"""Recoverable removal and restoration for desktop mod libraries."""

from __future__ import annotations

from collections.abc import Callable, Iterator, Sequence
from contextlib import contextmanager
from dataclasses import dataclass
from datetime import datetime
import json
import os
from pathlib import Path
import stat
import tempfile
from typing import Literal

import core
from deployment_journal import _sync_directory


ARCHIVED_MODS_DIR_NAME = "archived-mods"
MOD_INBOX_DIR_NAME = "inbox"
_INBOX_FILE_SUFFIXES = core.DIRECT_ARCHIVE_SUFFIXES | {".zip", ".dll"}
_KIT_ARCHIVE_COPY_PREFIX = "kit-copy-"


@dataclass(frozen=True)
class RemovalImpact:
    enabled_dependents: tuple[core.ModPackage, ...]
    affected_profiles: tuple[str, ...]
    is_deployed: bool


@dataclass(frozen=True)
class ArchivedMod:
    mod: core.ModPackage
    source: str
    library_root: Path

    @property
    def label(self) -> str:
        group = self.mod.root_dir.parent.name
        return f"{self.mod.name} v{self.mod.version} · {self.source} · {group} / {self.mod.root_dir.name}"


@dataclass(frozen=True)
class ArchiveRestoreToken:
    archived: tuple[Path, str]
    displaced: tuple[tuple[Path, str], ...]


@dataclass(frozen=True)
class ArchiveCopyResult:
    copied: int
    already_present: int


@dataclass(frozen=True)
class InboxImportResult:
    package: core.ModPackage
    status: Literal["imported", "unchanged", "archived"]


@dataclass(frozen=True)
class InboxReplacementToken:
    mod_id: str
    incoming_sha256: str
    current: tuple[Path, str]
    imported: tuple[tuple[Path, str], ...]


class InboxReplacementRequired(ValueError):
    def __init__(
        self, current: core.ModPackage, incoming: core.ModPackage, replacement_token: InboxReplacementToken,
    ):
        self.current = current
        self.incoming = incoming
        self.replacement_token = replacement_token
        super().__init__(
            f"The library has a different copy of {current.id} (v{current.version}). "
            f"Approve replacing it with the inbox copy (v{incoming.version})."
        )


def mod_inbox_path(data_dir: Path) -> Path:
    """Return the Mod Inbox path without creating it."""
    return data_dir.expanduser().absolute() / MOD_INBOX_DIR_NAME


def _inbox_directory(data_dir: Path, *, create: bool) -> Path | None:
    inbox = mod_inbox_path(data_dir)
    for path in (inbox.parent, inbox):
        try:
            info = core._local_source_info(path)
        except FileNotFoundError:
            if not create:
                return None
            path.mkdir(parents=True, exist_ok=True)
            info = core._local_source_info(path)
        if not stat.S_ISDIR(info.st_mode):
            raise ValueError(f"The Mod Inbox requires an ordinary directory: {path}")
    return inbox


def _inbox_entry_info(path: Path) -> os.stat_result:
    name = core._local_source_name(path.name)
    info = core._local_source_info(path)
    if name.startswith(".") or name.lower().endswith(".dtpack.zip"):
        raise ValueError(f"Not an individual Mod Inbox entry: {name}")
    if not stat.S_ISDIR(info.st_mode) and path.suffix.lower() not in _INBOX_FILE_SUFFIXES:
        raise ValueError(f"The Mod Inbox supports individual mod archives, extracted folders and DLLs: {name}")
    return info


def list_inbox_entries(data_dir: Path, *, create: bool = False) -> tuple[Path, ...]:
    """List top-level Mod Inbox entries without opening package contents."""
    inbox = _inbox_directory(data_dir, create=create)
    if inbox is None:
        return ()
    paths = []
    for entry in sorted(inbox.iterdir(), key=lambda path: (path.name.casefold(), path.name)):
        try:
            _inbox_entry_info(entry)
        except (OSError, ValueError):
            continue
        paths.append(entry)
    return tuple(paths)


