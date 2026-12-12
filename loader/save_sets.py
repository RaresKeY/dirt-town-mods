"""Opt-in progress switching for a verified Dirt Town loadout."""

from __future__ import annotations

from dataclasses import dataclass
import json
import ntpath
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import shutil
import stat
import tempfile
import time
from typing import Any
from uuid import uuid4

import saves


_SCHEMA = 1
SAVE_SET_DIR_NAME = "save-sets"
_STATE = "state.json"
_ID = re.compile(r"[0-9a-f]{32}")
_SHA256 = re.compile(r"[0-9a-f]{64}")
_SITE = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,127}")
_MAX_METADATA_BYTES = 8 * 1024 * 1024
_MAX_FILES = 16384
_MAX_FILE_BYTES = 16 * 1024**3
_MAX_TOTAL_BYTES = 64 * 1024**3
_PROGRESS_FILES = frozenset(saves.PLAYER_PROFILE_FILES) - {"bindings.toml"}
_is_reserved_name = getattr(ntpath, "isreserved", lambda name: PureWindowsPath(name).is_reserved())


@dataclass(frozen=True)
class SaveSwitch:
    profile: Path
    game: Path
    source_key: str
    target_key: str
    source_sites: tuple[str, ...]
    target_sites: tuple[str, ...]
    transaction_id: str


@dataclass(frozen=True)
class _File:
    sha256: str
    size: int
    mtime_ns: int

    def content_matches(self, other: _File | None) -> bool:
        return other is not None and (self.sha256, self.size) == (other.sha256, other.size)


@dataclass(frozen=True)
class _Snapshot:
    id: str
    path: Path
    sites: tuple[str, ...]
    files: dict[str, _File]
    deployment: str | None
    tracks_all_sidecars: bool


def _stat(path: Path) -> os.stat_result | None:
    try:
        info = path.lstat()
    except FileNotFoundError:
        return None
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"Save switch refuses a link or reparse point: {path}")
    return info


def _is_dir(path: Path) -> bool:
    info = _stat(path)
    if info is None:
        return False
    if not stat.S_ISDIR(info.st_mode):
        raise ValueError(f"Expected a save switch directory: {path}")
    return True


def _directory(path: Path, *, create: bool = False) -> bool:
    if _is_dir(path):
        return True
    if create:
        path.mkdir()
        return True
    return False


def _component(name: str) -> bool:
    return (
        0 < len(name) <= 255 and name not in (".", "..") and not name.endswith((".", " "))
        and not any(ord(ch) < 32 or ch in '<>:"/\\|?*' for ch in name)
        and not _is_reserved_name(name)
    )


def _site_names(names: tuple[str, ...] | list[str]) -> tuple[str, ...]:
    if not isinstance(names, (tuple, list)) or len(names) > _MAX_FILES or any(
        not isinstance(name, str) or not _SITE.fullmatch(name) or not _component(name) for name in names
    ):
        raise ValueError("Invalid managed site names for a save switch")
    if len({name.casefold() for name in names}) != len(names):
        raise ValueError("Managed site names collide by case")
    return tuple(sorted(names))


def _key(value: Any) -> str:
    if not isinstance(value, str) or not 0 < len(value) <= 256 or any(ord(ch) < 32 for ch in value):
        raise ValueError("Invalid loadout identity for a save switch")
    return value


def _deployment(value: Any) -> str | None:
    return None if value is None else _key(value)


def _identity(profile: Path, game: Path) -> tuple[Path, Path]:
    if not _is_dir(profile.expanduser()) or not _is_dir(game.expanduser()):
        raise ValueError("Choose existing Dirt Town game and profile directories")
    return profile.expanduser().resolve(), game.expanduser().resolve()


def _storage(profile: Path, *, create: bool = False) -> Path:
    backups = profile / saves.SAVE_BACKUP_DIR_NAME
    if _directory(backups, create=create):
        _directory(backups / SAVE_SET_DIR_NAME, create=create)
    return backups / SAVE_SET_DIR_NAME


