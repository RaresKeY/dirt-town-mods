"""Convert a local 7-Zip or RAR package to a ZIP inside the loader's sandbox."""

from __future__ import annotations

import ctypes
import os
import resource
import stat
import sys
import zipfile
from contextlib import contextmanager
from dataclasses import dataclass


_FORMATS = {
    ".7z": ((b"7z\xbc\xaf\x27\x1c", 0xE0000, "archive_read_support_format_7zip"),),
    ".rar": (
        (b"Rar!\x1a\x07\x00", 0xD0000, "archive_read_support_format_rar"),
        (b"Rar!\x1a\x07\x01\x00", 0x100000, "archive_read_support_format_rar5"),
    ),
}
_OK = 0
_EOF = 1
_MIN_LIBARCHIVE = 3008011
_MAX_NAME_BYTES = 4096
_COPY_BLOCK_BYTES = 1 << 20


@dataclass
class _PathEntry:
    spelling: str
    children: dict[str, _PathEntry] | None
    declared: bool = False


def _load_library() -> ctypes.CDLL:
    library = ctypes.CDLL("libarchive.so.13")
    library.archive_version_number.argtypes = ()
    library.archive_version_number.restype = ctypes.c_int
    if library.archive_version_number() < _MIN_LIBARCHIVE:
        raise ValueError("Direct archive import requires libarchive 3.8.11 or newer.")

    pointer = ctypes.c_void_p
    integer = ctypes.c_int
    size = ctypes.c_size_t
    offset = ctypes.c_int64
    string = ctypes.c_char_p
    ref = ctypes.POINTER
    signatures = (
        ("archive_read_new", pointer, ()),
        ("archive_read_support_filter_none", integer, (pointer,)),
        ("archive_read_support_format_7zip", integer, (pointer,)),
        ("archive_read_support_format_rar", integer, (pointer,)),
        ("archive_read_support_format_rar5", integer, (pointer,)),
        ("archive_read_open_fd", integer, (pointer, integer, size)),
        ("archive_read_next_header", integer, (pointer, ref(pointer))),
        ("archive_read_data_block", integer, (pointer, ref(pointer), ref(size), ref(offset))),
        ("archive_read_data_skip", integer, (pointer,)),
        ("archive_read_has_encrypted_entries", integer, (pointer,)),
        ("archive_read_close", integer, (pointer,)),
        ("archive_read_free", integer, (pointer,)),
        ("archive_format", integer, (pointer,)),
        ("archive_error_string", string, (pointer,)),
        ("archive_entry_pathname_utf8", string, (pointer,)),
        ("archive_entry_filetype", ctypes.c_uint, (pointer,)),
        ("archive_entry_filetype_is_set", integer, (pointer,)),
        ("archive_entry_size_is_set", integer, (pointer,)),
        ("archive_entry_size", offset, (pointer,)),
        ("archive_entry_hardlink_is_set", integer, (pointer,)),
        ("archive_entry_symlink", string, (pointer,)),
        ("archive_entry_is_encrypted", integer, (pointer,)),
        ("archive_entry_sparse_count", integer, (pointer,)),
    )
    for name, result, arguments in signatures:
        function = getattr(library, name)
        function.restype = result
        function.argtypes = arguments
    return library


def _require_ok(library: ctypes.CDLL, archive: int, status: int, action: str) -> None:
    if status != _OK:
        raw_detail = library.archive_error_string(archive) or b""
        detail = raw_detail[:256].decode("utf-8", "replace")
        detail = "".join(char if char.isprintable() else " " for char in detail)
        raise ValueError(f"Could not {action}: {detail or 'archive error'}.")


@contextmanager
def _reader(library: ctypes.CDLL, readers: tuple[str, ...]):
    archive = library.archive_read_new()
    if not archive:
        raise ValueError("Could not allocate an archive reader.")
    try:
        _require_ok(library, archive, library.archive_read_support_filter_none(archive), "initialize reader")
        for reader_name in readers:
            _require_ok(library, archive, getattr(library, reader_name)(archive), "initialize archive format")
        yield archive
    finally:
        library.archive_read_free(archive)


