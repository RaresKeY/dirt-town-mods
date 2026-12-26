"""Durable replacement of a selected set of profile files during manual restore."""

from dataclasses import dataclass
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import tempfile
import time

from deployment_journal import _read_file, _retire, _sync_directory
import saves
from save_sets import (
    _File,
    _MAX_FILE_BYTES,
    _MAX_FILES,
    _MAX_METADATA_BYTES,
    _MAX_TOTAL_BYTES,
    _SHA256,
    _component,
    _copy_progress_file,
    _directory,
    _file,
    _is_dir,
    _location,
)


_PENDING = "pending-manual-restore"
_PLAN = "plan.json"
_RETRY = "Retry the same backup with the same restore options."


@dataclass(frozen=True)
class _Entry:
    path: PurePosixPath
    before: _File | None
    desired: _File | None


def _profile_path(profile: Path) -> Path:
    profile = profile.expanduser()
    if not _is_dir(profile):
        raise ValueError("Choose an existing Dirt Town profile folder.")
    return profile.resolve(strict=True)


def _profile_identity(profile: Path) -> list[int]:
    if not _is_dir(profile):
        raise ValueError("The Dirt Town profile no longer exists.")
    info = profile.lstat()
    return [info.st_dev, info.st_ino]


def _backup_root(profile: Path) -> Path:
    return profile / saves.SAVE_BACKUP_DIR_NAME


def _pending(profile: Path) -> Path | None:
    root = _backup_root(profile)
    directory = root / _PENDING
    return directory if _is_dir(root) and _is_dir(directory) else None


def has_pending(profile: Path) -> bool:
    """Return whether this profile has a published manual restore plan."""
    return _pending(_profile_path(profile)) is not None


def _relative_path(name: str) -> PurePosixPath:
    path = PurePosixPath(name)
    parts = path.parts
    if path.as_posix() == name and all(_component(part) for part in parts) and (
        (len(parts) == 2 and parts[0] == "saves" and saves._SAFE_SAVE_NAME_RE.fullmatch(parts[1]))
        or (len(parts) == 2 and parts[0] == "player" and parts[1] in saves.PLAYER_PROFILE_FILES)
        or (len(parts) == 1 and parts[0] in saves.MOD_CONTROL_SETTINGS_FILES)
        or (len(parts) == 1 and saves.VEHICLE_SIDECAR_RE.fullmatch(parts[0]))
    ):
        return path
    raise ValueError(f"Path is outside manual restore scope: {name!r}")


def _paths(names: list[str]) -> list[PurePosixPath]:
    if (
        len(names) > _MAX_FILES or any(not isinstance(name, str) for name in names)
        or len({name.casefold() for name in names}) != len(names)
    ):
        raise ValueError("Too many manual restore files or names collide by case.")
    return [_relative_path(name) for name in sorted(names)]


def _json(value: dict) -> bytes:
    try:
        encoded = json.dumps(value, ensure_ascii=True, allow_nan=False, sort_keys=True).encode("ascii")
    except (TypeError, ValueError, RecursionError) as error:
        raise ValueError("Invalid manual restore metadata.") from error
    if len(encoded) > _MAX_METADATA_BYTES:
        raise ValueError("Manual restore metadata is too large.")
    return encoded


def _unique_object(pairs: list[tuple[str, object]]) -> dict:
    value = dict(pairs)
    if len(value) != len(pairs):
        raise ValueError("Manual restore metadata contains duplicate keys.")
    return value


def _encode_file(record: _File | None) -> list | None:
    return None if record is None else [record.sha256, record.size, record.mtime_ns]


def _decode_file(value: object) -> _File | None:
    if value is None:
        return None
    if not (
        isinstance(value, list) and len(value) == 3
        and isinstance(value[0], str) and _SHA256.fullmatch(value[0])
        and type(value[1]) is int and 0 <= value[1] <= _MAX_FILE_BYTES
        and type(value[2]) is int and -(2**63) <= value[2] < 2**63
    ):
        raise ValueError("Invalid manual restore file record.")
    return _File(*value)


def _verify_image(directory: Path, path: PurePosixPath, record: _File | None) -> None:
    if record is not None and not record.content_matches(_file(_location(directory, path))):
        raise ValueError(f"Manual restore image failed verification: {path}")