def _read(path: Path) -> dict:
    info = _stat(path)
    if info is None or not stat.S_ISREG(info.st_mode) or info.st_size > _MAX_METADATA_BYTES:
        raise ValueError(f"Invalid save switch metadata: {path}")
    try:
        with path.open("rb") as stream:
            raw = stream.read(_MAX_METADATA_BYTES + 1)
        meta = json.loads(raw) if len(raw) <= _MAX_METADATA_BYTES else None
    except (UnicodeError, ValueError, RecursionError) as error:
        raise ValueError(f"Invalid save switch metadata: {path}") from error
    if not isinstance(meta, dict) or meta.get("schema") != _SCHEMA:
        raise ValueError(f"Invalid save switch metadata: {path}")
    return meta


def _write(path: Path, value: dict) -> None:
    data = (json.dumps(value, ensure_ascii=True, indent=2, sort_keys=True) + "\n").encode("utf-8")
    if len(data) > _MAX_METADATA_BYTES:
        raise ValueError("Save switch metadata exceeds its size limit")
    saves._atomic_write_bytes(path, data)


def _read_state(storage: Path) -> dict | None:
    path = storage / _STATE
    if _stat(path) is None:
        return None
    state = _read(path)
    if not isinstance(state.get("game"), str) or not isinstance(state.get("sets"), dict):
        raise ValueError("Invalid save switch state")
    if state.get("pending") is not None and not isinstance(state["pending"], dict):
        raise ValueError("Invalid pending save switch")
    for key, snapshot_id in state["sets"].items():
        _key(key)
        _snapshot_id(snapshot_id)
    if state.get("active") is not None:
        _key(state["active"])
    return state


def has_pending_save_switch(profile: Path) -> bool:
    """A corrupt journal raises instead of allowing another operation to proceed."""
    profile = profile.expanduser()
    if not _is_dir(profile):
        return False
    state = _read_state(_storage(profile.resolve()))
    return state is not None and state.get("pending") is not None


def _snapshot_id(value: Any) -> str:
    if not isinstance(value, str) or not _ID.fullmatch(value):
        raise ValueError("Invalid save snapshot identifier")
    return value


def _relative_path(value: str, sites: tuple[str, ...]) -> PurePosixPath:
    path = PurePosixPath(value)
    parts = path.parts
    if not parts or len(parts) > 32 or path.as_posix() != value or not all(_component(part) for part in parts):
        raise ValueError(f"Unsafe save-set path: {value}")
    if parts[-1].casefold() in saves.STEAM_CLOUD_IGNORED:
        raise ValueError(f"Steam Cloud metadata is outside the save set: {value}")
    if (
        (len(parts) == 2 and parts[0] == "saves" and saves._SAFE_SAVE_NAME_RE.fullmatch(parts[1].casefold()))
        or (len(parts) == 2 and parts[0] == "player" and parts[1].casefold() in _PROGRESS_FILES)
        or (len(parts) == 1 and saves.VEHICLE_SIDECAR_RE.fullmatch(parts[0]))
        or (len(parts) >= 3 and parts[0] == "sites" and parts[1] in sites)
    ):
        return path
    raise ValueError(f"Path is outside the save set: {value}")


def _location(root: Path, relative: PurePosixPath, *, create: bool = False) -> Path:
    directory = root
    for part in relative.parts[:-1]:
        directory /= part
        _directory(directory, create=create)
    return directory / relative.name


def _file(path: Path) -> _File | None:
    info = _stat(path)
    if info is None:
        return None
    if not stat.S_ISREG(info.st_mode) or info.st_size > _MAX_FILE_BYTES:
        raise ValueError(f"Invalid or oversized save-set file: {path}")
    if saves.VEHICLE_SIDECAR_RE.fullmatch(path.name):
        with saves._open_vehicle_sidecar(path) as handle:
            digest = saves._sha256_stream(handle)
    else:
        digest = saves._sha256_file(path)
    after = _stat(path)
    if after is None or (
        info.st_dev, info.st_ino, info.st_mode, info.st_size, info.st_mtime_ns, info.st_ctime_ns
    ) != (
        after.st_dev, after.st_ino, after.st_mode, after.st_size, after.st_mtime_ns, after.st_ctime_ns
    ):
        raise ValueError(f"Save-set file changed while reading: {path}")
    return _File(digest, info.st_size, info.st_mtime_ns)


