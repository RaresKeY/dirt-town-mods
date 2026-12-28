"""Dirt Town save-safety, DIGSAVEG header inspection, automatic backups & recovery.

100% offline, strictly Python 3.10+ stdlib, zero circular dependencies on core.py.
Protects player saves in `<profile_dir>/saves/` across modded <-> vanilla transitions:

  - Parses Dirt Town's binary `DIGSAVEG` save headers read-only (magic, format version,
    64-bit site content stamp, site path) without modifying save payloads.
  - Captures a permanent `auto-vanilla-baseline` snapshot before the first modded deploy
    and deduplicated rolling snapshots before site-altering applies, uninstalls, and restores.
  - Detects saves Dirt Town itself refused & moved to `<profile_dir>/backup/` via the
    newest `<profile_dir>/log/run.*.log` files.
  - Performs Steam-Cloud-safe atomic restores (refusing while `dirttown.exe` is running,
    backing up current saves first, never touching `steam_autocloud.vdf`, and updating
    restored mtimes to `now` so Steam Cloud treats the restored save as authoritative).
  - Plans `Uninstall (Vanilla)` save compatibility so vanilla-safe sessions transfer
    progress seamlessly while modded-stamp saves can swap cleanly to/from vanilla backups.
"""

from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass, field
import datetime as dt
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import sys
import tempfile
import time
from typing import Any, BinaryIO, Callable, Iterator, Literal

from deployment_journal import _check_directories, _copy_file, _read_file, _relative_path, _sync_directory


DIGSAVEG_MAGIC = b"DIGSAVEG"
SAVE_BACKUP_DIR_NAME = "dt_save_backups"
BACKUP_MANIFEST_NAME = "manifest.json"
BACKUP_META_NAME = "meta.json"
BACKUP_SCHEMA_VERSION = 1
MAX_AUTO_BACKUPS = 12
MAX_HEADER_READ_BYTES = 1024
MAX_SITE_PATH_BYTES = 512
MAX_LOG_SCAN_BYTES = 512 * 1024

# Files managed by Steam Cloud that must NEVER be copied over, deleted, or restored.
STEAM_CLOUD_IGNORED = frozenset({"steam_autocloud.vdf"})

# Player profile TOML files backed up alongside saves for complete progression safety.
PLAYER_PROFILE_FILES = (
    "owned.toml",
    "paint.toml",
    "logbook.toml",
    "briefed.toml",
    "bindings.toml",
)

# Profile-local custom mod control settings backed up and recovered alongside player/bindings.toml.
MOD_CONTROL_SETTINGS_FILES = (
    "settings.vehicle_framework.toml",
    "settings.qh400.toml",
)

# Dirt Town's built-in backup filename pattern: `<save_stem>-YYYYMMDD-HHMMSS.save`.
_GAME_BACKUP_RE = re.compile(r"^(?P<stem>.+)-(?P<date>\d{8})-(?P<time>\d{6})(?P<ext>\.save)$", re.IGNORECASE)
_VF_SIDECAR_RE = re.compile(r"^dt_vf_[0-9a-fA-F]{8}\.vfsave$")
VEHICLE_SIDECAR_RE = re.compile(
    r"(?:dt_vf_[0-9a-f]{8}\.vfsave|dt_qh400_[0-9a-f]{8}\.qhsave)(?:\.bak)?",
    re.ASCII | re.IGNORECASE,
)
_SAFE_BACKUP_ID_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$")
_BACKUP_ID_STAMP_ONLY_RE = re.compile(r"^\d{8}-\d{6}$")
_BACKUP_ID_SUFFIX_RE = re.compile(r"^(?P<base>.+?)-(?P<suffix>\d+)$")
_MAX_TRACKED_SUFFIX_BASES = 32
_SAFE_SAVE_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._ -]{0,127}\.save$", re.ASCII | re.IGNORECASE)
_MAP_EDIT_BACKUP_RE = re.compile(r"[0-9]{8}-[0-9]{6}-site-edits-[a-z0-9_-]+")
_MAP_EDIT_META_NAME = "map-edits.json"
_REFUSED_LOG_RE = re.compile(
    r'save:\s*refused\b.*?set\s+(?P<src>["\']?.+?\.save["\']?)\s+aside\s+as\s+(?P<dst>["\']?.+?\.save["\']?)',
    re.IGNORECASE,
)

# Stock Dirt Town shipped site IDs (used as fallback when no vanilla baseline was recorded yet).
KNOWN_STOCK_SITE_IDS = frozenset({"flower_hill", "valley"})

# Save-impact UI / metadata taxonomy.
SAVE_IMPACT_LEVELS = ("vanilla_safe", "custom_site", "site_or_runtime_change")

SAVE_IMPACT_LABELS = {
    "vanilla_safe": "Vanilla-Save Safe",
    "custom_site": "Custom Map Save",
    "site_or_runtime_change": "Modifies Site / Game Data",
}

SAVE_IMPACT_SHORT_LABELS = {
    "vanilla_safe": "Save Safe",
    "custom_site": "Custom Map",
    "site_or_runtime_change": "Auto-Backed Up",
}

SAVE_IMPACT_DEFAULT_NOTES = {
    "vanilla_safe": (
        "Does not alter Dirt Town save files or site stamps. "
        "Your saves carry straight over if you uninstall to vanilla."
    ),
    "custom_site": (
        "Creates saves bound to this custom map. Uninstalling removes the map from the menu "
        "while preserving your saves and backing up any editor changes."
    ),
    "site_or_runtime_change": (
        "May modify site data or catalog entries. The loader automatically backs up your saves "
        "before applying or uninstalling."
    ),
}

# Presentation-only overlay file prefixes that never touch sites, terrain, or catalog saves.
_PRESENTATION_OVERLAY_PREFIXES = ("ui/", "textures/", "sounds/", "shaders/", "audio/", "fonts/")


@dataclass(frozen=True)
class SaveImpact:
    level: str
    label: str
    short_label: str
    note: str


@dataclass(frozen=True)
class SaveFileInfo:
    path: Path
    filename: str
    size_bytes: int
    mtime: float
    is_valid_digsaveg: bool
    format_version: int | None = None
    site_stamp_hex: str | None = None
    site_path: str | None = None
    site_id: str | None = None


@dataclass(frozen=True)
class GameBackupInfo:
    path: Path
    filename: str
    target_save_name: str
    timestamp_display: str
    size_bytes: int
    mtime: float
    header: SaveFileInfo


@dataclass(frozen=True)
class RefusedSaveNotice:
    log_filename: str
    raw_line: str
    save_name: str | None
    backup_name: str | None
    backup_path: Path | None


@dataclass(frozen=True)
class LoaderBackupRecord:
    backup_id: str
    path: Path
    reason: str
    kind: str
    created_at: str
    pinned: bool
    save_count: int
    player_file_count: int
    vf_sidecar_count: int
    total_bytes: int
    content_fingerprint: str
    active_mods: tuple[str, ...] = ()
    stamps: dict[str, tuple[str, ...]] = field(default_factory=dict)
    vehicle_sidecar_count: int = 0
    created_seq: int = 0
    mod_settings_count: int = 0


BACKUP_KIND_LABELS = {
    "auto-vanilla-baseline": "Before first mod install",
    "manual": "Manual backup",
    "auto-pre-apply": "Before applying mods",
    "auto-pre-uninstall": "Before returning to vanilla",
    "auto-pre-restore": "Before restoring a backup",
    "modded-before-vanilla-swap": "Modded progress before vanilla",
}


def loader_backup_display_label(record: LoaderBackupRecord) -> str:
    """Readable restore-point label; selection still uses the exact backup ID."""
    title = BACKUP_KIND_LABELS.get(record.kind, "Save backup")
    pinned = " ★" if record.pinned else ""
    try:
        created = dt.datetime.fromisoformat(record.created_at.replace("Z", "+00:00"))
        if created.tzinfo is None:
            created = created.replace(tzinfo=dt.timezone.utc)
        when = created.astimezone().strftime("%d %b %Y %H:%M:%S %Z").strip()
    except (ValueError, OverflowError, OSError):
        # Older or manually edited metadata must remain distinguishable.
        when = record.backup_id
    sidecars = record.vehicle_sidecar_count
    side = f" + {sidecars} sidecar{'s' if sidecars != 1 else ''}" if sidecars else ""
    return f"{title}{pinned} · {when} · {record.save_count} save(s){side}"


@dataclass(frozen=True)
class MapEditBackupRecord:
    backup_id: str
    path: Path
    site_name: str | None
    status: Literal["verified", "legacy", "invalid"]
    file_count: int


@dataclass(frozen=True)
class UninstallSavePlan:
    profile_dir: Path | None
    active_saves: tuple[SaveFileInfo, ...]
    mismatched_saves: tuple[SaveFileInfo, ...]
    custom_map_saves: tuple[SaveFileInfo, ...]
    vf_sidecar_count: int
    vanilla_baseline_id: str | None
    site_altering_mods_active: bool
    all_vanilla_compatible: bool
    summary: str


@dataclass(frozen=True)
class SaveOverview:
    profile_dir: Path | None
    active_saves: tuple[SaveFileInfo, ...]
    game_backups: tuple[GameBackupInfo, ...]
    loader_backups: tuple[LoaderBackupRecord, ...]
    refused_saves: tuple[RefusedSaveNotice, ...]
    vf_sidecars: tuple[Path, ...]
    vanilla_baseline_id: str | None
    map_edit_backups: tuple[MapEditBackupRecord, ...] = ()


def _atomic_write_bytes(path: Path, data: bytes) -> None:
    if path.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{path.name}.", suffix=".dt-tmp", dir=path.parent)
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_path, path)
    except Exception:
        try:
            tmp_path.unlink(missing_ok=True)
        except OSError:
            pass
        raise


