"""Inspect local release bundles and mod archives before an update."""

from __future__ import annotations

from contextlib import nullcontext
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import stat
import tempfile
import zipfile
import zlib

import core
from packs import compute_mod_content_sha256
from verify import sha256_file, verify_win64_dll


_LOADER = "loader/main.py"
_RUNTIME = "runtime/version.dll"
_RECEIPT = "SHA256SUMS"
_MOD_FOLDER_MARKERS = ("mod.json", "mod.toml", core.CHAINLOAD_MANIFEST_FILENAME, core.PKG_META_FILENAME)
_MAX_FILES = 8192
_MAX_BYTES = 2 << 30
_MAX_ARCHIVES = 128
_VERSION = re.compile(r"CLI and Desktop GUI entry point \(v([^\s()]{1,32})\)")
_NUMERIC_VERSION = re.compile(r"v?(\d{1,9}(?:\.\d{1,9}){0,3})", re.ASCII)
_WINDOWS_DEVICES = {"CON", "AUX", "NUL", "PRN"} | {
    f"{kind}{number}" for kind in ("COM", "LPT") for number in "123456789¹²³"
}


def default_downloads_dir() -> Path:
    configured = os.environ.get("XDG_DOWNLOAD_DIR", "")
    if not configured and os.name != "nt":
        settings = Path(os.environ.get("XDG_CONFIG_HOME", Path.home() / ".config")) / "user-dirs.dirs"
        try:
            with settings.open("rb") as stream:
                match = re.search(rb'^XDG_DOWNLOAD_DIR="([^"\r\n]*)"$', stream.read(65536), re.MULTILINE)
                if match:
                    configured = os.fsdecode(match[1])
        except OSError:
            pass
    if configured:
        candidate = Path(configured.replace("$HOME", str(Path.home()), 1)).expanduser()
        if candidate.is_absolute():
            return candidate
    return Path.home() / "Downloads"


def _safe_member(name: str) -> PurePosixPath:
    rel = core._safe_relpath(name)
    if rel.as_posix() != name or any(
        part.endswith((".", " ")) or any(ord(char) < 32 or char in '<>"|?*' for char in part) or
        part.split(".", 1)[0].upper() in _WINDOWS_DEVICES
        for part in rel.parts
    ):
        raise ValueError(f"Unsafe bundle path {name!r}")
    return rel


def _zip_entries(archive: zipfile.ZipFile) -> dict[str, zipfile.ZipInfo]:
    infos = archive.infolist()
    if not infos or len(infos) > _MAX_FILES or sum(info.file_size for info in infos) > _MAX_BYTES:
        raise ValueError("ZIP exceeds update preview file or size limits")
    entries: dict[str, zipfile.ZipInfo] = {}
    paths: dict[str, str] = {}
    for info in infos:
        if info.orig_filename != info.filename:
            raise ValueError("Unsafe ZIP member name")
        kind = stat.S_IFMT(info.external_attr >> 16)
        if kind not in (0, stat.S_IFDIR if info.is_dir() else stat.S_IFREG):
            raise ValueError(f"Special file rejected in ZIP ({info.filename!r})")
        rel = _safe_member(info.filename[:-1] if info.is_dir() else info.filename)
        for item in (rel, *rel.parents[:-1]):
            name = item.as_posix()
            previous = paths.setdefault(name.casefold(), name)
            if previous != name:
                raise ValueError(f"Case-colliding paths in ZIP ({name!r}, {previous!r})")
        if not info.is_dir():
            if rel.as_posix() in entries:
                raise ValueError(f"Duplicate ZIP member ({info.filename!r})")
            _check_preview_file_size(rel, info.file_size)
            entries[rel.as_posix()] = info
    if any(parent.as_posix() in entries for name in paths.values() for parent in PurePosixPath(name).parents):
        raise ValueError("ZIP reuses a file path as a directory")
    return entries


def _directory_member(root: Path, name: str) -> Path:
    path = root
    for part in _safe_member(name).parts:
        path = path / part
        if path.is_symlink():
            raise ValueError(f"Symlink rejected in update source ({name!r})")
    if not path.is_file():
        raise ValueError(f"Missing or non-regular file in update source ({name!r})")
    return path


def _validate_directory_receipt(root: Path) -> dict[str, str]:
    receipt = root / _RECEIPT
    if not (receipt.exists() or receipt.is_symlink()):
        return {}
    if _directory_member(root, _RECEIPT).stat().st_size > (2 << 20):
        raise ValueError("SHA256SUMS is too large")
    sums = core.read_checksums(receipt)
    if not sums or len(sums) > _MAX_FILES:
        raise ValueError("SHA256SUMS has an invalid entry count")
    paths = {name: _directory_member(root, name) for name in sums}
    if sum(path.stat().st_size for path in paths.values()) > _MAX_BYTES:
        raise ValueError("Listed update files exceed the preview size limit")
    for name, path in paths.items():
        if sha256_file(path) != sums[name]:
            raise ValueError(f"Checksum mismatch for {name}")
    return sums