def _read_plan(profile: Path, directory: Path, request: dict[str, object]) -> tuple[list[_Entry], list[int], dict]:
    with _read_file(directory / _PLAN) as stream:
        raw = stream.read(_MAX_METADATA_BYTES + 1)
    if len(raw) > _MAX_METADATA_BYTES:
        raise ValueError("Manual restore plan is too large.")
    try:
        plan = json.loads(raw, object_pairs_hook=_unique_object)
    except (ValueError, RecursionError) as error:
        raise ValueError("Invalid manual restore plan.") from error
    if (
        not isinstance(plan, dict) or type(plan.get("schema")) is not int or plan["schema"] != 1
        or not isinstance(plan.get("request"), dict) or not isinstance(plan.get("result"), dict)
        or not isinstance(plan.get("entries"), dict) or not plan["entries"]
    ):
        raise ValueError("Invalid manual restore plan.")
    if _json(plan["request"]) != _json(request):
        raise ValueError(f"A different manual restore is pending. {_RETRY}")
    identity = _profile_identity(profile)
    if plan.get("profile") != os.path.normcase(str(profile)) or plan.get("identity") != identity:
        raise ValueError("The pending manual restore belongs to a different profile directory.")
    before_dir, desired_dir = directory / "before", directory / "desired"
    if not _is_dir(before_dir) or not _is_dir(desired_dir):
        raise ValueError("The pending manual restore images are incomplete.")

    entries = []
    for path in _paths(list(plan["entries"])):
        record = plan["entries"][path.as_posix()]
        if not isinstance(record, list) or len(record) != 2:
            raise ValueError(f"Invalid manual restore record: {path}")
        before, desired = (_decode_file(item) for item in record)
        if desired is None and not saves.VEHICLE_SIDECAR_RE.fullmatch(path.as_posix()):
            raise ValueError(f"Manual restore cannot remove this file: {path}")
        entries.append(_Entry(path, before, desired))
    for image_dir, field in ((before_dir, "before"), (desired_dir, "desired")):
        records = [(entry.path, getattr(entry, field)) for entry in entries]
        if sum(record.size for _, record in records if record is not None) > _MAX_TOTAL_BYTES:
            raise ValueError("Manual restore exceeds its file size limit.")
        for path, record in records:
            _verify_image(image_dir, path, record)
    return entries, identity, plan["result"]


def _image(source: Path, directory: Path, path: PurePosixPath, expected: _File, mtime_ns: int) -> _File:
    target = _location(directory, path, create=True)
    _copy_progress_file(source, target)
    os.utime(target, ns=(mtime_ns, mtime_ns))
    with target.open("r+b") as stream:
        os.fsync(stream.fileno())
    copied = _file(target)
    if not expected.content_matches(copied):
        raise ValueError(f"Manual restore file changed while staging: {path}")
    assert copied is not None
    return copied


def _publish(
    profile: Path, root: Path, request: dict[str, object],
    changes: dict[str, tuple[Path | None, str | None]], result: dict,
) -> Path:
    identity = _profile_identity(profile)
    timestamp = time.time_ns()
    sizes = {"before": 0, "desired": 0}
    staged = Path(tempfile.mkdtemp(prefix=".manual-restore-", dir=root))
    try:
        before_dir, desired_dir = staged / "before", staged / "desired"
        before_dir.mkdir()
        desired_dir.mkdir()
        entries = {}
        for path in _paths(list(changes)):
            name = path.as_posix()
            source, digest = changes[name]
            live_path = _location(profile, path)
            before = _file(live_path)
            desired = _file(source) if source is not None else None
            if source is None and (digest is not None or not saves.VEHICLE_SIDECAR_RE.fullmatch(name)):
                raise ValueError(f"Manual restore cannot remove this file: {name}")
            if source is not None and (desired is None or (digest is not None and desired.sha256 != digest)):
                raise ValueError(f"Manual restore source failed verification: {name}")
            sizes["before"] += before.size if before is not None else 0
            sizes["desired"] += desired.size if desired is not None else 0
            if max(sizes.values()) > _MAX_TOTAL_BYTES:
                raise ValueError("Manual restore exceeds its file size limit.")
            if before is not None:
                _image(live_path, before_dir, path, before, before.mtime_ns)
            if desired is not None:
                assert source is not None
                desired = _image(source, desired_dir, path, desired, timestamp)
            entries[name] = [_encode_file(before), _encode_file(desired)]
        if _profile_identity(profile) != identity:
            raise ValueError("The Dirt Town profile changed while staging manual restore.")
        plan = {
            "schema": 1,
            "profile": os.path.normcase(str(profile)),
            "identity": identity,
            "request": request,
            "result": result,
            "entries": entries,
        }
        saves._atomic_write_bytes(staged / _PLAN, _json(plan))
        for directory, _, _ in os.walk(staged, topdown=False):
            _sync_directory(Path(directory))
        final = root / _PENDING
        staged.rename(final)
        _sync_directory(root)
        return final
    finally:
        shutil.rmtree(staged, ignore_errors=True)


