"""Content-addressed, local snapshots of selected mod packages."""

from __future__ import annotations

from contextlib import nullcontext
import hashlib
import os
from pathlib import Path
import re
import stat
import sys
import tempfile
import unicodedata

import core
from deployment_journal import _sync_directory


REVISION_STORE_NAME = "mod-revisions"
_DIGEST = re.compile(r"[0-9a-f]{64}")
_READ_FLAGS = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
_FORMAT = b"dt-mod-revision-v1\0"
_BLOCK = 1 << 20


def _check_mod_id(mod_id: str) -> None:
    if not isinstance(mod_id, str) or not core.ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid retained mod ID: {mod_id!r}")
    core._local_source_name(mod_id)


def _revision_parent(data_dir: Path, mod_id: str, *, create: bool = False) -> Path | None:
    store = data_dir / REVISION_STORE_NAME
    parent = store / mod_id
    for directory in (store, parent):
        try:
            info = core._local_source_info(directory)
        except FileNotFoundError:
            if not create:
                return None
            directory.mkdir(mode=0o700)
        else:
            if not stat.S_ISDIR(info.st_mode):
                raise ValueError(f"Retained revision store requires a regular directory: {directory}")
    return parent


def unchanged_file_info(
    before: os.stat_result, after: os.stat_result, *, path_to_descriptor: bool = False,
) -> bool:
    # Windows path stats can report creation time where descriptor stats report change time.
    same_ctime = (path_to_descriptor and sys.platform == "win32") or before.st_ctime_ns == after.st_ctime_ns
    return (os.path.samestat(before, after) and before.st_mode == after.st_mode
            and before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns
            and same_ctime)


def _tree_digest(root: Path, *, copy_to: Path | None = None) -> str:
    root_info = core._local_source_info(root)
    if not stat.S_ISDIR(root_info.st_mode):
        raise ValueError(f"Revision package must be a directory: {root}")
    hasher = hashlib.sha256(_FORMAT)

    def visit(directory: Path, before: os.stat_result, destination: Path | None) -> None:
        names: set[str] = set()
        for entry in sorted(directory.iterdir(), key=lambda child: child.name):
            name = core._local_source_name(entry.name)
            key = unicodedata.normalize("NFC", name).casefold()
            if key in names:
                raise ValueError(f"Conflicting case-insensitive revision paths at {entry.relative_to(root)}")
            names.add(key)
            info = core._local_source_info(entry)
            if info.st_dev != root_info.st_dev:
                raise ValueError(f"Revision contains a path on a different device: {entry.relative_to(root)}")
            is_directory = stat.S_ISDIR(info.st_mode)
            try:
                relative = entry.relative_to(root).as_posix().encode("utf-8")
            except UnicodeError as error:
                raise ValueError(f"Invalid UTF-8 revision path: {entry!s}") from error
            size = 0 if is_directory else info.st_size
            # Length-prefixed records include empty folders and keep file boundaries unambiguous.
            hasher.update(b"D" if is_directory else b"F")
            hasher.update(len(relative).to_bytes(4, "big"))
            hasher.update(relative)
            hasher.update(size.to_bytes(8, "big"))
            target = destination / name if destination is not None else None
            if is_directory:
                if target is not None:
                    target.mkdir(mode=0o700)
                visit(entry, info, target)
            else:
                output = target.open("xb") if target is not None else nullcontext()
                with output as dst, os.fdopen(os.open(entry, _READ_FLAGS), "rb") as src:
                    opened = os.fstat(src.fileno())
                    if (not unchanged_file_info(info, opened, path_to_descriptor=True)
                            or not unchanged_file_info(info, core._local_source_info(entry))):
                        raise ValueError(f"Revision file changed while being read: {entry}")
                    remaining = size
                    while remaining:
                        chunk = src.read(min(_BLOCK, remaining))
                        if not chunk:
                            break
                        hasher.update(chunk)
                        if dst is not None:
                            dst.write(chunk)
                        remaining -= len(chunk)
                    if remaining or src.read(1) or not unchanged_file_info(opened, os.fstat(src.fileno())):
                        raise ValueError(f"Revision file changed while being read: {entry}")
                    if dst is not None:
                        dst.flush()
                        os.fsync(dst.fileno())
                if not unchanged_file_info(info, core._local_source_info(entry)):
                    raise ValueError(f"Revision file changed while being read: {entry}")
        if not unchanged_file_info(before, core._local_source_info(directory)):
            raise ValueError(f"Revision directory changed while being read: {directory}")
        if destination is not None:
            _sync_directory(destination)

    visit(root, root_info, copy_to)
    return hasher.hexdigest()