def _atomic_copy_file(
    src: Path, dst: Path, *, set_mtime_now: bool = False, validate: Callable[[Path], None] | None = None,
) -> int:
    if src.is_symlink() or not src.is_file():
        raise ValueError(f"Expected regular source file: {src}")
    if dst.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {dst}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{dst.name}.", suffix=".dt-tmp", dir=dst.parent)
    tmp_path = Path(tmp_name)
    total = 0
    try:
        with src.open("rb") as reader, os.fdopen(fd, "wb") as writer:
            while True:
                chunk = reader.read(1024 * 1024)
                if not chunk:
                    break
                writer.write(chunk)
                total += len(chunk)
            writer.flush()
            os.fsync(writer.fileno())
        if validate is not None:
            validate(tmp_path)
        os.replace(tmp_path, dst)
        if set_mtime_now:
            now_ns = time.time_ns()
            os.utime(dst, ns=(now_ns, now_ns))
        return total
    except Exception:
        try:
            tmp_path.unlink(missing_ok=True)
        except OSError:
            pass
        raise


def _sha256_stream(handle: BinaryIO) -> str:
    h = hashlib.sha256()
    for chunk in iter(lambda: handle.read(1024 * 1024), b""):
        h.update(chunk)
    return h.hexdigest()


def _sha256_file(path: Path) -> str:
    with path.open("rb") as handle:
        return _sha256_stream(handle)


def _is_link(info: os.stat_result) -> bool:
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _is_plain_directory(path: Path) -> bool:
    try:
        info = path.lstat()
    except (FileNotFoundError, NotADirectoryError):
        return False
    return stat.S_ISDIR(info.st_mode) and not _is_link(info)


def _is_plain_sidecar(info: os.stat_result) -> bool:
    return stat.S_ISREG(info.st_mode) and not _is_link(info) and info.st_nlink <= 1


@contextmanager
def _open_vehicle_sidecar(path: Path) -> Iterator[BinaryIO]:
    expected = path.lstat()
    if not _is_plain_sidecar(expected):
        raise ValueError(f"Expected an unlinked vehicle sidecar: {path}")
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    with os.fdopen(os.open(path, flags), "rb") as handle:
        opened = os.fstat(handle.fileno())
        if not _is_plain_sidecar(opened) or not os.path.samestat(opened, expected):
            raise ValueError(f"Vehicle sidecar changed while opening: {path}")
        yield handle


def _copy_vehicle_sidecar(source: Path, destination: Path) -> int:
    with _open_vehicle_sidecar(source) as reader, destination.open("xb") as writer:
        shutil.copyfileobj(reader, writer)
        writer.flush()
        os.fsync(writer.fileno())
        return writer.tell()


def _extract_site_id(site_path: str | None) -> str | None:
    if not site_path:
        return None
    norm = site_path.replace("\\", "/").strip("/")
    parts = [p for p in norm.split("/") if p]
    if len(parts) >= 2 and parts[0].lower() == "sites":
        return parts[1]
    if parts:
        stem = Path(parts[-1]).stem
        return stem or None
    return None


def parse_save_header(path: Path) -> SaveFileInfo:
    """Read-only parser for Dirt Town's binary DIGSAVEG save header."""
    p = path.expanduser()
    if p.is_symlink() or not p.is_file():
        raise ValueError(f"Expected regular save file: {path}")
    st = p.stat()
    try:
        with p.open("rb") as handle:
            hdr = handle.read(MAX_HEADER_READ_BYTES)
    except OSError:
        return SaveFileInfo(
            path=p.resolve(),
            filename=p.name,
            size_bytes=st.st_size,
            mtime=st.st_mtime,
            is_valid_digsaveg=False,
        )

    if len(hdr) < 24 or hdr[:8] != DIGSAVEG_MAGIC:
        return SaveFileInfo(
            path=p.resolve(),
            filename=p.name,
            size_bytes=st.st_size,
            mtime=st.st_mtime,
            is_valid_digsaveg=False,
        )

    fmt_ver, site_stamp, path_len = struct.unpack_from("<IQI", hdr, 8)
    if not (1 <= fmt_ver <= 1000) or path_len > st.st_size - 24:
        return SaveFileInfo(
            path=p.resolve(),
            filename=p.name,
            size_bytes=st.st_size,
            mtime=st.st_mtime,
            is_valid_digsaveg=False,
        )

    site_path: str | None = None
    if 0 < path_len <= MAX_SITE_PATH_BYTES and 24 + path_len <= len(hdr):
        raw_path = hdr[24 : 24 + path_len]
        if b"\x00" not in raw_path:
            try:
                decoded = raw_path.decode("utf-8")
                if all(32 <= ord(ch) < 127 or ord(ch) > 127 for ch in decoded):
                    site_path = decoded
            except UnicodeDecodeError:
                site_path = None

    return SaveFileInfo(
        path=p.resolve(),
        filename=p.name,
        size_bytes=st.st_size,
        mtime=st.st_mtime,
        is_valid_digsaveg=True,
        format_version=int(fmt_ver),
        site_stamp_hex=f"{site_stamp:016x}",
        site_path=site_path,
        site_id=_extract_site_id(site_path),
    )


def classify_mod_save_impact(mod: Any) -> SaveImpact:
    """Classify how a ModPackage interacts with Dirt Town save files.

    Accepts any ModPackage-like object with `.id`, `.kind`, `.requires`, `.deploy_meta`.
    """
    mod_id = str(getattr(mod, "id", "") or "").lower()
    kind = str(getattr(mod, "kind", "plugin") or "plugin").lower()
    requires = tuple(str(r).lower() for r in (getattr(mod, "requires", ()) or ()))
    meta = getattr(mod, "deploy_meta", None) or {}

    if kind == "map":
        return SaveImpact(
            level="custom_site",
            label=SAVE_IMPACT_LABELS["custom_site"],
            short_label=SAVE_IMPACT_SHORT_LABELS["custom_site"],
            note=SAVE_IMPACT_DEFAULT_NOTES["custom_site"],
        )

    if kind in ("plugin", "shader_pack"):
        if mod_id == "vehicle-framework" or "vehicle-framework" in requires:
            return SaveImpact(
                level="vanilla_safe",
                label=SAVE_IMPACT_LABELS["vanilla_safe"],
                short_label=SAVE_IMPACT_SHORT_LABELS["vanilla_safe"],
                note=(
                    "Vanilla saves stay untouched; custom vehicles are stored in a separate "
                    ".vfsave sidecar and return automatically if you reinstall mods."
                ),
            )
        return SaveImpact(
            level="vanilla_safe",
            label=SAVE_IMPACT_LABELS["vanilla_safe"],
            short_label=SAVE_IMPACT_SHORT_LABELS["vanilla_safe"],
            note=SAVE_IMPACT_DEFAULT_NOTES["vanilla_safe"],
        )

    if kind == "overlay":
        site_edits = meta.get("site_edits") or []
        ov_files = [str(f).replace("\\", "/").lstrip("/").lower() for f in (meta.get("overlay_files") or ())]
        touches_sites = bool(site_edits) or any(
            f.startswith("sites/") or f.startswith("data/sites/") for f in ov_files
        )
        all_presentation = bool(ov_files) and not site_edits and all(
            f.startswith(_PRESENTATION_OVERLAY_PREFIXES) and not f.endswith(".toml")
            for f in ov_files
        )
        if not touches_sites and all_presentation:
            return SaveImpact(
                level="vanilla_safe",
                label=SAVE_IMPACT_LABELS["vanilla_safe"],
                short_label=SAVE_IMPACT_SHORT_LABELS["vanilla_safe"],
                note=SAVE_IMPACT_DEFAULT_NOTES["vanilla_safe"],
            )
        if touches_sites:
            return SaveImpact(
                level="site_or_runtime_change",
                label=SAVE_IMPACT_LABELS["site_or_runtime_change"],
                short_label=SAVE_IMPACT_SHORT_LABELS["site_or_runtime_change"],
                note=(
                    "Edits site files or recipes, which can change the site save stamp. "
                    "Saves are backed up automatically before applying or uninstalling."
                ),
            )
        return SaveImpact(
            level="site_or_runtime_change",
            label=SAVE_IMPACT_LABELS["site_or_runtime_change"],
            short_label=SAVE_IMPACT_SHORT_LABELS["site_or_runtime_change"],
            note=SAVE_IMPACT_DEFAULT_NOTES["site_or_runtime_change"],
        )

    # official, community, proxy_version, proxy_winmm
    return SaveImpact(
        level="site_or_runtime_change",
        label=SAVE_IMPACT_LABELS["site_or_runtime_change"],
        short_label=SAVE_IMPACT_SHORT_LABELS["site_or_runtime_change"],
        note=SAVE_IMPACT_DEFAULT_NOTES["site_or_runtime_change"],
    )


def mods_have_site_or_runtime_save_impact(mods: list[Any] | tuple[Any, ...], chainload_dlls: list[str] | tuple[str, ...] = ()) -> bool:
    """Return True if any enabled mod or chainload DLL may change site stamps or save behavior."""
    if chainload_dlls:
        return True
    return any(classify_mod_save_impact(m).level == "site_or_runtime_change" for m in mods)


def _cmdline_is_dirt_town(argv: list[str]) -> bool:
    """Return True only when the process executable (or Wine/Proton target) is dirttown.exe."""
    if not argv:
        return False
    first = argv[0].replace("\\", "/").rsplit("/", 1)[-1].lower()
    if first == "dirttown.exe":
        return True
    if first in ("wine", "wine64", "wine-preloader", "wine64-preloader", "proton"):
        for arg in argv[1:]:
            base = arg.replace("\\", "/").rsplit("/", 1)[-1].lower()
            if base == "dirttown.exe":
                return True
    return False