def _validate_inventory(
    files: dict[str, _File], sites: tuple[str, ...], *, between_sets: bool = False,
) -> None:
    if len(files) > _MAX_FILES or sum(record.size for record in files.values()) > _MAX_TOTAL_BYTES:
        raise ValueError("Save set exceeds its file or size limit")
    # Check directory spelling too. Cross-platform restores cannot distinguish these aliases.
    folded: dict[str, str] = {}
    for value in files:
        relative = _relative_path(value, sites)
        for path in (*relative.parents, relative):
            name = path.as_posix()
            previous = folded.setdefault(name.casefold(), name)
            # Each set is checked separately. During a switch the outgoing file
            # is parked before its differently cased replacement arrives.
            if previous != name and not (between_sets and previous in files and name in files):
                raise ValueError(f"Save-set paths collide by case: {name}")
    for value in files:
        if any(parent.as_posix() in files for parent in PurePosixPath(value).parents):
            raise ValueError(f"Save-set file conflicts with a directory: {value}")


def _collect(profile: Path, sites: tuple[str, ...], *, tracks_all_sidecars: bool) -> dict[str, _File]:
    files = {}
    total = 0
    site_entries = 0

    def add(path: Path) -> None:
        nonlocal total
        relative = path.relative_to(profile).as_posix()
        _relative_path(relative, sites)
        record = _file(path)
        if record is None:
            raise ValueError(f"Save-set file disappeared: {path}")
        total += record.size
        if len(files) >= _MAX_FILES or total > _MAX_TOTAL_BYTES:
            raise ValueError("Save set exceeds its file or size limit")
        files[relative] = record

    save_dir = profile / "saves"
    if _is_dir(save_dir):
        for path in save_dir.iterdir():
            if path.suffix.casefold() == ".save":
                add(path)
    player = profile / "player"
    if _is_dir(player):
        for path in player.iterdir():
            if path.name.casefold() in _PROGRESS_FILES:
                add(path)
    sidecars = saves.VEHICLE_SIDECAR_RE if tracks_all_sidecars else saves._VF_SIDECAR_RE
    for path in profile.iterdir():
        if sidecars.fullmatch(path.name.casefold()):
            add(path)

    def walk(directory: Path) -> None:
        nonlocal site_entries
        for path in directory.iterdir():
            site_entries += 1
            if site_entries > _MAX_FILES * 2:
                raise ValueError("Save-set sites exceed their entry limit")
            if path.name.casefold() in saves.STEAM_CLOUD_IGNORED:
                continue
            if not _component(path.name) or len(path.relative_to(profile).parts) > 32:
                raise ValueError(f"Unsafe managed site entry: {path}")
            info = _stat(path)
            if info is None:
                raise ValueError(f"Managed site entry disappeared: {path}")
            if stat.S_ISDIR(info.st_mode):
                walk(path)
            else:
                add(path)

    sites_dir = profile / "sites"
    if sites and _is_dir(sites_dir):
        for site in sites:
            directory = sites_dir / site
            if _is_dir(directory):
                walk(directory)
    _validate_inventory(files, sites)
    return files


def _read_snapshot(storage: Path, identifier: str, sites: tuple[str, ...]) -> _Snapshot:
    identifier = _snapshot_id(identifier)
    path = storage / identifier
    if not _is_dir(path) or not _is_dir(path / "files"):
        raise ValueError(f"Missing save-set snapshot: {identifier}")
    meta = _read(path / "snapshot.json")
    raw = meta.get("files")
    tracks_all_sidecars = meta.get("tracks_all_sidecars", False)
    if (type(tracks_all_sidecars) is not bool or _site_names(meta.get("sites")) != sites
            or not isinstance(raw, dict) or len(raw) > _MAX_FILES):
        raise ValueError(f"Invalid save-set snapshot: {identifier}")
    files = {}
    for name, value in raw.items():
        if (
            not isinstance(value, list) or len(value) != 3
            or not isinstance(value[0], str) or not _SHA256.fullmatch(value[0])
            or type(value[1]) is not int or not 0 <= value[1] <= _MAX_FILE_BYTES
            or type(value[2]) is not int or not -(2**63) <= value[2] < 2**63
        ):
            raise ValueError(f"Invalid save-set file metadata: {name}")
        files[name] = _File(*value)
    _validate_inventory(files, sites)
    if not tracks_all_sidecars and any(_extended_sidecar(name) for name in files):
        raise ValueError(f"Save-set snapshot contains sidecars outside its recorded scope: {identifier}")
    current = _collect(path / "files", sites, tracks_all_sidecars=tracks_all_sidecars)
    if current.keys() != files.keys():
        raise ValueError(f"Save-set snapshot failed verification: file list differs for {identifier}")
    for name, record in files.items():
        if not record.content_matches(current[name]):
            raise ValueError(f"Save-set snapshot failed verification: {name}")
    return _Snapshot(identifier, path, sites, files, _deployment(meta.get("deployment")), tracks_all_sidecars)


