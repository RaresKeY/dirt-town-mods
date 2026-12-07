"""Core operations for the Dirt Town Native Mod Loader (v0.2.0 runtime plugin host).

Manages the version.dll runtime plugin host and multiple simultaneous standalone
plugin DLLs under <game_dir>/mods/<id>/ without ever modifying dirttown.exe on disk.
"""

from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass
import json
import os
from pathlib import Path, PurePosixPath
import re
import secrets
import shutil
import sys
import tempfile
import zipfile

import steam
from verify import (
    BUILD_ID,
    STOCK_EXE_SHA256,
    read_verified_provider,
    sha256_bytes,
    sha256_file,
    verify_win64_dll,
)


STOCK_MANIFEST = "stock-files.sha256"
STATE_FILENAME = ".dt-mod-state.json"
CONFIG_FILENAME = "dt_mods.toml"
INGAME_CONFIG_FILENAME = "dt_mods.ingame.toml"
INGAME_CONTROL_ID = "ingame-control"
INGAME_HEADER = "# Base SHA-256: "
HOST_DLL_NAME = "version.dll"
LOG_FILENAME = "dt_mod_loader.log"
ID_PATTERN = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")
MAX_IMPORT_BYTES = 64 * 1024 * 1024
MAX_IMPORT_FILES = 128
HOST_ABI_VERSION = 1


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
    plugin_dll: Path
    plugin_dll_name: str
    abi_version: int
    default_priority: int
    conflicts: tuple[str, ...]
    providers: tuple[ProviderSpec, ...]
    root_dir: Path


@dataclass(frozen=True)
class GameStatus:
    game_dir: Path
    exe_sha256: str
    exe_is_stock: bool
    host_installed: bool
    host_up_to_date: bool
    active_mods: tuple[str, ...]
    has_log: bool
    missing_stock_files: tuple[str, ...]


def default_data_dir() -> Path:
    if sys.platform == "win32":
        return Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local")) / "DirtTownNativeModLoader"
    return Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "dirt-town-native-mod-loader"


def find_host_dll(kit_dir: Path, loader_dir: Path) -> Path | None:
    """Locate the bundled version.dll runtime host binary."""
    for candidate in (
        kit_dir / "runtime" / HOST_DLL_NAME,
        loader_dir / "runtime" / HOST_DLL_NAME,
        kit_dir / ".local/build" / HOST_DLL_NAME,
    ):
        if candidate.is_file() and not candidate.is_symlink():
            return candidate.resolve()
    return None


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
    if raw.get("schema") != 2:
        raise ValueError(f"Unsupported mod.json schema {raw.get('schema')!r} (expected 2) in {manifest_path}")
    mod_id = raw.get("id", "")
    if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid mod id {mod_id!r}")

    plugin_cfg = raw.get("plugin")
    if not isinstance(plugin_cfg, dict):
        raise ValueError(f"Missing plugin section in {manifest_path}")
    dll_name = plugin_cfg.get("dll", "")
    dll_rel = _safe_relpath(dll_name)
    if len(dll_rel.parts) != 1 or not dll_name.lower().endswith(".dll"):
        raise ValueError(f"Plugin dll must be a top-level .dll filename: {dll_name!r}")
    dll_path = (mod_dir / dll_rel).resolve()
    if not dll_path.is_relative_to(mod_dir.resolve()):
        raise ValueError(f"Unsafe plugin path for {mod_id}")
    verify_win64_dll(dll_path)

    abi_ver = int(plugin_cfg.get("abi_version", 1))
    if abi_ver != HOST_ABI_VERSION:
        raise ValueError(f"Plugin {mod_id} targets ABI v{abi_ver}; this host supports ABI v{HOST_ABI_VERSION}")
    default_prio = int(plugin_cfg.get("priority", 50))

    conflicts: list[str] = []
    for cid in raw.get("conflicts", []):
        if not isinstance(cid, str) or not ID_PATTERN.fullmatch(cid):
            raise ValueError(f"Invalid conflict mod id {cid!r} in {manifest_path}")
        if cid != mod_id and cid not in conflicts:
            conflicts.append(cid)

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
        plugin_dll=dll_path,
        plugin_dll_name=dll_name,
        abi_version=abi_ver,
        default_priority=default_prio,
        conflicts=tuple(conflicts),
        providers=tuple(providers),
        root_dir=mod_dir.resolve(),
    )


def discover_mods(kit_dir: Path, data_dir: Path) -> list[ModPackage]:
    """Discover valid runtime plugin packages from data_dir/mods and optional kit_dir/mods."""
    found: dict[str, ModPackage] = {}
    for root in (kit_dir / "mods", data_dir / "mods"):
        if not root.is_dir() or root.is_symlink():
            continue
        for child in sorted(root.iterdir()):
            if not child.is_dir() or child.is_symlink() or not (child / "mod.json").is_file():
                continue
            try:
                pkg = load_mod_manifest(child)
            except (OSError, ValueError, KeyError, json.JSONDecodeError):
                continue
            found[pkg.id] = pkg
    return sorted(found.values(), key=lambda m: (-m.default_priority, m.name.lower(), m.id))


