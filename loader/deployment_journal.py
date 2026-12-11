"""Write-ahead undo records for the desktop loader's installation writes."""

from __future__ import annotations

from collections.abc import Iterator, Sequence
from contextlib import contextmanager
from dataclasses import dataclass
import errno
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import tempfile
from typing import Any, BinaryIO
from uuid import uuid4


JOURNAL_DIR_NAME = "deployment-journals"
_OFFLINE_PROFILE_PATH = Path("out", "home", "local")
_PROTECTED_GAME_ROOTS = frozenset({
    "dirttown.exe", "data.pack", "steam_api64.dll", "third-party-licenses.md", "shaders",
    "backup", "saves", "player", "dt_save_backups", "out", "userdata", "steamapps", "compatdata",
})
_SHARED_DIRECTORIES = frozenset({"mods", "dt_mods", "dt_overlays", "sites"})
_RESERVED_WINDOWS_NAME = re.compile(r"(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)", re.IGNORECASE)
_READ_FLAGS = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
_CHUNK_SIZE = 4 << 20


class DeploymentRecoveryError(ValueError):
    """A retained deployment journal needs an explicit recovery retry."""


@dataclass(frozen=True)
class _Entry:
    root: Path
    relative: PurePosixPath
    kind: str
    mode: int | None = None
    atime: int | None = None
    mtime: int | None = None
    sha256: str | None = None

    @property
    def path(self) -> Path:
        return self.root.joinpath(*self.relative.parts)

    def encode(self) -> dict[str, Any]:
        record: dict[str, Any] = {"root": _identity(self.root), "path": self.relative.as_posix(), "kind": self.kind}
        if self.mode is not None:
            record.update(mode=self.mode, atime=self.atime, mtime=self.mtime)
        if self.sha256 is not None:
            record["sha256"] = self.sha256
        return record


def _absolute(path: Path) -> Path:
    absolute = path.expanduser().absolute()
    if ".." in absolute.parts:
        raise ValueError(f"Deployment recovery rejects parent traversal: {path}")
    return absolute


def _identity(path: Path) -> str:
    return os.path.normcase(str(path.resolve(strict=True)))


def _path_info(path: Path) -> os.stat_result | None:
    try:
        info = path.lstat()
    except FileNotFoundError:
        return None
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"Deployment recovery rejects a link or reparse point: {path}")
    if not (stat.S_ISREG(info.st_mode) or stat.S_ISDIR(info.st_mode)):
        raise ValueError(f"Deployment recovery requires a regular file or directory: {path}")
    return info


def _check_directories(path: Path, *, root: Path | None = None, allow_missing: bool = False) -> bool:
    anchor = path if root is None else root
    relative = path.relative_to(anchor)
    for part in (anchor, *(anchor.joinpath(*relative.parts[:end]) for end in range(1, len(relative.parts) + 1))):
        info = _path_info(part)
        if info is None and allow_missing:
            return False
        if info is None or not stat.S_ISDIR(info.st_mode):
            raise ValueError(f"Deployment recovery requires a regular directory: {part}")
    return True


def validate_offline_profile(game_dir: Path, profile_dir: Path) -> Path:
    """Require the stock offline profile path with regular directories below the game."""
    game = _absolute(game_dir)
    profile = _absolute(profile_dir)
    if profile != game / _OFFLINE_PROFILE_PATH:
        raise ValueError("Choose the game's exact offline profile folder.")
    _check_directories(profile, root=game)
    return profile


def _check_offline_file(path: Path, info: os.stat_result | None) -> None:
    if info is not None and stat.S_ISREG(info.st_mode) and info.st_nlink != 1:
        raise ValueError(f"Deployment recovery rejects a hard-linked offline profile file: {path}")


def _sync_directory(path: Path) -> None:
    if os.name == "nt":
        return
    descriptor = os.open(path, os.O_RDONLY | getattr(os, "O_DIRECTORY", 0) | getattr(os, "O_NOFOLLOW", 0))
    try:
        try:
            os.fsync(descriptor)
        except OSError as error:
            if error.errno not in (errno.EINVAL, errno.ENOTSUP):
                raise
    finally:
        os.close(descriptor)


