"""Read local mod files and their deployment or Workshop evidence."""

from __future__ import annotations

from dataclasses import dataclass, field
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
from typing import Iterator

import core
import steam


_INSTALLER = "dirt-town-native-mod-loader"
_GAME_FOLDERS = ("mods", core.NATIVE_ISOLATED_MODS_DIR, core.OVERLAYS_DIR_NAME, "dt_loader_mods", "mod_configs")
_PROFILE_FOLDERS = ("mods", "sites")
_MAX_RECEIPT_BYTES = 16 << 20
_STAMP = tuple[int, int, int]


@dataclass(frozen=True)
class InstalledFile:
    location: str
    path: str
    owner: str
    status: str


@dataclass(frozen=True, order=True)
class RecordedFolder:
    location: str
    path: str


@dataclass(frozen=True)
class WorkshopItem:
    item_id: str
    status: str


@dataclass
class InstallInventory:
    files: list[InstalledFile] = field(default_factory=list)
    recorded_folders: list[RecordedFolder] = field(default_factory=list)
    workshop_items: list[WorkshopItem] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)


def _lstat(path: Path) -> os.stat_result | None:
    try:
        return path.lstat()
    except (FileNotFoundError, NotADirectoryError):
        return None


def _is_link(info: os.stat_result) -> bool:
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _path_details(root: Path, relative: PurePosixPath) -> tuple[str, os.stat_result | None]:
    parent = root
    for index, part in enumerate(relative.parts):
        parent /= part
        info = _lstat(parent)
        if info is None:
            return "missing", None
        if _is_link(info):
            return "linked", None
        if not stat.S_ISDIR(info.st_mode) or index == len(relative.parts) - 1:
            if index < len(relative.parts) - 1:
                return "missing", None
            return ("file" if stat.S_ISREG(info.st_mode) else "other"), info
    return "missing", None


def _scan_folder(root: Path, relative: PurePosixPath, warnings: list[str]) -> Iterator[str]:
    pending = [relative]
    while pending:
        current = pending.pop()
        path = root / current
        try:
            info = _lstat(path)
            if info is None:
                continue
            if stat.S_ISDIR(info.st_mode) and not _is_link(info):
                pending.extend(current / child.name for child in path.iterdir())
            else:
                yield current.as_posix()
        except OSError:
            warnings.append(f"Could not inspect {current.as_posix()}.")


def _read_receipt(game: Path, warnings: list[str]) -> dict:
    path = game / core.STATE_FILENAME
    try:
        info = _lstat(path)
        if info is None:
            return {}
        if _is_link(info) or not stat.S_ISREG(info.st_mode):
            raise ValueError
        flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
        with os.fdopen(os.open(path, flags), "rb") as stream:
            opened = os.fstat(stream.fileno())
            if (_is_link(opened) or not stat.S_ISREG(opened.st_mode)
                    or not os.path.samestat(opened, info)):
                raise ValueError
            raw = stream.read(_MAX_RECEIPT_BYTES + 1)
        if len(raw) > _MAX_RECEIPT_BYTES:
            raise ValueError
        receipt = json.loads(raw)
        if isinstance(receipt, dict):
            schema = receipt.get("schema")
            if (type(schema) is int and schema in (1, 2, 3)
                    and receipt.get("installer", _INSTALLER if schema < 3 else "") == _INSTALLER):
                return receipt
    except (OSError, ValueError, RecursionError):
        pass
    warnings.append("The deployment receipt could not be read or has an unsupported format.")
    return {}


def _strings(state: dict, key: str) -> list[str]:
    values = state.get(key)
    return [value for value in values if isinstance(value, str)] if isinstance(values, list) else []


def _safe_path(value: str) -> str | None:
    try:
        rel = core._safe_relpath(value)
        for part in rel.parts:
            core._local_source_name(part)
    except ValueError:
        return None
    return value if rel.as_posix() == value else None


