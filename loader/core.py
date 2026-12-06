"""Core operations for the Dirt Town Native Mod Loader.

Supports Windows and Linux Steam installations with verified stock backups,
one-click restore, standalone mod ZIP import, and separate-copy staging.
"""

from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import sys
import tempfile
import zipfile

from patcher import (
    BUILD_ID,
    STOCK_EXE_SHA256,
    SUPPORTED_MAGICS,
    apply_payload,
    inspect_payload,
    read_verified_provider,
    sha256_bytes,
    sha256_file,
)
import steam


STOCK_MANIFEST = "stock-files.sha256"
STATE_FILENAME = ".dt-mod-state.json"
ID_PATTERN = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")
MAX_IMPORT_BYTES = 64 * 1024 * 1024
MAX_IMPORT_FILES = 128


@dataclass(frozen=True)
class ProviderSpec:
    id: str
    filename: str
    label: str
    sha256: str
    required: bool
    source_url: str


@dataclass(frozen=True)
class ModPackage:
    id: str
    name: str
    version: str
    summary: str
    steam_app_id: str
    steam_build_id: str
    stock_exe_sha256: str
    patch_file: Path
    patch_magic: str
    providers: tuple[ProviderSpec, ...]
    root_dir: Path


@dataclass(frozen=True)
class GameStatus:
    game_dir: Path
    exe_sha256: str
    state: str  # "stock", "modded", "modified"
    active_mod_id: str | None
    active_mod_name: str | None
    active_mod_version: str | None
    backup_verified: bool
    backup_path: Path
    missing_stock_files: tuple[str, ...]


def default_data_dir() -> Path:
    if sys.platform == "win32":
        return Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local")) / "DirtTownNativeModLoader"
    return Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "dirt-town-native-mod-loader"


def backup_exe_path(data_dir: Path, build_id: str = BUILD_ID) -> Path:
    return data_dir / "backups" / build_id / "dirttown.exe"


def read_checksums(receipt: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line in receipt.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        digest, name = line.split("  ", 1)
        relative = PurePosixPath(name)
        if (not relative.parts or relative.is_absolute() or ".." in relative.parts
                or any(mark in name for mark in "\\:") or relative.as_posix() != name
                or name in entries or not re.fullmatch(r"[0-9a-f]{64}", digest)):
            raise ValueError(f"Invalid checksum entry in {receipt.name}")
        entries[name] = digest
    return entries


def load_stock_manifest(loader_dir: Path) -> dict[str, str]:
    manifest = loader_dir / STOCK_MANIFEST
    if not manifest.is_file():
        raise ValueError(f"Missing stock file checksum manifest: {manifest}")
    return read_checksums(manifest)


@contextmanager
def operation_lock(data_dir: Path):
    """Cross-platform non-blocking file lock preventing concurrent mutations."""
    data_dir.mkdir(parents=True, exist_ok=True)
    lock = data_dir / "loader.lock"
    if lock.is_symlink():
        raise ValueError("Loader lock must be a regular local file")
    with lock.open("a+b") as stream:
        if not stream.tell():
            stream.write(b"\0")
            stream.flush()
        stream.seek(0)
        try:
            if os.name == "nt":
                import msvcrt

                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl

                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError("Another loader operation is already running") from error
        try:
            yield
        finally:
            if os.name == "nt":
                import msvcrt

                stream.seek(0)
                msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)