def _snapshot(
    storage: Path, root: Path, sites: tuple[str, ...], files: dict[str, _File], deployment: str | None,
    *, tracks_all_sidecars: bool,
) -> _Snapshot:
    identifier = uuid4().hex
    staged = Path(tempfile.mkdtemp(prefix=".snapshot-", dir=storage))
    try:
        payload = staged / "files"
        payload.mkdir()
        for name, record in files.items():
            relative = PurePosixPath(name)
            target = _location(payload, relative, create=True)
            _copy_progress_file(_location(root, relative), target)
            if not record.content_matches(_file(target)):
                raise ValueError(f"Save-set file changed while copying: {name}")
        _write(staged / "snapshot.json", {
            "schema": _SCHEMA,
            "sites": sites,
            "deployment": deployment,
            "tracks_all_sidecars": tracks_all_sidecars,
            "files": {name: [record.sha256, record.size, record.mtime_ns] for name, record in files.items()},
        })
        path = storage / identifier
        staged.rename(path)
    finally:
        if staged.exists():
            shutil.rmtree(staged)
    return _Snapshot(identifier, path, sites, files, deployment, tracks_all_sidecars)


def _read_switch(state: dict, profile: Path, game: Path) -> SaveSwitch:
    pending = state.get("pending")
    if pending is None:
        raise ValueError("No save switch is pending")
    source_key = _key(pending.get("source_key"))
    target_key = _key(pending.get("target_key"))
    if (
        type(pending.get("keep_if_new")) is not bool
        or source_key == target_key or state.get("active") not in (None, source_key)
        or "target_snapshot" not in pending or pending["target_snapshot"] != state["sets"].get(target_key)
    ):
        raise ValueError("Invalid pending save switch")
    return SaveSwitch(
        profile, game, source_key, target_key,
        _site_names(pending.get("source_sites")), _site_names(pending.get("target_sites")),
        _snapshot_id(pending.get("id")),
    )


def _same_game(state: dict, game: Path) -> None:
    if state["game"] != os.path.normcase(str(game)):
        raise ValueError("This profile's save sets are bound to a different Dirt Town game directory")


def prepare_save_switch(
    profile: Path,
    game: Path,
    source_key: str | None,
    target_key: str,
    *,
    source_sites: tuple[str, ...] = (),
    target_sites: tuple[str, ...] = (),
    keep_if_new: bool = False,
    source_deployment: str | None = None,
) -> SaveSwitch | None:
    """Archive the active progress and verify the requested destination before deployment."""
    profile, game = _identity(profile, game)
    target_key = _key(target_key)
    target_sites = _site_names(target_sites)
    source_sites = _site_names(source_sites)
    source_deployment = _deployment(source_deployment)
    storage = _storage(profile)
    state = _read_state(storage)
    if state is not None:
        _same_game(state, game)
        if state.get("pending") is not None:
            transition = _read_switch(state, profile, game)
            if (
                target_key != transition.target_key or target_sites != transition.target_sites
                or source_key not in (None, transition.source_key, transition.target_key)
            ):
                raise ValueError("Finish the pending save switch before selecting a different loadout")
            pending = state["pending"]
            _read_snapshot(storage, pending.get("source_snapshot"), transition.source_sites)
            if pending.get("target_snapshot") is not None:
                _read_snapshot(storage, pending["target_snapshot"], target_sites)
            return transition
        if state.get("active") not in (None, source_key):
            raise ValueError("The current loadout does not match this profile's active save set")
    if source_key is None:
        raise ValueError("Verify the active Dirt Town loadout before starting a save switch")
    source_key = _key(source_key)
    if source_key == target_key:
        if source_sites != target_sites:
            raise ValueError("The loadout identity has inconsistent managed sites")
        return None

    storage = _storage(profile, create=True)
    if state is None:
        state = {"schema": _SCHEMA, "game": os.path.normcase(str(game)), "sets": {}, "active": None}
    target_snapshot = state["sets"].get(target_key)
    if target_snapshot is not None:
        _read_snapshot(storage, target_snapshot, target_sites)
    source = _snapshot(
        storage, profile, source_sites, _collect(profile, source_sites, tracks_all_sidecars=True),
        source_deployment, tracks_all_sidecars=True,
    )
    identifier = uuid4().hex
    state["pending"] = {
        "id": identifier,
        "source_key": source_key,
        "target_key": target_key,
        "source_sites": source_sites,
        "target_sites": target_sites,
        "source_snapshot": source.id,
        "target_snapshot": target_snapshot,
        "keep_if_new": bool(keep_if_new),
    }
    _write(storage / _STATE, state)
    return SaveSwitch(profile, game, source_key, target_key, source_sites, target_sites, identifier)