def _recorded_folders(state: dict, same_profile: bool) -> list[RecordedFolder]:
    native = state.get("native_mods_dir")
    if native not in ("mods", core.NATIVE_ISOLATED_MODS_DIR):
        native = "mods"
    native_key = "managed_native_mods" if "managed_native_mods" in state else "managed_mods"
    groups = [
        ("game", native, native_key),
        ("game", "mods", "managed_community_mods"),
        ("game", core.OVERLAYS_DIR_NAME, "managed_overlays"),
    ]
    if same_profile:
        groups.extend((("profile", "mods", "managed_official_mods"), ("profile", "sites", "managed_maps")))
    folders = {
        RecordedFolder(location, f"{folder}/{name}")
        for location, folder, key in groups for name in _strings(state, key)
        if "/" not in name and _safe_path(name)
    }
    folders.update(
        RecordedFolder("game", path) for path in _strings(state, "managed_isolated_mods_dirs")
        if path.startswith("dt_loader_mods/") and path.count("/") == 1 and _safe_path(path)
    )
    return sorted(folders)


def _stamp(record: object, sizes: dict[int, int]) -> _STAMP | None:
    if isinstance(record, list) and len(record) in sizes:
        start = sizes[len(record)]
        size, modified, inode = record[start:start + 3]
        if all(type(value) is int for value in (size, modified, inode)):
            return size, modified, inode
    return None


def _recorded_files(
    state: dict, location: str, folders: list[RecordedFolder],
) -> dict[str, _STAMP | None]:
    exact: dict[str, _STAMP | None] = {}
    prefix = f"profile:{state.get('profile_dir')}/" if location == "profile" else ""
    if location == "game":
        for field_name in ("managed_proxy_version_dlls", "managed_winmm_files", "managed_providers"):
            exact.update((path, None) for path in _strings(state, field_name) if _safe_path(path))
        exact.update((path.as_posix(), None) for path in core._recorded_chainload_companions(state))
        if state.get("host_dll") == core.HOST_DLL_NAME:
            exact[core.HOST_DLL_NAME] = None
            exact[core.CONFIG_FILENAME] = None
        providers = state.get("provider_fingerprints")
        if state.get("schema") == 3 and isinstance(providers, dict):
            for path in _strings(state, "managed_providers"):
                if path in exact:
                    exact[path] = _stamp(providers.get(path), {8: 5})
    fingerprints = state.get("deployed_fingerprints")
    if state.get("schema") != 3 or not isinstance(fingerprints, dict):
        return exact
    folder_prefixes = tuple(f"{folder.path}/" for folder in folders if folder.location == location)
    for name, record in fingerprints.items():
        if not name.startswith(prefix):
            continue
        path = name[len(prefix):]
        if _safe_path(path) and (path in exact or path.startswith(folder_prefixes)):
            if (stamp := _stamp(record, {7: 3, 11: 8})) is not None:
                exact[path] = stamp
    return exact


def _collect_files(
    root: Path, location: str, discovered: set[str], recorded: dict[str, _STAMP | None], report: InstallInventory,
) -> None:
    if os.name == "nt":
        spellings: dict[str, list[str]] = {}
        for name in discovered:
            spellings.setdefault(os.path.normcase(name), []).append(name)
        for name in sorted(recorded.keys() - discovered):
            matches = spellings.get(os.path.normcase(name), [])
            if len(matches) == 1 and matches[0] not in recorded:
                try:
                    _, old = _path_details(root, PurePosixPath(name))
                    _, current = _path_details(root, PurePosixPath(matches[0]))
                    if old is not None and current is not None and os.path.samestat(old, current):
                        recorded[matches[0]] = recorded.pop(name)
                except OSError:
                    pass
    for name in sorted(discovered | recorded.keys()):
        try:
            kind, info = _path_details(root, PurePosixPath(name))
        except OSError:
            kind, info = "unreadable", None
        if kind != "file":
            if kind != "missing" or name in recorded:
                owner = "loader_receipt" if kind == "missing" else "unknown"
                report.files.append(InstalledFile(location, name, owner, kind))
            continue
        if name not in recorded:
            report.files.append(InstalledFile(location, name, "unrecorded", "present"))
            continue
        stamp = recorded[name]
        assert info is not None
        actual = (info.st_size, info.st_mtime_ns, info.st_ino)
        status = "no_fingerprint" if stamp is None else ("stat_matches" if stamp == actual else "stat_changed")
        report.files.append(InstalledFile(location, name, "loader_receipt", status))


