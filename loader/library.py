"""Recoverable removal and restoration for desktop mod libraries."""

from __future__ import annotations

from collections.abc import Iterator, Sequence
from contextlib import contextmanager
from dataclasses import dataclass
from datetime import datetime
import json
from pathlib import Path
import tempfile

import core


ARCHIVED_MODS_DIR_NAME = "archived-mods"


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
                        found.append(ArchivedMod(mod, source, root))
    return sorted(found, key=lambda entry: (entry.mod.name.casefold(), entry.mod.id, entry.label))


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


def restore_archived(
    kit_dir: Path, data_dir: Path, entry: ArchivedMod, *, replace: bool = False,
) -> core.ModPackage:
    mod_id = entry.mod.id
    with core.operation_lock(data_dir):
        locations = _locations(kit_dir, data_dir)
        archived = next(
            (item for item in list_archived(kit_dir, data_dir)
             if item.mod.root_dir == entry.mod.root_dir and item.mod.id == mod_id
             and item.mod.version == entry.mod.version),
            None,
        )
        if archived is None:
            raise ValueError("This copy is no longer in Archived Mods. Reopen the archive to refresh it.")
        copies = _matching_copies(locations, mod_id)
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
