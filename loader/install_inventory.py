"""Read local mod files and their deployment or Workshop evidence."""

from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
from typing import Iterator

import core
from deployment_journal import JOURNAL_DIR_NAME
from library import ARCHIVED_MODS_DIR_NAME, MOD_INBOX_DIR_NAME
from provider_paths import PROVIDER_PATHS_FILENAME
from revisions import REVISION_STORE_NAME, unchanged_file_info
from save_sets import SAVE_SET_DIR_NAME
from saves import SAVE_BACKUP_DIR_NAME, VEHICLE_SIDECAR_RE
import steam


_INSTALLER = "dirt-town-native-mod-loader"
_GAME_FOLDERS = ("mods", core.NATIVE_ISOLATED_MODS_DIR, core.OVERLAYS_DIR_NAME, "dt_loader_mods", "mod_configs")
_PROFILE_FOLDERS = ("mods", "sites")
_MAX_RECEIPT_BYTES = 16 << 20
_READ_FLAGS = (os.O_RDONLY | getattr(os, "O_BINARY", 0)
               | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0))
_STAMP = tuple[int, int, int]
_SETTINGS_FILE = re.compile(r"settings(?:\.[^/]+)?\.toml|settings\.fullscreen\.dat", re.IGNORECASE)


@dataclass(frozen=True)
class InstalledFile:
    location: str
    path: str
    owner: str
    status: str


@dataclass(frozen=True)
class InstalledDll:
    location: str
    path: str
    actual_sha256: str | None
    expected_sha256: str | None
    status: str


@dataclass(frozen=True, order=True)
class RecordedFolder:
    location: str
    path: str


@dataclass(frozen=True)
class WorkshopItem:
    item_id: str
    status: str


@dataclass(frozen=True)
class StoragePath:
    location: str
    role: str
    path: str
    status: str


@dataclass
class InstallInventory:
    files: list[InstalledFile] = field(default_factory=list)
    recorded_folders: list[RecordedFolder] = field(default_factory=list)
    workshop_items: list[WorkshopItem] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)
    storage: list[StoragePath] = field(default_factory=list)
    dlls: list[InstalledDll] = field(default_factory=list)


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
        with os.fdopen(os.open(path, _READ_FLAGS), "rb") as stream:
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


def _recorded_dll_hashes(state: dict, recorded: dict[str, _STAMP | None]) -> dict[str, str]:
    claims: dict[str, set[str]] = {}

    def remember(name: str, value: object) -> None:
        digest = core._read_recorded_digest(value)
        if name in recorded and PurePosixPath(name).suffix.lower() == ".dll" and digest is not None:
            claims.setdefault(name, set()).add(digest)

    if state.get("host_dll") == core.HOST_DLL_NAME:
        remember(core.HOST_DLL_NAME, state.get("host_sha256"))

    providers = state.get("provider_fingerprints")
    if state.get("schema") == 3 and isinstance(providers, dict):
        for name in _strings(state, "managed_providers"):
            fingerprint = providers.get(name)
            if name in recorded and PurePosixPath(name).name == name and _stamp(fingerprint, {8: 5}) is not None:
                remember(name, fingerprint[4])

    proxy_hashes = core._recorded_file_digests(state, "proxy_version_alias_sha256")
    for name in _strings(state, "managed_proxy_version_dlls"):
        mod_id = name.removeprefix("dt_chainload_").removesuffix(".dll")
        if core.ID_PATTERN.fullmatch(mod_id) and core._proxy_version_target_name(mod_id) == name:
            remember(name, proxy_hashes.get(name))

    winmm_companion_hashes = core._recorded_file_digests(state, "winmm_companion_sha256")
    for name in _strings(state, "managed_winmm_files"):
        if name == core.WINMM_DLL_NAME:
            remember(name, state.get("winmm_sha256"))
        elif name in winmm_companion_hashes:
            try:
                core._winmm_companion_path(name)
            except ValueError:
                continue
            remember(name, winmm_companion_hashes[name])

    for path, (_, digest) in core._recorded_chainload_companions(state).items():
        remember(path.as_posix(), digest)

    native_root = state.get("native_mods_dir", "mods")
    fingerprints = state.get("deployed_fingerprints")
    if native_root in ("mods", core.NATIVE_ISOLATED_MODS_DIR) and isinstance(fingerprints, dict):
        native_key = "managed_native_mods" if "managed_native_mods" in state else "managed_mods"
        native_ids = {mod_id for mod_id in _strings(state, native_key) if core.ID_PATTERN.fullmatch(mod_id)}
        for name, digest in core._recorded_file_digests(state, "native_plugin_sha256").items():
            path = PurePosixPath(name)
            fingerprint = fingerprints.get(name)
            if (recorded.get(name) is not None and len(path.parts) >= 3
                    and path.parts[0] == native_root and path.parts[1] in native_ids
                    and isinstance(fingerprint, list) and len(fingerprint) == 7
                    and isinstance(fingerprint[6], str) and fingerprint[6].startswith("plugin_dll|")):
                remember(name, digest)

    return {name: next(iter(digests)) for name, digests in claims.items() if len(digests) == 1}


