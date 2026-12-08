"""Zero-dependency LSB-first bit-shifted DXIL delta patcher (DTDP0001).

Reconstructs modified Dirt Town DXIL shaders locally from the player's own verified
stock shaders/*.dxil without redistributing stock shader bytecode and without needing
DXC or a C++ compiler on the player's machine.
"""

from __future__ import annotations

import hashlib
import struct
import zlib

DXIL_PATCH_MAGIC = b"DTDP0001"
_HEADER_FMT = "<8s32s32sII"
_HEADER_SIZE = struct.calcsize(_HEADER_FMT)
_MIN_MATCH = 6


def _encode_varint(value: int, out: bytearray) -> None:
    if value < 0:
        raise ValueError("Varint must be non-negative")
    while value >= 0x80:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)


def _decode_varint(buf: bytes, pos: int) -> tuple[int, int]:
    value = 0
    shift = 0
    n = len(buf)
    while pos < n:
        byte = buf[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        if (byte & 0x80) == 0:
            return value, pos
        shift += 7
        if shift > 35:
            raise ValueError("Corrupt varint in DXIL patch")
    raise ValueError("Truncated varint in DXIL patch")


def _bit_shift_lsb(data: bytes, shift: int) -> bytes:
    if shift == 0 or not data:
        return data
    val = int.from_bytes(data, "little") >> shift
    return val.to_bytes(len(data), "little")


def build_dxil_patch(stock: bytes, target: bytes) -> bytes:
    """Build a deterministic DTDP0001 bit-shifted delta patch from stock DXIL to target DXIL."""
    shifted = [_bit_shift_lsb(stock, s) for s in range(8)]
    index: dict[bytes, tuple[int, int]] = {}
    for s in range(8):
        buf = shifted[s]
        limit = len(buf) - _MIN_MATCH
        for off in range(0, limit + 1):
            key = buf[off:off + _MIN_MATCH]
            if key not in index:
                index[key] = (s, off)

    ops = bytearray()
    literal = bytearray()
    pos = 0
    n = len(target)

    def flush_literal() -> None:
        if literal:
            ops.append(0)
            _encode_varint(len(literal), ops)
            ops.extend(literal)
            literal.clear()

    while pos + _MIN_MATCH <= n:
        hit = index.get(target[pos:pos + _MIN_MATCH])
        if hit is not None:
            s, soff = hit
            buf = shifted[s]
            mlen = _MIN_MATCH
            max_len = min(n - pos, len(buf) - soff)
            while mlen < max_len and target[pos + mlen] == buf[soff + mlen]:
                mlen += 1
            flush_literal()
            ops.append(1 + s)
            _encode_varint(soff, ops)
            _encode_varint(mlen, ops)
            pos += mlen
        else:
            literal.append(target[pos])
            pos += 1

    if pos < n:
        literal.extend(target[pos:])
    flush_literal()

    compressed = zlib.compress(bytes(ops), level=9)
    header = struct.pack(
        _HEADER_FMT,
        DXIL_PATCH_MAGIC,
        hashlib.sha256(stock).digest(),
        hashlib.sha256(target).digest(),
        n,
        len(compressed),
    )
    patch = header + compressed
    # Self-verify exact byte-for-byte round-trip before returning.
    if apply_dxil_patch(stock, patch) != target:
        raise RuntimeError("DXIL patch round-trip verification failed")
    return patch


def inspect_dxil_patch(patch: bytes) -> dict[str, object]:
    """Validate DTDP0001 header framing and return metadata without applying."""
    if len(patch) < _HEADER_SIZE:
        raise ValueError("DXIL patch is truncated")
    magic, stock_sha, target_sha, target_size, comp_len = struct.unpack_from(_HEADER_FMT, patch, 0)
    if magic != DXIL_PATCH_MAGIC:
        raise ValueError(f"Unsupported DXIL patch magic: {magic!r}")
    if _HEADER_SIZE + comp_len != len(patch):
        raise ValueError("DXIL patch length mismatch")
    if target_size > 16 * 1024 * 1024:
        raise ValueError("DXIL patch target size exceeds 16 MiB safety limit")
    return {
        "stock_sha256": stock_sha.hex(),
        "target_sha256": target_sha.hex(),
        "target_size": target_size,
        "patch_bytes": len(patch),
    }


def apply_dxil_patch(stock: bytes, patch: bytes) -> bytes:
    """Reconstruct target DXIL bytes from local stock DXIL and a DTDP0001 patch."""
    if len(patch) < _HEADER_SIZE:
        raise ValueError("DXIL patch is truncated")
    magic, stock_sha, target_sha, target_size, comp_len = struct.unpack_from(_HEADER_FMT, patch, 0)
    if magic != DXIL_PATCH_MAGIC:
        raise ValueError(f"Unsupported DXIL patch magic: {magic!r}")
    if _HEADER_SIZE + comp_len != len(patch):
        raise ValueError("DXIL patch length mismatch")
    if target_size > 16 * 1024 * 1024:
        raise ValueError("DXIL patch target size exceeds 16 MiB safety limit")

    actual_stock = hashlib.sha256(stock).digest()
    if actual_stock != stock_sha:
        raise ValueError(
            f"Stock DXIL SHA-256 mismatch: expected {stock_sha.hex()[:16]}..., got {actual_stock.hex()[:16]}..."
        )

    max_stream = min(32 * 1024 * 1024, max(target_size * 4 + 65536, 1024 * 1024))
    decomp = zlib.decompressobj()
    stream = decomp.decompress(patch[_HEADER_SIZE:], max_stream)
    if decomp.unconsumed_tail:
        raise ValueError("DXIL patch decompressed stream exceeds safety limit")
    if not decomp.eof:
        stream += decomp.flush()
    shifted_cache: dict[int, bytes] = {}
    out = bytearray()
    pos = 0
    slen = len(stream)
    stock_len = len(stock)

    while pos < slen:
        op = stream[pos]
        pos += 1
        if op == 0:
            lit_len, pos = _decode_varint(stream, pos)
            if pos + lit_len > slen or len(out) + lit_len > target_size:
                raise ValueError("DXIL patch literal out of bounds")
            out.extend(stream[pos:pos + lit_len])
            pos += lit_len
        elif 1 <= op <= 8:
            shift = op - 1
            src_off, pos = _decode_varint(stream, pos)
            copy_len, pos = _decode_varint(stream, pos)
            if src_off + copy_len > stock_len or len(out) + copy_len > target_size:
                raise ValueError("DXIL patch copy out of bounds")
            buf = shifted_cache.get(shift)
            if buf is None:
                buf = _bit_shift_lsb(stock, shift)
                shifted_cache[shift] = buf
            out.extend(buf[src_off:src_off + copy_len])
        else:
            raise ValueError(f"Invalid DXIL patch opcode {op:#x}")

    if len(out) != target_size:
        raise ValueError(f"Reconstructed DXIL size mismatch: expected {target_size}, got {len(out)}")
    result = bytes(out)
    actual_target = hashlib.sha256(result).digest()
    if actual_target != target_sha:
        raise ValueError(
            f"Reconstructed DXIL SHA-256 mismatch: expected {target_sha.hex()[:16]}..., got {actual_target.hex()[:16]}..."
        )
    return result