def _limit(kind: int, ceiling: int) -> None:
    soft, hard = resource.getrlimit(kind)
    bounded_soft = ceiling if soft == resource.RLIM_INFINITY else min(ceiling, soft)
    bounded_hard = ceiling if hard == resource.RLIM_INFINITY else min(ceiling, hard)
    resource.setrlimit(kind, (bounded_soft, bounded_hard))


def _member_name(library: ctypes.CDLL, entry: ctypes.c_void_p, directory: bool) -> str:
    raw = library.archive_entry_pathname_utf8(entry)
    if not raw or len(raw) > _MAX_NAME_BYTES:
        raise ValueError("Archive entry has an invalid UTF-8 path length.")
    name = raw.decode("utf-8")
    relative = name.removesuffix("/") if directory else name
    if (any(part in {"", ".", ".."} for part in relative.split("/"))
            or any(char in "\\:" or ord(char) < 32 or 127 <= ord(char) <= 159 for char in relative)):
        raise ValueError("Unsafe relative path in archive.")
    return relative + "/" if directory else relative


def _record_path(paths: dict[str, _PathEntry], name: str, directory: bool) -> None:
    *parents, leaf = name.removesuffix("/").split("/")
    for part in parents:
        key = part.casefold()
        parent = paths.get(key)
        if parent is None:
            parent = paths[key] = _PathEntry(part, {})
        if parent.spelling != part or parent.children is None:
            raise ValueError("Archive contains conflicting entry names.")
        paths = parent.children

    key = leaf.casefold()
    entry = paths.get(key)
    if entry is None:
        paths[key] = _PathEntry(leaf, {} if directory else None, declared=True)
    elif directory and entry.spelling == leaf and entry.children is not None and not entry.declared:
        entry.declared = True
    else:
        raise ValueError("Archive contains conflicting entry names.")


def _copy_member(library: ctypes.CDLL, archive: int, destination, declared: int) -> None:
    buffer = ctypes.c_void_p()
    size = ctypes.c_size_t()
    offset = ctypes.c_int64()
    written = 0
    while True:
        status = library.archive_read_data_block(
            archive, ctypes.byref(buffer), ctypes.byref(size), ctypes.byref(offset)
        )
        if status == _EOF:
            if size.value or offset.value != written or written != declared:
                raise ValueError("Archive entry size does not match its header.")
            return
        _require_ok(library, archive, status, "read archive data")
        # RAR5 can advance its decompressor without yielding a byte range.
        if not size.value:
            continue
        if offset.value != written or not buffer.value or size.value > declared - written:
            raise ValueError("Archive entry has noncontiguous or invalid data.")
        # A decompressor can return a block larger than its input read buffer.
        for position in range(0, size.value, _COPY_BLOCK_BYTES):
            count = min(_COPY_BLOCK_BYTES, size.value - position)
            destination.write(ctypes.string_at(buffer.value + position, count))
        written += size.value