def _change(profile: Path, entry: _Entry, images: Path, *, rollback: bool) -> None:
    target, previous = (entry.before, entry.desired) if rollback else (entry.desired, entry.before)
    destination = _location(profile, entry.path)
    live = _file(destination)
    if live == target:
        return
    if live != previous:
        raise ValueError(f"Profile changed during manual restore; preserved {entry.path}")
    if target is None:
        destination.unlink()
    else:
        destination = _location(profile, entry.path, create=True)
        with tempfile.TemporaryDirectory(prefix=".restore-file-", dir=destination.parent) as stage:
            candidate = _image(_location(images, entry.path), Path(stage), PurePosixPath(entry.path.name),
                               target, target.mtime_ns)
            if candidate != target or _file(destination) != previous:
                raise ValueError(f"Could not safely replace {entry.path}; the live file was preserved.")
            os.replace(Path(stage) / entry.path.name, destination)
    _sync_directory(destination.parent)


def _finish(profile: Path, directory: Path, request: dict[str, object]) -> dict:
    try:
        entries, identity, result = _read_plan(profile, directory, request)
    except (OSError, ValueError) as error:
        raise ValueError(f"Manual restore remains pending: {error} {_RETRY}") from error

    try:
        for entry in entries:
            if _file(_location(profile, entry.path)) not in (entry.before, entry.desired):
                raise ValueError(f"Profile changed during manual restore; preserved {entry.path}")
        for entry in entries:
            if _profile_identity(profile) != identity:
                raise ValueError("The Dirt Town profile changed during manual restore.")
            _change(profile, entry, directory / "desired", rollback=False)
        for entry in entries:
            if _file(_location(profile, entry.path)) != entry.desired:
                raise ValueError(f"Manual restore could not verify {entry.path} after writing.")
    except (OSError, ValueError) as error:
        blockers = []
        for entry in reversed(entries):
            try:
                if _profile_identity(profile) != identity:
                    raise ValueError("The Dirt Town profile changed during manual restore.")
                _change(profile, entry, directory / "before", rollback=True)
            except (OSError, ValueError) as rollback_error:
                blockers.append(str(rollback_error))
        status = f"Rollback is blocked: {blockers[0]}" if blockers else "The live files were rolled back."
        raise ValueError(f"Manual restore remains pending: {error} {status} {_RETRY}") from error
    try:
        _retire(directory)
    except OSError as error:
        if _is_dir(directory):
            raise ValueError(f"The files were restored, but finalizing is still pending: {error} {_RETRY}") from error
    return result


def resume(profile: Path, request: dict[str, object]) -> dict | None:
    """Retry a matching request from staged images under the caller's profile lock."""
    profile = _profile_path(profile)
    directory = _pending(profile)
    return _finish(profile, directory, request) if directory is not None else None


def restore(
    profile: Path, request: dict[str, object],
    changes: dict[str, tuple[Path | None, str | None]], result: dict,
) -> dict:
    """Stage and commit a manual restore under the caller's profile lock."""
    profile = _profile_path(profile)
    if _pending(profile) is not None:
        raise ValueError(f"A manual restore is already pending. {_RETRY}")
    if not changes:
        return result
    _json(request)
    _json(result)
    root = _backup_root(profile)
    _directory(root, create=True)
    try:
        directory = _publish(profile, root, request, changes, result)
    except (OSError, ValueError) as error:
        if _pending(profile) is not None:
            raise ValueError(f"Manual restore remains pending: {error} {_RETRY}") from error
        raise
    return _finish(profile, directory, request)