@contextmanager
def _read_file(path: Path) -> Iterator[BinaryIO]:
    expected = _path_info(path)
    if expected is None or not stat.S_ISREG(expected.st_mode):
        raise ValueError(f"Deployment recovery requires a regular file: {path}")
    with os.fdopen(os.open(path, _READ_FLAGS), "rb") as stream:
        actual = os.fstat(stream.fileno())
        if not stat.S_ISREG(actual.st_mode) or not os.path.samestat(expected, actual):
            raise ValueError(f"Deployment recovery found a changed file: {path}")
        yield stream


def _write_record(path: Path, record: dict[str, Any]) -> None:
    fd, name = tempfile.mkstemp(prefix=".write-", dir=path.parent)
    temp = Path(name)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(json.dumps(record, ensure_ascii=True, separators=(",", ":")).encode("ascii"))
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp, path)
        _sync_directory(path.parent)
    finally:
        temp.unlink(missing_ok=True)


def _read_record(path: Path) -> dict[str, Any]:
    with _read_file(path) as stream:
        raw = stream.read((1 << 20) + 1)
    if len(raw) > 1 << 20:
        raise ValueError(f"Deployment recovery record is too large: {path}")
    try:
        record = json.loads(raw)
    except (ValueError, RecursionError) as error:
        raise ValueError(f"Invalid deployment recovery record: {path}") from error
    if not isinstance(record, dict):
        raise ValueError(f"Invalid deployment recovery record: {path}")
    return record


def _file_digest(path: Path) -> str:
    digest = hashlib.sha256()
    with _read_file(path) as stream:
        while chunk := stream.read(_CHUNK_SIZE):
            digest.update(chunk)
    return digest.hexdigest()


