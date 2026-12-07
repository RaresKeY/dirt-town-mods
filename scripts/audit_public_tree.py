#!/usr/bin/env python3
"""Static public-tree and release-archive hygiene audit for dirt-town-mods."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile


ROOT = Path(__file__).resolve().parents[1]

# Patterns that must never appear in public tracked text files or packaged docs/code.
FORBIDDEN_PATTERNS = (
    (r"/home/[a-zA-Z0-9._-]+", "hardcoded Linux home path"),
    (r"C:\\Users\\[a-zA-Z0-9._-]+", "hardcoded Windows user path"),
    (r"loginusers\.vdf|WantsOfflineMode", "Steam account file modification"),
    (r"\bFUN_14[0-9a-fA-F]+\b|\bDAT_14[0-9a-fA-F]+\b", "Ghidra auto-generated symbol"),
    (r"ImageGen|bake_atlas|surface-detail\.hlsl", "unshipped ImageGen/material reference"),
    (r"outlines\.patch", "obsolete static outlines.patch reference"),
)

FORBIDDEN_TRACKED_EXTENSIONS = {
    ".exe", ".dll", ".dxil", ".dxilpatch", ".dtmat", ".pack", ".patch", ".zip", ".7z", ".rar",
    ".so", ".lib", ".o", ".obj", ".elf", ".bin", ".pyc", ".pyo", ".png", ".jpg", ".mp4",
}

DOCUMENTATION_PNGS = {
    "mods/qh400-helicopter/qh400-showcase.png",
    "mods/tow-optimization/tow-chain-benchmarks.png",
    "mods/tow-optimization/tow-chain-benchmarks-v2.png",
}
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
QH4M_MAGIC = b"QH4M"
DTDP_MAGIC = b"DTDP0001"
DTMAT_MAGIC = b"DTMT\x01\x00\x00\x00"
ALLOWED_MOD_ASSET_EXTENSIONS = {".qh4m", ".wav"}
ALLOWED_SHADER_PACK_EXTENSIONS = {".dxilpatch", ".dtmat"}

FORBIDDEN_GAME_OR_VENDOR_FILES = {
    "dirttown.exe",
    "data.pack",
    "steam_api64.dll",
    "nvngx_dlss.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
}

NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")
FORBIDDEN_BINARY_MAGICS = (b"MZ", b"\x7fELF")

SELF_PATH = Path(__file__).resolve()


def tracked_files(repo: Path) -> list[Path]:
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


def scan_text(label: str, text: str) -> list[str]:
    findings: list[str] = []
    for pattern, reason in FORBIDDEN_PATTERNS:
        m = re.search(pattern, text)
        if m:
            findings.append(f"{label}: {reason} (matched {m.group(0)!r})")
    return findings


def audit_tree(repo: Path) -> list[str]:
    findings: list[str] = []
    for path in tracked_files(repo):
        rel = path.relative_to(repo).as_posix()
        if path.resolve() == SELF_PATH:
            continue
        if path.suffix.lower() in FORBIDDEN_TRACKED_EXTENSIONS:
            if rel in DOCUMENTATION_PNGS and path.is_file() and path.read_bytes().startswith(PNG_MAGIC):
                continue
            findings.append(f"{rel}: forbidden tracked binary/media extension {path.suffix}")
            continue
        if not path.is_file():
            continue
        raw = path.read_bytes()
        if raw[:2] == b"MZ" or raw[:4] == b"\x7fELF" or raw[:4] == b"DXBC":
            findings.append(f"{rel}: forbidden binary header {raw[:4]!r}")
            continue
        ext = path.suffix.lower()
        if ext in ALLOWED_MOD_ASSET_EXTENSIONS:
            if ext == ".qh4m" and raw[:4] != QH4M_MAGIC:
                findings.append(f"{rel}: invalid .qh4m mesh header {raw[:4]!r}")
            elif ext == ".wav" and not (raw[:4] == b"RIFF" and raw[8:12] == b"WAVE"):
                findings.append(f"{rel}: invalid .wav header {raw[:12]!r}")
            continue
        text = raw.decode("utf-8", errors="ignore")
        findings.extend(scan_text(rel, text))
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


def _is_allowed_release_binary(zip_name: str, member_name: str, declared_plugin_dll: str | None) -> bool:
    is_loader_zip = zip_name.startswith("dirt-town-native-mod-loader-")
    is_windows_portable = is_loader_zip and zip_name.endswith("-windows-x64.zip")

    if is_loader_zip and member_name == "runtime/version.dll":
        return True
    if declared_plugin_dll and member_name == declared_plugin_dll:
        return True
    if is_windows_portable and member_name.startswith("python/"):
        return Path(member_name).suffix.lower() in {".exe", ".dll", ".pyd"}
    return False


def audit_dist(dist_dir: Path) -> list[str]:
    findings: list[str] = []
    zips = sorted(dist_dir.glob("*.zip"))
    if not zips:
        return [f"{dist_dir}: no release .zip files found"]
    for zpath in zips:
        with zipfile.ZipFile(zpath, "r") as zf:
            declared_dll = _declared_plugin_dll(zf)
            is_shader_pack = _declared_shader_pack(zf)
            for info in zf.infolist():
                if info.is_dir():
                    continue
                name = info.filename
                ext = Path(name).suffix.lower()
                # Read only header for large .dtmat GPU texture atlases to avoid buffering 214 MiB per audit.
                if is_shader_pack and ext == ".dtmat":
                    with zf.open(info, "r") as stream:
                        hdr = stream.read(16)
                    if not hdr.startswith(DTMAT_MAGIC):
                        findings.append(f"{zpath.name}:{name}: invalid .dtmat GPU atlas header")
                    continue
                data = zf.read(info)
                for magic in NESTED_ARCHIVE_MAGICS:
                    if data.startswith(magic):
                        findings.append(f"{zpath.name}:{name}: nested archive rejected ({magic!r})")
                lower_base = Path(name).name.lower()
                if lower_base in FORBIDDEN_GAME_OR_VENDOR_FILES:
                    findings.append(f"{zpath.name}:{name}: forbidden game or vendor file")
                    continue
                allowed_bin = _is_allowed_release_binary(zpath.name, name, declared_dll)
                if not allowed_bin:
                    for magic in FORBIDDEN_BINARY_MAGICS:
                        if data.startswith(magic):
                            findings.append(f"{zpath.name}:{name}: forbidden native executable/DLL ({magic!r})")
                    if ext in {".exe", ".dll", ".dxil", ".pack", ".patch", ".pyc", ".png"}:
                        findings.append(f"{zpath.name}:{name}: forbidden packaged file type")
                    if ext == ".dxilpatch":
                        if not is_shader_pack or not data.startswith(DTDP_MAGIC):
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
                    findings.extend(scan_text(f"{zpath.name}:{name}", data.decode("utf-8", errors="ignore")))
    return findings


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dist", type=Path, help="Optional directory containing built release ZIPs to audit")
    args = parser.parse_args()

    findings = audit_tree(ROOT)
    if args.dist:
        findings.extend(audit_dist(args.dist.expanduser().resolve()))

    if findings:
        print("AUDIT FAILED:", file=sys.stderr)
        for item in findings:
            print(f"  - {item}", file=sys.stderr)
        return 1
    checked_scope = "source tree + release archives" if args.dist else "source tree"
    print(f"Public hygiene audit passed ({checked_scope}).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