def _collect_files(
    root: Path, location: str, discovered: set[str], recorded: dict[str, _STAMP | None], report: InstallInventory,
    *, expected_dll_hashes: dict[str, str] | None = None,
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
                        if expected_dll_hashes is not None and name in expected_dll_hashes:
                            expected_dll_hashes[matches[0]] = expected_dll_hashes.pop(name)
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


def _hash_inventory_dll(root: Path, relative: PurePosixPath) -> tuple[str | None, str]:
    try:
        kind, before = _path_details(root, relative)
        if before is None or kind != "file":
            return None, kind if kind in ("missing", "linked") else "unreadable"

        hasher = hashlib.sha256()
        with os.fdopen(os.open(root / relative, _READ_FLAGS), "rb") as stream:
            opened = os.fstat(stream.fileno())
            _, current = _path_details(root, relative)
            if (_is_link(opened) or not unchanged_file_info(before, opened, path_to_descriptor=True)
                    or current is None or not unchanged_file_info(before, current)):
                return None, "unreadable"

            remaining = opened.st_size
            while remaining:
                chunk = stream.read(min(remaining, 1 << 20))
                if not chunk:
                    return None, "unreadable"
                hasher.update(chunk)
                remaining -= len(chunk)
            if stream.read(1) or not unchanged_file_info(opened, os.fstat(stream.fileno())):
                return None, "unreadable"

        _, after = _path_details(root, relative)
        if after is None or not unchanged_file_info(before, after):
            return None, "unreadable"
        return hasher.hexdigest(), ""
    except (OSError, ValueError):
        return None, "unreadable"


def _collect_dll_hashes(game: Path, expected: dict[str, str], report: InstallInventory) -> None:
    for installed in report.files:
        relative = PurePosixPath(installed.path)
        if installed.location != "game" or relative.suffix.lower() != ".dll":
            continue
        recorded_digest = expected.get(installed.path)
        actual, failure = _hash_inventory_dll(game, relative)
        if failure:
            status = failure
        elif recorded_digest is None:
            status = "no_recorded_hash"
        else:
            status = "match" if actual == recorded_digest else "mismatch"
        report.dlls.append(InstalledDll(installed.location, installed.path, actual, recorded_digest, status))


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


def _profile(
    game: Path, explicit: Path | None, receipt: dict, warnings: list[str],
    *, selection_hint: str = "Use --profile-dir to include one.",
) -> Path | None:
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
        warnings.append(f"More than one profile was found. {selection_hint}")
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


def _storage_path(location: str, role: str, root: Path, relative: str | PurePosixPath = "") -> StoragePath:
    try:
        info = _lstat(root)
        status = "missing"
        if info is not None:
            if _is_link(info):
                status = "linked"
            elif relative and stat.S_ISDIR(info.st_mode):
                status, info = _path_details(root, PurePosixPath(relative))
            elif not relative:
                status = "file" if stat.S_ISREG(info.st_mode) else "other"
        if status == "other" and info is not None and stat.S_ISDIR(info.st_mode):
            status = "directory"
    except OSError:
        status = "unreadable"
    return StoragePath(location, role, str(root / relative), status)


def _saved_plugin_files(location: str, root: Path) -> Iterator[StoragePath]:
    for child in sorted(root.iterdir()):
        if _SETTINGS_FILE.fullmatch(child.name):
            yield _storage_path(location, "runtime_settings", root, child.name)
        elif VEHICLE_SIDECAR_RE.fullmatch(child.name):
            role = "vehicle_sidecar_backup" if child.name.casefold().endswith(".bak") else "vehicle_sidecar"
            yield _storage_path(location, role, root, child.name)


def _collect_storage(
    report: InstallInventory, game: Path | None, profile: Path | None, kit: Path, data: Path,
) -> None:
    groups = (
        ("game", game, (
            ("game_directory", ""), ("native_and_community_mods", "mods"),
            ("isolated_native_mods", core.NATIVE_ISOLATED_MODS_DIR),
            ("chainload_mods", "dt_loader_mods"), ("overlays", core.OVERLAYS_DIR_NAME),
            ("mod_config_folder", "mod_configs"), ("runtime_loadout", core.CONFIG_FILENAME),
            ("in_game_mod_choices", core.INGAME_CONFIG_FILENAME), ("deployment_receipt", core.STATE_FILENAME),
        )),
        ("kit", kit, (("kit_directory", ""), ("bundled_mods", "mods"), ("archived_mods", ARCHIVED_MODS_DIR_NAME))),
        ("loader", data, (
            ("loader_data", ""), ("mod_inbox", MOD_INBOX_DIR_NAME), ("imported_mods", "mods"),
            ("archived_mods", ARCHIVED_MODS_DIR_NAME),
            ("retained_revisions", REVISION_STORE_NAME), ("loadout_profiles", core.PROFILES_FILENAME),
            ("overlay_order", core.OVERLAY_ORDER_FILENAME), ("trust_preferences", core.TRUST_PREFS_FILENAME),
            ("provider_paths", PROVIDER_PATHS_FILENAME),
            ("deployment_journals", JOURNAL_DIR_NAME),
        )),
    )
    for location, root, paths in groups:
        if root is not None:
            report.storage.extend(_storage_path(location, role, root, relative) for role, relative in paths)

    if game is not None:
        local_home = _storage_path("game", "local_game_data", game, PurePosixPath("out", "home", "local"))
        if local_home.status != "missing":
            report.storage.append(local_home)
        if local_home.status == "directory":
            try:
                report.storage.extend(_saved_plugin_files("game_local", Path(local_home.path)))
            except OSError:
                report.warnings.append("Could not inspect settings and sidecars in the local game-data directory.")
        try:
            report.storage.extend(_saved_plugin_files("game", game))
        except OSError:
            report.warnings.append("Could not inspect settings and sidecars in the game directory.")

    if profile is not None:
        profile_paths = (
            ("selected_profile", ""), ("official_mods", "mods"), ("sites", "sites"),
            ("active_saves", "saves"), ("steam_cloud_marker", "saves/steam_autocloud.vdf"),
            ("player_progress_and_controls", "player"), ("game_save_backups", "backup"),
            ("loader_save_backups", SAVE_BACKUP_DIR_NAME),
            ("saved_modes", f"{SAVE_BACKUP_DIR_NAME}/{SAVE_SET_DIR_NAME}"),
        )
        report.storage.extend(_storage_path("profile", role, profile, relative) for role, relative in profile_paths)
        if _storage_path("profile", "selected_profile", profile).status == "directory":
            try:
                report.storage.extend(_saved_plugin_files("profile", profile))
            except OSError:
                report.warnings.append("Could not inspect settings and sidecars in the selected profile.")

    if game is None:
        return
    settings_roots = steam.discover_settings_dirs(game, profile)
    if not settings_roots:
        report.warnings.append("Could not identify a settings parent folder for this installation.")
    for root in settings_roots:
        entry = _storage_path("settings", "settings_directory", root)
        report.storage.append(entry)
        if entry.status == "directory":
            try:
                report.storage.extend(_saved_plugin_files("settings", root))
            except OSError:
                report.warnings.append("Could not inspect the settings parent folder.")


def inspect_storage_locations(
    game_dir: Path | None, profile_dir: Path | None, kit_dir: Path, data_dir: Path,
) -> InstallInventory:
    """List known local storage paths and file kinds without scanning mod payloads."""
    report = InstallInventory()
    game = None
    if game_dir is not None:
        candidate = game_dir.expanduser().absolute()
        entry = _storage_path("game", "game_directory", candidate)
        executable = _storage_path("game", "game_executable", candidate, "dirttown.exe")
        if entry.status == "directory" and executable.status == "file":
            game = candidate
        else:
            report.storage.append(entry)
            report.warnings.append("The selected game folder has no accessible regular dirttown.exe.")
    else:
        report.warnings.append("Select a Dirt Town game folder to see its storage locations.")

    profile = profile_dir.expanduser().absolute() if profile_dir is not None else None
    if profile is not None:
        if _storage_path("profile", "selected_profile", profile).status != "directory":
            report.warnings.append("The selected profile folder is unavailable.")
    elif game is not None:
        receipt = _read_receipt(game, report.warnings)
        warning_count = len(report.warnings)
        profile = _profile(
            game, None, receipt, report.warnings, selection_hint="Select a profile in Steam Installation.",
        )
        if profile is None and len(report.warnings) == warning_count:
            report.warnings.append("No Dirt Town profile was found for this installation.")

    _collect_storage(report, game, profile, kit_dir.expanduser().absolute(), data_dir.expanduser().absolute())
    return report


def format_storage_locations(report: InstallInventory) -> str:
    sections = {
        "game": "Game installation",
        "game_local": "Local game data",
        "profile": "Selected profile",
        "settings": "Settings parent (possible legacy files)",
        "kit": "Mod kit",
        "loader": "Loader library",
    }
    status_labels = {"directory": "Folder", "file": "File", "other": "Other file type"}
    lines = list(report.warnings)
    for location, heading in sections.items():
        entries = [
            entry for entry in report.storage
            if ("game_local" if entry.role == "local_game_data" else entry.location) == location
        ]
        if entries:
            if lines:
                lines.append("")
            lines.append(heading)
            for entry in entries:
                role = entry.role.replace("_", " ").capitalize()
                status = status_labels.get(entry.status, entry.status.capitalize())
                lines.extend((f"{role} · {status}", entry.path))
    return "\n".join(lines)


def inspect_install_inventory(
    game_dir: Path, profile_dir: Path | None, loader_dir: Path,
    *, storage_roots: tuple[Path, Path] | None = None, verify_dlls: bool = False,
) -> InstallInventory:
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
    recorded = _recorded_files(receipt, "game", report.recorded_folders)
    expected = _recorded_dll_hashes(receipt, recorded) if verify_dlls else None
    _collect_files(game, "game", candidates, recorded, report, expected_dll_hashes=expected)
    if expected is not None:
        _collect_dll_hashes(game, expected, report)
    if profile is not None:
        candidates = {name for folder in _PROFILE_FOLDERS
                      for name in _scan_folder(profile, PurePosixPath(folder), report.warnings)}
        recorded = _recorded_files(receipt, "profile", report.recorded_folders) if same_profile else {}
        _collect_files(profile, "profile", candidates, recorded, report)
    if storage_roots is not None:
        kit, data = storage_roots
        storage_profile = profile_dir.expanduser().absolute() if profile_dir is not None else profile
        _collect_storage(report, game, storage_profile, kit, data)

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
