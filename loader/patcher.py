"""Zero-dependency binary patch format and verified file helpers for Dirt Town mods."""

from __future__ import annotations

import hashlib
import itertools
from pathlib import Path
import struct


APP_ID = "5275590"
BUILD_ID = "27140130"
STOCK_EXE_SHA256 = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"

DLSS_MAGIC = b"DTDLS001"
SUPPORTED_MAGICS = {DLSS_MAGIC}

HEADER = struct.Struct("<8s32s32sIII")
EDIT = struct.Struct("<II")

NGX_PROVIDER = (
    "nvngx_dlss.dll",
    "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e",
    "NVIDIA DLSS 310.9.16 Windows x64",
)


def sha256_bytes(data: bytes | bytearray) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def inspect_payload(payload: bytes) -> dict:
    """Validate payload framing and return its metadata without modifying any files."""
    if len(payload) < HEADER.size:
        raise ValueError("Truncated patch payload")
    magic, original_hash, patched_hash, original_size, patched_size, count = HEADER.unpack_from(payload)
    if magic not in SUPPORTED_MAGICS or patched_size <= original_size:
        raise ValueError("Unsupported patch payload")
    cursor, previous_end, edit_bytes = HEADER.size, 0, 0
    for _ in range(count):
        if cursor + EDIT.size > len(payload):
            raise ValueError("Truncated patch edit")
        start, size = EDIT.unpack_from(payload, cursor)
        cursor += EDIT.size
        end = start + size
        if not size or start < previous_end or end > original_size or cursor + size > len(payload):
            raise ValueError("Invalid patch edit")
        previous_end = end
        edit_bytes += size
        cursor += size
    appended_bytes = len(payload) - cursor
    if appended_bytes != patched_size - original_size:
        raise ValueError("Unexpected patch section size")
    return {
        "magic": magic.decode("ascii"),
        "original_sha256": original_hash.hex(),
        "patched_sha256": patched_hash.hex(),
        "original_size": original_size,
        "patched_size": patched_size,
        "edit_count": count,
        "edit_bytes": edit_bytes,
        "appended_bytes": appended_bytes,
    }


def build_payload(stock: bytes, patched: bytes, magic: bytes = DLSS_MAGIC) -> bytes:
    """Create a deterministic binary patch from verified stock and patched executables."""
    if magic not in SUPPORTED_MAGICS:
        raise ValueError("Unsupported patch magic")
    if len(patched) <= len(stock):
        raise ValueError("Expected a patched executable with appended PE sections")
    changes = (i for i, (old, new) in enumerate(zip(stock, patched)) if old != new)
    edits = []
    for _, group in itertools.groupby(enumerate(changes), key=lambda item: item[1] - item[0]):
        offsets = [offset for _, offset in group]
        start, end = offsets[0], offsets[-1] + 1
        edits.append(EDIT.pack(start, end - start) + patched[start:end])
    return b"".join((
        HEADER.pack(
            magic,
            hashlib.sha256(stock).digest(),
            hashlib.sha256(patched).digest(),
            len(stock),
            len(patched),
            len(edits),
        ),
        *edits,
        patched[len(stock):],
    ))


def apply_payload(stock: bytes, payload: bytes) -> bytearray:
    """Apply a binary patch to a verified matching stock executable."""
    if len(payload) < HEADER.size:
        raise ValueError("Truncated patch payload")
    magic, original_hash, patched_hash, original_size, patched_size, count = HEADER.unpack_from(payload)
    if magic not in SUPPORTED_MAGICS or patched_size <= original_size:
        raise ValueError("Unsupported patch payload")
    if len(stock) != original_size or hashlib.sha256(stock).digest() != original_hash:
        raise ValueError(f"Patch requires stock Dirt Town Steam build {BUILD_ID}")
    output = bytearray(stock)
    cursor, previous_end = HEADER.size, 0
    for _ in range(count):
        if cursor + EDIT.size > len(payload):
            raise ValueError("Truncated patch edit")
        start, size = EDIT.unpack_from(payload, cursor)
        cursor += EDIT.size
        end = start + size
        if not size or start < previous_end or end > original_size or cursor + size > len(payload):
            raise ValueError("Invalid patch edit")
        output[start:end] = payload[cursor:cursor + size]
        previous_end = end
        cursor += size
    if len(payload) - cursor != patched_size - original_size:
        raise ValueError("Unexpected patch section size")
    output.extend(payload[cursor:])
    if hashlib.sha256(output).digest() != patched_hash:
        raise ValueError("Patched executable failed integrity verification")
    return output


def read_verified_provider(dll_path: Path, expected_name: str, expected_sha256: str, label: str) -> tuple[str, bytes]:
    """Read a user-supplied vendor DLL and verify its exact SHA-256 digest."""
    if not dll_path.is_file():
        raise ValueError(f"Provider DLL not found: {dll_path}")
    data = dll_path.read_bytes()
    actual = sha256_bytes(data)
    if actual != expected_sha256:
        raise ValueError(
            f"Expected {label} ({expected_name}, SHA-256 {expected_sha256[:16]}...), "
            f"got {actual[:16]}... at {dll_path}"
        )
    return expected_name, data