def _equal(left: _File | None, right: _File | None) -> bool:
    return left is right or (left is not None and left.content_matches(right))


def _extended_sidecar(name: str) -> bool:
    return (saves.VEHICLE_SIDECAR_RE.fullmatch(name) is not None
            and saves._VF_SIDECAR_RE.fullmatch(name.casefold()) is None)


def _copy_progress_file(source: Path, target: Path) -> None:
    if saves.VEHICLE_SIDECAR_RE.fullmatch(source.name):
        saves._copy_vehicle_sidecar(source, target)
    else:
        saves._atomic_copy_file(source, target)


def _check_live(live: dict[str, _File], before: dict[str, _File], desired: dict[str, _File]) -> None:
    for name in sorted(live.keys() | before.keys() | desired.keys()):
        if not _equal(live.get(name), before.get(name)) and not _equal(live.get(name), desired.get(name)):
            raise ValueError(f"Profile changed during the save switch; preserved {name}")


def _replace(
    profile: Path,
    storage: Path,
    live: dict[str, _File],
    destination: _Snapshot,
    sites: tuple[str, ...],
    *,
    restoring_original: bool,
) -> tuple[int, int]:
    changes = {
        name for name in live.keys() | destination.files.keys()
        if not _equal(live.get(name), destination.files.get(name))
        or (
            restoring_original and name in destination.files and name in live
            and live[name].mtime_ns != destination.files[name].mtime_ns
        )
    }
    incoming = sorted(changes & destination.files.keys())
    outgoing = sorted(changes - destination.files.keys())
    with tempfile.TemporaryDirectory(prefix=".switch-files-", dir=storage) as staging:
        staged = Path(staging)
        paths = {}
        for index, name in enumerate(incoming):
            source = _location(destination.path / "files", PurePosixPath(name))
            target = staged / f"in-{index}"
            record = destination.files[name]
            _copy_progress_file(source, target)
            if not record.content_matches(_file(target)):
                raise ValueError(f"Save set changed during staging: {name}")
            mtime = record.mtime_ns if restoring_original or name.startswith("sites/") else time.time_ns()
            os.utime(target, ns=(mtime, mtime))
            paths[name] = target
        # Everything needed for rollback is already in the immutable recovery snapshot.
        # Move files out individually to avoid touching unrelated entries in the same directory.
        if _collect(profile, sites, tracks_all_sidecars=destination.tracks_all_sidecars) != live:
            raise ValueError("Profile changed while staging the save switch")
        for index, name in enumerate(outgoing):
            path = _location(profile, PurePosixPath(name))
            if not _equal(live[name], _file(path)):
                raise ValueError(f"Profile changed during the save switch; preserved {name}")
            os.replace(path, staged / f"out-{index}")
        for name in incoming:
            path = _location(profile, PurePosixPath(name), create=True)
            if not _equal(live.get(name), _file(path)):
                raise ValueError(f"Profile changed during the save switch; preserved {name}")
            os.replace(paths[name], path)
    return len(incoming), len(outgoing)