@contextmanager
def _inbox_source(path: Path, info: os.stat_result) -> Iterator[Path]:
    if not stat.S_ISREG(info.st_mode) or path.suffix.lower() != ".zip":
        yield path
        return
    from revisions import unchanged_file_info

    # Ordinary ZIPs need a stable private copy for classification and DLL approval.
    if info.st_size > core.MAX_IMPORT_BYTES + (16 << 20):
        raise ValueError(f"Inbox ZIP exceeds the import size limit: {path.name}")
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    with tempfile.TemporaryDirectory(prefix="dirttown-inbox-") as temp:
        snapshot = Path(temp) / path.name
        with os.fdopen(os.open(path, flags), "rb") as source, snapshot.open("xb") as output:
            opened = os.fstat(source.fileno())
            if (not unchanged_file_info(info, opened, path_to_descriptor=True)
                    or not unchanged_file_info(info, core._local_source_info(path))):
                raise ValueError(f"Inbox file changed while opening: {path.name}")
            remaining = info.st_size
            while remaining:
                chunk = source.read(min(remaining, 1 << 20))
                if not chunk:
                    break
                output.write(chunk)
                remaining -= len(chunk)
            if (remaining or source.read(1) or not unchanged_file_info(opened, os.fstat(source.fileno()))
                    or not unchanged_file_info(info, core._local_source_info(path))):
                raise ValueError(f"Inbox file changed while reading: {path.name}")
        yield snapshot


def import_inbox_entry(
    kit_dir: Path,
    data_dir: Path,
    name: str,
    *,
    confirm_dlls: Callable[[list[core.UntrustedDllEntry], bool], bool],
    replace_existing: bool = False,
    expected_replacement: InboxReplacementToken | None = None,
) -> InboxImportResult:
    """Review one inbox entry with the common importer and keep its source intact."""
    if not isinstance(name, str) or name in (".", ".."):
        raise ValueError("Choose a single filename from the Mod Inbox.")
    core._local_source_name(name)
    if not callable(confirm_dlls):
        raise ValueError("The Mod Inbox requires an explicit DLL trust callback.")
    inbox = _inbox_directory(data_dir, create=False)
    if inbox is None:
        raise ValueError("The Mod Inbox does not exist yet.")
    entry = inbox / name
    try:
        info = _inbox_entry_info(entry)
    except FileNotFoundError as error:
        raise ValueError(f"The Mod Inbox entry no longer exists: {name}") from error
    data_dir = inbox.parent.resolve()
    status: Literal["imported", "unchanged", "archived"] = "imported"

    def commit(
        package: core.ModPackage, destination: Path, install: Callable[[], core.ModPackage],
    ) -> core.ModPackage:
        nonlocal status
        result = _install_from_inbox(
            package, destination, install, kit_dir, data_dir, replace_existing, expected_replacement,
        )
        status = result.status
        return result.package

    with _inbox_source(entry, info) as source:
        package = core.import_mod_source(source, data_dir, confirm_dlls=confirm_dlls, _commit_inbox=commit)
    return InboxImportResult(package, status)


def _install_from_inbox(
    staged: core.ModPackage, destination: Path, install: Callable[[], core.ModPackage],
    kit_dir: Path, data_dir: Path, replace_existing: bool, expected_replacement: InboxReplacementToken | None,
) -> InboxImportResult:
    from revisions import package_tree_sha256

    digest = package_tree_sha256(staged.root_dir)
    current = next((mod for mod in core.discover_mods(kit_dir, data_dir) if mod.id == staged.id), None)
    current_digest = package_tree_sha256(current.root_dir) if current is not None else ""
    if current is not None and current_digest == digest:
        return InboxImportResult(current, "unchanged")
    for entry in list_archived(kit_dir, data_dir):
        if entry.mod.id == staged.id and package_tree_sha256(entry.mod.root_dir) == digest:
            return InboxImportResult(entry.mod, "archived")
    imported = _matching_copies({destination.parent: "Imported"}, staged.id)
    if (destination.exists() or destination.is_symlink()) and not any(
        mod.root_dir == destination for mod in imported
    ):
        raise ValueError(f"The import destination is not a valid library package: {destination}")
    if current is not None and (not replace_existing or expected_replacement is not None):
        token = InboxReplacementToken(
            staged.id, digest, (current.root_dir, current_digest),
            tuple((mod.root_dir, current_digest if mod.root_dir == current.root_dir
                   else package_tree_sha256(mod.root_dir)) for mod in imported),
        )
        if token != expected_replacement:
            raise InboxReplacementRequired(current, staged, token)
    elif current is None and expected_replacement is not None:
        raise ValueError("The inbox package or its current copy changed. Select the inbox entry to review it again.")
    # Alternate imported directory names can shadow the canonical destination.
    alternates = [mod.root_dir for mod in imported if mod.root_dir != destination]
    with _move_all(_archive_moves(alternates)):
        return InboxImportResult(install(), "imported")


