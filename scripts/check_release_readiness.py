#!/usr/bin/env python3
"""Clean-room release readiness, build-matrix parity, and package-recognition checker."""

from __future__ import annotations

import argparse
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile

if __package__:
    from .generate_stock_header import render_header
else:
    from generate_stock_header import render_header

ROOT = Path(__file__).resolve().parents[1]
SELF_PATH = Path(__file__).resolve()

DOCUMENTATION_PNGS = frozenset({
    "docs/download-bundle-guide.png",
    "mods/core-optimizations/core-optimizations-benchmarks.png",
    "mods/core-optimizations/tow-chain-benchmarks-v3.png",
    "mods/core-optimizations/tow-chain-benchmarks-v2.png",
    "mods/core-optimizations/tow-chain-benchmarks.png",
    "mods/multiplayer-optimizations/multiplayer-optimizations-benchmarks.png",
    "mods/outlines/outlines-benchmarks.png",
    "mods/qh400-helicopter/qh400-showcase.png",
})
LOADER_MEDIA_PNG_RE = re.compile(
    r"^(?:loader/media|mods/[a-z0-9][a-z0-9_-]{0,47}/media)/[a-z0-9][a-z0-9._-]{0,63}\.png$"
)
DIST_MEDIA_PNG_RE = re.compile(
    r"^(?:loader/media|media|mods/[a-z0-9][a-z0-9_-]{0,47}/media)/[a-z0-9][a-z0-9._-]{0,63}\.png$"
)
FORBIDDEN_TRACKED_EXTENSIONS = frozenset({
    ".exe", ".dll", ".dxil", ".dxilpatch", ".dtmat", ".pack", ".patch",
    ".zip", ".7z", ".rar", ".so", ".lib", ".o", ".obj", ".elf", ".bin",
    ".pyc", ".pyo", ".png", ".jpg", ".mp4",
})
ALLOWED_MOD_ASSET_EXTENSIONS = frozenset({".qh4m", ".wav"})
ALLOWED_SHADER_PACK_EXTENSIONS = frozenset({".dxilpatch", ".dtmat"})
FORBIDDEN_GAME_OR_VENDOR_FILES = frozenset({
    "dirttown.exe",
    "data.pack",
    "steam_api64.dll",
    "nvngx_dlss.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
})
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
QH4M_MAGIC = b"QH4M"
DTDP_MAGIC = b"DTDP0001"
DTMAT_MAGICS = (b"DTMT\x01\x00\x00\x00", b"DTMT\x02\x00\x00\x00")
NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")
FORBIDDEN_BINARY_MAGICS = (b"MZ", b"\x7fELF")

# Strictly generic credential/token shapes (never real secret values).
GENERIC_SECRET_PATTERNS = (
    (re.compile(r"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----"), "private key header"),
    (re.compile(r"\b(?:ghp|gho|ghu|ghs|ghr)_[A-Za-z0-9]{20,}\b"), "token pattern"),
    (re.compile(r"\bgithub_pat_[A-Za-z0-9_]{20,}\b"), "token pattern"),
    (re.compile(r"\bAKIA[0-9A-Z]{16}\b"), "cloud key pattern"),
    (re.compile(r"\bxox[baprs]-[A-Za-z0-9-]{10,}\b"), "chat token pattern"),
    (re.compile(r"\bAIza[0-9A-Za-z_-]{35}\b"), "API key pattern"),
)
HOME_PATH_PATTERN = re.compile(
    r"(?<![A-Za-z0-9_])(?:/home/[A-Za-z0-9._-]+/|C:\\Users\\[A-Za-z0-9._-]+\\)"
)
SUPPORTED_SHAS_CAP_RE = re.compile(r"\bchar\s+supported_shas\[(\d+)\]\s*;")
RAW_SUPPORTED_SHAS_RE = re.compile(r'"supported_exe_sha256"\s*:\s*\[([^\]]*)\]', re.S)


