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
import dxilpatch
from verify import (
    BUILD_ID,
    KNOWN_STOCK_BUILDS,
    STOCK_EXE_SHA256,
    read_verified_provider,
    sha256_bytes,
    sha256_file,
    verify_win64_dll,
)


STOCK_MANIFEST = "stock-files.sha256"
STATE_FILENAME = ".dt-mod-state.json"
CONFIG_FILENAME = "dt_mods.toml"
MATERIALS_CONFIG_FILENAME = "dt_materials.toml"
INGAME_CONFIG_FILENAME = "dt_mods.ingame.toml"
INGAME_CONTROL_ID = "ingame-control"
INGAME_HEADER = "# Base SHA-256: "
HOST_DLL_NAME = "version.dll"
PRESERVED_FOREIGN_HOST_NAME = "dt_chainload_version.dll"
LOG_FILENAME = "dt_mod_loader.log"
SOFT_STOCK_FILES = frozenset({"data.pack"})
CHAINLOAD_FILENAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,122}\.dll$", re.IGNORECASE)
_HASH_CACHE: dict[tuple[str, int, int], str] = {}
PROTON_DLL_OVERRIDES_RE = re.compile(r"^\[Software\\\\Wine\\\\DllOverrides\](?:\s+\d+)?\s*$", re.IGNORECASE)
PROTON_VERSION_KEY_RE = re.compile(r'^"version"\s*=\s*"([^"]*)"\s*$', re.IGNORECASE)
PROTON_VERSION_OVERRIDE_VALUE = "native,builtin"
PROTON_VERSION_OVERRIDE_LINE = f'"version"="{PROTON_VERSION_OVERRIDE_VALUE}"'
ID_PATTERN = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")
PATCH_STEM_PATTERN = re.compile(r"^([a-z0-9][a-z0-9_-]{0,47})(?:\.([0-9]{5,12}))?$")
MAX_IMPORT_BYTES = 512 * 1024 * 1024
MAX_IMPORT_FILES = 256
HOST_ABI_VERSION = 1
DTMAT_MAGIC = b"DTMT"
FORBIDDEN_ASSET_EXTENSIONS = {
    ".exe", ".dll", ".pyd", ".so", ".dylib", ".bat", ".cmd", ".ps1",
    ".sh", ".vbs", ".msi", ".scr", ".com", ".zip", ".7z", ".rar", ".dxil",
}


@dataclass(frozen=True)
class ProviderSpec:
    id: str
    filename: str
    label: str
    sha256: str
    required: bool
    source_url: str


@dataclass(frozen=True)
class ShaderPackSpec:
    patches_dir: str
    mod_toml: str | None
    atlas: str | None
    patch_files: tuple[str, ...]
    priority: int
    procedural_patches_dir: str | None = None
    procedural_patch_files: tuple[str, ...] = ()


@dataclass(frozen=True)
class ModPackage:
    id: str
    name: str
    version: str
    summary: str
    steam_app_id: str
    steam_build_id: str
    stock_exe_sha256: str
    plugin_dll: Path | None
    plugin_dll_name: str
    abi_version: int
    default_priority: int
    conflicts: tuple[str, ...]
    providers: tuple[ProviderSpec, ...]
    root_dir: Path
    requires: tuple[str, ...] = ()
    recommended: tuple[str, ...] = ()
    assets: tuple[str, ...] = ()
    shader_pack: ShaderPackSpec | None = None
    supported_exe_sha256: tuple[str, ...] = ()
    supported_builds: tuple[str, ...] = ()
    allow_unknown_build: bool = False

    @property
    def is_plugin(self) -> bool:
        return self.plugin_dll is not None

    @property
    def is_shader_pack(self) -> bool:
        return self.shader_pack is not None

    def supports_exe(self, exe_sha: str) -> bool:
        if self.allow_unknown_build:
            return True
        return exe_sha == self.stock_exe_sha256 or exe_sha in self.supported_exe_sha256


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
    build_id: str = "unknown"
    foreign_host_dll: bool = False
    data_pack_modified: bool = False
    chainload_dlls: tuple[str, ...] = ()
    third_party_items: tuple[str, ...] = ()
    preserved_foreign_host: str | None = None


def cached_sha256_file(path: Path) -> str:
    """Stat-keyed SHA-256 helper so repeated UI refreshes don't re-hash 300 MiB data.pack."""
    st = path.stat()
    key = (str(path.resolve()), st.st_mtime_ns, st.st_size)
    cached = _HASH_CACHE.get(key)
    if cached is not None:
        return cached
    digest = sha256_file(path)
    if len(_HASH_CACHE) >= 256:
        _HASH_CACHE.clear()
    _HASH_CACHE[key] = digest
    return digest


def normalize_chainload_name(raw: str) -> str:
    """Validate a top-level sibling DLL filename for [chainload] in dt_mods.toml."""
    name = raw.strip()
    if not name or not CHAINLOAD_FILENAME_RE.fullmatch(name) or ".." in name:
        raise ValueError(f"Invalid chainload DLL filename (must be a top-level *.dll beside dirttown.exe): {raw!r}")
    if name.lower() == HOST_DLL_NAME:
        raise ValueError("Cannot chainload version.dll itself (would recurse infinitely)")
    return name


def parse_chainload_csv(raw: str) -> list[str]:
    """Split a comma- or semicolon-separated GUI chainload input into deduplicated DLL filenames."""
    out: list[str] = []
    for part in re.split(r"[,;]", raw or ""):
        token = part.strip()
        if not token:
            continue
        norm = normalize_chainload_name(token)
        if not any(x.lower() == norm.lower() for x in out):
            out.append(norm)
    return out


def parse_chainload_toml(text: str) -> tuple[str, ...]:
    """Read enabled sibling DLL names from a [chainload] section in dt_mods.toml."""
    in_chain = False
    items: list[str] = []
    for raw_line in text.splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            in_chain = line[1:-1].strip() == "chainload"
            continue
        if not in_chain or "=" not in line:
            continue
        left, right = line.split("=", 1)
        key = left.strip().strip('"')
        val = right.strip().lower()
        try:
            norm = normalize_chainload_name(key)
        except ValueError:
            continue
        if val == "true":
            if not any(x.lower() == norm.lower() for x in items):
                items.append(norm)
        elif val == "false":
            items = [x for x in items if x.lower() != norm.lower()]
    return tuple(items)