def _is_deployed(game_dir: Path | None, mod_id: str) -> bool:
    if game_dir is None:
        return False
    path = game_dir / core.STATE_FILENAME
    if not path.is_file() or path.is_symlink():
        return False
    try:
        state = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    fields = ("enabled_mods", "enabled_non_native", "managed_mods", "managed_native_mods")
    return isinstance(state, dict) and any(
        isinstance(ids, list) and mod_id in ids for ids in (state.get(field) for field in fields)
    )


def inspect_removal(
    kit_dir: Path, data_dir: Path, mod_id: str, enabled_ids: set[str], game_dir: Path | None,
) -> RemovalImpact:
    mods = core.discover_mods(kit_dir, data_dir)
    affected_ids = {mod_id}
    while True:
        next_ids = affected_ids | {mod.id for mod in mods if affected_ids.intersection(mod.requires)}
        if next_ids == affected_ids:
            break
        affected_ids = next_ids
    dependents = tuple(mod for mod in mods if mod.id != mod_id and mod.id in affected_ids & enabled_ids)
    profiles = tuple(
        name for name, profile in core.load_profiles(data_dir).items()
        if affected_ids.intersection(profile["enabled_ids"])
    )
    return RemovalImpact(dependents, profiles, _is_deployed(game_dir, mod_id))


def removal_message(name: str, impact: RemovalImpact) -> str:
    lines = [f"Move every copy of {name} to Archived Mods and remove it from the current selection?"]
    if impact.enabled_dependents:
        dependents = ", ".join(mod.name for mod in impact.enabled_dependents)
        lines.append(f"Also unchecked because they require it: {dependents}.")
    if impact.affected_profiles:
        profiles = ", ".join(impact.affected_profiles)
        lines.append(f"Saved profiles that need this mod: {profiles}. Their saved choices are preserved.")
    if impact.is_deployed:
        lines.append("Close Dirt Town, then use Apply to Steam to update the loader-managed installation.")
    return "\n\n".join(lines)


def replacement_message(current: core.ModPackage, archived: ArchivedMod) -> str:
    return (
        f"The library already has {current.name} v{current.version}.\n\n"
        f"Restore {archived.mod.name} v{archived.mod.version} ({archived.source}) "
        "unchecked and move the current copies to the archive?"
    )


def deployment_selection_stamp(game_dir: Path | None) -> str:
    """Identify the deployment whose stale in-game choices predate a restore."""
    if game_dir is None:
        return ""
    config = game_dir / core.CONFIG_FILENAME
    if config.is_symlink() or not config.is_file():
        return ""
    try:
        stat = config.stat()
    except OSError:
        return ""
    return f"{stat.st_dev}:{stat.st_ino}:{stat.st_mtime_ns}:{stat.st_ctime_ns}"


def _archive_root(library_root: Path) -> Path:
    archive = library_root.parent.resolve() / ARCHIVED_MODS_DIR_NAME
    if archive.is_symlink() or (archive.exists() and archive.resolve() != archive):
        raise ValueError(f"Archive directory must be a local folder: {archive}")
    return archive


def _locations(kit_dir: Path, data_dir: Path) -> dict[Path, str]:
    locations = {kit_dir.expanduser().resolve() / "mods": "Bundled", data_dir.expanduser().resolve() / "mods": "Imported"}
    for root in locations:
        archive = _archive_root(root)
        if (root.parent / "dirttown.exe").is_file():
            raise ValueError("Open the loader and its library from a folder separate from the Dirt Town installation.")
        if any(archive.is_relative_to(other) for other in locations):
            raise ValueError("The archive must be outside every mod library directory.")
    return locations


def list_archived(kit_dir: Path, data_dir: Path) -> list[ArchivedMod]:
    found = []
    for root, source in _locations(kit_dir, data_dir).items():
        archive = _archive_root(root)
        if archive.is_dir():
            for group in sorted(archive.iterdir(), reverse=True):
                for mod in core.iter_mod_packages(group):
                    if mod.root_dir.parent == group:
                        is_kit_copy = source == "Imported" and group.name.startswith(_KIT_ARCHIVE_COPY_PREFIX)
                        label = "Previous Kit" if is_kit_copy else source
                        found.append(ArchivedMod(mod, label, root))
    return sorted(found, key=lambda entry: (entry.mod.name.casefold(), entry.mod.id, entry.label))