def _load_module(name: str, path: Path, extra_paths: tuple[Path, ...] = ()):
    added: list[str] = []
    for extra in extra_paths:
        text = str(extra)
        if text not in sys.path:
            sys.path.insert(0, text)
            added.append(text)
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError(f"Could not load module {name} from {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    try:
        spec.loader.exec_module(module)
    finally:
        for text in added:
            if text in sys.path:
                sys.path.remove(text)
    return module


def _tracked_files(repo: Path) -> list[Path]:
    res = subprocess.run(
        ["git", "-C", str(repo), "ls-files", "--cached", "--others", "--exclude-standard", "-z"],
        check=True,
        capture_output=True,
    )
    rels = [p for p in res.stdout.decode("utf-8").split("\0") if p]
    if not rels:
        out: list[Path] = []
        skip_dirs = {".git", ".local", "dist", "build", "__pycache__"}
        for path in sorted(repo.rglob("*")):
            if any(part in skip_dirs for part in path.relative_to(repo).parts):
                continue
            if path.is_file():
                out.append(path)
        return out
    return [repo / rel for rel in rels]


def _scan_generic_text(label: str, text: str, *, check_home_paths: bool) -> list[str]:
    findings: list[str] = []
    for rx, reason in GENERIC_SECRET_PATTERNS:
        if rx.search(text):
            findings.append(f"{label}: generic {reason} detected")
    if check_home_paths:
        m = HOME_PATH_PATTERN.search(text)
        if m:
            findings.append(f"{label}: hardcoded home path ({m.group(0)!r})")
    return findings


def _load_stock_exe_sha(manifest_path: Path) -> str | None:
    for line in manifest_path.read_text(encoding="utf-8").splitlines():
        entry = line.strip()
        if not entry:
            continue
        parts = entry.split("  ", 1)
        if len(parts) == 2 and parts[1] == "dirttown.exe" and re.fullmatch(r"[0-9a-f]{64}", parts[0]):
            return parts[0]
    return None


def _parse_loader_version(loader_core_path: Path) -> str | None:
    m = re.search(r'^LOADER_VERSION\s*=\s*"([^"]+)"', loader_core_path.read_text(encoding="utf-8"), re.M)
    return m.group(1) if m else None


def check_build_and_manifest_parity(repo: Path) -> list[str]:
    """Verify build tables, stock manifests, mod.json matrices, host buffer headroom, catalog, and docs."""
    findings: list[str] = []
    repo = repo.resolve()
    loader_dir = repo / "loader"
    scripts_dir = repo / "scripts"
    host_core = repo / "host" / "host_core.h"

    try:
        verify_mod = _load_module("_dt_rr_verify", loader_dir / "verify.py")
        policy_mod = _load_module("_dt_rr_policy", scripts_dir / "release_policy.py")
        offsets_mod = _load_module("_dt_rr_offsets", scripts_dir / "verify_plugin_offsets.py", (scripts_dir,))
    except Exception as exc:
        return [f"failed to load repository policy/verification modules: {exc}"]

    known_stock: dict[str, tuple[str, str]] = dict(verify_mod.KNOWN_STOCK_BUILDS)
    header = repo / "sdk" / "dt_stock_builds.h"
    if not header.is_file() or header.read_text(encoding="ascii") != render_header(known_stock):
        findings.append("sdk/dt_stock_builds.h: regenerate with scripts/generate_stock_header.py")
    known_labels: dict[str, str] = dict(verify_mod.KNOWN_BUILD_LABELS)
    build_shas: dict[str, str] = dict(offsets_mod.BUILD_SHAS)
    partial_builds: dict[str, frozenset[str]] = dict(policy_mod.PARTIAL_SUPPORT_BUILDS)
    held_mods: frozenset[str] = frozenset(policy_mod.HELD_RELEASE_MOD_IDS)
    audited_mods: tuple[str, ...] = tuple(offsets_mod.AUDITED_MODS)

    sha_by_build: dict[str, str] = {}
    for sha, (bid, manifest_name) in known_stock.items():
        if bid in sha_by_build:
            findings.append(f"loader/verify.py: duplicate build ID {bid!r} in KNOWN_STOCK_BUILDS")
        sha_by_build[bid] = sha
        manifest_path = loader_dir / manifest_name
        if not manifest_path.is_file():
            findings.append(f"loader/{manifest_name}: missing stock manifest for build {bid}")
            continue
        exe_sha = _load_stock_exe_sha(manifest_path)
        if exe_sha != sha:
            findings.append(
                f"loader/{manifest_name}: dirttown.exe digest {exe_sha!r} != KNOWN_STOCK_BUILDS[{bid}] ({sha})"
            )

    if set(known_labels.keys()) != set(sha_by_build.keys()):
        missing = sorted(set(sha_by_build) - set(known_labels))
        extra = sorted(set(known_labels) - set(sha_by_build))
        findings.append(f"loader/verify.py: KNOWN_BUILD_LABELS drift (missing={missing}, extra={extra})")

    if build_shas != sha_by_build:
        missing = sorted(set(sha_by_build) - set(build_shas))
        extra = sorted(set(build_shas) - set(sha_by_build))
        mismatched = sorted(b for b in set(sha_by_build) & set(build_shas) if sha_by_build[b] != build_shas[b])
        findings.append(
            f"scripts/verify_plugin_offsets.py: BUILD_SHAS mismatch vs KNOWN_STOCK_BUILDS "
            f"(missing={missing}, extra={extra}, mismatched={mismatched})"
        )

    for bid in sorted(set(partial_builds) - set(sha_by_build)):
        findings.append(f"scripts/release_policy.py: PARTIAL_SUPPORT_BUILDS references unknown build {bid}")

    supported_shas_cap: int | None = None
    if host_core.is_file():
        m = SUPPORTED_SHAS_CAP_RE.search(host_core.read_text(encoding="utf-8"))
        if m:
            supported_shas_cap = int(m.group(1))
        else:
            findings.append("host/host_core.h: could not parse char supported_shas[N] capacity")
    else:
        findings.append("host/host_core.h: missing")

    all_builds = set(sha_by_build.keys())
    manifests = sorted((repo / "mods").glob("*/mod.json"))
    if not manifests:
        findings.append("mods/*/mod.json: no plugin manifests found")
    seen = set()
    for manifest_path in manifests:
        rel = manifest_path.relative_to(repo).as_posix()
        try:
            raw_text = manifest_path.read_text(encoding="utf-8")
            meta = json.loads(raw_text)
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            findings.append(f"{rel}: unreadable manifest ({exc})")
            continue
        if not isinstance(meta, dict):
            findings.append(f"{rel}: manifest must be an object")
            continue
        mod_id = meta.get("id")
        if not isinstance(mod_id, str) or not mod_id:
            findings.append(f"{rel}: missing id")
            continue
        if manifest_path.parent.name != mod_id or mod_id in seen or mod_id not in audited_mods:
            findings.append(f"{rel}: unexpected plugin identity {mod_id!r}")
        seen.add(mod_id)
        if meta.get("schema") != 2 or not isinstance(meta.get("plugin"), dict):
            findings.append(f"{rel}: expected a schema 2 native plugin")
            continue
        primary_bid = meta.get("steam_build_id")
        primary_sha = meta.get("stock_exe_sha256")
        if primary_bid not in sha_by_build or sha_by_build[primary_bid] != primary_sha:
            findings.append(f"{rel}: steam_build_id={primary_bid!r} does not match stock_exe_sha256")

        sup_builds = meta.get("supported_steam_builds")
        sup_shas = meta.get("supported_exe_sha256")
        if not isinstance(sup_builds, list) or not isinstance(sup_shas, list):
            findings.append(f"{rel}: missing supported_steam_builds or supported_exe_sha256 list")
            continue
        if len(sup_builds) != len(sup_shas):
            findings.append(f"{rel}: supported_steam_builds ({len(sup_builds)}) != supported_exe_sha256 ({len(sup_shas)})")
            continue
        if not all(isinstance(v, str) for v in [*sup_builds, *sup_shas]):
            findings.append(f"{rel}: non-string build or digest")
            continue
        if len(set(sup_builds)) != len(sup_builds) or len(set(sup_shas)) != len(sup_shas):
            findings.append(f"{rel}: duplicate entries in supported_steam_builds or supported_exe_sha256")
            continue
        for bid, sha in zip(sup_builds, sup_shas):
            if sha_by_build.get(bid) != sha:
                findings.append(f"{rel}: build {bid!r} paired with mismatched SHA-256 {sha!r}")

        expected_builds = {
            bid for bid in all_builds if bid not in partial_builds or mod_id in partial_builds[bid]
        }
        actual_builds = set(sup_builds)
        if actual_builds != expected_builds:
            missing = sorted(expected_builds - actual_builds)
            extra = sorted(actual_builds - expected_builds)
            findings.append(f"{rel}: build matrix drift vs policy (missing={missing}, extra={extra})")

        if supported_shas_cap is not None:
            raw_match = RAW_SUPPORTED_SHAS_RE.search(raw_text)
            if not raw_match:
                findings.append(f"{rel}: could not measure supported_exe_sha256")
            else:
                lf_inner = raw_match.group(1).replace("\r\n", "\n")
                crlf_inner = lf_inner.replace("\n", "\r\n")
                worst_len = max(len(lf_inner.encode("utf-8")), len(crlf_inner.encode("utf-8")))
                if worst_len + 1 >= supported_shas_cap:
                    findings.append(
                        f"{rel}: supported_exe_sha256 raw length ({worst_len} B CRLF) exceeds "
                        f"host/host_core.h supported_shas[{supported_shas_cap}] capacity"
                    )

    for missing in sorted(set(audited_mods) - seen):
        findings.append(f"mods/{missing}/mod.json: missing audited plugin")
    for bid, mods in partial_builds.items():
        for unknown in sorted(set(mods) - set(audited_mods)):
            findings.append(f"Partial build {bid} lists unknown plugin {unknown}")
    catalog_path = loader_dir / "native-hook-catalog.json"
    loader_version = _parse_loader_version(loader_dir / "core.py")
    if not catalog_path.is_file():
        findings.append("loader/native-hook-catalog.json: missing")
    else:
        try:
            catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            findings.append(f"loader/native-hook-catalog.json: invalid JSON ({exc})")
            catalog = None
        if isinstance(catalog, dict):
            expected_release = f"v{loader_version}" if loader_version else None
            if expected_release and catalog.get("release") != expected_release:
                findings.append(
                    f"loader/native-hook-catalog.json: release={catalog.get('release')!r} != {expected_release!r}"
                )
            builds_map = catalog.get("builds")
            if not isinstance(builds_map, dict):
                findings.append("loader/native-hook-catalog.json: missing builds object")
            else:
                if set(builds_map.keys()) != set(known_stock.keys()):
                    missing = sorted(known_stock[s][0] for s in set(known_stock) - set(builds_map))
                    extra = sorted(set(builds_map) - set(known_stock))
                    findings.append(
                        f"loader/native-hook-catalog.json: builds drift (missing={missing}, extra={extra})"
                    )
                for sha, record in builds_map.items():
                    if sha not in known_stock or not isinstance(record, dict):
                        continue
                    bid = known_stock[sha][0]
                    if record.get("build_id") != bid:
                        findings.append(
                            f"loader/native-hook-catalog.json: {sha[:12]} build_id={record.get('build_id')!r} != {bid!r}"
                        )
                    allowed_mods = set(audited_mods) - held_mods
                    if bid in partial_builds:
                        allowed_mods &= partial_builds[bid]
                    actual_mods = {m for m in record.get("mods", {}) if m != "<host>"}
                    if actual_mods != allowed_mods:
                        missing_m = sorted(allowed_mods - actual_mods)
                        extra_m = sorted(actual_mods - allowed_mods)
                        findings.append(
                            f"loader/native-hook-catalog.json: build {bid} mods drift "
                            f"(missing={missing_m}, extra={extra_m})"
                        )

    newest_full = sorted((bid for bid in all_builds if bid not in partial_builds), key=int, reverse=True)
    newest_public = sorted(
        (bid for bid in all_builds if known_labels.get(bid, "").lower().startswith("public")),
        key=int,
        reverse=True,
    )
    required_doc_bids = sorted({*(newest_full[:2]), *(newest_public[:1])}, key=int, reverse=True)
    for doc_rel in ("README.md", "PROVENANCE.md", "specs/_readme.md", "specs/mod-loader.md"):
        doc_path = repo / doc_rel
        if not doc_path.is_file():
            findings.append(f"{doc_rel}: missing required doc")
            continue
        text = doc_path.read_text(encoding="utf-8")
        for bid in required_doc_bids:
            if bid not in text:
                findings.append(f"{doc_rel}: missing latest build reference {bid}")

    index_path = repo / "specs" / "_readme.md"
    if index_path.is_file():
        index_text = index_path.read_text(encoding="utf-8")
        for rel_link in re.findall(r"\]\(([^)]+\.md)\)", index_text):
            if not (index_path.parent / rel_link).is_file():
                findings.append(f"specs/_readme.md: broken link {rel_link!r}")
        chk = subprocess.run(
            ["git", "-C", str(repo), "check-ignore", "specs/_readme.md"],
            capture_output=True,
            text=True,
        )
        if chk.returncode == 0:
            findings.append("specs/_readme.md: must not be git-ignored")

    return findings


def audit_clean_room_tree(repo: Path) -> list[str]:
    """Generic clean-room tree audit (no private literals or secret values)."""
    findings: list[str] = []
    repo = repo.resolve()
    for path in _tracked_files(repo):
        rel = path.relative_to(repo).as_posix()
        if path.resolve() == SELF_PATH or not path.is_file():
            continue
        ext = path.suffix.lower()
        if ext in FORBIDDEN_TRACKED_EXTENSIONS:
            if (rel in DOCUMENTATION_PNGS or LOADER_MEDIA_PNG_RE.fullmatch(rel)) and path.read_bytes().startswith(PNG_MAGIC):
                continue
            findings.append(f"{rel}: forbidden tracked binary/media extension {ext}")
            continue
        raw = path.read_bytes()
        if raw[:2] == b"MZ" or raw[:4] == b"\x7fELF" or raw[:4] == b"DXBC":
            findings.append(f"{rel}: forbidden binary header {raw[:4]!r}")
            continue
        if ext in ALLOWED_MOD_ASSET_EXTENSIONS:
            if ext == ".qh4m" and raw[:4] != QH4M_MAGIC:
                findings.append(f"{rel}: invalid .qh4m mesh header {raw[:4]!r}")
            elif ext == ".wav" and not (raw[:4] == b"RIFF" and raw[8:12] == b"WAVE"):
                findings.append(f"{rel}: invalid .wav header {raw[:12]!r}")
            continue
        text = raw.decode("utf-8", errors="ignore")
        findings.extend(_scan_generic_text(rel, text, check_home_paths=not rel.startswith("tests/")))
    return findings


def _declared_plugin_dll(zf: zipfile.ZipFile) -> str | None:
    if "mod.json" not in zf.namelist():
        return None
    try:
        meta = json.loads(zf.read("mod.json").decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError):
        return None
    if meta.get("schema") == 2 and isinstance(meta.get("plugin"), dict):
        dll = meta["plugin"].get("dll")
        if isinstance(dll, str) and "/" not in dll and dll.lower().endswith(".dll"):
            return dll
    return None


def _declared_shader_pack(zf: zipfile.ZipFile) -> bool:
    if "mod.json" not in zf.namelist():
        return False
    try:
        meta = json.loads(zf.read("mod.json").decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError):
        return False
    return meta.get("schema") == 2 and isinstance(meta.get("shader_pack"), dict)


def _bundle_declarations(zf: zipfile.ZipFile) -> tuple[set[str], set[str]]:
    dlls: set[str] = set()
    shader_roots: set[str] = set()
    for name in zf.namelist():
        parts = Path(name).parts
        if len(parts) == 3 and parts[0] == "mods" and parts[2] == "mod.json":
            try:
                meta = json.loads(zf.read(name).decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                continue
            if meta.get("schema") != 2:
                continue
            mod_root = f"mods/{parts[1]}/"
            plugin = meta.get("plugin")
            if isinstance(plugin, dict):
                dll = plugin.get("dll")
                if isinstance(dll, str) and "/" not in dll and dll.lower().endswith(".dll"):
                    dlls.add(f"{mod_root}{dll}")
            if isinstance(meta.get("shader_pack"), dict):
                shader_roots.add(mod_root)
    return dlls, shader_roots


def _is_allowed_release_binary(
    zip_name: str,
    member_name: str,
    declared_plugin_dll: str | None,
    bundle_plugin_dlls: set[str] | None = None,
) -> bool:
    is_loader_zip = zip_name.startswith("dirt-town-native-mod-loader-")
    is_bundle_zip = zip_name.startswith("dirt-town-all-mods-bundle-")
    is_windows_portable = (is_loader_zip or is_bundle_zip) and zip_name.endswith("-windows-x64.zip")
    if (is_loader_zip or is_bundle_zip) and member_name == "runtime/version.dll":
        return True
    if declared_plugin_dll and member_name == declared_plugin_dll:
        return True
    if bundle_plugin_dlls and member_name in bundle_plugin_dlls:
        return True
    if is_windows_portable and member_name.startswith("python/"):
        return Path(member_name).suffix.lower() in {".exe", ".dll", ".pyd"}
    return False


def _audit_release_bundle_at_top(dist_dir: Path) -> list[str]:
    findings: list[str] = []
    release_files = [
        p.name for p in dist_dir.iterdir()
        if p.is_file() and (p.suffix.lower() == ".zip" or p.name == "SHA256SUMS")
    ]
    zips = sorted(n for n in release_files if n.lower().endswith(".zip"))
    sorted_assets = sorted(release_files, key=lambda name: (name.casefold(), name))
    win_bundles = [
        n for n in sorted_assets
        if n.startswith("dirt-town-all-mods-bundle-") and n.endswith("-windows-x64.zip")
    ]
    cross_bundles = [
        n for n in sorted_assets
        if n.startswith("dirt-town-all-mods-bundle-") and n.endswith(".zip") and not n.endswith("-windows-x64.zip")
    ]
    if len(win_bundles) != 1:
        findings.append(
            f"{dist_dir.name}: missing mandatory Windows x64 All-in-One Bundle "
            f"(dirt-town-all-mods-bundle-*-b*-windows-x64.zip; found {len(win_bundles)})"
        )
    if len(cross_bundles) != 1:
        findings.append(
            f"{dist_dir.name}: missing mandatory cross-platform All-in-One Bundle "
            f"(dirt-town-all-mods-bundle-*-b*.zip; found {len(cross_bundles)})"
        )
    if len(win_bundles) == 1 and len(cross_bundles) == 1:
        expected_top = [win_bundles[0], cross_bundles[0]]
        if sorted_assets[:2] != expected_top:
            findings.append(
                f"{dist_dir.name}: All-in-One Bundles must sort #1 and #2 at top of GitHub Releases; "
                f"expected {expected_top}, got {sorted_assets[:2]}"
            )
    sums_path = dist_dir / "SHA256SUMS"
    if not sums_path.is_file():
        findings.append(f"{dist_dir.name}: missing SHA256SUMS")
    else:
        listed: set[str] = set()
        for raw_line in sums_path.read_text(encoding="utf-8").splitlines():
            line = raw_line.strip()
            if not line:
                continue
            parts = line.split("  ", 1)
            if len(parts) != 2 or len(parts[0]) != 64:
                findings.append(f"{dist_dir.name}: malformed SHA256SUMS entry {raw_line!r}")
                continue
            listed.add(parts[1])
        missing = sorted(set(zips) - listed)
        extra = sorted(listed - set(zips))
        if missing:
            findings.append(f"{dist_dir.name}: SHA256SUMS missing archive(s): {', '.join(missing)}")
        if extra:
            findings.append(f"{dist_dir.name}: SHA256SUMS references absent archive(s): {', '.join(extra)}")
    return findings


def audit_clean_room_dist(dist_dir: Path, *, allow_partial_dev: bool = False) -> list[str]:
    """Generic clean-room audit of built release archives."""
    findings: list[str] = []
    zips = sorted(dist_dir.glob("*.zip"))
    if not zips:
        return [f"{dist_dir}: no release .zip files found"]
    if not allow_partial_dev:
        findings.extend(_audit_release_bundle_at_top(dist_dir))
    for zpath in zips:
        with zipfile.ZipFile(zpath, "r") as zf:
            declared_dll = _declared_plugin_dll(zf)
            is_shader_pack = _declared_shader_pack(zf)
            bundle_dlls, bundle_shader_roots = (
                _bundle_declarations(zf) if zpath.name.startswith("dirt-town-all-mods-bundle-") else (set(), set())
            )
            for info in zf.infolist():
                if info.is_dir():
                    continue
                name = info.filename
                ext = Path(name).suffix.lower()
                member_is_shader_pack = is_shader_pack or any(name.startswith(r) for r in bundle_shader_roots)
                if member_is_shader_pack and ext == ".dtmat":
                    with zf.open(info, "r") as stream:
                        hdr = stream.read(16)
                    if not any(hdr.startswith(m) for m in DTMAT_MAGICS):
                        findings.append(f"{zpath.name}:{name}: invalid .dtmat GPU atlas header")
                    continue
                data = zf.read(info)
                for magic in NESTED_ARCHIVE_MAGICS:
                    if data.startswith(magic):
                        findings.append(f"{zpath.name}:{name}: nested archive rejected ({magic!r})")
                if Path(name).name.lower() in FORBIDDEN_GAME_OR_VENDOR_FILES:
                    findings.append(f"{zpath.name}:{name}: forbidden game or vendor file")
                    continue
                allowed_bin = _is_allowed_release_binary(zpath.name, name, declared_dll, bundle_dlls)
                if not allowed_bin:
                    for magic in FORBIDDEN_BINARY_MAGICS:
                        if data.startswith(magic):
                            findings.append(f"{zpath.name}:{name}: forbidden native executable/DLL ({magic!r})")
                    if ext in {".exe", ".dll", ".dxil", ".pack", ".patch", ".pyc", ".png"}:
                        if ext == ".png" and DIST_MEDIA_PNG_RE.fullmatch(name) and data.startswith(PNG_MAGIC):
                            continue
                        findings.append(f"{zpath.name}:{name}: forbidden packaged file type")
                    if ext == ".dxilpatch" and (not member_is_shader_pack or not data.startswith(DTDP_MAGIC)):
                        findings.append(f"{zpath.name}:{name}: invalid or undeclared .dxilpatch")
                    if ext == ".dtmat":
                        findings.append(f"{zpath.name}:{name}: undeclared .dtmat outside shader_pack")
                    if ext == ".qh4m" and data[:4] != QH4M_MAGIC:
                        findings.append(f"{zpath.name}:{name}: invalid .qh4m mesh header")
                    if ext == ".wav" and not (data[:4] == b"RIFF" and data[8:12] == b"WAVE"):
                        findings.append(f"{zpath.name}:{name}: invalid .wav header")
                if (
                    not allowed_bin
                    and not name.startswith("python/")
                    and ext not in ALLOWED_MOD_ASSET_EXTENSIONS
                    and ext not in ALLOWED_SHADER_PACK_EXTENSIONS
                ):
                    findings.extend(
                        _scan_generic_text(
                            f"{zpath.name}:{name}",
                            data.decode("utf-8", errors="ignore"),
                            check_home_paths=True,
                        )
                    )
    return findings


def _index_mod_zips(dist_dir: Path) -> tuple[dict[str, tuple[Path, list[str]]], list[str]]:
    indexed: dict[str, tuple[Path, list[str]]] = {}
    findings: list[str] = []
    for zpath in sorted(dist_dir.glob("*.zip")):
        if zpath.name.startswith(("dirt-town-all-mods-bundle-", "dirt-town-native-mod-loader-")):
            continue
        with zipfile.ZipFile(zpath, "r") as zf:
            manifest_name = None
            for name in zf.namelist():
                if name == "mod.json" or re.fullmatch(r"mods/[^/]+/mod\.json", name):
                    manifest_name = name
                    break
            if manifest_name is None:
                continue
            try:
                meta = json.loads(zf.read(manifest_name).decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                findings.append(f"{zpath.name}: invalid {manifest_name} ({exc})")
                continue
            mod_id = meta.get("id")
            if not isinstance(mod_id, str) or not mod_id:
                findings.append(f"{zpath.name}: missing id in {manifest_name}")
                continue
            if mod_id in indexed:
                findings.append(f"{zpath.name}: duplicate standalone archive for mod id {mod_id!r}")
                continue
            reqs = [r for r in meta.get("requires", []) if isinstance(r, str)]
            indexed[mod_id] = (zpath, reqs)
    return indexed, findings


def verify_dist_packages_recognized(dist_dir: Path, loader_dir: Path) -> list[str]:
    """Run real loader.package_check.check_package() on every standalone mod ZIP."""
    loader_path = str(loader_dir.resolve())
    indexed, findings = _index_mod_zips(dist_dir)
    if not indexed:
        return findings + [f"{dist_dir}: no standalone mod ZIPs found for package recognition check"]

    def collect_deps(mod_id: str) -> list[Path]:
        seen: set[str] = {mod_id}
        stack = list(indexed[mod_id][1])
        deps: list[Path] = []
        while stack:
            req_id = stack.pop(0)
            if req_id in seen:
                continue
            seen.add(req_id)
            if req_id in indexed:
                dep_path, dep_reqs = indexed[req_id]
                deps.append(dep_path)
                stack.extend(dep_reqs)
        return deps

    added = loader_path not in sys.path
    if added:
        sys.path.insert(0, loader_path)
    try:
        # Keep loader_dir on sys.path through execution because core.import_mod_zip lazily imports siblings.
        import package_check

        for mod_id, (zpath, _) in sorted(indexed.items()):
            report = package_check.check_package(zpath, collect_deps(mod_id), (), loader_dir.resolve())
            for err in report.errors:
                findings.append(f"package_check({zpath.name}): {err}")
    finally:
        if added and loader_path in sys.path:
            sys.path.remove(loader_path)
    return findings


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, default=ROOT, help="Repository root to check")
    parser.add_argument("--dist", type=Path, help="Optional release ZIP directory to audit")
    parser.add_argument(
        "--allow-partial-dev",
        action="store_true",
        help="Skip All-in-One Bundle top-of-downloads check for partial dev scratch zips",
    )
    parser.add_argument(
        "--check-packages",
        action="store_true",
        help="Validate every standalone mod ZIP in --dist via loader.package_check.check_package()",
    )
    parser.add_argument(
        "--skip-tree",
        action="store_true",
        help="Skip source tree clean-room and parity checks",
    )
    args = parser.parse_args()

    repo = args.repo.expanduser().resolve()
    findings: list[str] = []
    if not args.skip_tree:
        findings.extend(audit_clean_room_tree(repo))
        findings.extend(check_build_and_manifest_parity(repo))
    if args.dist:
        dist_dir = args.dist.expanduser().resolve()
        findings.extend(audit_clean_room_dist(dist_dir, allow_partial_dev=args.allow_partial_dev))
        if args.check_packages:
            findings.extend(verify_dist_packages_recognized(dist_dir, repo / "loader"))
    elif args.check_packages:
        parser.error("--check-packages requires --dist")

    if findings:
        print("RELEASE READINESS FAILED:", file=sys.stderr)
        for item in findings:
            print(f"  - {item}", file=sys.stderr)
        return 1
    scope = "dist + package recognition" if args.check_packages else ("tree + dist" if args.dist else "tree + parity")
    print(f"Release readiness check passed ({scope}).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