def _write_members(library: ctypes.CDLL, archive: int, output: zipfile.ZipFile,
                   format_id: int, max_bytes: int, max_entries: int) -> None:
    entry = ctypes.c_void_p()
    count = 0
    written = 0
    paths: dict[str, _PathEntry] = {}
    has_file = False
    while True:
        status = library.archive_read_next_header(archive, ctypes.byref(entry))
        if status == _EOF:
            break
        _require_ok(library, archive, status, "read archive metadata")
        if library.archive_format(archive) != format_id:
            raise ValueError("Archive content does not match its file type.")
        count += 1
        if count > max_entries:
            raise ValueError("Archive has too many entries.")
        kind = library.archive_entry_filetype(entry)
        if (not library.archive_entry_filetype_is_set(entry)
                or kind not in (stat.S_IFREG, stat.S_IFDIR)
                or library.archive_entry_hardlink_is_set(entry)
                or library.archive_entry_symlink(entry) is not None):
            raise ValueError("Archive contains a link or special file.")
        if library.archive_entry_is_encrypted(entry) or library.archive_entry_sparse_count(entry):
            raise ValueError("Encrypted or sparse archive entries are unsupported.")
        size = library.archive_entry_size(entry)
        if not library.archive_entry_size_is_set(entry) or size < 0:
            raise ValueError("Archive entry has an invalid or missing size.")
        if size > max_bytes - written:
            raise ValueError("Archive exceeds maximum uncompressed size limit.")

        directory = kind == stat.S_IFDIR
        name = _member_name(library, entry, directory)
        _record_path(paths, name, directory)
        info = zipfile.ZipInfo(name)
        info.external_attr = ((stat.S_IFDIR | 0o755) << 16 | 0x10
                              if directory else (stat.S_IFREG | 0o644) << 16)
        if directory:
            if size != 0:
                raise ValueError("Archive directory has a nonzero size.")
            _require_ok(library, archive, library.archive_read_data_skip(archive), "read archive directory")
            output.writestr(info, b"")
        else:
            with output.open(info, "w") as destination:
                _copy_member(library, archive, destination, size)
            has_file = True
            written += size
    if not has_file:
        raise ValueError("Archive contains no regular files.")
    if library.archive_read_has_encrypted_entries(archive) != 0:
        raise ValueError("Archive encryption state could not be verified.")


def _convert(library: ctypes.CDLL, extension: str, max_bytes: int, max_entries: int) -> None:
    source = sys.stdin.fileno()
    destination = sys.stdout.fileno()
    if (not stat.S_ISREG(os.fstat(source).st_mode)
            or not stat.S_ISREG(os.fstat(destination).st_mode)):
        raise ValueError("Archive import requires seekable input and output files.")
    header = os.pread(source, 8, 0)
    formats = [format_info for format_info in _FORMATS[extension] if header.startswith(format_info[0])]
    if not formats:
        raise ValueError("Archive signature does not match its file extension.")
    _, format_id, reader_name = formats[0]
    os.lseek(source, 0, os.SEEK_SET)

    # Stored ZIP writes each pathname twice, once per local and central record.
    _limit(resource.RLIMIT_FSIZE, max_bytes + max_entries * (2 * _MAX_NAME_BYTES + 256) + 65536)
    with _reader(library, (reader_name,)) as archive:
        _require_ok(library, archive, library.archive_read_open_fd(archive, source, 65536), "open archive")
        with zipfile.ZipFile(sys.stdout.buffer, "w", allowZip64=False) as output:
            _write_members(library, archive, output, format_id, max_bytes, max_entries)
        _require_ok(library, archive, library.archive_read_close(archive), "close archive")
    sys.stdout.buffer.flush()


def main(args: list[str]) -> int:
    try:
        _limit(resource.RLIMIT_CORE, 0)
        _limit(resource.RLIMIT_CPU, 60)
        _limit(resource.RLIMIT_AS, 1536 << 20)
        library = _load_library()
        if args == ["--probe"]:
            readers = tuple(reader for formats in _FORMATS.values() for _, _, reader in formats)
            with _reader(library, readers):
                pass
        elif len(args) == 3 and args[0] in _FORMATS:
            max_bytes, max_entries = map(int, args[1:])
            if max_bytes < 0 or max_entries < 1:
                raise ValueError("Invalid archive reader limits.")
            _convert(library, args[0], max_bytes, max_entries)
        else:
            raise ValueError("Invalid archive reader invocation.")
    except (OSError, AttributeError, ValueError, MemoryError, zipfile.LargeZipFile) as error:
        print(str(error) or "Archive reader could not complete.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