def _kit_archive_packages(archive: Path) -> Iterator[Path]:
    for group in sorted(archive.iterdir()):
        if group.name.startswith(".") or not stat.S_ISDIR(core._local_source_info(group).st_mode):
            continue
        for package in sorted(group.iterdir()):
            if not stat.S_ISDIR(core._local_source_info(package).st_mode):
                continue
            for name in ("mod.json", core.PKG_META_FILENAME):
                marker = package / name
                try:
                    core._local_source_info(marker)
                except FileNotFoundError:
                    continue
                yield package
                break


def copy_archives_from_kit(source_kit: Path, data_dir: Path) -> ArchiveCopyResult:
    """Copy validated archive history into durable loader data for a kit upgrade."""
    from revisions import package_tree_sha256

    source_kit = core.expand_windows_short_path(Path(os.path.abspath(source_kit.expanduser())))
    if not stat.S_ISDIR(core._local_source_info(source_kit).st_mode):
        raise ValueError(f"Choose a local mod loader kit folder: {source_kit}")
    if source_kit.resolve() != source_kit or (source_kit / "dirttown.exe").is_file():
        raise ValueError(f"Choose a mod loader kit folder separate from the game: {source_kit}")
    source_archive = source_kit / ARCHIVED_MODS_DIR_NAME
    try:
        archive_info = core._local_source_info(source_archive)
    except FileNotFoundError:
        return ArchiveCopyResult(0, 0)
    if not stat.S_ISDIR(archive_info.st_mode):
        raise ValueError(f"Expected a local archive folder: {source_archive}")

    sources = tuple(_kit_archive_packages(source_archive))
    if not sources:
        return ArchiveCopyResult(0, 0)
    data_dir = data_dir.expanduser().resolve()
    archive = _archive_root(data_dir / "mods")
    if (data_dir / "dirttown.exe").is_file():
        raise ValueError("Choose a loader data directory outside the game.")
    if source_archive == archive:
        return ArchiveCopyResult(0, len(sources))
    if source_archive.is_relative_to(archive) or archive.is_relative_to(source_archive):
        raise ValueError("The source and destination archives must be separate directories.")

    with core.operation_lock(data_dir):
        existing = {package_tree_sha256(item.mod.root_dir) for item in list_archived(data_dir, data_dir)}
        additions = {}
        for source in sources:
            digest = package_tree_sha256(source)
            if digest not in existing:
                additions.setdefault(digest, source)
        if not additions:
            return ArchiveCopyResult(0, len(sources))

        archive.mkdir(exist_ok=True)
        if not stat.S_ISDIR(core._local_source_info(archive).st_mode):
            raise ValueError(f"Expected a local archive folder: {archive}")
        with tempfile.TemporaryDirectory(prefix=".carry-", dir=archive) as work:
            moves = []
            for digest, source in additions.items():
                group = Path(work) / digest
                staged = group / core._local_source_name(source.name)
                staged.mkdir(parents=True)
                if package_tree_sha256(source, copy_to=staged) != digest:
                    raise ValueError(f"Archived package changed while copying: {source}")
                load = core.load_mod_manifest if (staged / "mod.json").is_file() else core.load_pkg_metadata
                try:
                    load(staged)
                except (KeyError, TypeError, AttributeError, RecursionError) as error:
                    raise ValueError(f"Invalid archived package: {source}: {error}") from error
                _sync_directory(group)
                name = f"{_KIT_ARCHIVE_COPY_PREFIX}{digest}"
                target = archive / name
                suffix = 2
                # Restoring a package can leave its original archive group behind.
                while os.path.lexists(target):
                    target = archive / f"{name}-{suffix}"
                    suffix += 1
                moves.append((group, target))
            with _move_all(moves):
                _sync_directory(archive)
        return ArchiveCopyResult(len(additions), len(sources) - len(additions))


def _matching_copies(locations: dict[Path, str], mod_id: str) -> list[core.ModPackage]:
    return [
        mod for root in locations for mod in core.iter_mod_packages(root)
        if mod.id == mod_id and mod.root_dir.parent == root
    ]


def _archive_moves(sources: Sequence[Path]) -> list[tuple[Path, Path]]:
    groups: dict[Path, Path] = {}
    moves = []
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    for source in sources:
        root = source.parent
        if root not in groups:
            archive = _archive_root(root)
            archive.mkdir(exist_ok=True)
            groups[root] = Path(tempfile.mkdtemp(prefix=f"{stamp}-", dir=archive))
        moves.append((source, groups[root] / source.name))
    return moves