def atomic_write(path: Path, data: bytes | bytearray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def _safe_relpath(name: str) -> PurePosixPath:
    rel = PurePosixPath(name)
    if (not rel.parts or rel.is_absolute() or ".." in rel.parts
            or any(ch in name for ch in ("\\", ":"))):
        raise ValueError(f"Unsafe relative path: {name}")
    return rel


def load_mod_manifest(mod_dir: Path) -> ModPackage:
    manifest_path = mod_dir / "mod.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        raise ValueError(f"Missing mod.json in {mod_dir}")
    raw = json.loads(manifest_path.read_text(encoding="utf-8"))
    if raw.get("schema") != 1:
        raise ValueError(f"Unsupported mod.json schema in {manifest_path}")
    mod_id = raw.get("id", "")
    if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid mod id {mod_id!r}")
    patch_cfg = raw.get("patch")
    if not isinstance(patch_cfg, dict):
        raise ValueError(f"Missing patch configuration in {manifest_path}")
    patch_rel = _safe_relpath(patch_cfg.get("file", ""))
    patch_path = (mod_dir / patch_rel).resolve()
    if not patch_path.is_relative_to(mod_dir.resolve()) or not patch_path.is_file():
        raise ValueError(f"Missing patch payload {patch_rel} for mod {mod_id}")
    magic = patch_cfg.get("magic", "")
    if magic.encode("ascii", errors="ignore") not in SUPPORTED_MAGICS:
        raise ValueError(f"Unsupported patch magic {magic!r} in {manifest_path}")
    info = inspect_payload(patch_path.read_bytes())
    if info["magic"] != magic:
        raise ValueError(f"Patch magic mismatch in {patch_path.name}: expected {magic}, got {info['magic']}")

    providers: list[ProviderSpec] = []
    for item in raw.get("providers", []):
        fname = item.get("filename", "")
        _safe_relpath(fname)
        if "/" in fname:
            raise ValueError(f"Provider filename must not contain folders: {fname}")
        digest = item.get("sha256", "")
        if not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError(f"Invalid provider SHA-256 in {manifest_path}")
        providers.append(ProviderSpec(
            id=str(item["id"]),
            filename=fname,
            label=str(item.get("label", fname)),
            sha256=digest,
            required=bool(item.get("required", True)),
            source_url=str(item.get("source_url", "")),
        ))

    return ModPackage(
        id=mod_id,
        name=str(raw.get("name", mod_id)),
        version=str(raw.get("version", "0.0.0")),
        summary=str(raw.get("summary", "")),
        steam_app_id=str(raw.get("steam_app_id", steam.APP_ID)),
        steam_build_id=str(raw.get("steam_build_id", BUILD_ID)),
        stock_exe_sha256=str(raw.get("stock_exe_sha256", STOCK_EXE_SHA256)),
        patch_file=patch_path,
        patch_magic=magic,
        providers=tuple(providers),
        root_dir=mod_dir.resolve(),
    )


def discover_mods(kit_dir: Path, data_dir: Path) -> list[ModPackage]:
    """Discover valid mod packages from imported data/mods and optional local kit/mods."""
    found: dict[str, ModPackage] = {}
    search_roots = [kit_dir / "mods", data_dir / "mods"]
    for root in search_roots:
        if not root.is_dir() or root.is_symlink():
            continue
        for child in sorted(root.iterdir()):
            if not child.is_dir() or child.is_symlink():
                continue
            if not (child / "mod.json").is_file():
                continue
            try:
                pkg = load_mod_manifest(child)
            except (OSError, ValueError, KeyError, json.JSONDecodeError):
                continue
            # Imported mods under data_dir override bundled copies with the same id.
            found[pkg.id] = pkg
    return sorted(found.values(), key=lambda m: (m.name.lower(), m.id))


def import_mod_zip(zip_path: Path, data_dir: Path) -> ModPackage:
    """Safely validate and import a standalone Dirt Town mod ZIP into data_dir/mods/<id>."""
    zip_path = zip_path.expanduser().resolve()
    if not zip_path.is_file():
        raise ValueError(f"Mod archive not found: {zip_path}")

    with zipfile.ZipFile(zip_path, "r") as archive:
        members = [info for info in archive.infolist() if not info.is_dir()]
        if not members or len(members) > MAX_IMPORT_FILES:
            raise ValueError("Archive file count is invalid or too large")
        total_bytes = sum(info.file_size for info in members)
        if total_bytes > MAX_IMPORT_BYTES:
            raise ValueError("Archive exceeds maximum uncompressed size limit")

        # Support either flat archives (mod.json at root) or single top-level folder archives.
        normalized: list[tuple[zipfile.ZipInfo, PurePosixPath]] = []
        for info in members:
            rel = _safe_relpath(info.filename)
            normalized.append((info, rel))
        top_dirs = {rel.parts[0] for _, rel in normalized if len(rel.parts) > 1}
        has_root_manifest = any(rel == PurePosixPath("mod.json") for _, rel in normalized)
        strip_prefix = None
        if not has_root_manifest and len(top_dirs) == 1:
            candidate = next(iter(top_dirs))
            if any(rel == PurePosixPath(candidate, "mod.json") for _, rel in normalized):
                strip_prefix = candidate

        mods_root = data_dir / "mods"
        mods_root.mkdir(parents=True, exist_ok=True)
        with operation_lock(data_dir):
            with tempfile.TemporaryDirectory(prefix=".import-", dir=mods_root) as td:
                staged = Path(td) / "pkg"
                staged.mkdir()
                for info, rel in normalized:
                    out_rel = PurePosixPath(*rel.parts[1:]) if strip_prefix else rel
                    if not out_rel.parts:
                        continue
                    data = archive.read(info)
                    # Reject nested archives inside mod ZIPs.
                    if data[:4] in (b"PK\x03\x04", b"PK\x05\x06") or data[:6] == b"7z\xbc\xaf\x27\x1c":
                        raise ValueError(f"Nested archive rejected: {out_rel.as_posix()}")
                    dest = staged / out_rel
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    dest.write_bytes(data)

                if (staged / "SHA256SUMS").is_file():
                    sums = read_checksums(staged / "SHA256SUMS")
                    for rel_name, expected_digest in sums.items():
                        target = staged / rel_name
                        if not target.is_file() or sha256_file(target) != expected_digest:
                            raise ValueError(f"Archive checksum mismatch for {rel_name}")

                pkg = load_mod_manifest(staged)
                dest_dir = mods_root / pkg.id
                if dest_dir.is_symlink():
                    raise ValueError(f"Mod destination must not be a symlink: {dest_dir}")
                if dest_dir.exists():
                    shutil.rmtree(dest_dir)
                staged.rename(dest_dir)
                return load_mod_manifest(dest_dir)


def _check_non_exe_stock_files(game_dir: Path, stock_files: dict[str, str]) -> list[str]:
    problems: list[str] = []
    for name, digest in stock_files.items():
        if name == "dirttown.exe":
            continue
        target = game_dir / name
        if not target.is_file() or target.is_symlink() or sha256_file(target) != digest:
            problems.append(name)
    return problems


def inspect_game(game_dir: Path, data_dir: Path, loader_dir: Path, check_all_files: bool = False) -> GameStatus:
    """Inspect a Steam Dirt Town installation and its backup/mod status."""
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    exe_hash = sha256_file(exe)
    bpath = backup_exe_path(data_dir)
    backup_ok = bpath.is_file() and not bpath.is_symlink() and sha256_file(bpath) == STOCK_EXE_SHA256

    state_path = game_dir / STATE_FILENAME
    active_id = active_name = active_version = None
    if exe_hash == STOCK_EXE_SHA256:
        status = "stock"
    elif state_path.is_file() and not state_path.is_symlink():
        try:
            meta = json.loads(state_path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            meta = {}
        if meta.get("patched_sha256") == exe_hash:
            status = "modded"
            active_id = meta.get("mod_id")
            active_name = meta.get("mod_name")
            active_version = meta.get("mod_version")
        else:
            status = "modified"
    else:
        status = "modified"

    missing: list[str] = []
    if check_all_files:
        stock_files = load_stock_manifest(loader_dir)
        missing = _check_non_exe_stock_files(game_dir, stock_files)

    return GameStatus(
        game_dir=game_dir,
        exe_sha256=exe_hash,
        state=status,
        active_mod_id=active_id,
        active_mod_name=active_name,
        active_mod_version=active_version,
        backup_verified=backup_ok,
        backup_path=bpath,
        missing_stock_files=tuple(missing),
    )


def _resolve_verified_stock_bytes(game_dir: Path, data_dir: Path, expected_sha256: str) -> tuple[bytes, bool]:
    """Return verified stock dirttown.exe bytes and whether game_dir currently holds stock."""
    exe = game_dir / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    current = exe.read_bytes()
    if sha256_bytes(current) == expected_sha256:
        return current, True
    bpath = backup_exe_path(data_dir)
    if bpath.is_file() and not bpath.is_symlink():
        backup = bpath.read_bytes()
        if sha256_bytes(backup) == expected_sha256:
            return backup, False
    raise ValueError(
        f"dirttown.exe does not match stock Dirt Town Steam build {BUILD_ID} and no verified backup exists. "
        "Run Steam 'Verify integrity of game files' before installing."
    )


def _collect_providers(mod: ModPackage, provider_paths: dict[str, Path | None], game_dir: Path | None) -> dict[str, bytes]:
    staged: dict[str, bytes] = {}
    for spec in mod.providers:
        supplied = provider_paths.get(spec.id)
        if supplied is not None:
            name, data = read_verified_provider(supplied.expanduser().resolve(), spec.filename, spec.sha256, spec.label)
            staged[name] = data
            continue
        # Reuse an already-verified DLL sitting in the game directory if present.
        if game_dir is not None:
            existing = game_dir / spec.filename
            if existing.is_file() and not existing.is_symlink() and sha256_file(existing) == spec.sha256:
                staged[spec.filename] = existing.read_bytes()
                continue
        if spec.required:
            raise ValueError(
                f"{mod.name} requires {spec.label} ({spec.filename}). "
                f"Download it locally from {spec.source_url or 'the vendor release'} and select it."
            )
    return staged


def install_to_steam(
    game_dir: Path,
    mod: ModPackage,
    data_dir: Path,
    loader_dir: Path,
    provider_paths: dict[str, Path | None] | None = None,
    verify_depot: bool = True,
) -> dict:
    """Back up stock dirttown.exe, apply mod patch atomically into Steam, and copy verified DLLs."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    provider_paths = provider_paths or {}

    if data_dir.is_relative_to(game_dir) or game_dir.is_relative_to(data_dir):
        raise ValueError("Choose loader storage outside the Steam game directory")

    with operation_lock(data_dir):
        if verify_depot:
            stock_files = load_stock_manifest(loader_dir)
            bad = _check_non_exe_stock_files(game_dir, stock_files)
            if bad:
                preview = ", ".join(bad[:5]) + (" ..." if len(bad) > 5 else "")
                raise ValueError(
                    f"Stock build {BUILD_ID} verification failed for {len(bad)} game file(s): {preview}"
                )

        stock_bytes, _ = _resolve_verified_stock_bytes(game_dir, data_dir, mod.stock_exe_sha256)
        bpath = backup_exe_path(data_dir, mod.steam_build_id)
        if not (bpath.is_file() and sha256_file(bpath) == mod.stock_exe_sha256):
            atomic_write(bpath, stock_bytes)
            if sha256_file(bpath) != mod.stock_exe_sha256:
                raise ValueError("Stock backup verification failed; aborted without modifying Steam")

        payload_bytes = mod.patch_file.read_bytes()
        patched_bytes = apply_payload(stock_bytes, payload_bytes)
        providers = _collect_providers(mod, provider_paths, game_dir)

        # Clean previously managed provider files from an earlier mod if switching mods.
        prev_state = game_dir / STATE_FILENAME
        prev_managed: set[str] = set()
        if prev_state.is_file() and not prev_state.is_symlink():
            try:
                prev_managed = set(json.loads(prev_state.read_text(encoding="utf-8")).get("managed_files", []))
            except (OSError, json.JSONDecodeError):
                prev_managed = set()

        for old_rel in prev_managed - set(providers):
            old_path = game_dir / old_rel
            if old_path.is_file() and not old_path.is_symlink():
                old_path.unlink()

        for fname, content in providers.items():
            atomic_write(game_dir / fname, content)
        atomic_write(game_dir / "dirttown.exe", patched_bytes)

        patched_hash = sha256_bytes(patched_bytes)
        if sha256_file(game_dir / "dirttown.exe") != patched_hash:
            raise ValueError("Post-install verification failed for dirttown.exe")

        state = {
            "schema": 1,
            "installer": "dirt-town-native-mod-loader",
            "mod_id": mod.id,
            "mod_name": mod.name,
            "mod_version": mod.version,
            "build_id": mod.steam_build_id,
            "stock_sha256": mod.stock_exe_sha256,
            "patched_sha256": patched_hash,
            "backup_path": str(bpath),
            "managed_files": sorted(providers),
        }
        atomic_write(game_dir / STATE_FILENAME, (json.dumps(state, indent=2) + "\n").encode("utf-8"))
        return state


def restore_steam(game_dir: Path, data_dir: Path) -> Path:
    """Restore verified stock dirttown.exe and remove managed mod files."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    with operation_lock(data_dir):
        bpath = backup_exe_path(data_dir)
        if not bpath.is_file() or bpath.is_symlink():
            raise ValueError(
                f"No verified stock backup found at {bpath}. "
                "Use Steam 'Verify integrity of game files' to restore stock files."
            )
        stock_bytes = bpath.read_bytes()
        if sha256_bytes(stock_bytes) != STOCK_EXE_SHA256:
            raise ValueError(f"Stock backup checksum mismatch at {bpath}")

        atomic_write(game_dir / "dirttown.exe", stock_bytes)
        if sha256_file(game_dir / "dirttown.exe") != STOCK_EXE_SHA256:
            raise ValueError("Post-restore verification failed for dirttown.exe")

        state_path = game_dir / STATE_FILENAME
        if state_path.is_file() and not state_path.is_symlink():
            try:
                meta = json.loads(state_path.read_text(encoding="utf-8"))
                for rel in meta.get("managed_files", []):
                    _safe_relpath(rel)
                    target = game_dir / rel
                    if target.is_file() and not target.is_symlink():
                        target.unlink()
            finally:
                state_path.unlink(missing_ok=True)
        return game_dir / "dirttown.exe"


def stage_copy(
    game_dir: Path,
    output_dir: Path,
    mod: ModPackage,
    data_dir: Path,
    provider_paths: dict[str, Path | None] | None = None,
) -> Path:
    """Write patched dirttown.exe and verified provider DLLs to a fresh folder without modifying Steam."""
    game_dir = game_dir.expanduser().resolve()
    output_dir = output_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    provider_paths = provider_paths or {}
    if output_dir.exists() or output_dir.is_symlink():
        raise ValueError(f"Choose a new output folder that does not exist yet: {output_dir}")
    if output_dir.is_relative_to(game_dir) or game_dir.is_relative_to(output_dir):
        raise ValueError("Choose a staging folder outside the Steam game directory")

    with operation_lock(data_dir):
        stock_bytes, _ = _resolve_verified_stock_bytes(game_dir, data_dir, mod.stock_exe_sha256)
        patched_bytes = apply_payload(stock_bytes, mod.patch_file.read_bytes())
        providers = _collect_providers(mod, provider_paths, game_dir)
        output_dir.mkdir(parents=True)
        (output_dir / "dirttown.exe").write_bytes(patched_bytes)
        for fname, content in providers.items():
            (output_dir / fname).write_bytes(content)
        return output_dir