def _stage_bundle(archive: zipfile.ZipFile, entries: dict[str, zipfile.ZipInfo], root: Path) -> None:
    receipt_info = entries.get(_RECEIPT)
    if receipt_info is None or receipt_info.file_size > (2 << 20):
        raise ValueError("Bundle ZIP requires a bounded SHA256SUMS manifest")
    (root / _RECEIPT).write_bytes(archive.read(receipt_info))
    sums = core.read_checksums(root / _RECEIPT)
    if set(sums) != entries.keys() - {_RECEIPT}:
        raise ValueError("Bundle checksums must cover every payload file")
    for name, expected in sums.items():
        digest = hashlib.sha256()
        copy = name == _RUNTIME or name.startswith("mods/") or _is_loader_source(name)
        target = root / name
        if copy:
            target.parent.mkdir(parents=True, exist_ok=True)
        with archive.open(entries[name]) as stream, (target.open("wb") if copy else nullcontext()) as out:
            for chunk in iter(lambda: stream.read(1 << 20), b""):
                digest.update(chunk)
                if out is not None:
                    out.write(chunk)
        if digest.hexdigest() != expected:
            raise ValueError(f"Checksum mismatch for {name}")


def _check_preview_file_size(rel: PurePosixPath, size: int) -> None:
    if ((rel.name in ("mod.json", core.PKG_META_FILENAME) or _is_loader_source(rel.as_posix())) and size > (2 << 20) or
            rel.suffix.lower() == ".dll" and size > (128 << 20)):
        raise ValueError(f"Update file exceeds preview size limit ({rel.as_posix()})")


def _is_loader_source(name: str) -> bool:
    return name.startswith("loader/") and name.count("/") == 1 and name.endswith(".py")


def _loader_source_hashes(loader: Path) -> dict[str, str]:
    scripts = sorted(loader.glob("*.py"))
    if len(scripts) > _MAX_FILES:
        raise ValueError("Loader source file count exceeds the preview limit")
    hashes = {}
    for script in scripts:
        rel = PurePosixPath("loader", script.name)
        path = _directory_member(loader, script.name)
        _check_preview_file_size(rel, path.stat().st_size)
        hashes[script.name] = sha256_file(path)
    return hashes


def _mod_files(root: Path) -> set[str]:
    names: set[str] = set()
    files: set[str] = set()
    size = 0
    for directory, dirs, children in os.walk(root, followlinks=False):
        for name in [*dirs, *children]:
            item = Path(directory) / name
            rel = _safe_member(item.relative_to(root).as_posix())
            info = item.lstat()
            folded = rel.as_posix().casefold()
            if folded in names:
                raise ValueError(f"Case-colliding paths in mods folder ({rel.as_posix()!r})")
            names.add(folded)
            if stat.S_ISREG(info.st_mode):
                _check_preview_file_size(rel, info.st_size)
                size += info.st_size
                if "__pycache__" not in rel.parts:
                    files.add(rel.as_posix())
            elif not stat.S_ISDIR(info.st_mode):
                raise ValueError(f"Symlink or special file rejected in mods folder ({rel.as_posix()!r})")
            if len(names) > _MAX_FILES or size > _MAX_BYTES:
                raise ValueError("Mods folder exceeds preview file or size limits")
    return files


def _candidate_mods(root: Path) -> tuple[list[core.ModPackage], set[str]]:
    if root.is_symlink() or (root.exists() and not root.is_dir()):
        raise ValueError("The candidate mod folder is not a regular directory")
    if not root.exists():
        return [], set()
    files = _mod_files(root)
    mods = []
    for child in sorted(root.iterdir()):
        if child.is_symlink():
            raise ValueError(f"Symlink rejected in mod folder ({child.name!r})")
        if not child.is_dir():
            continue
        manifest = child / "mod.json"
        metadata = child / core.PKG_META_FILENAME
        if manifest.is_file():
            _directory_member(child, manifest.name)
            mods.append(core.load_mod_manifest(child))
        elif metadata.is_file():
            _directory_member(child, metadata.name)
            mods.append(core.load_pkg_metadata(child))
    if len({mod.id for mod in mods}) != len(mods):
        raise ValueError("Several candidate packages have the same mod ID")
    return mods, files


def _standalone_folder_marker(source: Path) -> str | None:
    markers = {child.name.casefold(): child.name for child in source.iterdir()
               if child.name.casefold() in {"mod.json", "mod.toml"}}
    for name in _MOD_FOLDER_MARKERS:
        if name in markers:
            return markers[name]
        if os.path.lexists(source / name):
            return name
    if (os.path.lexists(source / core.HOST_DLL_NAME)
            and os.path.lexists(source / core._DTML_COMPANION_ROOT)):
        return core.HOST_DLL_NAME
    return None