@contextmanager
def _move_all(moves: Sequence[tuple[Path, Path]]) -> Iterator[None]:
    completed = []
    try:
        for source, target in moves:
            if target.exists() or target.is_symlink():
                raise ValueError(f"Another item already occupies {target}. Move it first.")
            source.rename(target)
            completed.append((source, target))
        yield
    except BaseException as error:
        failed = []
        for source, target in reversed(completed):
            try:
                if source.exists() or source.is_symlink():
                    raise OSError(f"Another item already occupies {source}")
                target.rename(source)
            except OSError:
                failed.append(str(target))
        if failed:
            raise ValueError(f"{error}\nSome copies still need recovery from: {', '.join(failed)}") from error
        raise


def install_imported_package(staged: core.ModPackage, destination: Path) -> core.ModPackage:
    """Install a staged import and archive its previous directory under the caller's operation lock."""
    if destination.is_symlink():
        raise ValueError(f"Mod destination must not be a symlink: {destination}")
    moves = []
    if destination.exists():
        if not destination.is_dir():
            raise ValueError(f"Mod destination must be a directory: {destination}")
        moves = _archive_moves([destination])
    with _move_all([*moves, (staged.root_dir, destination)]):
        load = core.load_mod_manifest if staged.is_native else core.load_pkg_metadata
        return load(destination)


def archive_mod(kit_dir: Path, data_dir: Path, mod_id: str) -> None:
    with core.operation_lock(data_dir):
        locations = _locations(kit_dir, data_dir)
        copies = _matching_copies(locations, mod_id)
        if not copies:
            raise ValueError(f"Mod {mod_id!r} is no longer in the library.")
        with _move_all(_archive_moves([mod.root_dir for mod in copies])):
            pass


def _current_archive(kit_dir: Path, data_dir: Path, entry: ArchivedMod) -> ArchivedMod:
    archived = next(
        (item for item in list_archived(kit_dir, data_dir)
         if item.mod.root_dir == entry.mod.root_dir and item.mod.id == entry.mod.id
         and item.mod.version == entry.mod.version),
        None,
    )
    if archived is None:
        raise ValueError("This copy is no longer in Archived Mods. Reopen the archive to refresh it.")
    return archived


def _archive_restore_token(archived: ArchivedMod, copies: Sequence[core.ModPackage]) -> ArchiveRestoreToken:
    from revisions import package_tree_sha256

    source = archived.mod.root_dir
    return ArchiveRestoreToken(
        (source, package_tree_sha256(source)),
        tuple((mod.root_dir, package_tree_sha256(mod.root_dir)) for mod in copies),
    )


def preview_archive_restore(
    kit_dir: Path, data_dir: Path, entry: ArchivedMod,
) -> tuple[core.ModPackage | None, ArchiveRestoreToken]:
    """Capture the selected archive and every copy that confirmation would displace."""
    with core.operation_lock(data_dir):
        archived = _current_archive(kit_dir, data_dir, entry)
        copies = _matching_copies(_locations(kit_dir, data_dir), entry.mod.id)
        # Imported copies and later directory names take precedence in discover_mods().
        return (copies[-1] if copies else None), _archive_restore_token(archived, copies)


def restore_archived(
    kit_dir: Path, data_dir: Path, entry: ArchivedMod, *, replace: bool = False,
    expected_replacement: ArchiveRestoreToken | None = None,
) -> core.ModPackage:
    mod_id = entry.mod.id
    with core.operation_lock(data_dir):
        archived = _current_archive(kit_dir, data_dir, entry)
        locations = _locations(kit_dir, data_dir)
        copies = _matching_copies(locations, mod_id)
        if expected_replacement is not None and expected_replacement != _archive_restore_token(archived, copies):
            raise ValueError("The archive or library copies changed. Reopen Archived Mods to review the restore again.")
        if copies and not replace:
            raise ValueError(f"A copy of {mod_id!r} is already in the library.")
        root = archived.library_root
        if root.is_symlink() or (root.exists() and root.resolve() != root):
            raise ValueError(f"Mod library directory must be a local folder: {root}")
        root.mkdir(exist_ok=True)
        source = archived.mod.root_dir
        target = root / source.name
        if (target.exists() or target.is_symlink()) and not any(mod.root_dir == target for mod in copies):
            raise ValueError(f"Another item already occupies {target}. Move it first.")
        moves = _archive_moves([mod.root_dir for mod in copies])
        with _move_all([*moves, (source, target)]):
            load = core.load_mod_manifest if archived.mod.is_native else core.load_pkg_metadata
            return load(target)