def import_mod_zip(zip_path: Path, data_dir: Path) -> ModPackage:
    """Safely validate and import a standalone Dirt Town plugin ZIP into data_dir/mods/<id>."""
    zip_path = zip_path.expanduser().resolve()
    if not zip_path.is_file():
        raise ValueError(f"Mod archive not found: {zip_path}")

    with zipfile.ZipFile(zip_path, "r") as archive:
        members = [info for info in archive.infolist() if not info.is_dir()]
        if not members or len(members) > MAX_IMPORT_FILES:
            raise ValueError("Archive file count is invalid or too large")
        if sum(info.file_size for info in members) > MAX_IMPORT_BYTES:
            raise ValueError("Archive exceeds maximum uncompressed size limit")

        normalized: list[tuple[zipfile.ZipInfo, PurePosixPath]] = []
        for info in members:
            normalized.append((info, _safe_relpath(info.filename)))
        top_dirs = {rel.parts[0] for _, rel in normalized if len(rel.parts) > 1}
        has_root = any(rel == PurePosixPath("mod.json") for _, rel in normalized)
        strip_prefix = None
        if not has_root and len(top_dirs) == 1:
            cand = next(iter(top_dirs))
            if any(rel == PurePosixPath(cand, "mod.json") for _, rel in normalized):
                strip_prefix = cand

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
                    if data[:4] in (b"PK\x03\x04", b"PK\x05\x06") or data[:6] == b"7z\xbc\xaf\x27\x1c":
                        raise ValueError(f"Nested archive rejected: {out_rel.as_posix()}")
                    dest = staged / out_rel
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    dest.write_bytes(data)

                if (staged / "SHA256SUMS").is_file():
                    sums = read_checksums(staged / "SHA256SUMS")
                    for rel_name, expected in sums.items():
                        target = staged / rel_name
                        if not target.is_file() or sha256_file(target) != expected:
                            raise ValueError(f"Archive checksum mismatch for {rel_name}")

                pkg = load_mod_manifest(staged)
                dest_dir = mods_root / pkg.id
                if dest_dir.is_symlink():
                    raise ValueError(f"Mod destination must not be a symlink: {dest_dir}")
                if dest_dir.exists():
                    shutil.rmtree(dest_dir)
                staged.rename(dest_dir)
                return load_mod_manifest(dest_dir)


def _check_stock_files(game_dir: Path, stock_files: dict[str, str]) -> list[str]:
    bad: list[str] = []
    for name, digest in stock_files.items():
        target = game_dir / name
        if not target.is_file() or target.is_symlink() or sha256_file(target) != digest:
            bad.append(name)
    return bad


def saved_ingame_choices(game_dir: Path) -> dict[str, bool]:
    """Read the choices for this deployment, ignoring a previous game's stale overlay."""
    config = game_dir / CONFIG_FILENAME
    overlay = game_dir / INGAME_CONFIG_FILENAME
    try:
        if config.is_symlink() or overlay.is_symlink() or overlay.stat().st_size >= 8191:
            return {}
        digest = sha256_file(config) if config.is_file() else sha256_bytes(b"")
        header, section, *choices = overlay.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeError, ValueError):
        return {}
    if header != INGAME_HEADER + digest or section != "[enabled]":
        return {}
    enabled = {}
    for line in choices:
        match = re.fullmatch(r'"([a-z0-9][a-z0-9_-]{0,47})" = (true|false)', line)
        if not match:
            return {}
        enabled[match[1]] = match[2] == "true"
    return enabled


def inspect_game(game_dir: Path, kit_dir: Path, loader_dir: Path, check_all_files: bool = False) -> GameStatus:
    """Inspect a Dirt Town Steam installation and runtime host/plugin deployment."""
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    exe_hash = sha256_file(exe)
    is_stock = exe_hash == STOCK_EXE_SHA256

    installed_host = game_dir / HOST_DLL_NAME
    host_installed = installed_host.is_file() and not installed_host.is_symlink()
    bundled_host = find_host_dll(kit_dir, loader_dir)
    host_current = host_installed and (
        bundled_host is None or sha256_file(installed_host) == sha256_file(bundled_host)
    )

    active: list[str] = []
    state_path = game_dir / STATE_FILENAME
    if state_path.is_file() and not state_path.is_symlink():
        try:
            meta = json.loads(state_path.read_text(encoding="utf-8"))
            active = list(meta.get("enabled_mods", []))
            overrides = saved_ingame_choices(game_dir)
            if overrides:
                baseline = set(active)
                active = [
                    mod_id for mod_id in meta.get("managed_mods", active)
                    if overrides.get(mod_id, mod_id in baseline)
                ]
        except (OSError, json.JSONDecodeError):
            pass

    missing: list[str] = []
    if check_all_files:
        missing = _check_stock_files(game_dir, load_stock_manifest(loader_dir))

    return GameStatus(
        game_dir=game_dir,
        exe_sha256=exe_hash,
        exe_is_stock=is_stock,
        host_installed=host_installed,
        host_up_to_date=host_current,
        active_mods=tuple(active),
        has_log=(game_dir / LOG_FILENAME).is_file(),
        missing_stock_files=tuple(missing),
    )