def _wrapped_folder_marker(source: Path) -> str | None:
    children = source.iterdir()
    child = next(children, None)
    if child is None or next(children, None) is not None:
        return None
    info = child.lstat()
    if (not stat.S_ISDIR(info.st_mode)
            or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
            or (child / _LOADER).is_file() or (child / _RUNTIME).is_file()):
        return None
    marker = _standalone_folder_marker(child)
    return PurePosixPath(child.name, marker).as_posix() if marker is not None else None


def _version(text: str) -> tuple[int, ...] | None:
    match = _NUMERIC_VERSION.fullmatch(text)
    return tuple(int(item) for item in (match[1].split(".") + ["0"] * 4)[:4]) if match else None


def _loader_version(path: Path) -> str:
    with path.open("rb") as stream:
        match = _VERSION.search(stream.read(8192).decode("utf-8", errors="replace"))
    return match[1] if match else "unknown"


def _mod_lines(
    mods: list[core.ModPackage], installed: dict[str, core.ModPackage],
    game_dir: Path | None, loader_dir: Path,
) -> list[str]:
    if game_dir is not None:
        effective = {**installed, **{mod.id: mod for mod in mods}}
        build, report = core.inspect_mod_build_compatibility(game_dir, list(effective.values()), loader_dir)
        compatibility = {result.mod_id: result for result in report}
        lines = [f"Game build · {build}"]
    else:
        compatibility = {}
        lines = ["Select a game folder to check build compatibility."]
    for mod in mods:
        old = installed.get(mod.id)
        if old is None:
            summary = f"Not in library → {mod.version}"
        else:
            old_num, new_num = _version(old.version), _version(mod.version)
            if old.version == mod.version:
                same = compute_mod_content_sha256(old.root_dir) == compute_mod_content_sha256(mod.root_dir)
                change = "same content" if same else "different content"
            elif old_num is not None and new_num is not None and old_num != new_num:
                change = "newer" if new_num > old_num else "older"
            else:
                change = "different version"
            summary = f"{old.version} → {mod.version} ({change})"
        lines.append(f"{mod.name} ({mod.id}) · {summary}")
        if mod.id in compatibility:
            result = compatibility[mod.id]
            lines.append(f"  {result.status} · {result.detail}")
    return lines


def _bundle_lines(
    root: Path, installed: dict[str, core.ModPackage], kit_dir: Path, loader_dir: Path,
    game_dir: Path | None, checked: set[str],
) -> list[str]:
    source_loader = _directory_member(root, _LOADER)
    source_runtime = _directory_member(root, _RUNTIME)
    _check_preview_file_size(PurePosixPath(_RUNTIME), source_runtime.stat().st_size)
    verify_win64_dll(source_runtime)
    current_runtime = core.find_host_dll(kit_dir, loader_dir)
    if current_runtime is None:
        runtime = "No bundled runtime in current loader"
    elif sha256_file(current_runtime) == sha256_file(source_runtime):
        runtime = "Matches current bundled runtime"
    else:
        runtime = "Different from current bundled runtime"
    mods, files = _candidate_mods(root / "mods")
    source_hashes = _loader_source_hashes(source_loader.parent)
    same_loader = source_hashes == _loader_source_hashes(loader_dir)
    loader_change = "Python files match" if same_loader else "Python files differ"
    compared_files = {_RUNTIME} | {f"loader/{name}" for name in source_hashes} | {f"mods/{name}" for name in files}
    unchecked = compared_files - checked
    lines = [f"Checksums match for {len(checked)} files" if checked else "No bundle checksum manifest supplied"]
    if checked and unchecked:
        lines.append(f"{len(unchecked)} previewed files have no listed checksum.")
    return [
        *lines,
        f"Desktop loader · {_loader_version(loader_dir / 'main.py')} → {_loader_version(source_loader)} ({loader_change})",
        f"Runtime host · {runtime}",
        *_mod_lines(mods, installed, game_dir, loader_dir),
    ]


def _archive_lines(
    source: Path, installed: dict[str, core.ModPackage], kit_dir: Path,
    loader_dir: Path, game_dir: Path | None,
) -> list[str]:
    with (
        core.open_mod_archive_as_zip(source) as zip_source,
        tempfile.TemporaryDirectory(prefix="dt-update-preview-") as tmp,
    ):
        scratch = Path(tmp)
        with zipfile.ZipFile(zip_source, "r") as archive:
            entries = _zip_entries(archive)
            if source.suffix.lower() == ".zip" and (_LOADER in entries or _RUNTIME in entries):
                _stage_bundle(archive, entries, scratch)
                return _bundle_lines(scratch, installed, kit_dir, loader_dir, game_dir, set(entries) - {_RECEIPT})
        mod = core.import_mod_zip(zip_source, scratch, _source_name=source.name)
        return _imported_mod_lines(mod, installed, loader_dir, game_dir)