def finish_save_switch(transition: SaveSwitch, *, target_deployment: str | None = None) -> dict:
    """Restore progress after the caller has verified the destination deployment."""
    profile, game = _identity(transition.profile, transition.game)
    target_deployment = _deployment(target_deployment)
    storage = _storage(profile)
    state = _read_state(storage)
    if state is None:
        raise ValueError("No save switch is pending")
    _same_game(state, game)
    if state.get("pending") is None and state.get("last_switch") == transition.transaction_id:
        return state["last_result"]
    if _read_switch(state, profile, game) != transition:
        raise ValueError("A different save switch is pending")
    pending = state["pending"]
    source = _read_snapshot(storage, pending.get("source_snapshot"), transition.source_sites)
    sites = transition.target_sites
    target_id = pending.get("target_snapshot")
    target = _read_snapshot(storage, target_id, sites) if target_id is not None else None
    if target is not None and target.deployment != target_deployment:
        raise ValueError("The installed loadout does not match the saved progress")
    # An older snapshot cannot tell whether its missing recovery files existed.
    # Keep those live files outside the switch when resuming its recorded scope.
    tracks_all_sidecars = source.tracks_all_sidecars and (target is None or target.tracks_all_sidecars)
    if target is not None and target.tracks_all_sidecars != tracks_all_sidecars:
        raise ValueError("The pending switch did not capture the destination sidecar types")
    live = _collect(profile, sites, tracks_all_sidecars=tracks_all_sidecars)

    # The first finish runs only after deployment. Capture that state so rollback
    # preserves newly deployed site files instead of recreating the old loadout.
    rollback_id = pending.get("rollback_snapshot")
    if rollback_id is None:
        original_progress = {
            name: record for name, record in source.files.items()
            if not name.startswith("sites/") and (tracks_all_sidecars or not _extended_sidecar(name))
        }
        live_progress = {name: record for name, record in live.items() if not name.startswith("sites/")}
        _check_live(live_progress, original_progress, original_progress)
        original = _snapshot(storage, profile, sites, live, target_deployment, tracks_all_sidecars=tracks_all_sidecars)
        pending["rollback_snapshot"] = original.id
        _write(storage / _STATE, state)
    else:
        original = _read_snapshot(storage, rollback_id, sites)
        if original.deployment != target_deployment:
            raise ValueError("The installed loadout changed during the pending save switch")
        if original.tracks_all_sidecars != tracks_all_sidecars:
            raise ValueError("The pending save switch has inconsistent sidecar coverage")

    if target is not None:
        destination = target
        status = "resumed"
    elif pending.get("keep_if_new") is True:
        destination = original
        status = "kept"
    else:
        # A fresh loadout retains progression settings and deployed sites. Old
        # save slots and vehicle sidecars stay in the departing loadout snapshot.
        retained = {
            name: record for name, record in original.files.items() if name.startswith(("player/", "sites/"))
        }
        destination = _Snapshot(original.id, original.path, sites, retained, original.deployment, tracks_all_sidecars)
        status = "parked"

    _validate_inventory(original.files | destination.files, sites, between_sets=True)
    _check_live(live, original.files, destination.files)
    try:
        _replace(profile, storage, live, destination, sites, restoring_original=False)
        current = _collect(profile, sites, tracks_all_sidecars=tracks_all_sidecars)
        _check_live(current, destination.files, destination.files)
        result = {
            "switched": True,
            "restored_snapshot": target_id,
            "save_set_status": status,
            "save_set_restored_files": sum(
                not _equal(original.files.get(name), record) for name, record in destination.files.items()
            ),
            "save_set_parked_files": len(original.files.keys() - destination.files.keys()),
        }
        state["sets"][transition.source_key] = source.id
        state["active"] = transition.target_key
        state["pending"] = None
        state["last_switch"] = transition.transaction_id
        state["last_result"] = result
        _write(storage / _STATE, state)
    except (OSError, ValueError) as error:
        try:
            committed = _read_state(storage)
            if committed is not None and committed.get("pending") is None and committed.get("last_switch") == transition.transaction_id:
                return committed["last_result"]
            current = _collect(profile, sites, tracks_all_sidecars=tracks_all_sidecars)
            _check_live(current, original.files, destination.files)
            _replace(profile, storage, current, original, sites, restoring_original=True)
        except (OSError, ValueError) as rollback_error:
            raise ValueError(f"Save switch remains pending; original files are preserved: {rollback_error}") from error
        raise ValueError(f"Save switch remains pending; the live save set was rolled back: {error}") from error
    return result