def _format_dt_mods_toml(mods: list[ModPackage], enabled_ids: set[str], priorities: dict[str, int]) -> str:
    # Invalidate choices made from a game session that predates this deployment.
    lines = ["# Dirt Town Native Mod Loader plugin configuration",
             f"# Deployment: {secrets.token_hex(16)}", "", "[enabled]"]
    for mod in mods:
        checked = "true" if mod.id in enabled_ids else "false"
        lines.append(f'"{mod.id}" = {checked}')
    lines.extend(["", "[priority]"])
    for mod in mods:
        lines.append(f'"{mod.id}" = {priorities.get(mod.id, mod.default_priority)}')
    lines.append("")
    return "\n".join(lines)


def _verified_providers(mod: ModPackage, game_dir: Path, provider_paths: dict[str, Path | None]) -> dict[str, bytes]:
    providers = {}
    for spec in mod.providers:
        supplied = provider_paths.get(spec.id)
        if supplied is not None:
            name, content = read_verified_provider(
                supplied.expanduser().resolve(), spec.filename, spec.sha256, spec.label
            )
            providers[name] = content
            continue
        existing = game_dir / spec.filename
        if existing.is_file() and not existing.is_symlink() and sha256_file(existing) == spec.sha256:
            providers[spec.filename] = existing.read_bytes()
            continue
        if spec.required:
            raise ValueError(
                f"{mod.name} requires {spec.label} ({spec.filename}). "
                f"Download it locally from {spec.source_url or 'the vendor release'} and select it."
            )
    return providers


def check_mod_conflicts(enabled_mods: list[ModPackage]) -> None:
    """Reject enabling mutually exclusive plugins simultaneously (e.g. dlss + fsr)."""
    for idx, mod in enumerate(enabled_mods):
        for other in enabled_mods[idx + 1:]:
            if other.id in mod.conflicts or mod.id in other.conflicts:
                raise ValueError(
                    f"{mod.name} ({mod.id}) and {other.name} ({other.id}) cannot be enabled "
                    "at the same time. Uncheck one before applying."
                )