def detect_third_party_items(game_dir: Path, managed_mods: set[str] | None = None) -> tuple[str, ...]:
    """Non-destructively detect coexisting third-party Dirt Town loaders/mods in game_dir."""
    managed = managed_mods or set()
    found: list[str] = []
    if (game_dir / "winmm.dll").is_file() and not (game_dir / "winmm.dll").is_symlink():
        found.append("winmm.dll")
    if (game_dir / "modloader_dt.exe").is_file() and not (game_dir / "modloader_dt.exe").is_symlink():
        found.append("modloader_dt.exe")
    mods_dir = game_dir / "mods"
    if mods_dir.is_dir() and not mods_dir.is_symlink():
        try:
            children = sorted(mods_dir.iterdir(), key=lambda p: p.name.lower())
        except OSError:
            children = []
        for child in children:
            if child.is_symlink():
                continue
            if child.is_file() and child.suffix.lower() == ".zip":
                found.append(f"mods/{child.name}")
            elif child.is_dir() and child.name not in managed and not (child / "mod.json").is_file():
                if (child / "mod.toml").is_file():
                    found.append(f"mods/{child.name} (mod.toml)")
                elif any(child.iterdir()):
                    found.append(f"mods/{child.name}/")
    return tuple(found)


def format_game_status(st: GameStatus) -> str:
    """Format a compact compatibility-aware status summary shared by Qt and Tk GUIs."""
    parts: list[str] = [f"Stock build {st.build_id}" if st.exe_is_stock else "Different/modified exe"]
    if st.host_installed:
        if not st.active_mods:
            mods_txt = "host only"
        elif len(st.active_mods) <= 3:
            mods_txt = ", ".join(st.active_mods)
        else:
            mods_txt = f"{', '.join(st.active_mods[:3])} +{len(st.active_mods) - 3}"
        parts.append(f"Host active ({mods_txt})")
    elif st.foreign_host_dll:
        parts.append("Third-party version.dll detected (auto-chainloads on Apply)")
    else:
        parts.append("Vanilla (host not installed)")
    if st.chainload_dlls:
        parts.append(f"Chainload: {', '.join(st.chainload_dlls)}")
    if st.data_pack_modified:
        parts.append("Modified data.pack (compatible)")
    if st.third_party_items:
        shown = ", ".join(st.third_party_items[:3])
        extra = f" +{len(st.third_party_items) - 3}" if len(st.third_party_items) > 3 else ""
        parts.append(f"Coexisting: {shown}{extra}")
    return " · ".join(parts)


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


def detect_stock_build(exe_sha: str, loader_dir: Path | None = None) -> tuple[str | None, str | None]:
    """Identify a known stock Dirt Town executable digest and its depot manifest filename."""
    if exe_sha == STOCK_EXE_SHA256:
        return BUILD_ID, STOCK_MANIFEST
    known = KNOWN_STOCK_BUILDS.get(exe_sha)
    if known is not None:
        bid, manifest_name = known
        if loader_dir is None or (loader_dir / manifest_name).is_file():
            return bid, manifest_name
        return bid, None
    return None, None


def load_stock_manifest(loader_dir: Path, manifest_name: str = STOCK_MANIFEST) -> dict[str, str]:
    manifest = loader_dir / manifest_name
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