def _matches_profile(profile: Path, saved: object) -> bool:
    if not isinstance(saved, str):
        return False
    path = Path(saved)
    if not path.is_absolute() or path != profile:
        return False
    if str(path) == str(profile):
        return True
    try:
        expected, observed = _lstat(path), _lstat(profile)
        return (expected is not None and observed is not None and not _is_link(expected)
                and os.path.samestat(expected, observed))
    except OSError:
        return False


def _profile(game: Path, explicit: Path | None, receipt: dict, warnings: list[str]) -> Path | None:
    if explicit is not None:
        profile = explicit.expanduser().resolve()
        if not profile.is_dir():
            raise ValueError("The selected profile directory does not exist.")
        return profile
    found = steam.discover_profile_dirs(game)
    saved = receipt.get("profile_dir")
    for profile in found:
        if _matches_profile(profile, saved):
            return profile
    if len(found) == 1:
        return found[0]
    if found:
        warnings.append("More than one profile was found. Use --profile-dir to include one.")
    return None


def _game_file_names(game: Path, loader_dir: Path) -> Iterator[str]:
    stock = {
        name.casefold()
        for filename in {manifest for _, manifest in core.KNOWN_STOCK_BUILDS.values()}
        for name in core.load_stock_manifest(loader_dir, filename)
    }
    for path in game.iterdir():
        name = path.name.casefold()
        if (name not in stock and path.suffix.lower() in (".dll", ".exe")) or re.fullmatch(
            r"(?:dt_[^/]+|settings\.[^/]+)\.toml", name
        ):
            yield path.name


def inspect_install_inventory(game_dir: Path, profile_dir: Path | None, loader_dir: Path) -> InstallInventory:
    """Inspect the selected installation without adopting or modifying any files."""
    game = game_dir.expanduser().resolve()
    if _path_details(game, PurePosixPath("dirttown.exe"))[0] != "file":
        raise ValueError("The selected game directory has no regular dirttown.exe.")
    report = InstallInventory()
    receipt = _read_receipt(game, report.warnings)
    profile = _profile(game, profile_dir, receipt, report.warnings)
    same_profile = profile is not None and _matches_profile(profile, receipt.get("profile_dir"))
    report.recorded_folders = _recorded_folders(receipt, same_profile)
    candidates = set(_game_file_names(game, loader_dir))
    for folder in _GAME_FOLDERS:
        candidates.update(_scan_folder(game, PurePosixPath(folder), report.warnings))
    _collect_files(game, "game", candidates, _recorded_files(receipt, "game", report.recorded_folders), report)
    if profile is not None:
        candidates = {name for folder in _PROFILE_FOLDERS
                      for name in _scan_folder(profile, PurePosixPath(folder), report.warnings)}
        recorded = _recorded_files(receipt, "profile", report.recorded_folders) if same_profile else {}
        _collect_files(profile, "profile", candidates, recorded, report)

    for item in steam.discover_workshop_installations(game):
        directory = item.content_dir
        names = sorted(_scan_folder(directory.parent, PurePosixPath(directory.name), report.warnings))
        has_payload = False
        for name in names:
            try:
                kind, _ = _path_details(directory.parent, PurePosixPath(name))
            except OSError:
                kind = "unreadable"
            has_payload |= kind == "file"
            status = "steam_recorded_cache" if item.recorded else "present"
            report.files.append(InstalledFile("workshop", name, "unknown", status if kind == "file" else kind))
        status = "unconfirmed"
        if item.recorded:
            if has_payload:
                status = "installed"
            else:
                try:
                    status = "missing_cache" if _lstat(directory) is None else "no_regular_payload"
                except OSError:
                    status = "unreadable"
        report.workshop_items.append(WorkshopItem(item.item_id, status))
    return report