def _load_package(path: Path, mod_id: str) -> core.ModPackage:
    load = core.load_mod_manifest if (path / "mod.json").is_file() else core.load_pkg_metadata
    try:
        mod = load(path)
    except (KeyError, TypeError, AttributeError, RecursionError) as error:
        raise ValueError(f"Invalid package metadata at {path}: {error}") from error
    if mod.id != mod_id:
        raise ValueError(f"Expected package ID {mod_id!r}, found {mod.id!r}")
    return mod


def package_tree_sha256(root: Path, *, copy_to: Path | None = None) -> str:
    """Hash the full package tree, optionally copying it into empty staging."""
    return _tree_digest(root, copy_to=copy_to)


def load_revision(data_dir: Path, mod_id: str, digest: str) -> core.ModPackage:
    """Return a verified snapshot without acquiring the library operation lock."""
    _check_mod_id(mod_id)
    if not isinstance(digest, str) or not _DIGEST.fullmatch(digest):
        raise ValueError(f"Invalid retained revision digest: {digest!r}")
    parent = _revision_parent(data_dir.expanduser().resolve(), mod_id)
    revision = f"{mod_id}@{digest}"
    if parent is None:
        raise ValueError(f"Retained revision {revision} is missing")
    path = parent / digest
    try:
        path.lstat()
    except FileNotFoundError as error:
        raise ValueError(f"Retained revision {revision} is missing") from error
    try:
        if _tree_digest(path) != digest:
            raise ValueError("package content does not match its SHA-256")
        return _load_package(path, mod_id)
    except (OSError, ValueError, RecursionError) as error:
        raise ValueError(f"Retained revision {revision} is corrupt: {error}") from error


def list_revisions(data_dir: Path, mod_id: str) -> list[tuple[str, core.ModPackage]]:
    """List verified revisions for one mod in digest order."""
    _check_mod_id(mod_id)
    data_dir = data_dir.expanduser().resolve()
    parent = _revision_parent(data_dir, mod_id)
    if parent is None:
        return []
    digests = sorted(entry.name for entry in parent.iterdir() if _DIGEST.fullmatch(entry.name))
    return [(digest, load_revision(data_dir, mod_id, digest)) for digest in digests]


def retain_revision(data_dir: Path, mod: core.ModPackage) -> str:
    """Snapshot the exact package selected by the caller and return its digest."""
    _check_mod_id(mod.id)
    data_dir = data_dir.expanduser().resolve()
    source = mod.root_dir.expanduser().absolute()
    core._local_source_info(source)
    if source.resolve() != source or (data_dir / REVISION_STORE_NAME).is_relative_to(source):
        raise ValueError(f"Invalid revision source folder: {source}")
    with core.operation_lock(data_dir):
        digest = _tree_digest(source)
        parent = _revision_parent(data_dir, mod.id, create=True)
        assert parent is not None
        destination = parent / digest
        if destination.exists() or destination.is_symlink():
            load_revision(data_dir, mod.id, digest)
            return digest

        with tempfile.TemporaryDirectory(prefix=".staging-", dir=parent) as work:
            staged = Path(work) / "package"
            staged.mkdir(mode=0o700)
            if _tree_digest(source, copy_to=staged) != digest:
                raise ValueError(f"Package changed while saving revision: {mod.id}")
            _load_package(staged, mod.id)
            staged.rename(destination)
            _sync_directory(parent)
        return digest