def is_dirt_town_running() -> bool:
    """Return True if a `dirttown.exe` process appears to be running locally."""
    if sys.platform == "win32":
        try:
            import ctypes
            from ctypes import wintypes

            TH32CS_SNAPPROCESS = 0x00000002
            INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value

            class PROCESSENTRY32W(ctypes.Structure):
                _fields_ = [
                    ("dwSize", wintypes.DWORD),
                    ("cntUsage", wintypes.DWORD),
                    ("th32ProcessID", wintypes.DWORD),
                    ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                    ("th32ModuleID", wintypes.DWORD),
                    ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD),
                    ("pcPriClassBase", ctypes.c_long),
                    ("dwFlags", wintypes.DWORD),
                    ("szExeFile", wintypes.WCHAR * 260),
                ]

            k32 = ctypes.windll.kernel32
            snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
            if snap == INVALID_HANDLE_VALUE:
                return False
            try:
                entry = PROCESSENTRY32W()
                entry.dwSize = ctypes.sizeof(PROCESSENTRY32W)
                if not k32.Process32FirstW(snap, ctypes.byref(entry)):
                    return False
                while True:
                    if str(entry.szExeFile).lower() == "dirttown.exe":
                        return True
                    if not k32.Process32NextW(snap, ctypes.byref(entry)):
                        break
            finally:
                k32.CloseHandle(snap)
        except Exception:
            return False
        return False

    proc_root = Path("/proc")
    if not proc_root.is_dir():
        return False
    my_pid = str(os.getpid())
    try:
        for entry in proc_root.iterdir():
            if not entry.name.isdigit() or entry.name == my_pid:
                continue
            try:
                comm = (entry / "comm").read_text(encoding="utf-8", errors="ignore").strip().lower()
                if comm == "dirttown.exe":
                    return True
                cmdline_raw = (entry / "cmdline").read_bytes()
                if b"dirttown.exe" in cmdline_raw.lower():
                    argv = [part.decode("utf-8", errors="ignore") for part in cmdline_raw.split(b"\x00") if part]
                    if _cmdline_is_dirt_town(argv):
                        return True
            except OSError:
                continue
    except OSError:
        return False
    return False


def list_active_saves(profile_dir: Path) -> list[SaveFileInfo]:
    """List regular `.save` files in `<profile_dir>/saves/` sorted newest-first."""
    saves_dir = profile_dir / "saves"
    if not _is_plain_directory(saves_dir):
        return []
    out: list[SaveFileInfo] = []
    try:
        for item in saves_dir.iterdir():
            try:
                info = item.lstat()
            except OSError:
                continue
            if _is_link(info) or not stat.S_ISREG(info.st_mode):
                continue
            if item.name.lower() in STEAM_CLOUD_IGNORED or not item.name.lower().endswith(".save"):
                continue
            try:
                out.append(parse_save_header(item))
            except (OSError, ValueError):
                continue
    except OSError:
        return []
    out.sort(key=lambda info: (-info.mtime, info.filename.lower()))
    return out


def list_vf_sidecars(profile_dir: Path) -> list[Path]:
    """List Vehicle Framework `.vfsave` sidecars directly under `<profile_dir>`."""
    if not _is_plain_directory(profile_dir):
        return []
    out: list[Path] = []
    try:
        for item in sorted(profile_dir.iterdir(), key=lambda p: p.name.lower()):
            try:
                info = item.lstat()
            except OSError:
                continue
            if _is_link(info) or not stat.S_ISREG(info.st_mode):
                continue
            if _VF_SIDECAR_RE.fullmatch(item.name):
                out.append(item.resolve())
    except OSError:
        return []
    return out


def discover_game_backups(profile_dir: Path) -> list[GameBackupInfo]:
    """Discover Dirt Town's own rolling & set-aside saves inside `<profile_dir>/backup/`."""
    backup_dir = profile_dir / "backup"
    if not _is_plain_directory(backup_dir):
        return []
    out: list[GameBackupInfo] = []
    try:
        for item in backup_dir.iterdir():
            try:
                info = item.lstat()
            except OSError:
                continue
            if _is_link(info) or not stat.S_ISREG(info.st_mode):
                continue
            m = _GAME_BACKUP_RE.fullmatch(item.name)
            if not m:
                continue
            stem = m.group("stem")
            d = m.group("date")
            t = m.group("time")
            ts_disp = f"{d[0:4]}-{d[4:6]}-{d[6:8]} {t[0:2]}:{t[2:4]}:{t[4:6]}"
            try:
                hdr = parse_save_header(item)
            except (OSError, ValueError):
                continue
            out.append(
                GameBackupInfo(
                    path=item.resolve(),
                    filename=item.name,
                    target_save_name=f"{stem}{m.group('ext')}",
                    timestamp_display=ts_disp,
                    size_bytes=hdr.size_bytes,
                    mtime=hdr.mtime,
                    header=hdr,
                )
            )
    except OSError:
        return []
    out.sort(key=lambda b: (b.timestamp_display, b.filename.lower()), reverse=True)
    return out


def discover_refused_saves(profile_dir: Path) -> list[RefusedSaveNotice]:
    """Inspect Dirt Town's latest `log/run.*.log` for refused saves that have not yet been restored."""
    log_dir = profile_dir / "log"
    if not _is_plain_directory(log_dir):
        return []
    logs: list[Path] = []
    try:
        for item in log_dir.iterdir():
            try:
                info = item.lstat()
            except OSError:
                continue
            if _is_link(info) or not stat.S_ISREG(info.st_mode):
                continue
            if item.name.lower().startswith("run.") and item.name.lower().endswith(".log"):
                logs.append(item)
    except OSError:
        return []
    if not logs:
        return []

    def _log_sort_key(p: Path) -> tuple[float, str]:
        try:
            return (p.stat().st_mtime, p.name)
        except OSError:
            return (0.0, p.name)

    logs.sort(key=_log_sort_key)
    latest_log = logs[-1]
    try:
        st = latest_log.stat()
        with latest_log.open("rb") as handle:
            if st.st_size > MAX_LOG_SCAN_BYTES:
                handle.seek(st.st_size - MAX_LOG_SCAN_BYTES)
            raw = handle.read(MAX_LOG_SCAN_BYTES)
        text = raw.decode("utf-8", errors="replace")
    except OSError:
        return []

    backup_dir = profile_dir / "backup"
    saves_dir = profile_dir / "saves"
    has_backup_dir = _is_plain_directory(backup_dir)
    notices: list[RefusedSaveNotice] = []
    seen_keys: set[tuple[str | None, str | None]] = set()
    for line in text.splitlines():
        if "save: refused" not in line.lower():
            continue
        m = _REFUSED_LOG_RE.search(line)
        save_name: str | None = None
        backup_name: str | None = None
        backup_path: Path | None = None
        if m:
            raw_src = m.group("src")
            raw_dst = m.group("dst")
            if raw_src:
                save_name = Path(raw_src.strip('"\'').replace("\\", "/")).name
            if raw_dst:
                backup_name = Path(raw_dst.strip('"\'').replace("\\", "/")).name
                cand = backup_dir / backup_name
                try:
                    cinfo = cand.lstat() if has_backup_dir else None
                except OSError:
                    cinfo = None
                if cinfo is not None and stat.S_ISREG(cinfo.st_mode) and not _is_link(cinfo):
                    backup_path = cand.resolve()
        # If the user already restored the exact backup back into saves/, do not nag.
        if save_name and backup_path is not None and _is_plain_directory(saves_dir):
            active_cands: list[Path] = []
            exact_cand = saves_dir / save_name
            if os.path.lexists(exact_cand):
                active_cands.append(exact_cand)
            else:
                folded = save_name.casefold()
                try:
                    for entry in saves_dir.iterdir():
                        if entry.name.casefold() == folded:
                            active_cands.append(entry)
                except OSError:
                    pass
            already_restored = False
            try:
                backup_size = backup_path.stat().st_size
                backup_sha: str | None = None
                for active_cand in active_cands:
                    try:
                        ainfo = active_cand.lstat()
                    except OSError:
                        continue
                    if stat.S_ISREG(ainfo.st_mode) and not _is_link(ainfo) and ainfo.st_size == backup_size:
                        if backup_sha is None:
                            backup_sha = _sha256_file(backup_path)
                        if _sha256_file(active_cand) == backup_sha:
                            already_restored = True
                            break
            except OSError:
                pass
            if already_restored:
                continue
        key = (save_name, backup_name)
        if key in seen_keys:
            continue
        seen_keys.add(key)
        # Store a path-free sanitized summary line.
        if save_name and backup_name:
            clean_line = f"save: refused {save_name} (set aside as backup/{backup_name})"
        else:
            clean_line = "save: refused (see Dirt Town backup/ folder)"
        notices.append(
            RefusedSaveNotice(
                log_filename=latest_log.name,
                raw_line=clean_line,
                save_name=save_name,
                backup_name=backup_name,
                backup_path=backup_path,
            )
        )
    return notices


def _backup_root(profile_dir: Path) -> Path:
    return profile_dir / SAVE_BACKUP_DIR_NAME


def _checked_backup_root(profile_dir: Path) -> Path:
    root = _backup_root(profile_dir)
    try:
        if _is_link(root.lstat()):
            raise ValueError(f"Refusing to use a linked save backup directory: {root}")
    except FileNotFoundError:
        pass
    return root


def _manifest_path(profile_dir: Path) -> Path:
    return _backup_root(profile_dir) / BACKUP_MANIFEST_NAME