def _imported_mod_lines(
    mod: core.ModPackage, installed: dict[str, core.ModPackage], loader_dir: Path, game_dir: Path | None,
) -> list[str]:
    checked = (mod.root_dir / _RECEIPT).is_file()
    return [
        "Provided mod checksums checked" if checked else "No mod checksums supplied",
        *_mod_lines([mod], installed, game_dir, loader_dir),
    ]


def _folder_lines(
    source: Path, marker: str, installed: dict[str, core.ModPackage], loader_dir: Path, game_dir: Path | None,
    *, official_only: bool = False,
) -> list[str]:
    _directory_member(source, marker)
    with tempfile.TemporaryDirectory(prefix="dt-update-preview-") as tmp:
        mod = core.import_mod_source(source, Path(tmp))
        if official_only and mod.kind != "official":
            raise ValueError("The selected mods folder does not contain a standalone official mod")
        return _imported_mod_lines(mod, installed, loader_dir, game_dir)


def preview_updates(
    source: Path, kit_dir: Path, data_dir: Path, loader_dir: Path, game_dir: Path | None = None,
) -> str:
    source = source.expanduser()
    if source.is_symlink() or not source.exists():
        raise ValueError(f"Update source is missing or is a symlink ({source})")
    installed = {mod.id: mod for mod in core.discover_mods(kit_dir, data_dir)}
    lines = [f"Update preview · {source.name}"]
    if source.is_dir() and ((source / _LOADER).is_file() or (source / _RUNTIME).is_file()):
        sums = _validate_directory_receipt(source)
        lines.extend(_bundle_lines(source, installed, kit_dir, loader_dir, game_dir, set(sums)))
    elif source.is_dir() and (marker := _standalone_folder_marker(source)) is not None:
        lines.extend(_folder_lines(source, marker, installed, loader_dir, game_dir))
    elif source.is_dir() and (source.name.lower() == "mods" or (source / "mods").is_dir()):
        root = source if source.name.lower() == "mods" else source / "mods"
        mods, _ = _candidate_mods(root)
        if mods:
            for mod in mods:
                checked = len(_validate_directory_receipt(mod.root_dir))
                lines.append(f"{mod.id} · Checksums match for {checked} files" if checked
                             else f"{mod.id} · No mod checksums supplied")
            lines.extend(_mod_lines(mods, installed, game_dir, loader_dir))
        else:
            marker = _wrapped_folder_marker(root)
            if marker is None or PurePosixPath(marker).name.casefold() != "mod.toml":
                raise ValueError("No mod packages found in the selected mods folder")
            child = root / PurePosixPath(marker).parent
            lines.extend(_folder_lines(child, PurePosixPath(marker).name, installed, loader_dir, game_dir, official_only=True))
    elif source.is_dir():
        suffixes = {".zip"}
        if core.can_import_direct_archives():
            suffixes.update(core.DIRECT_ARCHIVE_SUFFIXES)
        archives = sorted(path for path in source.iterdir() if path.suffix.lower() in suffixes and
                          path.is_file() and not path.is_symlink())
        if len(archives) > _MAX_ARCHIVES:
            raise ValueError("Too many archives in this folder. Select a smaller folder or one archive.")
        if sum(path.stat().st_size for path in archives) > _MAX_BYTES:
            raise ValueError("Archives in this folder exceed the preview size limit. Select one archive.")
        if not archives:
            marker = _wrapped_folder_marker(source)
            if marker is None:
                raise ValueError("No completed supported archives found in the selected folder")
            lines.extend(_folder_lines(source, marker, installed, loader_dir, game_dir))
        for archive in archives:
            lines.extend(("", archive.name))
            try:
                lines.extend(_archive_lines(archive, installed, kit_dir, loader_dir, game_dir))
            except (KeyError, OSError, ValueError, RuntimeError, EOFError, zipfile.BadZipFile, zipfile.LargeZipFile, zlib.error) as err:
                lines.append(f"Unavailable · {err}")
    elif source.is_file() and source.suffix.lower() in ({".zip"} | core.DIRECT_ARCHIVE_SUFFIXES):
        try:
            lines.extend(_archive_lines(source, installed, kit_dir, loader_dir, game_dir))
        except (KeyError, RuntimeError, EOFError, zipfile.BadZipFile, zipfile.LargeZipFile, zlib.error) as err:
            raise ValueError(f"Cannot preview {source.name} ({err})") from err
    else:
        raise ValueError("Select a bundle ZIP, mod archive, or folder")
    lines.extend(("", "Preview only. The loader, library, and game are unchanged."))
    return "\n".join(lines)