def _copy_file(source: Path, target: Path, *, entry: _Entry | None = None) -> str:
    fd, name = tempfile.mkstemp(prefix=".dt-undo-", dir=target.parent)
    temp = Path(name)
    digest = hashlib.sha256()
    try:
        with os.fdopen(fd, "wb") as destination, _read_file(source) as origin:
            before = os.fstat(origin.fileno())
            while chunk := origin.read(_CHUNK_SIZE):
                digest.update(chunk)
                destination.write(chunk)
            after = os.fstat(origin.fileno())
            if (before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (
                    after.st_size, after.st_mtime_ns, after.st_ctime_ns):
                raise ValueError(f"File changed while reading its deployment recovery image: {source}")
            destination.flush()
            if entry is not None:
                if digest.hexdigest() != entry.sha256:
                    raise ValueError(f"Deployment recovery image failed its checksum: {source}")
                _restore_metadata(temp, entry)
            os.fsync(destination.fileno())
        os.replace(temp, target)
        _sync_directory(target.parent)
    finally:
        temp.unlink(missing_ok=True)
    return digest.hexdigest()


def _restore_metadata(path: Path, entry: _Entry) -> None:
    assert entry.mode is not None and entry.atime is not None and entry.mtime is not None
    os.chmod(path, entry.mode)
    os.utime(path, ns=(entry.atime, entry.mtime))


def _relative_path(raw: Any) -> PurePosixPath:
    if not isinstance(raw, str) or any(ord(ch) < 32 or ch in '<>:"\\|?*' for ch in raw):
        raise ValueError("Invalid deployment recovery path")
    relative = PurePosixPath(raw)
    if not relative.parts or relative.is_absolute() or ".." in relative.parts or relative.as_posix() != raw:
        raise ValueError(f"Invalid deployment recovery path: {raw!r}")
    if any(part.endswith((".", " ")) or _RESERVED_WINDOWS_NAME.fullmatch(part.split(".", 1)[0].rstrip(" "))
           for part in relative.parts):
        raise ValueError(f"Invalid deployment recovery path: {raw!r}")
    return relative


def _validate_target(root: Path, relative: PurePosixPath, game: Path) -> None:
    first = relative.parts[0].casefold()
    if any(part.casefold() == "steam_autocloud.vdf" for part in relative.parts):
        raise ValueError(f"Refusing deployment recovery of a Steam Cloud marker: {relative}")
    if (root == game and first in _PROTECTED_GAME_ROOTS) or (root != game and first not in {"mods", "sites"}):
        raise ValueError(f"Refusing deployment recovery of a protected path: {relative}")


def _read_entry(path: Path, roots: dict[str, Path], game: Path) -> _Entry:
    record = _read_record(path)
    root_name = record.get("root")
    if not isinstance(root_name, str) or root_name not in roots:
        raise ValueError("Recovery requires the exact profile folder used by the interrupted Apply.")
    root = roots[root_name]
    relative = _relative_path(record.get("path"))
    _validate_target(root, relative, game)
    kind = record.get("kind")
    fields = {"root", "path", "kind"}
    if kind == "missing" and record.keys() == fields:
        return _Entry(root, relative, kind)
    if kind in ("file", "directory"):
        mode, atime, mtime = (record.get(key) for key in ("mode", "atime", "mtime"))
        digest = record.get("sha256")
        fields.update(("mode", "atime", "mtime"))
        if kind == "file":
            fields.add("sha256")
        if (record.keys() == fields and type(mode) is int and 0 <= mode <= 0o777
                and all(type(time) is int and -(1 << 63) <= time < 1 << 63 for time in (atime, mtime))
                and (kind == "directory" or isinstance(digest, str) and re.fullmatch(r"[0-9a-f]{64}", digest))):
            return _Entry(root, relative, kind, mode, atime, mtime, digest)
    raise ValueError(f"Invalid deployment recovery record: {path}")


@contextmanager
def _exclusive_lock(path: Path) -> Iterator[None]:
    _path_info(path)
    flags = os.O_CREAT | os.O_RDWR | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    with os.fdopen(os.open(path, flags, 0o600), "r+b") as stream:
        current = _path_info(path)
        opened = os.fstat(stream.fileno())
        if current is None or not stat.S_ISREG(opened.st_mode) or not os.path.samestat(current, opened):
            raise ValueError(f"Invalid deployment recovery lock: {path}")
        try:
            if os.name == "nt":
                import msvcrt

                if opened.st_size == 0:
                    stream.write(b"\0")
                    stream.flush()
                stream.seek(0)
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl

                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise DeploymentRecoveryError("Another Apply or recovery is running for this installation.") from error
        yield


def _retire(journal: Path) -> None:
    retired = journal.parent / f".finished-{uuid4().hex}"
    os.replace(journal, retired)
    _sync_directory(journal.parent)
    shutil.rmtree(retired, ignore_errors=True)


def _layout(data_dir: Path, game_dir: Path) -> tuple[Path, Path, Path]:
    data = _absolute(data_dir)
    game = _absolute(game_dir)
    _check_directories(game)
    canonical_game = game.resolve(strict=True)
    canonical_data = data.resolve()
    if canonical_data.is_relative_to(canonical_game) or canonical_game.is_relative_to(canonical_data):
        raise ValueError("Deployment recovery requires loader storage outside the game installation.")
    store = data / JOURNAL_DIR_NAME
    key = hashlib.sha256(os.fsencode(_identity(game))).hexdigest()
    return game, store / key, store / f"{key}.lock"


def _roots(
    journal: Path, game: Path, profile_dirs: Sequence[Path], offline_profile: Path | None,
) -> dict[str, Path]:
    roots = {_identity(game): game}
    for supplied in profile_dirs:
        profile = _absolute(supplied)
        if profile == offline_profile:
            continue
        _check_directories(profile)
        key = _identity(profile)
        if key in roots:
            if key != _identity(game):
                continue
            raise ValueError("Deployment recovery requires separate game and profile folders.")
        canonical_profile = profile.resolve(strict=True)
        other_roots = [path.resolve() for path in (*roots.values(), journal.parent.parent)]
        if any(canonical_profile.is_relative_to(root) or root.is_relative_to(canonical_profile) for root in other_roots):
            raise ValueError("Deployment recovery requires disjoint game, profile and loader storage.")
        roots[key] = profile
    if offline_profile is not None:
        roots[_identity(offline_profile)] = offline_profile
    return roots


def _root_identity(root: Path) -> list[int]:
    info = _path_info(root)
    if info is None or not stat.S_ISDIR(info.st_mode):
        raise ValueError(f"Deployment recovery requires a regular directory: {root}")
    return [info.st_dev, info.st_ino]


def _recover(journal: Path, game: Path, roots: dict[str, Path], offline_profile: Path | None) -> int:
    data_dir = journal.parent.parent
    _check_directories(journal / "records", root=data_dir)
    _check_directories(journal / "images", root=data_dir)
    descriptor = _read_record(journal / "game.json")
    identities = descriptor.get("roots")
    game_key = _identity(game)
    if (descriptor.get("schema") != 1 or descriptor.get("game") != game_key
            or not isinstance(identities, dict) or identities.get(game_key) != _root_identity(game)):
        raise ValueError("Deployment recovery journal belongs to a different installation.")

    offline_key = os.path.normcase(str(Path(game_key) / _OFFLINE_PROFILE_PATH))
    if "offline_profile" in descriptor or offline_key in identities:
        if descriptor.get("offline_profile") != offline_key or offline_key not in identities:
            raise ValueError("Invalid deployment recovery offline profile scope.")
        if offline_profile is None:
            raise ValueError("Recovery requires explicit authorization for the exact offline profile.")
        validate_offline_profile(game, offline_profile)
        if identities[offline_key] != _root_identity(offline_profile):
            raise ValueError(f"Deployment recovery root has changed: {offline_profile}")

    entries: list[tuple[_Entry, Path]] = []
    known_paths: set[Path] = set()
    for record in sorted((journal / "records").iterdir()):
        if record.name.startswith(".write-"):
            continue
        index = f"{len(entries):08}"
        if record.name != f"{index}.json":
            raise ValueError(f"Unexpected deployment recovery record: {record}")
        entry = _read_entry(record, roots, game)
        if identities.get(_identity(entry.root)) != _root_identity(entry.root):
            raise ValueError(f"Deployment recovery root has changed: {entry.root}")
        if entry.root == offline_profile and _check_directories(entry.path.parent, root=entry.root, allow_missing=True):
            _check_offline_file(entry.path, _path_info(entry.path))
        if entry.path in known_paths:
            raise ValueError(f"Duplicate deployment recovery target: {entry.path}")
        known_paths.add(entry.path)
        image = journal / "images" / index
        if entry.kind == "file" and _file_digest(image) != entry.sha256:
            raise ValueError(f"Deployment recovery image failed its checksum: {image}")
        entries.append((entry, image))

    directories = {entry.path: entry for entry, _ in entries if entry.kind == "directory"}
    for entry, image in reversed(entries):
        _restore(entry, image, directories, offline=entry.root == offline_profile)
    # Restoring child files changes parent timestamps. Finish directory metadata
    # after all content has been restored.
    for directory in sorted(directories, key=lambda path: len(path.parts), reverse=True):
        entry = directories[directory]
        _check_directories(directory, root=entry.root)
        _restore_metadata(directory, entry)
        _sync_directory(directory)
    _retire(journal)
    return len(entries)


def _restore(entry: _Entry, image: Path, directories: dict[Path, _Entry], *, offline: bool) -> None:
    path = entry.path
    missing_parents = []
    parent = path.parent
    while parent != entry.root:
        missing_parents.append(parent)
        parent = parent.parent
    _check_directories(entry.root)
    for parent in reversed(missing_parents):
        info = _path_info(parent)
        if info is None and entry.kind == "missing":
            return
        if info is None and parent in directories:
            parent.mkdir()
            _sync_directory(parent.parent)
        elif info is None or not stat.S_ISDIR(info.st_mode):
            raise ValueError(f"Recovery found an unexpected parent directory: {parent}")

    info = _path_info(path)
    if offline:
        _check_offline_file(path, info)
    if entry.kind == "missing":
        if info is not None:
            if stat.S_ISDIR(info.st_mode):
                try:
                    path.rmdir()
                except OSError as error:
                    raise ValueError(f"Recovery could not remove the directory without losing its contents: {path}") from error
            else:
                path.unlink()
            _sync_directory(path.parent)
    elif entry.kind == "directory":
        if info is None:
            path.mkdir()
            _sync_directory(path.parent)
        elif not stat.S_ISDIR(info.st_mode):
            raise ValueError(f"Recovery found an unexpected file where a directory belongs: {path}")
    elif info is not None and not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Recovery found an unexpected directory where a file belongs: {path}")
    elif info is None or _file_digest(path) != entry.sha256:
        _copy_file(image, path, entry=entry)
    else:
        _restore_metadata(path, entry)


def pending_deployment(data_dir: Path, game_dir: Path) -> bool:
    """Return whether this installation has a retained Apply journal."""
    _, journal, _ = _layout(data_dir, game_dir)
    return _check_directories(journal, root=journal.parent.parent, allow_missing=True)


def recover_deployment(
    data_dir: Path, game_dir: Path, profile_dirs: Sequence[Path] = (), *, offline_profile: Path | None = None,
) -> int:
    """Restore an interrupted Apply, returning the number of before-images replayed."""
    game, journal, lock = _layout(data_dir, game_dir)
    try:
        if not _check_directories(journal.parent, root=journal.parent.parent, allow_missing=True):
            return 0
        with _exclusive_lock(lock):
            if not _check_directories(journal, root=journal.parent.parent, allow_missing=True):
                return 0
            if offline_profile is not None:
                offline_profile = validate_offline_profile(game, offline_profile)
            return _recover(journal, game, _roots(journal, game, profile_dirs, offline_profile), offline_profile)
    except (OSError, ValueError) as error:
        raise DeploymentRecoveryError(f"Could not recover the interrupted Apply: {error}") from error


class DeploymentJournal:
    """Persist an installation's undo records until Apply commits or rolls back.

    File copies preserve bytes and timestamps but may change inode identity. Each
    write must call remember first. Only remember a whole tree before deleting it.
    An interruption during rollback can leave a .dt-undo-* staging file alongside
    the restored file. Retrying uses the same before-images.
    """

    def __init__(
        self, data_dir: Path, game_dir: Path, profile_dirs: Sequence[Path] = (), *, offline_profile: Path | None = None,
    ) -> None:
        self.game, self.journal, self.lock = _layout(data_dir, game_dir)
        self.offline_profile = (
            validate_offline_profile(self.game, offline_profile) if offline_profile is not None else None
        )
        self.roots = _roots(self.journal, self.game, profile_dirs, self.offline_profile)
        self._offline_root_identities: dict[Path, list[int]] = {}
        self._guard = None
        self._remembered: dict[Path, Path] = {}
        self._active = False

    def _check_offline_roots(self) -> None:
        if self.offline_profile is None:
            return
        validate_offline_profile(self.game, self.offline_profile)
        for root, identity in self._offline_root_identities.items():
            if _root_identity(root) != identity:
                raise ValueError(f"Deployment recovery root has changed: {root}")

    def __enter__(self) -> DeploymentJournal:
        data_dir = self.journal.parent.parent
        if not _check_directories(data_dir, allow_missing=True):
            data_dir.mkdir(parents=True, exist_ok=True, mode=0o700)
            _check_directories(data_dir)
        if not _check_directories(self.journal.parent, root=data_dir, allow_missing=True):
            self.journal.parent.mkdir(exist_ok=True, mode=0o700)
            _check_directories(self.journal.parent, root=data_dir)
            _sync_directory(data_dir)
        guard = _exclusive_lock(self.lock)
        guard.__enter__()
        try:
            if _check_directories(self.journal, root=data_dir, allow_missing=True):
                raise DeploymentRecoveryError("Recover the interrupted Apply before deploying again.")
            self._offline_root_identities.clear()
            initial = Path(tempfile.mkdtemp(prefix=".starting-", dir=self.journal.parent))
            try:
                (initial / "records").mkdir()
                (initial / "images").mkdir()
                self._check_offline_roots()
                identities = {key: _root_identity(root) for key, root in self.roots.items()}
                game_key = _identity(self.game)
                descriptor = {
                    "schema": 1,
                    "game": game_key,
                    "roots": identities,
                }
                if self.offline_profile is not None:
                    key = _identity(self.offline_profile)
                    descriptor["offline_profile"] = key
                    self._offline_root_identities = {
                        self.game: identities[game_key],
                        self.offline_profile: identities[key],
                    }
                _write_record(initial / "game.json", descriptor)
                os.replace(initial, self.journal)
                _sync_directory(self.journal.parent)
            finally:
                shutil.rmtree(initial, ignore_errors=True)
        except BaseException:
            guard.__exit__(None, None, None)
            raise
        self._remembered.clear()
        self._guard = guard
        self._active = True
        return self

    def __exit__(self, exc_type, exc_value, traceback) -> None:
        try:
            if self._active:
                _recover(self.journal, self.game, self.roots, self.offline_profile)
        except (OSError, ValueError) as error:
            raise DeploymentRecoveryError(
                f"Apply recovery is incomplete. Retry recovery before applying or launching. {error}"
            ) from error
        finally:
            self._active = False
            if self._guard is not None:
                self._guard.__exit__(exc_type, exc_value, traceback)
                self._guard = None

    def commit(self) -> None:
        """Keep this deployment and retire its undo records."""
        if not self._active:
            raise ValueError("No deployment journal is active.")
        self._check_offline_roots()
        if os.name != "nt":
            parents = {(path.parent, root) for path, root in self._remembered.items()}
            for parent, root in sorted(parents, key=lambda item: len(item[0].parts), reverse=True):
                if _check_directories(parent, root=root, allow_missing=True):
                    _sync_directory(parent)
        try:
            _retire(self.journal)
        finally:
            self._active = self.journal.exists()

    def remember(self, path: Path, *, recursive: bool = False, profile_root: Path | None = None) -> None:
        """Save the original path and missing parents, using explicit scope for offline profile writes."""
        if not self._active:
            raise ValueError("No deployment journal is active.")
        self._check_offline_roots()
        path = _absolute(path)
        if profile_root is None:
            # Game writes retain the game scope even when a profile is enrolled beneath it.
            root = next((candidate for candidate in self.roots.values() if path.is_relative_to(candidate)), None)
        else:
            root = _absolute(profile_root)
            if root == self.game or root not in self.roots.values() or not path.is_relative_to(root):
                raise ValueError(f"Deployment recovery path is outside the explicitly selected profile: {path}")
        if root is None:
            raise ValueError(f"Deployment recovery path is outside the selected installation and profiles: {path}")
        relative = _relative_path(path.relative_to(root).as_posix())
        _validate_target(root, relative, self.game)
        _check_directories(root)
        if recursive and len(relative.parts) == 1 and relative.name.casefold() in _SHARED_DIRECTORIES:
            raise ValueError(f"Refusing a recursive snapshot of a shared directory: {path}")
        for parent in reversed(relative.parents):
            if not parent.parts:
                continue
            parent_path = root.joinpath(*parent.parts)
            status = _path_info(parent_path)
            if status is None:
                self._remember_one(root, parent, status)
            elif not stat.S_ISDIR(status.st_mode):
                raise ValueError(f"Expected a directory before deployment: {parent_path}")

        self._remember_tree(root, relative, recursive)

    def _remember_tree(self, root: Path, relative: PurePosixPath, recursive: bool) -> None:
        relative = _relative_path(relative.as_posix())
        path = root.joinpath(*relative.parts)
        _validate_target(root, relative, self.game)
        info = _path_info(path)
        if root == self.offline_profile:
            _check_offline_file(path, info)
        self._remember_one(root, relative, info)
        if recursive and info is not None and stat.S_ISDIR(info.st_mode):
            for child in sorted(path.iterdir()):
                self._remember_tree(root, relative / child.name, recursive)

    def _remember_one(self, root: Path, relative: PurePosixPath, info: os.stat_result | None) -> None:
        path = root.joinpath(*relative.parts)
        if path in self._remembered:
            return
        index = f"{len(self._remembered):08}"
        if info is None:
            entry = _Entry(root, relative, "missing")
        else:
            kind = "directory" if stat.S_ISDIR(info.st_mode) else "file"
            digest = _copy_file(path, self.journal / "images" / index) if kind == "file" else None
            entry = _Entry(root, relative, kind, info.st_mode & 0o777, info.st_atime_ns, info.st_mtime_ns, digest)
        _write_record(self.journal / "records" / f"{index}.json", entry.encode())
        self._remembered[path] = root