def _load_backup_manifest(profile_dir: Path) -> dict[str, Any]:
    mpath = _manifest_path(profile_dir)
    if not mpath.is_file() or mpath.is_symlink():
        return {"schema": BACKUP_SCHEMA_VERSION, "vanilla_baseline": None}
    try:
        raw = json.loads(mpath.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            return raw
    except (OSError, json.JSONDecodeError):
        pass
    return {"schema": BACKUP_SCHEMA_VERSION, "vanilla_baseline": None}


def _save_backup_manifest(profile_dir: Path, manifest: dict[str, Any]) -> None:
    payload = dict(manifest)
    payload["schema"] = BACKUP_SCHEMA_VERSION
    _atomic_write_bytes(
        _manifest_path(profile_dir),
        (json.dumps(payload, indent=2, sort_keys=True) + "\n").encode("utf-8"),
    )


def _collect_profile_snapshot_files(
    profile_dir: Path,
    *,
    include_player_files: bool = True,
    include_vehicle_sidecars: bool = True,
) -> tuple[list[tuple[str, Path]], dict[str, list[str]], str, dict[str, tuple[int, str]], bool]:
    """Collect snapshotable files, DIGSAVEG stamp map, and deterministic content fingerprint."""
    items: list[tuple[str, Path]] = []
    stamps: dict[str, set[str]] = {}

    save_names: set[str] = set()
    for info in list_active_saves(profile_dir):
        if not _SAFE_SAVE_NAME_RE.fullmatch(info.filename):
            continue
        folded = info.filename.casefold()
        if folded in save_names:
            raise ValueError(f"Save filenames collide by case: {info.filename}")
        save_names.add(folded)
        items.append((f"saves/{info.filename}", info.path))
        if info.is_valid_digsaveg and info.site_stamp_hex:
            key = info.site_path or info.site_id or info.filename
            stamps.setdefault(key, set()).add(info.site_stamp_hex)

    if include_player_files:
        player_dir = profile_dir / "player"
        if _is_plain_directory(player_dir):
            for fname in PLAYER_PROFILE_FILES:
                cand = player_dir / fname
                try:
                    cinfo = cand.lstat()
                except FileNotFoundError:
                    continue
                if _is_plain_sidecar(cinfo):
                    items.append((f"player/{fname}", cand.resolve()))
        for fname in MOD_CONTROL_SETTINGS_FILES:
            cand = profile_dir / fname
            try:
                cinfo = cand.lstat()
            except FileNotFoundError:
                continue
            if _is_plain_sidecar(cinfo):
                items.append((f"settings/{fname}", cand.resolve()))

    sidecar_coverage_complete = include_vehicle_sidecars
    if include_vehicle_sidecars:
        names: set[str] = set()
        for sidecar in profile_dir.iterdir():
            if not VEHICLE_SIDECAR_RE.fullmatch(sidecar.name):
                continue
            if not _is_plain_sidecar(sidecar.lstat()):
                sidecar_coverage_complete = False
                continue
            folded = sidecar.name.casefold()
            if folded in names:
                raise ValueError(f"Vehicle sidecar names collide by case: {sidecar.name}")
            names.add(folded)
            items.append((f"sidecars/{sidecar.name}", sidecar))

    items.sort(key=lambda pair: pair[0].lower())
    fp_hasher = hashlib.sha256()
    members: dict[str, tuple[int, str]] = {}
    for rel, path in items:
        if rel.startswith("sidecars/"):
            with _open_vehicle_sidecar(path) as handle:
                before = os.fstat(handle.fileno())
                file_sha = _sha256_stream(handle)
                after = os.fstat(handle.fileno())
                if (before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (
                    after.st_size, after.st_mtime_ns, after.st_ctime_ns
                ):
                    raise ValueError(f"Vehicle sidecar changed while reading: {path}")
                size = before.st_size
        else:
            file_sha = _sha256_file(path)
            size = path.stat().st_size
        members[rel] = (size, file_sha)
        fp_hasher.update(f"{rel}|{size}|{file_sha}\n".encode("utf-8"))

    norm_stamps = {k: sorted(v) for k, v in sorted(stamps.items())}
    if not sidecar_coverage_complete:
        fp_hasher.update(b"incomplete vehicle sidecar coverage\n")
    return items, norm_stamps, fp_hasher.hexdigest(), members, sidecar_coverage_complete


def _parse_backup_timestamp(raw: str) -> tuple[int, int, int, int, int, int, int, int]:
    if not raw:
        return (0, 0, 0, 0, 0, 0, 0, 0)
    try:
        normalized = raw[:-1] + "+00:00" if raw.endswith(("Z", "z")) else raw
        parsed = dt.datetime.fromisoformat(normalized)
        if parsed.tzinfo is None:
            parsed = parsed.replace(tzinfo=dt.timezone.utc)
        else:
            parsed = parsed.astimezone(dt.timezone.utc)
        return (
            1,
            parsed.year,
            parsed.month,
            parsed.day,
            parsed.hour,
            parsed.minute,
            parsed.second,
            parsed.microsecond,
        )
    except (ValueError, OverflowError, OSError):
        return (0, 0, 0, 0, 0, 0, 0, 0)


def _backup_id_natural_key(backup_id: str) -> tuple[str, int]:
    if _BACKUP_ID_STAMP_ONLY_RE.fullmatch(backup_id):
        return (backup_id, 1)
    match = _BACKUP_ID_SUFFIX_RE.fullmatch(backup_id)
    if match:
        return (match.group("base"), int(match.group("suffix")))
    return (backup_id, 1)


def _backup_sort_key(
    record: LoaderBackupRecord,
) -> tuple[tuple[int, int, int, int, int, int, int, int], int, tuple[str, int], str]:
    """Chronological newest-first sort key (reverse=True) across new and legacy snapshots."""
    seq = record.created_seq if type(record.created_seq) is int and record.created_seq > 0 else 0
    return (
        _parse_backup_timestamp(record.created_at),
        seq,
        _backup_id_natural_key(record.backup_id),
        record.backup_id,
    )


def _is_backup_id(name: str) -> bool:
    return _SAFE_BACKUP_ID_RE.fullmatch(name) is not None and ".." not in name


def list_loader_backups(profile_dir: Path) -> list[LoaderBackupRecord]:
    """List published save snapshots under `<profile_dir>/dt_save_backups/` newest-first."""
    out: list[LoaderBackupRecord] = []
    try:
        root = _backup_root(profile_dir.expanduser().resolve())
        if not _is_plain_directory(root):
            return []
        for entry in root.iterdir():
            try:
                if not _is_backup_id(entry.name) or not _is_plain_directory(entry):
                    continue
                meta_file = entry / BACKUP_META_NAME
                info = meta_file.lstat()
                if not stat.S_ISREG(info.st_mode) or _is_link(info):
                    continue
                raw = json.loads(meta_file.read_text(encoding="utf-8"))
                if not isinstance(raw, dict):
                    continue
                backup_id = raw.get("backup_id", entry.name)
                if not isinstance(backup_id, str) or os.path.normcase(backup_id) != os.path.normcase(entry.name):
                    continue
                stamps_raw = raw.get("stamps") or {}
                stamps_clean: dict[str, tuple[str, ...]] = {}
                if isinstance(stamps_raw, dict):
                    for sk, sv in stamps_raw.items():
                        if isinstance(sk, str) and isinstance(sv, list):
                            stamps_clean[sk] = tuple(str(x) for x in sv if isinstance(x, str))
                raw_seq = raw.get("created_seq", 0)
                created_seq = raw_seq if type(raw_seq) is int and raw_seq > 0 else 0
                out.append(
                    LoaderBackupRecord(
                        backup_id=backup_id,
                        path=entry,
                        reason=str(raw.get("reason") or "backup"),
                        kind=str(raw.get("kind") or "manual"),
                        created_at=str(raw.get("created_at") or ""),
                        pinned=bool(raw.get("pinned", False)),
                        save_count=int(raw.get("save_count", 0)),
                        player_file_count=int(raw.get("player_file_count", 0)),
                        vf_sidecar_count=int(raw.get("vf_sidecar_count", 0)),
                        total_bytes=int(raw.get("total_bytes", 0)),
                        content_fingerprint=str(raw.get("content_fingerprint") or ""),
                        active_mods=tuple(str(m) for m in (raw.get("active_mods") or ()) if isinstance(m, str)),
                        stamps=stamps_clean,
                        vehicle_sidecar_count=int(raw.get("vehicle_sidecar_count", raw.get("vf_sidecar_count", 0))),
                        created_seq=created_seq,
                        mod_settings_count=int(raw.get("mod_settings_count", 0)),
                    )
                )
            except (OSError, json.JSONDecodeError, TypeError, ValueError):
                continue
    except (OSError, RuntimeError):
        return []
    out.sort(key=_backup_sort_key, reverse=True)
    return out


def _sanitize_reason_slug(reason: str) -> str:
    slug = re.sub(r"[^A-Za-z0-9_-]+", "-", (reason or "backup").strip().lower()).strip("-_")
    return (slug or "backup")[:40]


def prune_auto_backups(profile_dir: Path, max_auto: int = MAX_AUTO_BACKUPS, *, keep: tuple[str, ...] = ()) -> list[str]:
    """Prune oldest unpinned automatic snapshots beyond `max_auto`; never deletes pinned baselines or manual backups."""
    profile_dir = profile_dir.expanduser().resolve()
    root = _backup_root(profile_dir)
    if not _is_plain_directory(root):
        return []
    records = list_loader_backups(profile_dir)
    manifest = _load_backup_manifest(profile_dir)
    baseline_id = None
    vb = manifest.get("vanilla_baseline")
    if isinstance(vb, dict) and isinstance(vb.get("backup_id"), str):
        baseline_id = vb["backup_id"]

    unpinned_auto = [
        rec
        for rec in records
        if not rec.pinned
        and rec.kind not in ("manual", "auto-vanilla-baseline", "modded-before-vanilla-swap")
        and rec.backup_id != baseline_id
    ]
    removed: list[str] = []
    remaining = max(0, len(unpinned_auto) - max_auto)
    for stale in reversed(unpinned_auto):
        if not remaining:
            break
        if stale.backup_id in keep:
            continue
        remaining -= 1
        if stale.path.parent == root and _is_plain_directory(root) and _is_plain_directory(stale.path):
            shutil.rmtree(stale.path, ignore_errors=True)
            removed.append(stale.backup_id)
    return removed


def _matching_snapshot(backup: LoaderBackupRecord, members: dict[str, tuple[int, str]]) -> bool:
    # A matching index entry alone does not prove the archived files survived.
    try:
        meta = json.loads((backup.path / BACKUP_META_NAME).read_text(encoding="utf-8"))
        expected = {rel: digest for rel, (_, digest) in members.items() if not rel.startswith("sidecars/")}
        vehicle = {PurePosixPath(rel).name: digest for rel, (_, digest) in members.items() if rel.startswith("sidecars/")}
        if not isinstance(meta, dict) or meta.get("member_sha256") != expected or meta.get("vehicle_sidecar_sha256") != vehicle:
            return False
        for folder, matches, count in (
            ("saves", _SAFE_SAVE_NAME_RE.fullmatch, backup.save_count),
            ("player", PLAYER_PROFILE_FILES.__contains__, backup.player_file_count),
            ("settings", MOD_CONTROL_SETTINGS_FILES.__contains__, backup.mod_settings_count),
            ("sidecars", VEHICLE_SIDECAR_RE.fullmatch, backup.vehicle_sidecar_count),
        ):
            paths = _backup_members(backup.path / folder, matches, count, sidecars=folder in ("sidecars", "settings"))
            if len(paths) != sum(key.startswith(folder + "/") for key in members):
                return False
            for path in paths:
                item = members.get(f"{folder}/{path.name}")
                if item is None or path.stat().st_size != item[0] or _sha256_file(path) != item[1]:
                    return False
        return True
    except (OSError, ValueError, RecursionError):
        return False


def create_save_backup(
    profile_dir: Path,
    *,
    reason: str = "manual",
    kind: str = "manual",
    pinned: bool | None = None,
    active_mods: list[str] | tuple[str, ...] = (),
    dedupe: bool = True,
    record_as_vanilla_baseline: bool = False,
    keep_during_prune: tuple[str, ...] = (),
) -> LoaderBackupRecord | None:
    """Snapshot the selected profile's saves, player files, and vehicle sidecars.

    A pinned vanilla baseline still requires a save or player progression file.
    When `dedupe=True` and the newest existing backup has an identical content fingerprint
    (and we are not creating a manual backup or new vanilla baseline), reuses that backup.
    """
    profile_dir = profile_dir.expanduser()
    if not _is_plain_directory(profile_dir):
        return None
    profile_dir = profile_dir.resolve()
    root = _checked_backup_root(profile_dir)
    require_no_pending_loader_restore(profile_dir)

    items, stamps, fingerprint, members, sidecar_coverage_complete = _collect_profile_snapshot_files(profile_dir)
    sidecars = {name: info for name, info in members.items() if name.startswith("sidecars/")}
    save_items = [p for p in items if p[0].startswith("saves/")]
    player_items = [p for p in items if p[0].startswith("player/")]
    mod_settings_items = [p for p in items if p[0].startswith("settings/")]
    baseline = record_as_vanilla_baseline or kind == "auto-vanilla-baseline"
    if not items or (baseline and not save_items and not player_items):
        return None
    vf_sidecar_count = sum(bool(_VF_SIDECAR_RE.fullmatch(PurePosixPath(rel).name)) for rel in sidecars)

    is_pinned = pinned if pinned is not None else (kind in ("manual", "auto-vanilla-baseline", "modded-before-vanilla-swap"))
    manifest = _load_backup_manifest(profile_dir)
    existing = list_loader_backups(profile_dir)

    if dedupe and kind not in ("manual", "modded-before-vanilla-swap") and not record_as_vanilla_baseline:
        if existing and existing[0].content_fingerprint == fingerprint and _matching_snapshot(existing[0], members):
            return existing[0]

    root.mkdir(parents=True, exist_ok=True)

    now_utc = dt.datetime.now(dt.timezone.utc)
    stamp = now_utc.strftime("%Y%m%d-%H%M%S")
    reason_slug = _sanitize_reason_slug(reason)
    base_id = f"{stamp}-{reason_slug}"

    # Advance past the highest existing numeric suffix and manifest high-water mark so
    # pruned lower suffixes are never reused in the same UTC second.
    suffix_re = re.compile(rf"^{re.escape(base_id)}(?:-(\d+))?$", re.IGNORECASE)
    max_suffix = 0
    for entry in root.iterdir():
        match = suffix_re.fullmatch(entry.name)
        if match:
            num = int(match.group(1)) if match.group(1) is not None else 1
            if num > max_suffix:
                max_suffix = num
    recent_suffixes: dict[str, int] = {}
    raw_suffixes = manifest.get("last_backup_suffixes")
    if isinstance(raw_suffixes, dict):
        for sk, sv in raw_suffixes.items():
            if isinstance(sk, str) and type(sv) is int and sv > 0:
                recent_suffixes[sk] = sv
    prev_suffix = recent_suffixes.get(base_id, 0)
    if prev_suffix > max_suffix:
        max_suffix = prev_suffix

    suffix = max_suffix + 1
    backup_id = base_id if suffix == 1 else f"{base_id}-{suffix}"
    while os.path.lexists(root / backup_id):
        suffix += 1
        backup_id = f"{base_id}-{suffix}"

    raw_next_seq = manifest.get("next_backup_seq")
    next_from_manifest = raw_next_seq if type(raw_next_seq) is int and raw_next_seq > 0 else 1
    max_existing_seq = max((rec.created_seq for rec in existing), default=0)
    backup_seq = max(next_from_manifest, max_existing_seq + 1, len(existing) + 1)

    stage_dir = Path(tempfile.mkdtemp(prefix=f".{backup_id}.", suffix=".dt-tmp", dir=root))
    total_bytes = 0
    try:
        for rel, src in items:
            dst = stage_dir / rel
            if rel in sidecars:
                dst.parent.mkdir(exist_ok=True)
                size = _copy_vehicle_sidecar(src, dst)
                if (size, _sha256_file(dst)) != sidecars[rel]:
                    raise ValueError(f"Vehicle sidecar changed while copying: {src}")
                total_bytes += size
            else:
                size = _atomic_copy_file(src, dst, set_mtime_now=False)
                if (size, _sha256_file(dst)) != members[rel]:
                    raise ValueError(f"Save or player file changed while copying: {src}")
                total_bytes += size

        meta = {
            "schema": BACKUP_SCHEMA_VERSION,
            "backup_id": backup_id,
            "reason": reason,
            "kind": kind,
            "created_at": now_utc.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "created_seq": backup_seq,
            "pinned": bool(is_pinned),
            "save_count": len(save_items),
            "player_file_count": len(player_items),
            "mod_settings_count": len(mod_settings_items),
            "vf_sidecar_count": vf_sidecar_count,
            "vehicle_sidecar_count": len(sidecars),
            "member_sha256": {rel: digest for rel, (_, digest) in members.items() if rel not in sidecars},
            "vehicle_sidecar_sha256": {PurePosixPath(rel).name: digest for rel, (_, digest) in sidecars.items()},
            "vehicle_sidecar_coverage_complete": sidecar_coverage_complete,
            "total_bytes": total_bytes,
            "content_fingerprint": fingerprint,
            "active_mods": sorted({str(m) for m in active_mods if isinstance(m, str) and m}),
            "stamps": stamps,
        }
        _atomic_write_bytes(
            stage_dir / BACKUP_META_NAME,
            (json.dumps(meta, indent=2, sort_keys=True) + "\n").encode("utf-8"),
        )
        final_dir = root / backup_id
        os.replace(stage_dir, final_dir)
    except Exception:
        shutil.rmtree(stage_dir, ignore_errors=True)
        raise

    manifest["next_backup_seq"] = backup_seq + 1
    recent_suffixes[base_id] = max(suffix, recent_suffixes.get(base_id, 0))
    if len(recent_suffixes) > _MAX_TRACKED_SUFFIX_BASES:
        for old_key in sorted(recent_suffixes)[:-_MAX_TRACKED_SUFFIX_BASES]:
            del recent_suffixes[old_key]
    manifest["last_backup_suffixes"] = recent_suffixes
    if record_as_vanilla_baseline or (kind == "auto-vanilla-baseline" and not manifest.get("vanilla_baseline")):
        manifest["vanilla_baseline"] = {
            "backup_id": backup_id,
            "created_at": meta["created_at"],
            "stamps": stamps,
        }
    _save_backup_manifest(profile_dir, manifest)

    prune_auto_backups(profile_dir, keep=(*keep_during_prune, backup_id))

    return LoaderBackupRecord(
        backup_id=backup_id,
        path=final_dir.resolve(),
        reason=reason,
        kind=kind,
        created_at=meta["created_at"],
        pinned=bool(is_pinned),
        save_count=len(save_items),
        player_file_count=len(player_items),
        vf_sidecar_count=vf_sidecar_count,
        total_bytes=total_bytes,
        content_fingerprint=fingerprint,
        active_mods=tuple(meta["active_mods"]),
        stamps={k: tuple(v) for k, v in stamps.items()},
        vehicle_sidecar_count=len(sidecars),
        created_seq=backup_seq,
        mod_settings_count=len(mod_settings_items),
    )


def ensure_vanilla_baseline_backup(profile_dir: Path) -> LoaderBackupRecord | None:
    """Capture a permanent `auto-vanilla-baseline` snapshot once before a profile's first modded deploy."""
    profile_dir = profile_dir.expanduser()
    if not _is_plain_directory(profile_dir):
        return None
    profile_dir = profile_dir.resolve()
    root = _checked_backup_root(profile_dir)
    manifest = _load_backup_manifest(profile_dir)
    vb = manifest.get("vanilla_baseline")
    if isinstance(vb, dict) and isinstance(vb.get("backup_id"), str) and _is_backup_id(vb["backup_id"]):
        existing_dir = root / vb["backup_id"]
        if _is_plain_directory(existing_dir) and (existing_dir / BACKUP_META_NAME).is_file():
            for rec in list_loader_backups(profile_dir):
                if rec.backup_id == vb["backup_id"]:
                    return rec
    return create_save_backup(
        profile_dir,
        reason="before-first-mods",
        kind="auto-vanilla-baseline",
        pinned=True,
        dedupe=False,
        record_as_vanilla_baseline=True,
    )


def get_vanilla_baseline_info(profile_dir: Path) -> tuple[str | None, dict[str, set[str]]]:
    """Return `(backup_id, {site_key: {stamp_hex, ...}})` for the recorded vanilla baseline."""
    manifest = _load_backup_manifest(profile_dir)
    vb = manifest.get("vanilla_baseline")
    if not isinstance(vb, dict):
        return None, {}
    bid = vb.get("backup_id") if isinstance(vb.get("backup_id"), str) else None
    if bid is not None:
        bdir = _backup_root(profile_dir) / bid
        meta_file = bdir / BACKUP_META_NAME
        try:
            minfo = meta_file.lstat()
            valid_meta = stat.S_ISREG(minfo.st_mode) and not _is_link(minfo)
        except OSError:
            valid_meta = False
        if not (_is_backup_id(bid) and _is_plain_directory(bdir) and valid_meta):
            bid = None
    stamps_out: dict[str, set[str]] = {}
    raw_stamps = vb.get("stamps")
    if isinstance(raw_stamps, dict):
        for sk, sv in raw_stamps.items():
            if isinstance(sk, str) and isinstance(sv, list):
                stamps_out[sk] = {str(x).lower() for x in sv if isinstance(x, str)}
    return bid, stamps_out


def _restore_profile(profile: Path, *, check_running: bool) -> Path:
    selected = profile.expanduser()
    if not _is_plain_directory(selected):
        raise ValueError(f"Choose a regular profile directory: {selected}")
    if check_running and is_dirt_town_running():
        raise ValueError("Close Dirt Town before restoring saves so the game and Steam Cloud do not overwrite them.")
    return selected.resolve()


def _restore_directory(path: Path, *, allow_missing: bool = False) -> bool:
    if _is_plain_directory(path):
        return True
    if allow_missing and not os.path.lexists(path):
        return False
    raise ValueError(f"Expected a regular restore directory: {path}")


def require_no_pending_loader_restore(profile: Path) -> None:
    from backup_restore import has_pending

    if has_pending(profile):
        raise ValueError("Retry the pending restore with the same loader backup before changing this profile.")


@contextmanager
def _restore_lock(profile: Path) -> Iterator[Path]:
    from deployment_journal import _exclusive_lock
    from save_sets import has_pending_save_switch

    root = _checked_backup_root(profile)
    root.mkdir(exist_ok=True)
    lock = root / "loader.lock"
    if os.path.lexists(lock) and not _is_plain_sidecar(lock.lstat()):
        raise ValueError(f"Expected a regular local save operation lock: {lock}")
    with _exclusive_lock(lock):
        if has_pending_save_switch(profile):
            raise ValueError("Finish the pending save switch before restoring a backup.")
        yield root


def _backup_members(
    directory: Path, matches: Callable[[str], bool | re.Match[str] | None], expected: Any, *, sidecars: bool = False,
) -> list[Path]:
    files = []
    names: set[str] = set()
    if _restore_directory(directory, allow_missing=True):
        for path in sorted(directory.iterdir(), key=lambda entry: entry.name.casefold()):
            if not matches(path.name) or path.name.casefold() in STEAM_CLOUD_IGNORED:
                continue
            info = path.lstat()
            if not stat.S_ISREG(info.st_mode) or _is_link(info) or (sidecars and not _is_plain_sidecar(info)):
                raise ValueError(f"Backup member must be a regular, unlinked file: {path}")
            folded = path.name.casefold()
            if folded in names:
                raise ValueError(f"Backup filenames collide by case: {path.name}")
            names.add(folded)
            files.append(path)
    if expected is not None and (type(expected) is not int or expected != len(files)):
        raise ValueError(f"Incomplete backup in {directory}: expected {expected} files, found {len(files)}")
    return files


def _check_restore_target(path: Path) -> None:
    if _restore_directory(path.parent, allow_missing=True):
        folded = path.name.casefold()
        for entry in path.parent.iterdir():
            if entry.name != path.name and entry.name.casefold() == folded:
                raise ValueError(f"Live filename collides by case with restore target: {entry.name}")
    if os.path.lexists(path) and not _is_plain_sidecar(path.lstat()):
        raise ValueError(f"Restore target must be a regular, unlinked file: {path}")


def _vehicle_restore_changes(
    profile: Path, backup: Path, meta: dict[str, Any],
) -> dict[str, tuple[Path | None, str | None]]:
    has_digests = "vehicle_sidecar_sha256" in meta or "vehicle_sidecar_count" in meta
    coverage = meta.get("vehicle_sidecar_coverage_complete", False)
    if type(coverage) is not bool or (coverage and not has_digests):
        raise ValueError("Invalid vehicle sidecar coverage in the backup.")
    digests: dict[str, str] = {}
    if has_digests:
        raw = meta.get("vehicle_sidecar_sha256")
        count = meta.get("vehicle_sidecar_count")
        if (not isinstance(raw, dict) or type(count) is not int or count != len(raw)
                or any(not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest) for digest in raw.values())):
            raise ValueError("Invalid vehicle sidecar hashes or count in the backup.")
        digests = raw
        members = _backup_members(backup / "sidecars", VEHICLE_SIDECAR_RE.fullmatch, count, sidecars=True)
        if {path.name for path in members} != digests.keys():
            raise ValueError("Vehicle sidecar names do not match the backup hashes.")
        for path in members:
            with _open_vehicle_sidecar(path) as stream:
                digest = _sha256_stream(stream)
            if digest != digests[path.name]:
                raise ValueError(f"Vehicle sidecar hash does not match the backup: {path.name}")
    else:
        members = _backup_members(backup / "sidecars", _VF_SIDECAR_RE.fullmatch,
                                  meta.get("vf_sidecar_count"), sidecars=True)

    desired = {path.name.casefold(): path for path in members}
    affected = set(desired)
    if coverage:
        for name in desired:
            affected.add(name.removesuffix(".bak") if name.endswith(".bak") else name + ".bak")

    existing: dict[str, str] = {}
    for path in profile.iterdir():
        folded = path.name.casefold()
        if folded in affected:
            if folded in existing:
                raise ValueError(f"Live vehicle sidecar names collide by case: {path.name}")
            existing[folded] = path.name

    changes: dict[str, tuple[Path | None, str | None]] = {}
    for folded, source in sorted(desired.items()):
        changes[existing.get(folded, source.name)] = (source, digests.get(source.name))
    for folded in sorted(affected - desired.keys()):
        if folded in existing:
            changes[existing[folded]] = (None, None)
    return changes


def restore_game_backup(
    profile_dir: Path,
    backup_filename: str,
    *,
    check_running: bool = True,
) -> dict[str, Any]:
    """Restore a Dirt Town set-aside save from `<profile_dir>/backup/` into `<profile_dir>/saves/`.

    Backs up the current active saves first, copies atomically, and bumps mtime to `now`
    so Steam Cloud treats the restored save as authoritative.
    """
    profile_dir = _restore_profile(profile_dir, check_running=check_running)

    clean_name = Path(backup_filename).name
    if clean_name != backup_filename or ".." in backup_filename:
        raise ValueError(f"Invalid backup filename: {backup_filename!r}")
    m = _GAME_BACKUP_RE.fullmatch(clean_name)
    if not m:
        raise ValueError(f"Unrecognized Dirt Town backup filename: {backup_filename!r}")
    target_save_name = f"{m.group('stem')}{m.group('ext')}"
    if not _SAFE_SAVE_NAME_RE.fullmatch(target_save_name):
        raise ValueError(f"Unsafe target save filename: {target_save_name!r}")

    with _restore_lock(profile_dir):
        if check_running and is_dirt_town_running():
            raise ValueError("Close Dirt Town before restoring saves so the game and Steam Cloud do not overwrite them.")
        require_no_pending_loader_restore(profile_dir)
        src = profile_dir / "backup" / clean_name
        if not _restore_directory(src.parent, allow_missing=True) or not src.is_file() or _is_link(src.lstat()):
            raise ValueError(f"Game backup file not found: {clean_name}")

        def validate_header(candidate: Path) -> None:
            if not parse_save_header(candidate).is_valid_digsaveg:
                raise ValueError(f"Game backup {clean_name!r} has an unreadable Dirt Town save header.")

        validate_header(src)
        dst = profile_dir / "saves" / target_save_name
        _check_restore_target(dst)
        pre_backup = create_save_backup(
            profile_dir,
            reason="before-restore",
            kind="auto-pre-restore",
            pinned=False,
            dedupe=True,
        )
        size = _atomic_copy_file(src, dst, set_mtime_now=True, validate=validate_header)
    return {
        "source_backup": clean_name,
        "restored_save": target_save_name,
        "bytes": size,
        "pre_restore_backup_id": pre_backup.backup_id if pre_backup else None,
    }


def restore_loader_backup(
    profile_dir: Path,
    backup_id: str,
    *,
    restore_player_files: bool = True,
    restore_bindings: bool = True,
    restore_vf_sidecars: bool = False,
    restore_vehicle_sidecars: bool = False,
    pre_restore_reason: str = "before-restore",
    pre_restore_kind: str = "auto-pre-restore",
    pre_restore_pinned: bool = False,
    check_running: bool = True,
) -> dict[str, Any]:
    """Restore a loader snapshot from `<profile_dir>/dt_save_backups/<backup_id>/`.

    Safely backs up current saves first, restores `.save` files atomically with `mtime=now`
    (for Steam Cloud), and never touches `steam_autocloud.vdf`.
    With `restore_bindings=False`, preserves current controls and still snapshots them.
    """
    import backup_restore

    profile_dir = _restore_profile(profile_dir, check_running=check_running)
    if not _is_backup_id(backup_id):
        raise ValueError(f"Invalid backup ID: {backup_id!r}")
    if restore_vehicle_sidecars and restore_vf_sidecars:
        raise ValueError("Choose all captured vehicle sidecars or Vehicle Framework primaries.")
    request = {
        "backup_id": backup_id,
        "restore_player_files": restore_player_files,
        "restore_bindings": restore_bindings,
        "restore_vehicle_sidecars": restore_vehicle_sidecars,
    }
    if restore_vf_sidecars:
        request["restore_vf_sidecars"] = True
    # Uninstall's vanilla swap belongs to its separate deployment flow.
    recoverable = restore_vehicle_sidecars or pre_restore_kind != "modded-before-vanilla-swap"
    with _restore_lock(profile_dir) as root:
        if check_running and is_dirt_town_running():
            raise ValueError("Close Dirt Town before restoring saves so the game and Steam Cloud do not overwrite them.")
        if recoverable:
            resumed = backup_restore.resume(profile_dir, request)
            if resumed is not None:
                return resumed
        else:
            require_no_pending_loader_restore(profile_dir)

        bdir = root / backup_id
        if not _restore_directory(bdir, allow_missing=True):
            raise ValueError(f"Save backup not found: {backup_id}")
        meta_path = bdir / BACKUP_META_NAME
        if not meta_path.is_file() or _is_link(meta_path.lstat()):
            raise ValueError(f"Save backup metadata not found: {backup_id}")
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        if not isinstance(meta, dict):
            raise ValueError(f"Invalid snapshot metadata for {backup_id}")

        save_files = _backup_members(bdir / "saves", _SAFE_SAVE_NAME_RE.fullmatch, meta.get("save_count"))
        player_files = (
            _backup_members(bdir / "player", PLAYER_PROFILE_FILES.__contains__, meta.get("player_file_count"))
            if restore_player_files else []
        )
        if not restore_bindings:
            player_files = [path for path in player_files if path.name != "bindings.toml"]
        mod_settings_files = (
            _backup_members(
                bdir / "settings",
                MOD_CONTROL_SETTINGS_FILES.__contains__,
                meta.get("mod_settings_count"),
                sidecars=True,
            )
            if (restore_player_files and restore_bindings) else []
        )
        vehicle_changes: dict[str, tuple[Path | None, str | None]] = {}
        if restore_vehicle_sidecars:
            vehicle_changes = _vehicle_restore_changes(profile_dir, bdir, meta)
        elif restore_vf_sidecars:
            primaries = _backup_members(bdir / "sidecars", _VF_SIDECAR_RE.fullmatch,
                                        meta.get("vf_sidecar_count"), sidecars=True)
            vehicle_changes = {path.name: (path, None) for path in primaries}

        changes: dict[str, tuple[Path | None, str | None]] = {
            **{f"saves/{path.name}": (path, None) for path in save_files},
            **{f"player/{path.name}": (path, None) for path in player_files},
            **{path.name: (path, None) for path in mod_settings_files},
            **vehicle_changes,
        }
        if "member_sha256" in meta:
            digests = meta["member_sha256"]
            if not isinstance(digests, dict):
                raise ValueError("Invalid save backup hashes.")
            for path in (*save_files, *player_files):
                relative = f"{path.parent.name}/{path.name}"
                digest = digests.get(relative)
                if not isinstance(digest, str) or _sha256_file(path) != digest:
                    raise ValueError(f"Backup file hash mismatch: {relative}")
                changes[relative] = (path, digest)
            for path in mod_settings_files:
                member_key = f"settings/{path.name}"
                digest = digests.get(member_key)
                if not isinstance(digest, str) or _sha256_file(path) != digest:
                    raise ValueError(f"Backup file hash mismatch: {member_key}")
                changes[path.name] = (path, digest)
        for relative in changes:
            _check_restore_target(profile_dir / relative)

        pinned = pre_restore_pinned or restore_vehicle_sidecars
        pre_backup = create_save_backup(
            profile_dir,
            reason=pre_restore_reason,
            kind=pre_restore_kind,
            pinned=pinned,
            dedupe=not pinned,
            keep_during_prune=(backup_id,),
        )
        restored_vehicles = [name for name, (source, _) in vehicle_changes.items() if source is not None]
        result = {
            "backup_id": backup_id,
            "restored_saves": [path.name for path in save_files],
            "restored_player_files": [path.name for path in player_files],
            "restored_mod_settings": [path.name for path in mod_settings_files],
            "restored_vf_sidecars": [name for name in restored_vehicles if _VF_SIDECAR_RE.fullmatch(name)],
            "restored_vehicle_sidecars": restored_vehicles,
            "removed_vehicle_sidecars": [name for name, (source, _) in vehicle_changes.items() if source is None],
            "pre_restore_backup_id": pre_backup.backup_id if pre_backup else None,
        }
        if recoverable:
            return backup_restore.restore(profile_dir, request, changes, result)
        for relative, (source, expected) in changes.items():
            assert source is not None

            def check_copy(path: Path) -> None:
                if expected is not None and _sha256_file(path) != expected:
                    raise ValueError(f"Backup file changed while restoring: {relative}")

            _atomic_copy_file(source, profile_dir / relative, set_mtime_now=True, validate=check_copy)
        return result


def _map_path_component(name: str) -> str:
    if len(_relative_path(name).parts) != 1:
        raise ValueError(f"Expected a single map path component: {name!r}")
    return name


def _map_tree_files(root: Path, *, ignore_cloud_marker: bool = False) -> dict[str, os.stat_result]:
    """Inspect a map tree without treating links or cross-device paths as map data."""
    _check_directories(root)
    device = root.lstat().st_dev
    result: dict[str, os.stat_result] = {}

    def fail_walk(error: OSError) -> None:
        raise error

    for directory, folders, names in os.walk(root, onerror=fail_walk):
        seen: set[str] = set()
        directory = Path(directory)
        for name in sorted((*folders, *names)):
            path = directory / _map_path_component(name)
            info = path.lstat()
            folded = name.casefold()
            if ignore_cloud_marker and folded in STEAM_CLOUD_IGNORED and stat.S_ISREG(info.st_mode):
                continue
            if folded in seen:
                raise ValueError(f"Conflicting map filenames in {directory}: {name}")
            seen.add(folded)
            if _is_link(info) or info.st_dev != device:
                raise ValueError(f"Map backup refuses a linked or cross-device path: {path}")
            if stat.S_ISDIR(info.st_mode):
                continue
            if not _is_plain_sidecar(info):
                raise ValueError(f"Expected an unlinked regular map file: {path}")
            result[path.relative_to(root).as_posix()] = info
    return result


def _live_map_files(profile: Path, site_name: str, site: Path) -> dict[str, os.stat_result]:
    profile = profile.expanduser().absolute()
    site = site.expanduser().absolute()
    if ".." in profile.parts or site != profile / "sites" / _map_path_component(site_name):
        raise ValueError("Map backup requires a site within the selected profile.")
    if not _check_directories(site, root=profile, allow_missing=True):
        return {}
    return _map_tree_files(site, ignore_cloud_marker=True)


def _edited_map_paths(
    profile_dir: Path, site_name: str, files: dict[str, os.stat_result], deployed_fingerprints: dict[str, Any] | None,
) -> list[str]:
    fps = deployed_fingerprints if isinstance(deployed_fingerprints, dict) else {}
    prefix_variants = (
        f"profile:{profile_dir}/sites/{site_name}/",
        f"profile:{profile_dir.resolve()}/sites/{site_name}/",
    )

    # Index deployed output stats (dst_size, dst_mtime_ns, dst_ino) for this site if available.
    deployed_rel_stats: dict[str, tuple[int, int, int]] = {}
    for key, val in fps.items():
        if not isinstance(key, str) or not isinstance(val, list) or len(val) < 6:
            continue
        for pref in prefix_variants:
            if key.startswith(pref):
                rel = key[len(pref) :]
                if isinstance(val[3], int) and isinstance(val[4], int):
                    deployed_rel_stats[rel] = (val[3], val[4], val[5])
                break

    # Old receipts may have no fingerprints. Preserve every file we cannot identify.
    return sorted(
        name for name, info in files.items()
        if (info.st_size, info.st_mtime_ns, info.st_ino) != deployed_rel_stats.get(name)
    )


def modified_site_files(
    profile_dir: Path,
    site_name: str,
    site_dir: Path,
    deployed_fingerprints: dict[str, Any] | None = None,
) -> list[str]:
    """Return site files the loader cannot identify as its unchanged output."""
    files = _live_map_files(profile_dir, site_name, site_dir)
    return _edited_map_paths(profile_dir, site_name, files, deployed_fingerprints)


def _map_file_stamp(info: os.stat_result) -> tuple[int, ...]:
    return info.st_dev, info.st_ino, info.st_mode, info.st_size, info.st_mtime_ns, info.st_ctime_ns, info.st_nlink


def _map_file_sha256(path: Path) -> str:
    expected = path.lstat()
    if not _is_plain_sidecar(expected):
        raise ValueError(f"Expected an unlinked regular map backup file: {path}")
    with _read_file(path) as stream:
        before = os.fstat(stream.fileno())
        if not os.path.samestat(expected, before):
            raise ValueError(f"Map backup file changed before verification: {path}")
        digest = _sha256_stream(stream)
        after = os.fstat(stream.fileno())
    if _map_file_stamp(before) != _map_file_stamp(after) or _map_file_stamp(expected) != _map_file_stamp(path.lstat()):
        raise ValueError(f"Map backup file changed during verification: {path}")
    return digest


def _verified_map_edit_backup(entry: Path, metadata: Any) -> tuple[str, int]:
    if not isinstance(metadata, dict) or type(metadata.get("schema")) is not int or metadata["schema"] != 1:
        raise ValueError("Unsupported map edit backup metadata")
    site = metadata.get("site")
    if not isinstance(site, str):
        raise ValueError("Map edit backup has no site name")
    site_path = entry / _map_path_component(site)
    if set(entry.iterdir()) != {site_path, entry / _MAP_EDIT_META_NAME}:
        raise ValueError("Map edit backup contains an unexpected root path")
    files = _map_tree_files(site_path)
    expected = metadata.get("files")
    if not files or not isinstance(expected, dict) or files.keys() != expected.keys():
        raise ValueError("Map edit backup contents do not match its file list")
    for name in files:
        if _map_file_sha256(site_path / name) != expected[name]:
            raise ValueError(f"Map edit backup failed its checksum: {name}")
    return site, len(files)


def map_edit_backup_folder(profile_dir: Path, backup_id: str) -> Path:
    """Locate an existing local edited-map backup without opening its contents."""
    profile = profile_dir.expanduser().absolute()
    if ".." in profile.parts or not _MAP_EDIT_BACKUP_RE.fullmatch(backup_id):
        raise ValueError("Choose a named edited-map backup in the selected profile.")
    path = _backup_root(profile) / backup_id
    _check_directories(path, root=profile)
    return path


def list_map_edit_backups(profile_dir: Path) -> list[MapEditBackupRecord]:
    """List the selected profile's edited-map backup copies and verify recorded digests."""
    profile = profile_dir.expanduser().absolute()
    root = _backup_root(profile)
    if ".." in profile.parts or not _is_plain_directory(profile) or not _is_plain_directory(root):
        return []
    records = []
    for entry in sorted(root.iterdir(), reverse=True):
        if not _MAP_EDIT_BACKUP_RE.fullmatch(entry.name) or not _is_plain_directory(entry):
            continue
        manifest = entry / _MAP_EDIT_META_NAME
        site = None
        count = 0
        status: Literal["verified", "legacy", "invalid"]
        try:
            if os.path.lexists(manifest):
                if not _is_plain_sidecar(manifest.lstat()):
                    raise ValueError("Expected a regular map edit backup manifest")
                with _read_file(manifest) as stream:
                    metadata = json.load(stream)
                site, count = _verified_map_edit_backup(entry, metadata)
                status = "verified"
            else:
                children = list(entry.iterdir())
                if children:
                    if len(children) != 1:
                        raise ValueError("Unexpected legacy map backup layout")
                    site = _map_path_component(children[0].name)
                    count = len(_map_tree_files(children[0]))
                status = "legacy"
        except (OSError, ValueError, RecursionError):
            status = "invalid"
        records.append(MapEditBackupRecord(entry.name, entry, site, status, count))
    return records


def preserve_modified_site_files(
    profile_dir: Path,
    site_name: str,
    site_dir: Path,
    deployed_fingerprints: dict[str, Any] | None = None,
) -> list[str]:
    """Back up player-modified or player-added files inside a managed `<profile>/sites/<site>/` before removal.

    Returns relative paths of preserved files (empty list when the site matches deployed state).
    """
    profile_dir = profile_dir.expanduser().absolute()
    site_dir = site_dir.expanduser().absolute()
    source_files = _live_map_files(profile_dir, site_name, site_dir)
    modified = _edited_map_paths(profile_dir, site_name, source_files, deployed_fingerprints)
    if not modified:
        return []

    root = _checked_backup_root(profile_dir)
    root.mkdir(exist_ok=True)
    _check_directories(root, root=profile_dir)
    _sync_directory(root.parent)
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%d-%H%M%S")
    prefix = f".{stamp}-site-edits-{_sanitize_reason_slug(site_name)}-"
    stage = Path(tempfile.mkdtemp(prefix=prefix, dir=root))
    destination = root / stage.name[1:]
    try:
        hashes = {}
        for rel in modified:
            source = site_dir / rel
            _check_directories(source.parent, root=profile_dir)
            if _map_file_stamp(source.lstat()) != _map_file_stamp(source_files[rel]):
                raise ValueError(f"Map file changed before backup: {source}")
            target = stage / site_name / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            hashes[rel] = _copy_file(source, target)
        metadata = {"schema": 1, "site": site_name, "files": hashes}
        _atomic_write_bytes(stage / _MAP_EDIT_META_NAME, json.dumps(metadata, indent=2, sort_keys=True).encode("utf-8"))
        _verified_map_edit_backup(stage, metadata)
        for directory, _, _ in os.walk(stage, topdown=False):
            _sync_directory(Path(directory))
        current = _live_map_files(profile_dir, site_name, site_dir)
        if current.keys() != source_files.keys() or any(
            _map_file_stamp(info) != _map_file_stamp(source_files[name]) for name, info in current.items()
        ):
            raise ValueError(f"Map changed while its edits were backed up: {site_name}")
        if os.path.lexists(destination):
            raise ValueError(f"An edited-map backup already exists: {destination}")
        os.replace(stage, destination)
        _sync_directory(root)
    finally:
        shutil.rmtree(stage, ignore_errors=True)
    return [f"{site_name}/{rel}" for rel in modified]


def inspect_save_overview(profile_dir: Path | None, *, include_map_edit_backups: bool = False) -> SaveOverview:
    """Return a complete read-only overview of saves, backups, refused notices, and sidecars."""
    if profile_dir is None or not profile_dir.is_dir() or profile_dir.is_symlink():
        return SaveOverview(
            profile_dir=None,
            active_saves=(),
            game_backups=(),
            loader_backups=(),
            refused_saves=(),
            vf_sidecars=(),
            vanilla_baseline_id=None,
        )
    resolved = profile_dir.expanduser().resolve()
    baseline_id, _ = get_vanilla_baseline_info(resolved)
    return SaveOverview(
        profile_dir=resolved,
        active_saves=tuple(list_active_saves(resolved)),
        game_backups=tuple(discover_game_backups(resolved)),
        loader_backups=tuple(list_loader_backups(resolved)),
        refused_saves=tuple(discover_refused_saves(resolved)),
        vf_sidecars=tuple(list_vf_sidecars(resolved)),
        vanilla_baseline_id=baseline_id,
        map_edit_backups=tuple(list_map_edit_backups(profile_dir)) if include_map_edit_backups else (),
    )


def inspect_uninstall_save_plan(
    profile_dir: Path | None,
    state_meta: dict[str, Any] | None = None,
) -> UninstallSavePlan:
    """Inspect active saves before `Uninstall (Vanilla)` to detect vanilla compatibility vs stamp mismatches."""
    if profile_dir is None or not profile_dir.is_dir() or profile_dir.is_symlink():
        return UninstallSavePlan(
            profile_dir=None,
            active_saves=(),
            mismatched_saves=(),
            custom_map_saves=(),
            vf_sidecar_count=0,
            vanilla_baseline_id=None,
            site_altering_mods_active=False,
            all_vanilla_compatible=True,
            summary="No Dirt Town profile folder detected; uninstall only removes mod files from the game folder.",
        )

    resolved = profile_dir.expanduser().resolve()
    active = list_active_saves(resolved)
    sidecars = list_vf_sidecars(resolved)
    baseline_id, baseline_stamps = get_vanilla_baseline_info(resolved)

    meta = state_meta if isinstance(state_meta, dict) else {}
    managed_maps = {str(m).lower() for m in (meta.get("managed_maps") or ()) if isinstance(m, str)}
    site_altering = bool(
        meta.get("site_altering_mods_active")
        or meta.get("data_pack_modified")
        or meta.get("managed_overlays")
        or meta.get("managed_community_mods")
        or meta.get("managed_official_mods")
        or meta.get("managed_proxy_version_dlls")
        or meta.get("managed_winmm_files")
        or meta.get("chainload_dlls")
    )

    mismatched: list[SaveFileInfo] = []
    custom_map_saves: list[SaveFileInfo] = []

    for info in active:
        site_id_low = (info.site_id or "").lower()
        if site_id_low and site_id_low in managed_maps:
            custom_map_saves.append(info)
            continue
        if not info.is_valid_digsaveg or not info.site_stamp_hex:
            continue
        # Compare against the recorded vanilla baseline stamps for this site (by exact site_path or site_id).
        known_vanilla_stamps: set[str] = set()
        if info.site_path and info.site_path in baseline_stamps:
            known_vanilla_stamps.update(baseline_stamps[info.site_path])
        if info.site_id:
            for bk, bstamps in baseline_stamps.items():
                if (_extract_site_id(bk) or "").lower() == site_id_low:
                    known_vanilla_stamps.update(bstamps)
        if known_vanilla_stamps and info.site_stamp_hex.lower() not in known_vanilla_stamps and site_altering:
            mismatched.append(info)

    all_compat = len(mismatched) == 0
    if not active:
        summary = "No active .save files found; uninstall removes only managed mod files."
    elif mismatched:
        names = ", ".join(s.filename for s in mismatched[:3])
        if len(mismatched) > 3:
            names += f" (+{len(mismatched) - 3} more)"
        summary = (
            f"{len(mismatched)} save(s) ({names}) carry a modified site stamp from site-altering mods "
            "and may be set aside into backup/ when launched in vanilla."
        )
    else:
        parts = [f"All {len(active)} active save(s) are vanilla-compatible and carry over as-is."]
        if sidecars:
            parts.append(
                f"{len(sidecars)} Vehicle Framework sidecar(s) stay saved separately and will return if you reinstall mods."
            )
        if custom_map_saves:
            parts.append(
                f"{len(custom_map_saves)} custom-map save(s) stay safely on disk and return if you reinstall those maps."
            )
        summary = " ".join(parts)

    return UninstallSavePlan(
        profile_dir=resolved,
        active_saves=tuple(active),
        mismatched_saves=tuple(mismatched),
        custom_map_saves=tuple(custom_map_saves),
        vf_sidecar_count=len(sidecars),
        vanilla_baseline_id=baseline_id,
        site_altering_mods_active=site_altering,
        all_vanilla_compatible=all_compat,
        summary=summary,
    )


def format_bytes(size: int) -> str:
    if size < 1024:
        return f"{size} B"
    if size < 1024 * 1024:
        return f"{size / 1024:.1f} KB"
    return f"{size / (1024 * 1024):.2f} MB"