def find_proton_user_reg(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Locate Dirt Town's Proton prefix user.reg for a Steam installation, if present."""
    resolved = game_dir.expanduser().resolve()
    if resolved.parent.name != "common" or resolved.parent.parent.name != "steamapps":
        return None
    sibling = resolved.parent.parent / "compatdata" / steam.APP_ID / "pfx" / "user.reg"
    if sibling.is_file() and not sibling.is_symlink():
        return sibling
    if search_steam_roots and resolved in steam.discover():
        for root in steam.steam_roots():
            cand = root / "steamapps" / "compatdata" / steam.APP_ID / "pfx" / "user.reg"
            if cand.is_file() and not cand.is_symlink():
                return cand.resolve()
    return None


def _update_wine_user_reg_text(text: str, enabled: bool) -> tuple[str, bool]:
    """Add or remove the Wine native,builtin override for version.dll in user.reg text."""
    if not text.startswith("WINE REGISTRY Version 2"):
        raise ValueError("Unexpected Wine registry header in user.reg")
    newline = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()

    sec_start: int | None = None
    for idx, line in enumerate(lines):
        if PROTON_DLL_OVERRIDES_RE.match(line):
            sec_start = idx
            break

    if sec_start is not None:
        sec_end = len(lines)
        for idx in range(sec_start + 1, len(lines)):
            if lines[idx].startswith("["):
                sec_end = idx
                break

        existing_idx: int | None = None
        existing_val: str | None = None
        for idx in range(sec_start + 1, sec_end):
            match = PROTON_VERSION_KEY_RE.match(lines[idx].strip())
            if match:
                existing_idx = idx
                existing_val = match.group(1)
                break

        if enabled:
            if existing_idx is not None:
                if (existing_val or "").lower() == PROTON_VERSION_OVERRIDE_VALUE:
                    return text, False
                lines[existing_idx] = PROTON_VERSION_OVERRIDE_LINE
                return newline.join(lines) + newline, True
            insert_at = sec_start + 1
            for idx in range(sec_start + 1, sec_end):
                if lines[idx].strip():
                    insert_at = idx + 1
            lines.insert(insert_at, PROTON_VERSION_OVERRIDE_LINE)
            return newline.join(lines) + newline, True

        if existing_idx is not None and (existing_val or "").lower() == PROTON_VERSION_OVERRIDE_VALUE:
            del lines[existing_idx]
            return newline.join(lines) + newline, True
        return text, False

    if not enabled:
        return text, False
    while lines and not lines[-1].strip():
        lines.pop()
    lines.extend(["", r"[Software\\Wine\\DllOverrides]", PROTON_VERSION_OVERRIDE_LINE])
    return newline.join(lines) + newline, True


def set_proton_version_override(user_reg: Path, enabled: bool) -> bool:
    """Atomically set or remove version=native,builtin in a Proton prefix user.reg."""
    if user_reg.is_symlink() or not user_reg.is_file():
        raise ValueError(f"Refusing to modify missing or symlinked Proton registry: {user_reg}")
    raw = user_reg.read_bytes()
    text = raw.decode("utf-8", errors="surrogateescape")
    updated, changed = _update_wine_user_reg_text(text, enabled=enabled)
    if changed:
        atomic_write(user_reg, updated.encode("utf-8", errors="surrogateescape"))
    return changed


def ensure_proton_dll_override(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Ensure Dirt Town's Proton prefix loads local version.dll without manual Launch Options."""
    if not sys.platform.startswith("linux"):
        return None
    user_reg = find_proton_user_reg(game_dir, search_steam_roots=search_steam_roots)
    if user_reg is None:
        return None
    set_proton_version_override(user_reg, enabled=True)
    return user_reg


def remove_proton_dll_override(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Remove the loader's version=native,builtin entry from Dirt Town's Proton prefix on uninstall."""
    if not sys.platform.startswith("linux"):
        return None
    user_reg = find_proton_user_reg(game_dir, search_steam_roots=search_steam_roots)
    if user_reg is None:
        return None
    set_proton_version_override(user_reg, enabled=False)
    return user_reg


def atomic_copy_file(src: Path, dst: Path) -> None:
    """Stream-copy a large file (e.g. 214 MiB materials.dtmat) atomically, skipping if already identical."""
    if dst.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {dst}")
    src_size = src.stat().st_size
    if dst.is_file() and dst.stat().st_size == src_size and sha256_file(dst) == sha256_file(src):
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_name(dst.name + ".dt-tmp")
    with src.open("rb") as fin, tmp.open("wb") as fout:
        shutil.copyfileobj(fin, fout, length=4 * 1024 * 1024)
    os.replace(tmp, dst)


def _validate_dtmat_file(path: Path) -> None:
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"Missing or invalid GPU material atlas: {path}")
    size = path.stat().st_size
    if size < 32:
        raise ValueError(f"GPU material atlas is truncated: {path}")
    with path.open("rb") as stream:
        hdr = stream.read(32)
    if hdr[:4] != DTMAT_MAGIC:
        raise ValueError(f"Invalid GPU material atlas magic in {path.name}")
    import struct
    _, version, width, height, layers, mips, arrays, data_bytes = struct.unpack("<8I", hdr)
    if version not in (1, 2) or width != height or width < 16 or width > 2048 or (width & (width - 1)) != 0:
        raise ValueError(f"Invalid GPU material atlas dimensions in {path.name}")
    if not (16 <= layers <= 32) or not (1 <= mips <= 12) or arrays != 2 or data_bytes + 32 != size:
        raise ValueError(f"Corrupt GPU material atlas header in {path.name}")
    expected_per_layer = 0
    for m in range(mips):
        mw = max(1, width >> m)
        mh = max(1, height >> m)
        if version == 2:
            expected_per_layer += ((mw + 3) // 4) * ((mh + 3) // 4) * 16
        else:
            expected_per_layer += mw * mh * 4
    if expected_per_layer * layers * arrays != data_bytes:
        raise ValueError(f"Corrupt GPU material atlas payload size in {path.name}")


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

    mod_root_resolved = mod_dir.resolve()
    plugin_cfg = raw.get("plugin")
    sp_cfg = raw.get("shader_pack")
    if not isinstance(plugin_cfg, dict) and not isinstance(sp_cfg, dict):
        raise ValueError(f"Missing plugin or shader_pack section in {manifest_path}")

    dll_path: Path | None = None
    dll_name = ""
    abi_ver = HOST_ABI_VERSION
    shader_pack: ShaderPackSpec | None = None
    default_prio = 50

    if isinstance(plugin_cfg, dict):
        dll_name = plugin_cfg.get("dll", "")
        dll_rel = _safe_relpath(dll_name)
        if len(dll_rel.parts) != 1 or not dll_name.lower().endswith(".dll"):
            raise ValueError(f"Plugin dll must be a top-level .dll filename: {dll_name!r}")
        dll_path = (mod_dir / dll_rel).resolve()
        if not dll_path.is_relative_to(mod_root_resolved):
            raise ValueError(f"Unsafe plugin path for {mod_id}")
        verify_win64_dll(dll_path)

        abi_ver = int(plugin_cfg.get("abi_version", 1))
        if abi_ver != HOST_ABI_VERSION:
            raise ValueError(f"Plugin {mod_id} targets ABI v{abi_ver}; this host supports ABI v{HOST_ABI_VERSION}")
        default_prio = int(plugin_cfg.get("priority", 50))

    if isinstance(sp_cfg, dict):
        def _load_patches_dir(rel_spec: str) -> tuple[PurePosixPath, list[str]]:
            p_rel = _safe_relpath(rel_spec)
            p_dir = (mod_dir / p_rel).resolve()
            if p_dir.is_symlink() or not p_dir.is_dir() or not p_dir.is_relative_to(mod_root_resolved):
                raise ValueError(f"Missing or invalid shader patches directory in {manifest_path}")
            if any(p.suffix.lower() == ".dxil" for p in p_dir.iterdir() if p.is_file()):
                raise ValueError(f"Raw .dxil shader files are forbidden in shader packs ({manifest_path}); use .dxilpatch")
            files: list[str] = []
            for candidate in sorted(p_dir.iterdir()):
                if not candidate.is_file() or candidate.is_symlink() or candidate.suffix.lower() != ".dxilpatch":
                    continue
                stem = candidate.stem
                if not PATCH_STEM_PATTERN.fullmatch(stem):
                    raise ValueError(f"Invalid shader patch stem {stem!r} in {manifest_path}")
                dxilpatch.inspect_dxil_patch(candidate.read_bytes())
                files.append((p_rel / candidate.name).as_posix())
            if not files:
                raise ValueError(f"Shader pack declares no valid .dxilpatch files in {manifest_path}")
            return p_rel, files

        patches_rel, patch_files = _load_patches_dir(str(sp_cfg.get("patches_dir", "patches")))

        proc_rel_str: str | None = None
        proc_patch_files: list[str] = []
        if sp_cfg.get("procedural_patches_dir"):
            proc_rel, proc_patch_files = _load_patches_dir(str(sp_cfg["procedural_patches_dir"]))
            proc_rel_str = proc_rel.as_posix()

        mod_toml_str: str | None = None
        if sp_cfg.get("mod_toml") is not None or not isinstance(plugin_cfg, dict):
            mod_toml_rel = _safe_relpath(str(sp_cfg.get("mod_toml", "mod.toml")))
            mod_toml_path = (mod_dir / mod_toml_rel).resolve()
            if mod_toml_path.is_symlink() or not mod_toml_path.is_file() or not mod_toml_path.is_relative_to(mod_root_resolved):
                raise ValueError(f"Missing or invalid mod.toml in {manifest_path}")
            mod_toml_str = mod_toml_rel.as_posix()

        atlas_rel_str: str | None = None
        if sp_cfg.get("atlas"):
            atlas_rel = _safe_relpath(str(sp_cfg["atlas"]))
            atlas_path = (mod_dir / atlas_rel).resolve()
            if not atlas_path.is_relative_to(mod_root_resolved):
                raise ValueError(f"Unsafe atlas path in {manifest_path}")
            _validate_dtmat_file(atlas_path)
            atlas_rel_str = atlas_rel.as_posix()

        sp_prio = int(sp_cfg.get("priority", default_prio))
        if not isinstance(plugin_cfg, dict):
            default_prio = sp_prio
        shader_pack = ShaderPackSpec(
            patches_dir=patches_rel.as_posix(),
            mod_toml=mod_toml_str,
            atlas=atlas_rel_str,
            patch_files=tuple(patch_files),
            priority=sp_prio,
            procedural_patches_dir=proc_rel_str,
            procedural_patch_files=tuple(proc_patch_files),
        )

    conflicts: list[str] = []
    for cid in raw.get("conflicts", []):
        if not isinstance(cid, str) or not ID_PATTERN.fullmatch(cid):
            raise ValueError(f"Invalid conflict mod id {cid!r} in {manifest_path}")
        if cid != mod_id and cid not in conflicts:
            conflicts.append(cid)

    requires: list[str] = []
    for rid in raw.get("requires", []):
        if not isinstance(rid, str) or not ID_PATTERN.fullmatch(rid):
            raise ValueError(f"Invalid required mod id {rid!r} in {manifest_path}")
        if rid != mod_id and rid not in requires:
            requires.append(rid)

    recommended: list[str] = []
    for recid in raw.get("recommended", []):
        if not isinstance(recid, str) or not ID_PATTERN.fullmatch(recid):
            raise ValueError(f"Invalid recommended mod id {recid!r} in {manifest_path}")
        if recid != mod_id and recid not in recommended:
            recommended.append(recid)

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

    assets: list[str] = []
    for asset_entry in raw.get("assets", []):
        if not isinstance(asset_entry, str):
            raise ValueError(f"Invalid asset entry {asset_entry!r} in {manifest_path}")
        asset_rel = _safe_relpath(asset_entry)
        if asset_rel.suffix.lower() in FORBIDDEN_ASSET_EXTENSIONS:
            raise ValueError(f"Forbidden runtime asset extension in {manifest_path}: {asset_entry!r}")
        asset_path = mod_dir / asset_rel
        if asset_path.is_symlink() or not asset_path.is_file():
            raise ValueError(f"Missing or invalid declared asset in {manifest_path}: {asset_entry!r}")
        if not asset_path.resolve().is_relative_to(mod_root_resolved):
            raise ValueError(f"Asset path escapes mod directory in {manifest_path}: {asset_entry!r}")
        rel_str = asset_rel.as_posix()
        if rel_str not in assets:
            assets.append(rel_str)

    primary_build = str(raw.get("steam_build_id", BUILD_ID))
    primary_sha = str(raw.get("stock_exe_sha256", STOCK_EXE_SHA256))
    supported_shas: list[str] = [primary_sha]
    for sha in raw.get("supported_exe_sha256", []):
        if not isinstance(sha, str) or not re.fullmatch(r"[0-9a-f]{64}", sha):
            raise ValueError(f"Invalid supported_exe_sha256 entry in {manifest_path}")
        if sha not in supported_shas:
            supported_shas.append(sha)
    supported_builds: list[str] = [primary_build]
    for bid in raw.get("supported_steam_builds", []):
        if not isinstance(bid, str) or not re.fullmatch(r"[0-9]{5,12}", bid):
            raise ValueError(f"Invalid supported_steam_builds entry in {manifest_path}")
        if bid not in supported_builds:
            supported_builds.append(bid)
    allow_unknown = bool(raw.get("allow_unknown_build", False))

    return ModPackage(
        id=mod_id,
        name=str(raw.get("name", mod_id)),
        version=str(raw.get("version", "0.0.0")),
        summary=str(raw.get("summary", "")),
        steam_app_id=str(raw.get("steam_app_id", steam.APP_ID)),
        steam_build_id=primary_build,
        stock_exe_sha256=primary_sha,
        plugin_dll=dll_path,
        plugin_dll_name=dll_name,
        abi_version=abi_ver,
        default_priority=default_prio,
        conflicts=tuple(conflicts),
        providers=tuple(providers),
        root_dir=mod_root_resolved,
        requires=tuple(requires),
        recommended=tuple(recommended),
        assets=tuple(assets),
        shader_pack=shader_pack,
        supported_exe_sha256=tuple(supported_shas),
        supported_builds=tuple(supported_builds),
        allow_unknown_build=allow_unknown,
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


def symmetric_conflict_ids(mod_id: str, mods: list[ModPackage]) -> list[str]:
    """Return all mod IDs that conflict with `mod_id` symmetrically in canonical `mods` order."""
    by_id = {m.id: m for m in mods}
    target = by_id.get(mod_id)
    if target is None:
        return []
    direct = set(target.conflicts)
    out: list[str] = []
    for other in mods:
        if other.id != mod_id and (other.id in direct or mod_id in other.conflicts):
            out.append(other.id)
    return out


def active_conflicts_for(mod_id: str, mods: list[ModPackage], enabled_ids: set[str]) -> list[ModPackage]:
    """Return currently enabled ModPackage entries that conflict with `mod_id`."""
    by_id = {m.id: m for m in mods}
    return [by_id[cid] for cid in symmetric_conflict_ids(mod_id, mods) if cid in enabled_ids and cid in by_id]


def format_mod_summary(
    mod: ModPackage,
    mods: list[ModPackage] | None = None,
    enabled_ids: set[str] | None = None,
) -> str:
    """Format a uniform multi-line mod details summary shared by Qt and Tk UIs."""
    req_txt = f" · Requires: {', '.join(mod.requires)}" if mod.requires else ""
    if mod.is_plugin and mod.shader_pack:
        atlas_txt = " + 1K GPU atlas" if mod.shader_pack.atlas else ""
        total_sh = len({PATCH_STEM_PATTERN.fullmatch(PurePosixPath(p).stem).group(1) for p in mod.shader_pack.patch_files})
        proc_sh = len({PATCH_STEM_PATTERN.fullmatch(PurePosixPath(p).stem).group(1) for p in mod.shader_pack.procedural_patch_files})
        extra_proc = f" + {proc_sh} procedural" if proc_sh else ""
        kind_txt = f"Plugin + Shaders: mods/{mod.id}/{mod.plugin_dll_name} ({total_sh} PBR{extra_proc}{atlas_txt})"
    elif mod.shader_pack:
        atlas_txt = " + 1K GPU atlas" if mod.shader_pack.atlas else ""
        kind_txt = f"Shader pack: mods/{mod.id}/ ({len(mod.shader_pack.patch_files)} shaders{atlas_txt})"
    else:
        kind_txt = f"Plugin: mods/{mod.id}/{mod.plugin_dll_name}"
    builds_txt = ", ".join(mod.supported_builds) if mod.supported_builds else mod.steam_build_id
    build_lbl = "Target builds" if len(mod.supported_builds) > 1 else "Target build"

    conflict_line = ""
    if mods is not None:
        by_id = {m.id: m for m in mods}
        cids = symmetric_conflict_ids(mod.id, mods)
        if cids:
            active_set = enabled_ids or set()
            parts: list[str] = []
            for cid in cids:
                other = by_id.get(cid)
                label = f"{other.name} ({cid})" if other else cid
                if cid in active_set:
                    label += " [active — enabling this turns it off]"
                parts.append(label)
            conflict_line = "\nConflicts with: " + ", ".join(parts)
    elif mod.conflicts:
        conflict_line = f"\nConflicts with: {', '.join(mod.conflicts)}"

    return f"{mod.summary}\n{kind_txt} · {build_lbl} {builds_txt}{req_txt}.{conflict_line}"


def reconcile_mod_selection(
    mods: list[ModPackage],
    enabled_ids: set[str],
    toggled_id: str | None = None,
    toggled_state: bool | None = None,
) -> tuple[set[str], list[str]]:
    """Inductively maintain a conflict-free, transitively requires-closed mod selection.

    Returns (updated_enabled_ids, log_messages).
    - When `toggled_id` is enabled: enables its transitive `requires` closure (rejecting
      cleanly if any required mod is missing or internally conflicts), then unchecks any
      mod conflicting with the enabled closure and prunes orphaned dependents.
    - When `toggled_id` is disabled: unchecks `toggled_id` and transitively unchecks every
      enabled mod whose `requires` chain depends on it.
    - When `toggled_id is None`: resolves conflicts in canonical `mods` priority order and
      prunes any mod with unsatisfied `requires` (e.g. after merging `saved_ingame_choices`).
    """
    by_id: dict[str, ModPackage] = {m.id: m for m in mods}
    result: set[str] = {mid for mid in enabled_ids if mid in by_id}
    notes: list[str] = []

    def conflicts(a_id: str, b_id: str) -> bool:
        a, b = by_id[a_id], by_id[b_id]
        return b_id in a.conflicts or a_id in b.conflicts

    def prune_unsatisfied(reason_fmt: str) -> None:
        changed = True
        while changed:
            changed = False
            for m in mods:
                if m.id not in result:
                    continue
                missing = [dep for dep in m.requires if dep not in result]
                if missing:
                    result.remove(m.id)
                    notes.append(reason_fmt.format(mod=m.name, deps=", ".join(missing)))
                    changed = True

    if toggled_id is not None and toggled_id in by_id:
        chosen = by_id[toggled_id]
        if toggled_state:
            # Compute full transitive requires closure of `chosen`.
            closure: list[str] = []
            seen: set[str] = set()
            stack = [chosen.id]
            while stack:
                cur = stack.pop()
                if cur in seen:
                    continue
                if cur not in by_id:
                    notes.append(
                        f"Cannot enable {chosen.name}: required mod '{cur}' is not imported."
                    )
                    result.discard(chosen.id)
                    prune_unsatisfied("Unchecked {mod} (missing required {deps}).")
                    return result, notes
                seen.add(cur)
                closure.append(cur)
                for dep in by_id[cur].requires:
                    if dep not in seen:
                        stack.append(dep)

            # Reject internally contradictory requirement chains (A requires B and A conflicts with B).
            for idx, a_id in enumerate(closure):
                for b_id in closure[idx + 1:]:
                    if conflicts(a_id, b_id):
                        notes.append(
                            f"Cannot enable {chosen.name}: dependency {by_id[a_id].name} conflicts with {by_id[b_id].name}."
                        )
                        result.discard(chosen.id)
                        prune_unsatisfied("Unchecked {mod} (missing required {deps}).")
                        return result, notes

            for cid in closure:
                if cid not in result:
                    result.add(cid)
                    if cid != chosen.id:
                        notes.append(f"Auto-enabled {by_id[cid].name} (required by {chosen.name}).")

            # Symmetrically uncheck any previously enabled mod conflicting with the new closure.
            for other in mods:
                if other.id in seen or other.id not in result:
                    continue
                hit = next((cid for cid in closure if conflicts(other.id, cid)), None)
                if hit is not None:
                    result.remove(other.id)
                    notes.append(f"Unchecked {other.name} (conflicts with {by_id[hit].name}).")

            # Prune any mod whose dependency was unchecked by conflict resolution.
            prune_unsatisfied("Unchecked {mod} (required {deps} was disabled).")
            return result, notes

        # Unchecking `chosen`: remove it and transitively uncheck all dependents.
        result.discard(chosen.id)
        prune_unsatisfied("Unchecked {mod} (requires {deps}).")
        return result, notes

    # Startup / reload reconciliation: higher-priority mods win conflicts, then prune requires.
    kept: set[str] = set()
    for m in mods:
        if m.id not in result:
            continue
        blocker = next((k for k in kept if conflicts(m.id, k)), None)
        if blocker is not None:
            notes.append(f"Unchecked {m.name} (conflicts with {by_id[blocker].name}).")
            continue
        kept.add(m.id)
    result = kept
    prune_unsatisfied("Unchecked {mod} (missing required {deps}).")
    return result, notes


def default_enabled_for_mod(
    mod: ModPackage,
    kit_dir: Path,
    enabled_so_far: list[ModPackage] | None = None,
) -> bool:
    """Choose a safe initial enabled state for newly discovered mods.

    Bundled all-in-one kit mods that declare mutual conflicts (e.g. DLSS vs FSR)
    or require a user-supplied vendor DLL start unchecked so players explicitly
    pick one and Apply works out of the box without missing vendor DLLs.
    """
    if mod.id == INGAME_CONTROL_ID:
        return False
    if enabled_so_far and any(mod.id in other.conflicts or other.id in mod.conflicts for other in enabled_so_far):
        return False
    try:
        bundled_in_kit = mod.root_dir.resolve().is_relative_to((kit_dir / "mods").resolve())
    except OSError:
        bundled_in_kit = False
    if bundled_in_kit and (mod.conflicts or mod.providers):
        return False
    return True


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
        if not target.is_file() or target.is_symlink() or cached_sha256_file(target) != digest:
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
    exe_hash = cached_sha256_file(exe)
    detected_build, manifest_name = detect_stock_build(exe_hash, loader_dir)
    is_stock = detected_build is not None
    build_id = detected_build or "unknown"

    active: list[str] = []
    managed_mods: list[str] = []
    state_host_sha: str | None = None
    state_chainloads: list[str] = []
    preserved_foreign: str | None = None
    state_path = game_dir / STATE_FILENAME
    if state_path.is_file() and not state_path.is_symlink():
        try:
            meta = json.loads(state_path.read_text(encoding="utf-8"))
            active = list(meta.get("enabled_mods", []))
            managed_mods = list(meta.get("managed_mods", active))
            state_host_sha = meta.get("host_sha256")
            state_chainloads = [c for c in meta.get("chainload_dlls", []) if isinstance(c, str)]
            pf = meta.get("preserved_foreign_host")
            if isinstance(pf, str) and (game_dir / pf).is_file():
                preserved_foreign = pf
            overrides = saved_ingame_choices(game_dir)
            if overrides:
                baseline = set(active)
                active = [
                    mod_id for mod_id in managed_mods
                    if overrides.get(mod_id, mod_id in baseline)
                ]
                # Cross-domain consistency: if in-game choices disabled a required plugin
                # (e.g. material-runtime), drop dependent mods (e.g. shader packs) from active_mods.
                mods_dir = game_dir / "mods"
                req_map: dict[str, list[str]] = {}
                for mid in active:
                    mpath = mods_dir / mid / "mod.json"
                    if mpath.is_file() and not mpath.is_symlink():
                        try:
                            raw_m = json.loads(mpath.read_text(encoding="utf-8"))
                            req_map[mid] = [r for r in raw_m.get("requires", []) if isinstance(r, str)]
                        except (OSError, json.JSONDecodeError):
                            pass
                active_set = set(active)
                changed = True
                while changed:
                    changed = False
                    for mid in list(active_set):
                        if any(dep not in active_set for dep in req_map.get(mid, ())):
                            active_set.remove(mid)
                            changed = True
                active = [mid for mid in active if mid in active_set]
        except (OSError, json.JSONDecodeError):
            pass

    installed_host = game_dir / HOST_DLL_NAME
    host_present = installed_host.is_file() and not installed_host.is_symlink()
    bundled_host = find_host_dll(kit_dir, loader_dir)
    foreign_host = False
    host_installed = False
    host_current = False
    if host_present:
        installed_sha = cached_sha256_file(installed_host)
        bundled_sha = cached_sha256_file(bundled_host) if bundled_host is not None else None
        if bundled_sha is not None and installed_sha == bundled_sha:
            host_installed = True
            host_current = True
        elif state_host_sha is not None and installed_sha == state_host_sha:
            host_installed = True
            host_current = bundled_sha is None
        elif bundled_sha is None and state_host_sha is None:
            host_installed = True
            host_current = True
        else:
            foreign_host = True

    chainloads: tuple[str, ...] = tuple(state_chainloads)
    cfg_path = game_dir / CONFIG_FILENAME
    if not chainloads and cfg_path.is_file() and not cfg_path.is_symlink():
        try:
            chainloads = parse_chainload_toml(cfg_path.read_text(encoding="utf-8", errors="replace"))
        except OSError:
            chainloads = ()

    data_pack_modified = False
    missing: list[str] = []
    if manifest_name is not None:
        stock_manifest = load_stock_manifest(loader_dir, manifest_name)
        dp_expected = stock_manifest.get("data.pack")
        dp_path = game_dir / "data.pack"
        if dp_expected and dp_path.is_file() and not dp_path.is_symlink():
            data_pack_modified = cached_sha256_file(dp_path) != dp_expected
        if check_all_files:
            missing = _check_stock_files(game_dir, stock_manifest)
    elif check_all_files:
        missing = _check_stock_files(game_dir, load_stock_manifest(loader_dir, STOCK_MANIFEST))

    third_party = detect_third_party_items(game_dir, set(managed_mods))

    return GameStatus(
        game_dir=game_dir,
        exe_sha256=exe_hash,
        exe_is_stock=is_stock,
        host_installed=host_installed,
        host_up_to_date=host_current,
        active_mods=tuple(active),
        has_log=(game_dir / LOG_FILENAME).is_file(),
        missing_stock_files=tuple(missing),
        build_id=build_id,
        foreign_host_dll=foreign_host,
        data_pack_modified=data_pack_modified,
        chainload_dlls=chainloads,
        third_party_items=third_party,
        preserved_foreign_host=preserved_foreign,
    )


def _format_dt_mods_toml(
    mods: list[ModPackage],
    enabled_ids: set[str],
    priorities: dict[str, int],
    chainload_dlls: tuple[str, ...] | list[str] = (),
) -> str:
    # Invalidate choices made from a game session that predates this deployment.
    lines = ["# Dirt Town Native Mod Loader plugin configuration",
             f"# Deployment: {secrets.token_hex(16)}", "", "[enabled]"]
    for mod in mods:
        checked = "true" if mod.id in enabled_ids else "false"
        lines.append(f'"{mod.id}" = {checked}')
    lines.extend(["", "[priority]"])
    for mod in mods:
        lines.append(f'"{mod.id}" = {priorities.get(mod.id, mod.default_priority)}')
    if chainload_dlls:
        lines.extend(["", "[chainload]"])
        for dll_name in chainload_dlls:
            lines.append(f'"{dll_name}" = true')
    lines.append("")
    return "\n".join(lines)


def _format_dt_materials_toml(packs: list[ModPackage], enabled_ids: set[str], priorities: dict[str, int]) -> str:
    lines = ["# Dirt Town Material & Shader Runtime configuration", "", "[enabled]"]
    for pack in packs:
        checked = "true" if pack.id in enabled_ids else "false"
        lines.append(f'"{pack.id}" = {checked}')
    lines.extend(["", "[priority]"])
    for pack in packs:
        lines.append(f'"{pack.id}" = {priorities.get(pack.id, pack.default_priority)}')
    lines.append("")
    return "\n".join(lines)


def _select_shader_patches_from_list(
    mod: ModPackage, rel_patches: tuple[str, ...], game_dir: Path, build_id: str | None
) -> dict[str, Path]:
    """Select the matching .dxilpatch per shader stem for the target game build (with hash fallback)."""
    grouped: dict[str, dict[str | None, Path]] = {}
    for rel_patch in rel_patches:
        patch_path = mod.root_dir / PurePosixPath(rel_patch)
        m = PATCH_STEM_PATTERN.fullmatch(patch_path.stem)
        if not m:
            raise ValueError(f"Invalid shader patch filename {patch_path.name} in {mod.name}")
        stem, patch_build = m.group(1), m.group(2)
        grouped.setdefault(stem, {})[patch_build] = patch_path

    stock_shaders_dir = game_dir / "shaders"
    selected: dict[str, Path] = {}
    for stem, variants in sorted(grouped.items()):
        stock_shader = stock_shaders_dir / f"{stem}.dxil"
        if not stock_shader.is_file() or stock_shader.is_symlink():
            raise ValueError(f"Missing local stock shader {stock_shader.name} needed by {mod.name}")
        chosen = variants.get(build_id) if build_id else None
        if chosen is None:
            chosen = variants.get(None)
        if chosen is None:
            chosen = next(iter(variants.values()))
        # If multiple build deltas exist, prefer any variant whose stock SHA-256 matches the local shader.
        if len(variants) > 1:
            stock_digest = sha256_file(stock_shader)
            chosen_meta = dxilpatch.inspect_dxil_patch(chosen.read_bytes())
            if chosen_meta["stock_sha256"] != stock_digest:
                for cand in variants.values():
                    if dxilpatch.inspect_dxil_patch(cand.read_bytes())["stock_sha256"] == stock_digest:
                        chosen = cand
                        break
        selected[stem] = chosen
    return selected


def _select_shader_patches(mod: ModPackage, game_dir: Path, build_id: str | None) -> dict[str, Path]:
    assert mod.shader_pack is not None
    return _select_shader_patches_from_list(mod, mod.shader_pack.patch_files, game_dir, build_id)


def _reconstruct_patch_set(
    mod: ModPackage, rel_patches: tuple[str, ...], game_dir: Path, shaders_dst: Path, build_id: str | None
) -> None:
    stock_shaders_dir = game_dir / "shaders"
    reconstructed: dict[str, bytes] = {}
    for stem, patch_path in _select_shader_patches_from_list(mod, rel_patches, game_dir, build_id).items():
        stock_shader = stock_shaders_dir / f"{stem}.dxil"
        reconstructed[f"{stem}.dxil"] = dxilpatch.apply_dxil_patch(
            stock_shader.read_bytes(), patch_path.read_bytes()
        )
    shaders_dst.mkdir(parents=True, exist_ok=True)
    for existing in list(shaders_dst.glob("*.dxil")):
        if existing.name not in reconstructed and not existing.is_symlink():
            existing.unlink()
    for fname, dxil_bytes in reconstructed.items():
        atomic_write(shaders_dst / fname, dxil_bytes)


def _deploy_shader_pack(mod: ModPackage, game_dir: Path, dst: Path, build_id: str | None = None) -> None:
    assert mod.shader_pack is not None
    sp = mod.shader_pack
    _reconstruct_patch_set(mod, sp.patch_files, game_dir, dst / "shaders", build_id)
    if sp.procedural_patch_files:
        _reconstruct_patch_set(mod, sp.procedural_patch_files, game_dir, dst / "shaders_procedural", build_id)

    atomic_write(dst / "mod.json", (mod.root_dir / "mod.json").read_bytes())
    if sp.mod_toml:
        atomic_write(dst / "mod.toml", (mod.root_dir / PurePosixPath(sp.mod_toml)).read_bytes())

    atlas_dst = dst / "materials.dtmat"
    if sp.atlas:
        atomic_copy_file(mod.root_dir / PurePosixPath(sp.atlas), atlas_dst)
    elif atlas_dst.is_file() and not atlas_dst.is_symlink():
        atlas_dst.unlink()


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


def check_mod_requirements(enabled_mods: list[ModPackage]) -> None:
    """Reject enabling a plugin when any mod listed in its manifest 'requires' is not enabled."""
    enabled_ids = {mod.id for mod in enabled_mods}
    for mod in enabled_mods:
        missing = [dep for dep in mod.requires if dep not in enabled_ids]
        if missing:
            needed = ", ".join(missing)
            raise ValueError(
                f"{mod.name} ({mod.id}) requires {needed} to be enabled at the same time. "
                "Install and check the required mod before applying."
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
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    preserve_foreign_host: bool = True,
) -> dict:
    """Install version.dll host + all selected plugin DLLs without modifying dirttown.exe."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    provider_paths = provider_paths or {}
    priorities = priorities or {}
    warnings: list[str] = []

    if data_dir.is_relative_to(game_dir) or game_dir.is_relative_to(data_dir):
        raise ValueError("Choose loader storage outside the Steam game directory")

    check_mod_conflicts(enabled_mods)
    check_mod_requirements(enabled_mods)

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
        exe_hash = cached_sha256_file(exe)
        detected_build, manifest_name = detect_stock_build(exe_hash, loader_dir)
        data_pack_modified = False
        if verify_depot:
            manifest_to_use = manifest_name or STOCK_MANIFEST
            bad = _check_stock_files(game_dir, load_stock_manifest(loader_dir, manifest_to_use))
            hard_bad = [name for name in bad if name not in SOFT_STOCK_FILES]
            soft_bad = [name for name in bad if name in SOFT_STOCK_FILES]
            if hard_bad:
                preview = ", ".join(hard_bad[:5]) + (" ..." if len(hard_bad) > 5 else "")
                raise ValueError(
                    f"Stock build {detected_build or BUILD_ID} verification failed for {len(hard_bad)} file(s): {preview}"
                )
            if soft_bad:
                data_pack_modified = "data.pack" in soft_bad
                warnings.append(
                    "Modified data.pack detected (compatible — likely from another mod manager). "
                    "Stock dirttown.exe verified."
                )
            active_build = detected_build or BUILD_ID
        elif detected_build is None:
            raise ValueError(f"Expected untouched stock Dirt Town Steam build {BUILD_ID} dirttown.exe")
        else:
            active_build = detected_build

        for mod in enabled_mods:
            if not mod.supports_exe(exe_hash):
                raise ValueError(
                    f"{mod.name} ({mod.id}) targets Dirt Town build {mod.steam_build_id} "
                    f"and does not support the installed build ({active_build})."
                )

        # Install eligible unchecked mods as disabled when the in-game menu is selected.
        # A mod with a missing required vendor DLL still needs desktop setup first.
        enabled_ids = {mod.id for mod in enabled_mods}
        providers: dict[str, bytes] = {}
        for mod in enabled_mods:
            providers.update(_verified_providers(mod, game_dir, provider_paths))

        installed = list(enabled_mods)
        if INGAME_CONTROL_ID in enabled_ids:
            for mod in discover_mods(kit_dir, data_dir):
                if mod.id in enabled_ids or not mod.is_plugin or mod.is_shader_pack:
                    continue
                if not mod.supports_exe(exe_hash):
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

        # Validate shader packs against local stock shaders before mutating game_dir.
        for mod in installed:
            if mod.shader_pack is not None:
                _select_shader_patches(mod, game_dir, active_build)
                if mod.shader_pack.procedural_patch_files:
                    _select_shader_patches_from_list(
                        mod, mod.shader_pack.procedural_patch_files, game_dir, active_build
                    )

        # Read previous deployment state so removed mods/providers and preserved foreign hosts carry forward.
        prev_mods: set[str] = set()
        prev_providers: set[str] = set()
        prev_host_sha: str | None = None
        preserved_foreign_host: str | None = None
        preserved_foreign_sha: str | None = None
        state_path = game_dir / STATE_FILENAME
        if state_path.is_file() and not state_path.is_symlink():
            try:
                old = json.loads(state_path.read_text(encoding="utf-8"))
                prev_mods = set(old.get("managed_mods", []))
                prev_providers = set(old.get("managed_providers", []))
                prev_host_sha = old.get("host_sha256")
                pf = old.get("preserved_foreign_host")
                if isinstance(pf, str) and (game_dir / pf).is_file() and not (game_dir / pf).is_symlink():
                    preserved_foreign_host = pf
                    preserved_foreign_sha = old.get("preserved_foreign_host_sha256")
            except (OSError, json.JSONDecodeError):
                pass

        # Validate requested chainload DLLs before mutating game_dir.
        effective_chainloads: list[str] = []
        if preserved_foreign_host is not None:
            effective_chainloads.append(preserved_foreign_host)
        for raw_dll in chainload_dlls or ():
            norm = normalize_chainload_name(raw_dll)
            verify_win64_dll(game_dir / norm)
            if not any(x.lower() == norm.lower() for x in effective_chainloads):
                effective_chainloads.append(norm)

        # Preserve a foreign third-party version.dll (e.g. veilednet DirtTownModLoader) instead of clobbering it.
        host_bytes = host_dll.read_bytes()
        host_sha = sha256_bytes(host_bytes)
        existing_host = game_dir / HOST_DLL_NAME
        if existing_host.is_file() and not existing_host.is_symlink():
            existing_sha = cached_sha256_file(existing_host)
            is_ours = existing_sha == host_sha or (prev_host_sha is not None and existing_sha == prev_host_sha)
            if not is_ours and preserve_foreign_host:
                verify_win64_dll(existing_host)
                backup_dst = game_dir / PRESERVED_FOREIGN_HOST_NAME
                if backup_dst.is_symlink():
                    raise ValueError(f"Refusing to overwrite symlink: {backup_dst}")
                atomic_write(backup_dst, existing_host.read_bytes())
                preserved_foreign_host = PRESERVED_FOREIGN_HOST_NAME
                preserved_foreign_sha = existing_sha
                if not any(x.lower() == PRESERVED_FOREIGN_HOST_NAME.lower() for x in effective_chainloads):
                    effective_chainloads.insert(0, PRESERVED_FOREIGN_HOST_NAME)
                warnings.append(
                    f"Preserved existing third-party version.dll as {PRESERVED_FOREIGN_HOST_NAME} "
                    "and enabled [chainload] coexistence."
                )

        # 1. Deploy version.dll runtime host.
        atomic_write(game_dir / HOST_DLL_NAME, host_bytes)

        # 2. Deploy plugin & shader-pack folders under <game_dir>/mods/<id>/, preserving third-party folders.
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
            if mod.is_shader_pack:
                _deploy_shader_pack(mod, game_dir, dst, build_id=active_build)
            if mod.is_plugin:
                assert mod.plugin_dll is not None
                atomic_write(dst / "mod.json", (mod.root_dir / "mod.json").read_bytes())
                atomic_write(dst / mod.plugin_dll_name, mod.plugin_dll.read_bytes())
                for rel_asset in mod.assets:
                    asset_dst = dst / PurePosixPath(rel_asset)
                    if asset_dst.is_symlink():
                        raise ValueError(f"Refusing to overwrite symlink: {asset_dst}")
                    atomic_write(asset_dst, (mod.root_dir / PurePosixPath(rel_asset)).read_bytes())

        # 3. Deploy verified provider DLLs and remove unused previously managed providers.
        for stale_prov in prev_providers - set(providers):
            p = game_dir / stale_prov
            if p.is_file() and not p.is_symlink():
                p.unlink()
        for fname, content in providers.items():
            atomic_write(game_dir / fname, content)

        # 4. Write dt_mods.toml (native plugins + [chainload]), dt_materials.toml, and state receipt.
        ordered = sorted(installed, key=lambda m: (-priorities.get(m.id, m.default_priority), m.id))
        native_plugins = [m for m in ordered if m.is_plugin]
        standalone_packs = [m for m in ordered if m.is_shader_pack and not m.is_plugin]
        has_hybrid_materials = any(m.is_plugin and m.is_shader_pack for m in ordered)
        atomic_write(
            game_dir / CONFIG_FILENAME,
            _format_dt_mods_toml(native_plugins, enabled_ids, priorities, effective_chainloads).encode("utf-8"),
        )
        mat_cfg = game_dir / MATERIALS_CONFIG_FILENAME
        if standalone_packs:
            atomic_write(mat_cfg, _format_dt_materials_toml(standalone_packs, enabled_ids, priorities).encode("utf-8"))
        elif mat_cfg.is_file() and not mat_cfg.is_symlink():
            keep_toggles = has_hybrid_materials and "[toggles]" in mat_cfg.read_text(encoding="utf-8", errors="replace")
            if not keep_toggles:
                mat_cfg.unlink()

        state = {
            "schema": 2,
            "installer": "dirt-town-native-mod-loader",
            "host_dll": HOST_DLL_NAME,
            "host_sha256": host_sha,
            "build_id": active_build,
            "enabled_mods": [m.id for m in ordered if m.id in enabled_ids],
            "managed_mods": sorted(installed_ids),
            "managed_providers": sorted(providers),
            "chainload_dlls": effective_chainloads,
            "data_pack_modified": data_pack_modified,
            "warnings": warnings,
        }
        if preserved_foreign_host is not None:
            state["preserved_foreign_host"] = preserved_foreign_host
            if preserved_foreign_sha is not None:
                state["preserved_foreign_host_sha256"] = preserved_foreign_sha
        atomic_write(state_path, (json.dumps(state, indent=2) + "\n").encode("utf-8"))

        # 5. On Linux/Proton, configure Dirt Town's prefix DllOverrides so Steam loads local version.dll automatically.
        proton_reg: Path | None = None
        if sys.platform.startswith("linux"):
            try:
                proton_reg = ensure_proton_dll_override(game_dir)
            except (OSError, ValueError):
                proton_reg = None
        state["proton_override"] = proton_reg is not None
        return state


def uninstall_from_steam(game_dir: Path, data_dir: Path) -> dict:
    """Remove version.dll runtime host, dt_mods.toml, and loader-managed mod/provider files."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    restored_foreign_host = False
    with operation_lock(data_dir):
        state_path = game_dir / STATE_FILENAME
        managed_mods: list[str] = []
        managed_providers: list[str] = []
        preserved_foreign_host: str | None = None
        if state_path.is_file() and not state_path.is_symlink():
            try:
                meta = json.loads(state_path.read_text(encoding="utf-8"))
                managed_mods = list(meta.get("managed_mods", []))
                managed_providers = list(meta.get("managed_providers", []))
                pf = meta.get("preserved_foreign_host")
                if isinstance(pf, str):
                    preserved_foreign_host = pf
            except (OSError, json.JSONDecodeError):
                pass

        for fname in (HOST_DLL_NAME, CONFIG_FILENAME, MATERIALS_CONFIG_FILENAME,
                      MATERIALS_CONFIG_FILENAME + ".tmp", INGAME_CONFIG_FILENAME,
                      INGAME_CONFIG_FILENAME + ".tmp", LOG_FILENAME, STATE_FILENAME, *managed_providers):
            target = game_dir / fname
            if target.is_file() and not target.is_symlink():
                target.unlink()

        # If we preserved a previous third-party version.dll, restore it cleanly on uninstall.
        if preserved_foreign_host is not None:
            backup = game_dir / preserved_foreign_host
            if backup.is_file() and not backup.is_symlink():
                os.replace(backup, game_dir / HOST_DLL_NAME)
                restored_foreign_host = True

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
        if sys.platform.startswith("linux") and not restored_foreign_host:
            try:
                remove_proton_dll_override(game_dir)
            except (OSError, ValueError):
                pass
    return {"restored_foreign_host": restored_foreign_host}