def deploy_to_steam(
    game_dir: Path,
    enabled_mods: list[ModPackage],
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    provider_paths: dict[str, Path | None] | None = None,
    priorities: dict[str, int] | None = None,
    verify_depot: bool = True,
) -> dict:
    """Install version.dll host + all selected plugin DLLs without modifying dirttown.exe."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    provider_paths = provider_paths or {}
    priorities = priorities or {}

    if data_dir.is_relative_to(game_dir) or game_dir.is_relative_to(data_dir):
        raise ValueError("Choose loader storage outside the Steam game directory")

    check_mod_conflicts(enabled_mods)

    host_dll = find_host_dll(kit_dir, loader_dir)
    if host_dll is None:
        raise ValueError(
            f"Runtime host {HOST_DLL_NAME} not found under {kit_dir / 'runtime'}. "
            "Build it with 'python3 host/build.py --out runtime/version.dll' or use a release ZIP."
        )
    verify_win64_dll(host_dll)

    with operation_lock(data_dir):
        exe = game_dir / "dirttown.exe"
        if not exe.is_file() or exe.is_symlink():
            raise ValueError(f"dirttown.exe not found in {game_dir}")
        if verify_depot:
            bad = _check_stock_files(game_dir, load_stock_manifest(loader_dir))
            if bad:
                preview = ", ".join(bad[:5]) + (" ..." if len(bad) > 5 else "")
                raise ValueError(
                    f"Stock build {BUILD_ID} verification failed for {len(bad)} file(s): {preview}"
                )
        elif sha256_file(exe) != STOCK_EXE_SHA256:
            raise ValueError(f"Expected untouched stock Dirt Town Steam build {BUILD_ID} dirttown.exe")

        # Install eligible unchecked mods as disabled when the in-game menu is selected.
        # A mod with a missing required vendor DLL still needs desktop setup first.
        enabled_ids = {mod.id for mod in enabled_mods}
        providers: dict[str, bytes] = {}
        for mod in enabled_mods:
            providers.update(_verified_providers(mod, game_dir, provider_paths))

        installed = list(enabled_mods)
        if INGAME_CONTROL_ID in enabled_ids:
            for mod in discover_mods(kit_dir, data_dir):
                if mod.id in enabled_ids:
                    continue
                if mod.steam_build_id != BUILD_ID or mod.stock_exe_sha256 != STOCK_EXE_SHA256:
                    continue
                try:
                    extra = _verified_providers(mod, game_dir, provider_paths)
                except (OSError, ValueError):
                    continue
                if any(name in providers and providers[name] != content for name, content in extra.items()):
                    continue
                installed.append(mod)
                providers.update(extra)
        installed_ids = {mod.id for mod in installed}

        # Read previous deployment state so removed mods/providers are cleaned cleanly.
        prev_mods: set[str] = set()
        prev_providers: set[str] = set()
        state_path = game_dir / STATE_FILENAME
        if state_path.is_file() and not state_path.is_symlink():
            try:
                old = json.loads(state_path.read_text(encoding="utf-8"))
                prev_mods = set(old.get("managed_mods", []))
                prev_providers = set(old.get("managed_providers", []))
            except (OSError, json.JSONDecodeError):
                pass

        # 1. Deploy version.dll runtime host.
        host_bytes = host_dll.read_bytes()
        atomic_write(game_dir / HOST_DLL_NAME, host_bytes)

        # 2. Deploy plugin folders under <game_dir>/mods/<id>/, preserving third-party folders.
        mods_dst = game_dir / "mods"
        mods_dst.mkdir(exist_ok=True)
        for stale_id in prev_mods - installed_ids:
            stale_dir = mods_dst / stale_id
            if stale_dir.is_dir() and not stale_dir.is_symlink():
                shutil.rmtree(stale_dir)

        for mod in installed:
            dst = mods_dst / mod.id
            if dst.is_symlink():
                raise ValueError(f"Refusing to overwrite symlink: {dst}")
            dst.mkdir(parents=True, exist_ok=True)
            atomic_write(dst / "mod.json", (mod.root_dir / "mod.json").read_bytes())
            atomic_write(dst / mod.plugin_dll_name, mod.plugin_dll.read_bytes())

        # 3. Deploy verified provider DLLs and remove unused previously managed providers.
        for stale_prov in prev_providers - set(providers):
            p = game_dir / stale_prov
            if p.is_file() and not p.is_symlink():
                p.unlink()
        for fname, content in providers.items():
            atomic_write(game_dir / fname, content)

        # 4. Write dt_mods.toml and loader state receipt.
        ordered = sorted(installed, key=lambda m: (-priorities.get(m.id, m.default_priority), m.id))
        atomic_write(game_dir / CONFIG_FILENAME, _format_dt_mods_toml(ordered, enabled_ids, priorities).encode("utf-8"))

        state = {
            "schema": 2,
            "installer": "dirt-town-native-mod-loader",
            "host_dll": HOST_DLL_NAME,
            "host_sha256": sha256_file(game_dir / HOST_DLL_NAME),
            "build_id": BUILD_ID,
            "enabled_mods": [m.id for m in ordered if m.id in enabled_ids],
            "managed_mods": sorted(installed_ids),
            "managed_providers": sorted(providers),
        }
        atomic_write(state_path, (json.dumps(state, indent=2) + "\n").encode("utf-8"))
        return state


def uninstall_from_steam(game_dir: Path, data_dir: Path) -> None:
    """Remove version.dll runtime host, dt_mods.toml, and loader-managed mod/provider files."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    with operation_lock(data_dir):
        state_path = game_dir / STATE_FILENAME
        managed_mods: list[str] = []
        managed_providers: list[str] = []
        if state_path.is_file() and not state_path.is_symlink():
            try:
                meta = json.loads(state_path.read_text(encoding="utf-8"))
                managed_mods = list(meta.get("managed_mods", []))
                managed_providers = list(meta.get("managed_providers", []))
            except (OSError, json.JSONDecodeError):
                pass

        for fname in (HOST_DLL_NAME, CONFIG_FILENAME, INGAME_CONFIG_FILENAME,
                      INGAME_CONFIG_FILENAME + ".tmp", LOG_FILENAME, STATE_FILENAME, *managed_providers):
            target = game_dir / fname
            if target.is_file() and not target.is_symlink():
                target.unlink()

        mods_dir = game_dir / "mods"
        for mod_id in managed_mods:
            if ID_PATTERN.fullmatch(mod_id):
                mdir = mods_dir / mod_id
                if mdir.is_dir() and not mdir.is_symlink():
                    shutil.rmtree(mdir)
        if mods_dir.is_dir() and not mods_dir.is_symlink():
            try:
                mods_dir.rmdir()  # Only removes if empty (preserves any third-party mods).
            except OSError:
                pass
