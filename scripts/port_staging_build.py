#!/usr/bin/env python3
"""Staging/Public binary porting and shader delta analyzer for Dirt Town mods.

Clean-room developer tool that reuses `scripts/verify_plugin_offsets.py` to port
native plugin profiles, runtime host hooks, disassembly struct-offset contracts,
and stock shader `.dxilpatch` deltas from a previous Dirt Town build to an
incoming build.

Usage:
  python3 scripts/port_staging_build.py \
      --prev-exe /path/to/prev/dirttown.exe \
      --next-exe /path/to/next/dirttown.exe \
      --json /path/to/report.json

  python3 scripts/port_staging_build.py \
      --prev-exe /path/to/27267753/dirttown.exe \
      --next-exe /path/to/27290801/dirttown.exe \
      --check-against-build 27290801
"""

from __future__ import annotations

import argparse
import bisect
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time
from typing import Any

try:
    import numpy as np  # type: ignore[import-not-found]
except ImportError:  # pragma: no cover - pure-Python fallback is always supported
    np = None  # type: ignore[assignment]

_SCRIPTS_DIR = Path(__file__).resolve().parent
if str(_SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(_SCRIPTS_DIR))

import verify_plugin_offsets as vpo  # noqa: E402

ROOT = vpo.ROOT

STATUS_UNCHANGED = "UNCHANGED"
STATUS_AUTO_MATCHED = "AUTO_MATCHED"
STATUS_AMBIGUOUS = "AMBIGUOUS"
STATUS_NEEDS_MANUAL = "NEEDS_MANUAL"
STATUS_MISSING = "MISSING"

SHADER_CARRY_FORWARD = "CARRY_FORWARD"
SHADER_NEEDS_REPATCH = "NEEDS_REPATCH"
SHADER_NEW_IN_NEXT = "NEW_IN_NEXT"
SHADER_REMOVED_IN_NEXT = "REMOVED_IN_NEXT"

CONTRACT_UNCHANGED = "UNCHANGED"
CONTRACT_SHIFTED = "SHIFTED"
CONTRACT_AMBIGUOUS = "AMBIGUOUS"
CONTRACT_NEEDS_MANUAL = "NEEDS_MANUAL"

SHADER_PACK_MODS: tuple[str, ...] = (
    "materials",
    "heavy-shaders",
    "visual-overhaul",
    "flowing-water",
)

# ---------------------------------------------------------------------------
# Lightweight x86-64 instruction decoder & 3-tier wildcard normalizer
# ---------------------------------------------------------------------------

_LEGACY_PREFIXES = frozenset((0xF0, 0xF2, 0xF3, 0x2E, 0x36, 0x3E, 0x26, 0x64, 0x65, 0x66, 0x67))

_ONE_BYTE_MODRM = frozenset((
    0x00, 0x01, 0x02, 0x03, 0x08, 0x09, 0x0A, 0x0B,
    0x10, 0x11, 0x12, 0x13, 0x18, 0x19, 0x1A, 0x1B,
    0x20, 0x21, 0x22, 0x23, 0x28, 0x29, 0x2A, 0x2B,
    0x30, 0x31, 0x32, 0x33, 0x38, 0x39, 0x3A, 0x3B,
    0x63, 0x69, 0x6B,
    0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
    0xC0, 0xC1, 0xC6, 0xC7,
    0xD0, 0xD1, 0xD2, 0xD3,
    0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
    0xF6, 0xF7, 0xFE, 0xFF,
))

# 1-byte ModRM opcodes where ModRM.reg encodes an opcode extension (not a GPR)
_ONE_BYTE_GROUP_OPS = frozenset((
    0x80, 0x81, 0x82, 0x83, 0x8F, 0xC0, 0xC1, 0xC6, 0xC7,
    0xD0, 0xD1, 0xD2, 0xD3, 0xF6, 0xF7, 0xFE, 0xFF,
))

_ONE_BYTE_IMM8 = frozenset((
    0x04, 0x0C, 0x14, 0x1C, 0x24, 0x2C, 0x34, 0x3C,
    0x6A, 0xA8, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
    0xCD, 0xE4, 0xE5, 0xE6, 0xE7,
))

_ONE_BYTE_REL8 = frozenset((*range(0x70, 0x80), 0xE0, 0xE1, 0xE2, 0xE3, 0xEB))

_ONE_BYTE_IMM32 = frozenset((0x05, 0x0D, 0x15, 0x1D, 0x25, 0x2D, 0x35, 0x3D, 0x68, 0xA9))

_TWO_BYTE_NO_MODRM = frozenset((
    0x05, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0E,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x37,
    0x77, 0xA0, 0xA1, 0xA2, 0xA8, 0xA9, 0xAA,
    *range(0xC8, 0xD0),
))

_TWO_BYTE_MODRM_IMM8 = frozenset((0x70, 0x71, 0x72, 0x73, 0xA4, 0xAC, 0xBA, 0xC2, 0xC4, 0xC5, 0xC6))

_ZERO4 = b"\x00\x00\x00\x00"
_ZERO1 = b"\x00"


@dataclass(frozen=True)
class DecodedInsn:
    rva: int
    offset: int
    length: int
    raw: bytes
    tier1_bytes: bytes  # PC-relative rel32 / RIP-disp32 zeroed
    tier2_bytes: bytes  # Also non-RIP memory disp8/disp32 & rel8 zeroed
    tier3_tag: bytes    # Register-agnostic opcode/addressing-mode skeleton (immune to regalloc swaps)
    t1_span: tuple[int, int] | None = None  # Byte span masked in Tier-1 (for fast anchor extraction)
    t2_span: tuple[int, int] | None = None  # Additional byte span masked in Tier-2
    call_target: int | None = None
    is_call: bool = False
    is_jmp: bool = False
    rip_target: int | None = None
    is_rip_indirect: bool = False
    disp_value: int | None = None
    disp_size: int = 0
    imm_value: int | None = None
    imm_size: int = 0

    def tier1_mask(self) -> bytes:
        n = self.length
        sp = self.t1_span
        if sp is None:
            return b"\xff" * n
        s, e = sp
        return (b"\xff" * s) + (b"\x00" * (e - s)) + (b"\xff" * (n - e))

    def tier2_mask(self) -> bytes:
        n = self.length
        sp1 = self.t1_span
        sp2 = self.t2_span
        if sp1 is None and sp2 is None:
            return b"\xff" * n
        m = bytearray(b"\xff" * n)
        if sp1 is not None:
            for i in range(sp1[0], min(sp1[1], n)):
                m[i] = 0
        if sp2 is not None:
            for i in range(sp2[0], min(sp2[1], n)):
                m[i] = 0
        return bytes(m)


def _zero_span(raw: bytes, span: tuple[int, int] | None) -> bytes:
    if span is None:
        return raw
    s, e = span
    d = e - s
    if d == 4:
        return raw[:s] + _ZERO4 + raw[e:]
    if d == 1:
        return raw[:s] + _ZERO1 + raw[e:]
    return raw[:s] + (b"\x00" * d) + raw[e:]


def decode_x86_64_insn(buf: bytes, off: int, rva: int) -> DecodedInsn:
    """Decode one x86-64 instruction at `buf[off:]`, extracting length, targets, and 3-tier signatures."""
    n = len(buf)
    if off >= n:
        return DecodedInsn(rva, off, 0, b"", b"", b"", b"")

    p = off
    has_66 = False
    has_67 = False
    rep_pfx = 0  # 0, 0xF2, 0xF3
    rex = 0
    is_vex = False
    is_evex = False
    vex_map = 0
    vex_pp = 0
    vex_l = 0

    while p < n and buf[p] in _LEGACY_PREFIXES and (p - off) < 14:
        b0 = buf[p]
        if b0 == 0x66:
            has_66 = True
        elif b0 == 0x67:
            has_67 = True
        elif b0 in (0xF2, 0xF3):
            rep_pfx = b0
        p += 1

    if p < n and 0x40 <= buf[p] <= 0x4F:
        rex = buf[p]
        p += 1
    elif p + 1 < n and buf[p] == 0xC5:
        is_vex = True
        vex_map = 1
        p1 = buf[p + 1]
        vex_l = (p1 >> 2) & 1
        vex_pp = p1 & 3
        p += 2
    elif p + 2 < n and buf[p] == 0xC4:
        is_vex = True
        vex_map = buf[p + 1] & 0x1F
        p2 = buf[p + 2]
        vex_l = (p2 >> 2) & 1
        vex_pp = p2 & 3
        if p2 & 0x80:
            rex |= 0x08  # VEX.W
        p += 3
    elif p + 3 < n and buf[p] == 0x62:
        is_evex = True
        vex_map = buf[p + 1] & 0x07
        p2 = buf[p + 2]
        vex_pp = p2 & 3
        if p2 & 0x80:
            rex |= 0x08
        vex_l = (buf[p + 3] >> 5) & 3
        p += 4

    if p >= n:
        raw = buf[off:n]
        return DecodedInsn(rva, off, len(raw), raw, raw, raw, raw)

    rex_w = (rex & 0x08) != 0
    op = buf[p]
    p += 1

    has_modrm = False
    imm_size = 0
    rel_kind = 0  # 0=none, 1=rel8, 4=rel32
    is_call = False
    is_jmp = False
    op_is_ff = False
    op_is_group = False
    op_tag_bytes = b""

    if is_vex or is_evex:
        op_tag_bytes = bytes((0xE0 | vex_map, (vex_l << 4) | (vex_pp << 1) | (1 if rex_w else 0), op))
        if vex_map == 1 and op == 0x77:
            has_modrm = False
        else:
            has_modrm = True
            if vex_map == 3 or (vex_map == 1 and op in _TWO_BYTE_MODRM_IMM8):
                imm_size = 1
    elif op == 0x0F:
        if p >= n:
            raw = buf[off:n]
            return DecodedInsn(rva, off, len(raw), raw, raw, raw, raw)
        op2 = buf[p]
        p += 1
        if op2 == 0x38:
            op3 = buf[p] if p < n else 0
            if p < n:
                p += 1
            has_modrm = True
            op_tag_bytes = bytes((0x0F, 0x38, op3))
        elif op2 == 0x3A:
            op3 = buf[p] if p < n else 0
            if p < n:
                p += 1
            has_modrm = True
            imm_size = 1
            op_tag_bytes = bytes((0x0F, 0x3A, op3))
        elif 0x80 <= op2 <= 0x8F:
            rel_kind = 4
            op_tag_bytes = bytes((0x0F, op2))
        elif op2 in _TWO_BYTE_NO_MODRM:
            has_modrm = False
            # Canonicalize bswap reg (0F C8..CF)
            op_tag_bytes = bytes((0x0F, 0xC8 if 0xC8 <= op2 <= 0xCF else op2))
        else:
            has_modrm = True
            if op2 in _TWO_BYTE_MODRM_IMM8:
                imm_size = 1
            op_tag_bytes = bytes((0x0F, op2))
    else:
        if op in _ONE_BYTE_MODRM:
            has_modrm = True
            if op == 0xFF:
                op_is_ff = True
            if op in _ONE_BYTE_GROUP_OPS:
                op_is_group = True
            if op in (0x6B, 0x80, 0x82, 0x83, 0xC0, 0xC1, 0xC6):
                imm_size = 1
            elif op in (0x69, 0x81, 0xC7):
                imm_size = 2 if (has_66 and not rex_w) else 4
            op_tag_bytes = bytes((op,))
        elif op in _ONE_BYTE_IMM8:
            imm_size = 1
            op_tag_bytes = bytes((0xB0 if 0xB0 <= op <= 0xB7 else op,))
        elif op in _ONE_BYTE_REL8:
            rel_kind = 1
            op_tag_bytes = bytes((op,))
        elif op in _ONE_BYTE_IMM32:
            imm_size = 2 if (has_66 and not rex_w) else 4
            op_tag_bytes = bytes((op,))
        elif op in (0xE8, 0xE9):
            rel_kind = 4
            is_call = (op == 0xE8)
            is_jmp = (op == 0xE9)
            op_tag_bytes = bytes((op,))
        elif 0xB8 <= op <= 0xBF:
            imm_size = 8 if rex_w else (2 if has_66 else 4)
            op_tag_bytes = b"\xb8"
        elif op in (0xC2, 0xCA):
            imm_size = 2
            op_tag_bytes = bytes((op,))
        elif op == 0xC8:
            imm_size = 3
            op_tag_bytes = b"\xc8"
        elif 0xA0 <= op <= 0xA3:
            imm_size = 4 if has_67 else 8
            op_tag_bytes = bytes((op,))
        elif 0x50 <= op <= 0x5F:
            # push reg / pop reg canonicalized by direction
            op_tag_bytes = bytes((op & 0xF8,))
        else:
            op_tag_bytes = bytes((op,))

    t1_span: tuple[int, int] | None = None
    t2_span: tuple[int, int] | None = None

    rip_disp: int | None = None
    is_rip_indirect = False
    disp_value: int | None = None
    disp_size = 0
    mod_tag = 0  # Encodes addressing mode + optional group opcode extension for Tier-3

    if has_modrm and p < n:
        modrm = buf[p]
        p += 1
        mod = (modrm >> 6) & 3
        reg = (modrm >> 3) & 7
        rm = modrm & 7

        if not is_vex and not is_evex:
            if op == 0xF6 and reg in (0, 1):
                imm_size = 1
            elif op == 0xF7 and reg in (0, 1):
                imm_size = 2 if (has_66 and not rex_w) else 4

        # Addressing-mode class (register-agnostic):
        # 0=reg, 1=mem_base, 2=mem_disp8, 3=mem_disp32, 4=rip_rel, 5=mem_sib_idx
        if mod == 3:
            addr_cls = 0
        else:
            sib_base = -1
            has_idx = False
            if rm == 4 and p < n:
                sib = buf[p]
                sib_base = sib & 7
                has_idx = ((sib >> 3) & 7) != 4
                p += 1

            if mod == 0:
                if rm == 5:
                    addr_cls = 4
                    disp_start = p - off
                    if p + 4 <= n:
                        rip_disp = struct.unpack_from("<i", buf, p)[0]
                        t1_span = (disp_start, disp_start + 4)
                        if op_is_ff and reg in (2, 4):
                            is_rip_indirect = True
                    p += 4
                elif rm == 4 and sib_base == 5:
                    addr_cls = 3
                    disp_start = p - off
                    if p + 4 <= n:
                        disp_value = struct.unpack_from("<i", buf, p)[0]
                        disp_size = 4
                        t2_span = (disp_start, disp_start + 4)
                    p += 4
                else:
                    addr_cls = 5 if has_idx else 1
            elif mod == 1:
                addr_cls = 2
                disp_start = p - off
                if p + 1 <= n:
                    disp_value = struct.unpack_from("<b", buf, p)[0]
                    disp_size = 1
                    t2_span = (disp_start, disp_start + 1)
                p += 1
            else:
                addr_cls = 3
                disp_start = p - off
                if p + 4 <= n:
                    disp_value = struct.unpack_from("<i", buf, p)[0]
                    disp_size = 4
                    t2_span = (disp_start, disp_start + 4)
                p += 4

        ext_bits = (reg << 4) if op_is_group else 0
        mod_tag = ext_bits | addr_cls

    call_target: int | None = None
    imm_value: int | None = None

    if rel_kind == 1:
        rel_start = p - off
        if p + 1 <= n:
            t2_span = (rel_start, rel_start + 1)
        p += 1
    elif rel_kind == 4:
        rel_start = p - off
        if p + 4 <= n:
            rel_val = struct.unpack_from("<i", buf, p)[0]
            t1_span = (rel_start, rel_start + 4)
            if is_call or is_jmp:
                call_target = (rva + (p - off + 4) + rel_val) & 0xFFFFFFFF
        p += 4
    elif imm_size > 0:
        if p + imm_size <= n:
            if imm_size == 1:
                imm_value = struct.unpack_from("<b", buf, p)[0]
            elif imm_size == 2:
                imm_value = struct.unpack_from("<H", buf, p)[0]
            elif imm_size == 4:
                imm_value = struct.unpack_from("<i", buf, p)[0]
            elif imm_size == 8:
                imm_value = struct.unpack_from("<Q", buf, p)[0]
        p += imm_size

    length = min(max(1, p - off), n - off, 15)
    raw = buf[off : off + length]
    rip_target = ((rva + length + rip_disp) & 0xFFFFFFFF) if rip_disp is not None else None

    if t1_span is not None and t1_span[1] > length:
        t1_span = None
    if t2_span is not None and t2_span[1] > length:
        t2_span = None

    t1_b = _zero_span(raw, t1_span)
    t2_b = _zero_span(t1_b, t2_span)

    # Compact Tier-3 register-agnostic skeleton (keeps width, opcode, addressing mode, and imm8)
    flags_b = (1 if rex_w else 0) | (2 if has_66 else 0) | (4 if rep_pfx == 0xF2 else 0) | (8 if rep_pfx == 0xF3 else 0)
    if imm_size == 1 and imm_value is not None:
        t3_tag = bytes((flags_b, mod_tag, imm_value & 0xFF)) + op_tag_bytes
    else:
        t3_tag = bytes((flags_b, mod_tag)) + op_tag_bytes

    return DecodedInsn(
        rva=rva,
        offset=off,
        length=length,
        raw=raw,
        tier1_bytes=t1_b,
        tier2_bytes=t2_b,
        tier3_tag=t3_tag,
        t1_span=t1_span,
        t2_span=t2_span,
        call_target=call_target,
        is_call=is_call,
        is_jmp=is_jmp,
        rip_target=rip_target,
        is_rip_indirect=is_rip_indirect,
        disp_value=disp_value,
        disp_size=disp_size,
        imm_value=imm_value,
        imm_size=imm_size,
    )


def decode_range(buf: bytes, start_off: int, end_off: int, base_rva: int) -> list[DecodedInsn]:
    """Decode sequential x86-64 instructions from `buf[start_off:end_off]`."""
    insns: list[DecodedInsn] = []
    pos = max(0, start_off)
    limit = min(len(buf), end_off)
    while pos < limit:
        insn = decode_x86_64_insn(buf, pos, base_rva + (pos - start_off))
        if insn.length <= 0:
            break
        insns.append(insn)
        pos += insn.length
    return insns


# ---------------------------------------------------------------------------
# PE Indexer (imports, SDL3 DynAPI, .pdata functions, call & string-xrefs)
# ---------------------------------------------------------------------------

@dataclass
class FnFeatures:
    start_rva: int
    end_rva: int
    insns: list[DecodedInsn]
    insn_rvas: list[int]
    tier1_tokens: list[bytes]
    tier2_tokens: list[bytes]
    tier3_tokens: list[bytes]
    tier1_trigrams: Counter[Any]
    tier2_trigrams: Counter[Any]
    tier3_trigrams: Counter[Any]
    rdata_strings: set[str]
    rdata_scalars: set[bytes]
    called_imports: set[str]
    called_sdl_indices: set[int]
    call_sites: list[tuple[int, int]]  # (site_rva, target_rva)


class PeIndex:
    """Pre-indexed view of a PE64 executable for fast cross-build matching."""

    def __init__(self, pe: vpo.PeImage) -> None:
        self.pe = pe
        self.text_sec = next((s for s in pe.sections if s.name == ".text"), None)
        self.rdata_sec = next((s for s in pe.sections if s.name == ".rdata"), None)
        self.data_sec = next((s for s in pe.sections if s.name == ".data"), None)
        self.pdata_sec = next((s for s in pe.sections if s.name == ".pdata"), None)
        self.idata_sec = next((s for s in pe.sections if s.name == ".idata"), None)

        self.text_bytes = (
            pe.raw[self.text_sec.ra : self.text_sec.ra + self.text_sec.rsize]
            if self.text_sec is not None
            else b""
        )
        self.rdata_bytes = (
            pe.raw[self.rdata_sec.ra : self.rdata_sec.ra + self.rdata_sec.rsize]
            if self.rdata_sec is not None
            else b""
        )

        self.iat_to_symbol: dict[int, str] = {}
        self.symbol_to_iat: dict[str, int] = {}
        self.thunk_to_slot: dict[int, int] = {}
        self.slot_to_thunks: dict[int, list[int]] = defaultdict(list)

        self.fn_starts: list[int] = []
        self.fn_ends: list[int] = []
        self.fn_start_set: set[int] = set()
        self.fns_by_size_bucket: dict[int, list[tuple[int, int]]] = defaultdict(list)

        self._call_targets_sorted: Any = None
        self._call_sites_sorted: Any = None
        self._lea_targets_sorted: Any = None
        self._lea_sites_sorted: Any = None

        self.sdl_dynapi_base: int | None = None
        self.sdl_dynapi_size: int = 0
        self.sdl_dynapi_count: int = 0

        self._fn_cache: dict[tuple[int, int], FnFeatures] = {}
        self._string_cache: dict[int, str | None] = {}

        self._parse_imports()
        self._parse_pdata()
        self._scan_indirect_thunks()
        self._build_call_and_lea_indices()
        self._discover_sdl_dynapi()

    def _parse_imports(self) -> None:
        raw = self.pe.raw
        if len(raw) < 0x40:
            return
        e_lfanew = struct.unpack_from("<I", raw, 0x3C)[0]
        if e_lfanew + 24 + 0x80 > len(raw):
            return
        magic = struct.unpack_from("<H", raw, e_lfanew + 24)[0]
        if magic != 0x20B:
            return
        num_rvas = struct.unpack_from("<I", raw, e_lfanew + 24 + 0x6C)[0]
        if num_rvas < 2:
            return
        imp_rva, imp_size = struct.unpack_from("<II", raw, e_lfanew + 24 + 0x78)
        if imp_rva == 0 or imp_size == 0:
            return
        off = self.pe.rva_to_off(imp_rva)
        if off is None:
            return
        while off + 20 <= len(raw):
            oft, _ts, _fwd, name_rva, ft = struct.unpack_from("<IIIII", raw, off)
            if oft == 0 and name_rva == 0 and ft == 0:
                break
            noff = self.pe.rva_to_off(name_rva)
            if noff is None:
                off += 20
                continue
            nend = raw.find(b"\x00", noff, min(len(raw), noff + 256))
            if nend < 0:
                off += 20
                continue
            dll = raw[noff:nend].decode("ascii", "replace").lower()
            thunk_rva = oft if oft != 0 else ft
            idx = 0
            while idx < 8192:
                val = self.pe.read_u64_rva(thunk_rva + idx * 8)
                if val is None or val == 0:
                    break
                slot_rva = ft + idx * 8
                if val & (1 << 63):
                    sym = f"{dll}#{val & 0xFFFF}"
                else:
                    hoff = self.pe.rva_to_off(val & 0xFFFFFFFF)
                    if hoff is None or hoff + 2 >= len(raw):
                        idx += 1
                        continue
                    fend = raw.find(b"\x00", hoff + 2, min(len(raw), hoff + 512))
                    if fend < 0:
                        idx += 1
                        continue
                    fname = raw[hoff + 2 : fend].decode("ascii", "replace")
                    sym = f"{dll}!{fname}"
                self.iat_to_symbol[slot_rva] = sym
                self.symbol_to_iat[sym] = slot_rva
                idx += 1
            off += 20

    def _parse_pdata(self) -> None:
        raw = self.pe.raw
        e_lfanew = struct.unpack_from("<I", raw, 0x3C)[0]
        pdata_off: int | None = None
        pdata_len = 0
        if e_lfanew + 24 + 0x90 <= len(raw):
            magic = struct.unpack_from("<H", raw, e_lfanew + 24)[0]
            if magic == 0x20B:
                num_rvas = struct.unpack_from("<I", raw, e_lfanew + 24 + 0x6C)[0]
                if num_rvas > 3:
                    exc_rva, exc_sz = struct.unpack_from("<II", raw, e_lfanew + 24 + 0x88)
                    if exc_rva and exc_sz:
                        pdata_off = self.pe.rva_to_off(exc_rva)
                        pdata_len = exc_sz
        if pdata_off is None and self.pdata_sec is not None:
            pdata_off = self.pdata_sec.ra
            pdata_len = min(self.pdata_sec.vsize, self.pdata_sec.rsize)
        if pdata_off is None or pdata_len < 12:
            return

        entries: list[tuple[int, int]] = []
        end_off = min(len(raw), pdata_off + pdata_len)
        for off in range(pdata_off, end_off - 11, 12):
            b, e, _u = struct.unpack_from("<III", raw, off)
            if b == 0 or e <= b:
                continue
            entries.append((b, e))
        entries.sort()
        for b, e in entries:
            self.fn_starts.append(b)
            self.fn_ends.append(e)
            self.fn_start_set.add(b)
            self.fns_by_size_bucket[(e - b) // 8].append((b, e))

    def _scan_indirect_thunks(self) -> None:
        if self.text_sec is None or not self.text_bytes:
            return
        buf = self.text_bytes
        va = self.text_sec.va
        pos = 0
        n = len(buf)
        while True:
            idx = buf.find(b"\x48\xff\x25", pos)
            if idx < 0 or idx + 7 > n:
                break
            rel = struct.unpack_from("<i", buf, idx + 3)[0]
            thunk_rva = va + idx
            slot_rva = (thunk_rva + 7 + rel) & 0xFFFFFFFF
            sec = self.pe.section_for_rva(slot_rva)
            if sec in (".idata", ".data", ".rdata"):
                self.thunk_to_slot[thunk_rva] = slot_rva
                self.slot_to_thunks[slot_rva].append(thunk_rva)
            pos = idx + 1

    def _build_call_and_lea_indices(self) -> None:
        if self.text_sec is None or not self.text_bytes:
            self._call_targets_sorted = []
            self._call_sites_sorted = []
            self._lea_targets_sorted = []
            self._lea_sites_sorted = []
            return

        buf = self.text_bytes
        va = self.text_sec.va
        vsize = max(self.text_sec.vsize, self.text_sec.rsize)

        if np is not None and len(buf) >= 16:
            arr = np.frombuffer(buf, dtype=np.uint8)
            idx = np.flatnonzero((arr[:-4] == 0xE8) | (arr[:-4] == 0xE9))
            if len(idx) > 0:
                rel = (
                    arr[idx + 1].astype(np.int64)
                    | (arr[idx + 2].astype(np.int64) << 8)
                    | (arr[idx + 3].astype(np.int64) << 16)
                    | (arr[idx + 4].astype(np.int64) << 24)
                )
                rel = np.where(rel >= 0x80000000, rel - 0x100000000, rel)
                sites = idx.astype(np.int64) + va
                targets = sites + 5 + rel
                valid = (targets >= va) & (targets < va + vsize)
                sites = sites[valid]
                targets = targets[valid]
                if self.fn_starts:
                    fn_arr = np.array(self.fn_starts, dtype=np.int64)
                    pos = np.searchsorted(fn_arr, targets)
                    pos_c = np.clip(pos, 0, len(fn_arr) - 1)
                    is_fn = fn_arr[pos_c] == targets
                    if self.thunk_to_slot:
                        th_arr = np.array(sorted(self.thunk_to_slot.keys()), dtype=np.int64)
                        tpos = np.searchsorted(th_arr, targets)
                        tpos_c = np.clip(tpos, 0, len(th_arr) - 1)
                        is_fn = is_fn | (th_arr[tpos_c] == targets)
                    sites = sites[is_fn]
                    targets = targets[is_fn]
                order = np.argsort(targets, kind="mergesort")
                self._call_targets_sorted = targets[order]
                self._call_sites_sorted = sites[order]
            else:
                self._call_targets_sorted = np.empty(0, dtype=np.int64)
                self._call_sites_sorted = np.empty(0, dtype=np.int64)

            if self.rdata_sec is not None:
                rd_va = self.rdata_sec.va
                rd_end = rd_va + max(self.rdata_sec.vsize, self.rdata_sec.rsize)
                m = (
                    ((arr[:-6] == 0x48) | (arr[:-6] == 0x4C))
                    & (arr[1:-5] == 0x8D)
                    & ((arr[2:-4] & 0xC7) == 0x05)
                )
                lidx = np.flatnonzero(m)
                if len(lidx) > 0:
                    lrel = (
                        arr[lidx + 3].astype(np.int64)
                        | (arr[lidx + 4].astype(np.int64) << 8)
                        | (arr[lidx + 5].astype(np.int64) << 16)
                        | (arr[lidx + 6].astype(np.int64) << 24)
                    )
                    lrel = np.where(lrel >= 0x80000000, lrel - 0x100000000, lrel)
                    lsites = lidx.astype(np.int64) + va
                    ltgts = lsites + 7 + lrel
                    in_rd = (ltgts >= rd_va) & (ltgts < rd_end)
                    lsites = lsites[in_rd]
                    ltgts = ltgts[in_rd]
                    lorder = np.argsort(ltgts, kind="mergesort")
                    self._lea_targets_sorted = ltgts[lorder]
                    self._lea_sites_sorted = lsites[lorder]
                else:
                    self._lea_targets_sorted = np.empty(0, dtype=np.int64)
                    self._lea_sites_sorted = np.empty(0, dtype=np.int64)
            else:
                self._lea_targets_sorted = np.empty(0, dtype=np.int64)
                self._lea_sites_sorted = np.empty(0, dtype=np.int64)
            return

        call_pairs: list[tuple[int, int]] = []
        valid_targets = self.fn_start_set | set(self.thunk_to_slot.keys())
        for opcode_b in (b"\xe8", b"\xe9"):
            pos = 0
            limit = len(buf) - 5
            while pos <= limit:
                idx = buf.find(opcode_b, pos, limit + 1)
                if idx < 0:
                    break
                rel = struct.unpack_from("<i", buf, idx + 1)[0]
                site = va + idx
                tgt = (site + 5 + rel) & 0xFFFFFFFF
                if va <= tgt < va + vsize and (not valid_targets or tgt in valid_targets):
                    call_pairs.append((tgt, site))
                pos = idx + 1
        call_pairs.sort()
        self._call_targets_sorted = [t for t, _ in call_pairs]
        self._call_sites_sorted = [s for _, s in call_pairs]

        lea_pairs: list[tuple[int, int]] = []
        if self.rdata_sec is not None:
            rd_va = self.rdata_sec.va
            rd_end = rd_va + max(self.rdata_sec.vsize, self.rdata_sec.rsize)
            for prefix in (b"\x48\x8d", b"\x4c\x8d"):
                pos = 0
                limit = len(buf) - 7
                while pos <= limit:
                    idx = buf.find(prefix, pos, limit + 1)
                    if idx < 0:
                        break
                    if (buf[idx + 2] & 0xC7) == 0x05:
                        rel = struct.unpack_from("<i", buf, idx + 3)[0]
                        site = va + idx
                        tgt = (site + 7 + rel) & 0xFFFFFFFF
                        if rd_va <= tgt < rd_end:
                            lea_pairs.append((tgt, site))
                    pos = idx + 1
        lea_pairs.sort()
        self._lea_targets_sorted = [t for t, _ in lea_pairs]
        self._lea_sites_sorted = [s for _, s in lea_pairs]

    def find_callers(self, target_rva: int) -> list[int]:
        if len(self._call_targets_sorted) == 0:
            return []
        if np is not None and isinstance(self._call_targets_sorted, np.ndarray):
            lo = int(np.searchsorted(self._call_targets_sorted, target_rva, side="left"))
            hi = int(np.searchsorted(self._call_targets_sorted, target_rva, side="right"))
            return self._call_sites_sorted[lo:hi].tolist()
        lo = bisect.bisect_left(self._call_targets_sorted, target_rva)
        hi = bisect.bisect_right(self._call_targets_sorted, target_rva)
        return self._call_sites_sorted[lo:hi]

    def find_rdata_xrefs(self, rdata_rva: int) -> list[int]:
        if len(self._lea_targets_sorted) == 0:
            return []
        if np is not None and isinstance(self._lea_targets_sorted, np.ndarray):
            lo = int(np.searchsorted(self._lea_targets_sorted, rdata_rva, side="left"))
            hi = int(np.searchsorted(self._lea_targets_sorted, rdata_rva, side="right"))
            return self._lea_sites_sorted[lo:hi].tolist()
        lo = bisect.bisect_left(self._lea_targets_sorted, rdata_rva)
        hi = bisect.bisect_right(self._lea_targets_sorted, rdata_rva)
        return self._lea_sites_sorted[lo:hi]

    def enclosing_function(self, rva: int) -> tuple[int, int] | None:
        if not self.fn_starts:
            return None
        i = bisect.bisect_right(self.fn_starts, rva) - 1
        if i >= 0 and self.fn_starts[i] <= rva < self.fn_ends[i]:
            return (self.fn_starts[i], self.fn_ends[i])
        return None

    def read_c_string(self, rva: int, min_len: int = 4, max_len: int = 160) -> str | None:
        if rva in self._string_cache:
            return self._string_cache[rva]
        if self.rdata_sec is None:
            return None
        if not (self.rdata_sec.va <= rva < self.rdata_sec.va + self.rdata_sec.rsize):
            return None
        rel = rva - self.rdata_sec.va
        end = self.rdata_bytes.find(b"\x00", rel, min(len(self.rdata_bytes), rel + max_len))
        if end < 0 or (end - rel) < min_len:
            self._string_cache[rva] = None
            return None
        chunk = self.rdata_bytes[rel:end]
        if all(0x20 <= b <= 0x7E or b in (0x09, 0x0A, 0x0D) for b in chunk):
            s = chunk.decode("ascii")
            self._string_cache[rva] = s
            return s
        self._string_cache[rva] = None
        return None

    def find_rdata_string_rvas(self, text: str, max_hits: int = 8) -> list[int]:
        if self.rdata_sec is None or not self.rdata_bytes:
            return []
        needle = text.encode("ascii") + b"\x00"
        hits: list[int] = []
        pos = 0
        while len(hits) < max_hits:
            idx = self.rdata_bytes.find(needle, pos)
            if idx < 0:
                break
            if idx == 0 or self.rdata_bytes[idx - 1] == 0:
                hits.append(self.rdata_sec.va + idx)
            pos = idx + 1
        return hits

    def _discover_sdl_dynapi(self) -> None:
        """Locate SDL3 DynAPI jump table base & size via the `"SDL_DYNAPI_entry"` string xref."""
        if self.rdata_sec is None or self.data_sec is None or self.text_sec is None:
            return
        str_rvas = self.find_rdata_string_rvas("SDL_DYNAPI_entry", max_hits=4)
        for srva in str_rvas:
            for xref in self.find_rdata_xrefs(srva):
                fn = self.enclosing_function(xref)
                if fn is None:
                    continue
                b, e = fn
                insns = self.decode_rva_range(b, e - b)
                data_leas: Counter[int] = Counter()
                size_imms: Counter[int] = Counter()
                for ins in insns:
                    if ins.rip_target is not None and self.pe.section_for_rva(ins.rip_target) == ".data":
                        data_leas[ins.rip_target] += 1
                    if ins.imm_size == 4 and ins.imm_value is not None:
                        val = ins.imm_value
                        if 0x400 <= val <= 0x20000 and (val % 8) == 0:
                            size_imms[val] += 1
                if data_leas and size_imms:
                    base_rva = data_leas.most_common(1)[0][0]
                    tbl_size = size_imms.most_common(1)[0][0]
                    valid_ptrs = 0
                    for i in range(min(8, tbl_size // 8)):
                        ptr = self.pe.read_u64_rva(base_rva + i * 8)
                        if ptr and ptr >= self.pe.image_base:
                            if self.pe.section_for_rva(ptr - self.pe.image_base) == ".text":
                                valid_ptrs += 1
                    if valid_ptrs >= 6:
                        self.sdl_dynapi_base = base_rva
                        self.sdl_dynapi_size = tbl_size
                        self.sdl_dynapi_count = tbl_size // 8
                        return

    def sdl_slot_index(self, slot_rva: int) -> int | None:
        if self.sdl_dynapi_base is None:
            return None
        diff = slot_rva - self.sdl_dynapi_base
        if 0 <= diff < self.sdl_dynapi_size and (diff % 8) == 0:
            return diff // 8
        return None

    def decode_rva_range(self, start_rva: int, length: int) -> list[DecodedInsn]:
        if self.text_sec is None:
            return []
        rel = start_rva - self.text_sec.va
        if rel < 0 or rel >= len(self.text_bytes):
            return []
        return decode_range(self.text_bytes, rel, min(len(self.text_bytes), rel + length), start_rva)

    def get_fn_features(self, start_rva: int, end_rva: int) -> FnFeatures:
        key = (start_rva, end_rva)
        cached = self._fn_cache.get(key)
        if cached is not None:
            return cached
        insns = self.decode_rva_range(start_rva, end_rva - start_rva)
        insn_rvas = [ins.rva for ins in insns]
        t1_toks = [ins.tier1_bytes for ins in insns]
        t2_toks = [ins.tier2_bytes for ins in insns]
        t3_toks = [ins.tier3_tag for ins in insns]

        t1_tri: Counter[Any] = Counter(zip(t1_toks, t1_toks[1:], t1_toks[2:]))
        t2_tri: Counter[Any] = Counter(zip(t2_toks, t2_toks[1:], t2_toks[2:]))
        t3_tri: Counter[Any] = Counter(zip(t3_toks, t3_toks[1:], t3_toks[2:]))

        strings: set[str] = set()
        scalars: set[bytes] = set()
        imports: set[str] = set()
        sdl_idxs: set[int] = set()
        calls: list[tuple[int, int]] = []
        rd_va = self.rdata_sec.va if self.rdata_sec is not None else -1
        rd_end = (rd_va + self.rdata_sec.rsize) if self.rdata_sec is not None else -1

        for ins in insns:
            if ins.call_target is not None:
                calls.append((ins.rva, ins.call_target))
                slot = self.thunk_to_slot.get(ins.call_target)
                if slot is not None:
                    sym = self.iat_to_symbol.get(slot)
                    if sym is not None:
                        imports.add(sym)
                    sidx = self.sdl_slot_index(slot)
                    if sidx is not None:
                        sdl_idxs.add(sidx)
            if ins.rip_target is not None:
                if ins.is_rip_indirect:
                    sym = self.iat_to_symbol.get(ins.rip_target)
                    if sym is not None:
                        imports.add(sym)
                    sidx = self.sdl_slot_index(ins.rip_target)
                    if sidx is not None:
                        sdl_idxs.add(sidx)
                elif rd_va <= ins.rip_target < rd_end:
                    s = self.read_c_string(ins.rip_target)
                    if s is not None:
                        strings.add(s)
                    elif ins.raw and (ins.raw[0] in (0xC5, 0xC4, 0xF2, 0xF3, 0x66) or ins.raw[:2] in (b"\x0f\x10", b"\x0f\x28")):
                        sc = self.pe.read_rva(ins.rip_target, 8)
                        if sc is not None and sc != b"\x00" * 8:
                            scalars.add(sc)

        feat = FnFeatures(
            start_rva=start_rva,
            end_rva=end_rva,
            insns=insns,
            insn_rvas=insn_rvas,
            tier1_tokens=t1_toks,
            tier2_tokens=t2_toks,
            tier3_tokens=t3_toks,
            tier1_trigrams=t1_tri,
            tier2_trigrams=t2_tri,
            tier3_trigrams=t3_tri,
            rdata_strings=strings,
            rdata_scalars=scalars,
            called_imports=imports,
            called_sdl_indices=sdl_idxs,
            call_sites=calls,
        )
        self._fn_cache[key] = feat
        return feat


# ---------------------------------------------------------------------------
# Similarity & scoring utilities
# ---------------------------------------------------------------------------

def _counter_dice(a: Counter[Any], b: Counter[Any]) -> float:
    if not a and not b:
        return 1.0
    if not a or not b:
        return 0.0
    total = sum(a.values()) + sum(b.values())
    if total == 0:
        return 0.0
    inter = 0
    if len(a) <= len(b):
        for k, va in a.items():
            vb = b.get(k)
            if vb:
                inter += va if va < vb else vb
    else:
        for k, vb in b.items():
            va = a.get(k)
            if va:
                inter += va if va < vb else vb
    return (2.0 * inter) / total


def _token_seq_sim(a: list[bytes], b: list[bytes]) -> float:
    """Fast normalized sequence similarity for short instruction windows."""
    la, lb = len(a), len(b)
    if la == 0 and lb == 0:
        return 1.0
    if la == 0 or lb == 0:
        return 0.0
    if a == b:
        return 1.0
    if la <= 64 and lb <= 64:
        prev = [0] * (lb + 1)
        for ta in a:
            cur = [0] * (lb + 1)
            for j, tb in enumerate(b):
                if ta == tb:
                    cur[j + 1] = prev[j] + 1
                else:
                    v1 = prev[j + 1]
                    v2 = cur[j]
                    cur[j + 1] = v1 if v1 >= v2 else v2
            prev = cur
        return (2.0 * prev[lb]) / (la + lb)
    return _counter_dice(Counter(a), Counter(b))


def _set_jaccard(a: set[Any], b: set[Any]) -> float:
    if not a and not b:
        return 0.0
    union = len(a | b)
    if union == 0:
        return 0.0
    return len(a & b) / union


def _extract_literal_anchors(
    insns: list[DecodedInsn],
    *,
    use_tier2: bool = False,
    min_len: int = 8,
    max_anchors: int = 6,
) -> list[tuple[int, bytes]]:
    """Extract well-spaced fixed-byte runs (offset_from_fn_start, literal_bytes)."""
    if not insns:
        return []
    flat = bytearray()
    mask = bytearray()
    for ins in insns:
        flat.extend(ins.raw)
        mask.extend(ins.tier2_mask() if use_tier2 else ins.tier1_mask())

    runs: list[tuple[int, bytes]] = []
    i = 0
    n = len(flat)
    while i < n:
        while i < n and mask[i] == 0:
            i += 1
        s = i
        while i < n and mask[i] != 0:
            i += 1
        if i - s >= min_len:
            chunk = bytes(flat[s:i])
            if set(chunk) <= {0x90, 0xCC, 0x00}:
                continue
            seg_len = min(len(chunk), 14)
            start_shift = 0
            if s == 0 and len(chunk) >= min_len + 6:
                start_shift = min(4, len(chunk) - seg_len)
            runs.append((s + start_shift, chunk[start_shift : start_shift + seg_len]))

    if not runs:
        return []
    interior = [r for r in runs if r[0] >= 8]
    pool = interior if len(interior) >= 2 else runs
    if len(pool) <= max_anchors:
        return sorted(pool, key=lambda x: -len(x[1]))
    step = (len(pool) - 1) / (max_anchors - 1)
    picked = [pool[int(round(k * step))] for k in range(max_anchors)]
    longest = max(pool, key=lambda x: len(x[1]))
    if longest not in picked:
        picked[-1] = longest
    picked.sort(key=lambda x: -len(x[1]))
    return picked


def _masked_bytes_match(buf: bytes, off: int, pattern: bytes, mask: bytes) -> bool:
    m = len(pattern)
    if off < 0 or off + m > len(buf):
        return False
    for i in range(m):
        if mask[i] and buf[off + i] != pattern[i]:
            return False
    return True


def _disassemble_snippet(pe: vpo.PeImage, rva: int, before: int = 16, after: int = 32) -> list[str]:
    """Return short disassembly lines around `rva` (objdump if available, else raw hex)."""
    start_rva = max(0, rva - before)
    objdump = shutil.which("llvm-objdump") or shutil.which("objdump")
    if objdump and pe.path.is_file():
        s_va = pe.image_base + start_rva
        e_va = pe.image_base + rva + after
        cmd = [objdump, "-d"]
        if Path(objdump).name == "llvm-objdump":
            cmd.append("--no-show-raw-insn")
        cmd.extend([f"--start-address=0x{s_va:x}", f"--stop-address=0x{e_va:x}", str(pe.path)])
        try:
            out = subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL)
            lines: list[str] = []
            for ln in out.splitlines():
                if re.match(r"^\s*[0-9a-fA-F]+:", ln):
                    lines.append(ln.strip())
            if lines:
                return lines[:18]
        except Exception:
            pass
    raw = pe.read_rva(rva, after)
    if raw is None:
        return [f"0x{rva:X}: <unreadable>"]
    insns = decode_range(raw, 0, len(raw), rva)
    return [f"0x{ins.rva:X}: {ins.raw.hex()}" for ins in insns[:12]]


# ---------------------------------------------------------------------------
# Match result data structures
# ---------------------------------------------------------------------------

@dataclass
class CandidateMatch:
    rva: int
    score: float
    target_rva: int | None = None
    reason: str = ""
    local_score: float = 0.0
    fn_score: float = 0.0
    target_score: float = 0.0
    next_bytes_hex: str | None = None


@dataclass
class SitePortResult:
    mod: str
    file: str
    kind: str
    detail: str
    prev_rva: int
    prev_length: int
    prev_target: int | None
    prev_expected_hex: str | None
    status: str
    next_rva: int | None = None
    next_target: int | None = None
    next_expected_hex: str | None = None
    bytes_changed: bool = False
    confidence: float = 0.0
    reason: str = ""
    candidates: list[CandidateMatch] = field(default_factory=list)
    prev_disasm: list[str] = field(default_factory=list)
    candidate_disasm: dict[str, list[str]] = field(default_factory=dict)


@dataclass
class FnMatchResult:
    status: str
    prev_rva: int
    next_rva: int | None
    confidence: float
    reason: str
    candidates: list[CandidateMatch] = field(default_factory=list)


@dataclass
class StructOffsetFinding:
    contract: str
    profile_key: str
    field_name: str
    prev_anchor_rva: int
    next_anchor_rva: int | None
    prev_value: int
    next_value: int | None
    delta: int | None
    status: str  # UNCHANGED, SHIFTED, AMBIGUOUS, NEEDS_MANUAL
    reason: str = ""
    candidates: list[int] = field(default_factory=list)


# ---------------------------------------------------------------------------
# Core binary porting engine
# ---------------------------------------------------------------------------

class BinaryPortMatcher:
    """Multi-signal cross-build matcher for Dirt Town PE64 binaries."""

    def __init__(self, prev_idx: PeIndex, next_idx: PeIndex) -> None:
        self.prev_idx = prev_idx
        self.next_idx = next_idx
        self._fn_match_cache: dict[int, FnMatchResult] = {}
        self._op_match_cache: dict[tuple[str, int, int, int | None, bytes | None], SitePortResult] = {}
        self._in_caller_corrob: set[int] = set()

    def _window_insns(self, idx: PeIndex, rva: int, before_bytes: int = 48, after_bytes: int = 48) -> tuple[list[DecodedInsn], list[DecodedInsn]]:
        """Decode instruction-aligned windows immediately before and at/after `rva`."""
        fn = idx.enclosing_function(rva)
        if fn is not None:
            feat = idx.get_fn_features(fn[0], fn[1])
            insns = feat.insns
            pos = bisect.bisect_left(feat.insn_rvas, rva)
            # If rva lands inside an instruction (e.g., intra-instruction patch_bytes), snap to enclosing instruction
            if pos >= len(insns) or insns[pos].rva > rva:
                if pos > 0 and insns[pos - 1].rva <= rva < insns[pos - 1].rva + insns[pos - 1].length:
                    pos -= 1
            if 0 <= pos < len(insns):
                pre: list[DecodedInsn] = []
                acc = 0
                j = pos - 1
                while j >= 0 and acc < before_bytes:
                    pre.append(insns[j])
                    acc += insns[j].length
                    j -= 1
                pre.reverse()
                post: list[DecodedInsn] = []
                acc = 0
                j = pos
                while j < len(insns) and acc < after_bytes:
                    post.append(insns[j])
                    acc += insns[j].length
                    j += 1
                return pre, post

        post_raw = idx.pe.read_rva(rva, after_bytes) or b""
        post = decode_range(post_raw, 0, len(post_raw), rva)
        pre_start = max(idx.text_sec.va if idx.text_sec else 0, rva - before_bytes)
        pre_raw = idx.pe.read_rva(pre_start, rva - pre_start) or b""
        pre = decode_range(pre_raw, 0, len(pre_raw), pre_start)
        return pre, post

    def _local_window_score(self, prev_rva: int, next_rva: int, *, radius: int = 48) -> float:
        """Compare 3-tier normalized instruction context immediately before and after `prev_rva` vs `next_rva`."""
        p_pre, p_post = self._window_insns(self.prev_idx, prev_rva, radius, radius)
        n_pre, n_post = self._window_insns(self.next_idx, next_rva, radius, radius)

        if not p_post and not n_post:
            return 0.0

        p_pre_s = p_pre[-12:]
        n_pre_s = n_pre[-12:]
        p_post_s = p_post[:12]
        n_post_s = n_post[:12]

        def _tri_sim(a: list[DecodedInsn], b: list[DecodedInsn]) -> float:
            if not a and not b:
                return 1.0
            s1 = _token_seq_sim([i.tier1_bytes for i in a], [i.tier1_bytes for i in b])
            s2 = _token_seq_sim([i.tier2_bytes for i in a], [i.tier2_bytes for i in b])
            s3 = _token_seq_sim([i.tier3_tag for i in a], [i.tier3_tag for i in b])
            # Reward exact/struct-shifted bytes, while letting Tier-3 rescue pure register-allocation swaps
            reg_aware = 0.40 * s1 + 0.60 * s2
            return max(reg_aware, 0.25 * s2 + 0.72 * s3)

        pre_score = _tri_sim(p_pre_s, n_pre_s)
        post_score = _tri_sim(p_post_s, n_post_s)

        def _win_semantics(idx: PeIndex, insns: list[DecodedInsn]) -> set[str]:
            sem: set[str] = set()
            for ins in insns:
                if ins.rip_target is not None:
                    s = idx.read_c_string(ins.rip_target)
                    if s:
                        sem.add(f"str:{s}")
                    sym = idx.iat_to_symbol.get(ins.rip_target)
                    if sym:
                        sem.add(f"iat:{sym}")
                if ins.call_target is not None:
                    slot = idx.thunk_to_slot.get(ins.call_target)
                    if slot is not None:
                        sym = idx.iat_to_symbol.get(slot)
                        if sym:
                            sem.add(f"iat:{sym}")
                        sidx = idx.sdl_slot_index(slot)
                        if sidx is not None:
                            sem.add(f"sdl:{sidx}")
            return sem

        p_sem = _win_semantics(self.prev_idx, p_pre[-8:] + p_post[:8])
        n_sem = _win_semantics(self.next_idx, n_pre[-8:] + n_post[:8])
        sem_bonus = 0.0
        if p_sem and n_sem:
            j = _set_jaccard(p_sem, n_sem)
            sem_bonus = (j - 0.5) * 0.14

        if p_pre_s or n_pre_s:
            base = 0.48 * pre_score + 0.52 * post_score
        else:
            base = post_score
        return max(0.0, min(1.0, base + sem_bonus))

    def _score_function_pair(self, p_feat: FnFeatures, n_feat: FnFeatures) -> tuple[float, str]:
        """Compute multi-signal 3-tier similarity score in [0, 1] between two `.pdata` functions."""
        len_p = p_feat.end_rva - p_feat.start_rva
        len_n = n_feat.end_rva - n_feat.start_rva
        size_sim = min(len_p, len_n) / max(len_p, len_n, 1)

        if len(p_feat.insns) <= 36 and len(n_feat.insns) <= 52:
            t1_sim = _token_seq_sim(p_feat.tier1_tokens, n_feat.tier1_tokens)
            t2_sim = _token_seq_sim(p_feat.tier2_tokens, n_feat.tier2_tokens)
            t3_sim = _token_seq_sim(p_feat.tier3_tokens, n_feat.tier3_tokens)
        else:
            t1_sim = _counter_dice(p_feat.tier1_trigrams, n_feat.tier1_trigrams)
            t2_sim = _counter_dice(p_feat.tier2_trigrams, n_feat.tier2_trigrams)
            t3_sim = _counter_dice(p_feat.tier3_trigrams, n_feat.tier3_trigrams)

        # Tier-1 + Tier-2 measures register-exact / struct-shift similarity;
        # Tier-3 rescues functions where compiler register allocation swapped callee-saved registers.
        reg_exact_code = 0.40 * t1_sim + 0.60 * t2_sim
        code_sim = max(reg_exact_code, 0.25 * t2_sim + 0.72 * t3_sim)
        if t1_sim >= 0.995 and size_sim == 1.0:
            code_sim = 1.0

        str_inter = len(p_feat.rdata_strings & n_feat.rdata_strings)
        str_sim = _set_jaccard(p_feat.rdata_strings, n_feat.rdata_strings)
        has_str = bool(p_feat.rdata_strings or n_feat.rdata_strings)

        p_imp = p_feat.called_imports | {f"sdl:{i}" for i in p_feat.called_sdl_indices}
        n_imp = n_feat.called_imports | {f"sdl:{i}" for i in n_feat.called_sdl_indices}
        imp_sim = _set_jaccard(p_imp, n_imp)
        has_imp = bool(p_imp or n_imp)

        sc_sim = _set_jaccard(p_feat.rdata_scalars, n_feat.rdata_scalars)
        has_sc = bool(p_feat.rdata_scalars or n_feat.rdata_scalars)

        # High-signal string + size corroboration for mega-functions with heavy regalloc churn
        str_weight = 0.28 if (str_inter >= 4 and str_sim >= 0.75) else 0.15
        code_weight = 0.64 if (str_inter >= 4 and str_sim >= 0.75) else 0.72

        weights = code_weight + 0.08
        total = code_weight * code_sim + 0.08 * size_sim
        reasons: list[str] = [f"code={code_sim:.2f}(t1={t1_sim:.2f},t2={t2_sim:.2f},t3={t3_sim:.2f})"]

        if has_str:
            total += str_weight * str_sim
            weights += str_weight
            if str_sim > 0:
                reasons.append(f"str={str_sim:.2f}({str_inter})")
        if has_imp:
            total += 0.10 * imp_sim
            weights += 0.10
            if imp_sim > 0:
                reasons.append(f"imp={imp_sim:.2f}")
        if has_sc:
            total += 0.06 * sc_sim
            weights += 0.06
            if sc_sim > 0:
                reasons.append(f"flt={sc_sim:.2f}")

        score = total / weights
        if p_feat.rdata_strings and n_feat.rdata_strings and str_sim == 0.0 and t1_sim < 0.95:
            score *= 0.78
        return max(0.0, min(1.0, score)), " ".join(reasons)

    def _caller_corroborate_function(
        self,
        p_start: int,
        p_feat: FnFeatures,
        existing_cands: list[CandidateMatch],
    ) -> list[CandidateMatch]:
        """Disambiguate small or cloned functions via matched callers' call-site targets."""
        if p_start in self._in_caller_corrob:
            return existing_cands
        self._in_caller_corrob.add(p_start)
        try:
            prev_callers = self.prev_idx.find_callers(p_start)
            if not prev_callers:
                return existing_cands
            p_len = p_feat.end_rva - p_feat.start_rva

            # Prefer callers inside distinct medium/large functions (which match cleanly & uniquely!)
            caller_fns: list[tuple[int, tuple[int, int]]] = []
            seen_cfn: set[tuple[int, int]] = set()
            for cr in prev_callers:
                cfn = self.prev_idx.enclosing_function(cr)
                if cfn is None or cfn[0] == p_start or cfn in seen_cfn:
                    continue
                clen = cfn[1] - cfn[0]
                if clen >= max(p_len + 32, 96) and clen <= 32768:
                    seen_cfn.add(cfn)
                    caller_fns.append((cr, cfn))
                if len(caller_fns) >= 8:
                    break

            if not caller_fns:
                # Relax size bound to include larger mega-functions too if needed
                for cr in prev_callers:
                    cfn = self.prev_idx.enclosing_function(cr)
                    if cfn is None or cfn[0] == p_start or cfn in seen_cfn:
                        continue
                    seen_cfn.add(cfn)
                    caller_fns.append((cr, cfn))
                    if len(caller_fns) >= 4:
                        break

            votes: Counter[int] = Counter()
            cand_map = {c.rva: c for c in existing_cands}

            for cr, cfn in caller_fns:
                if cfn[0] in self._in_caller_corrob:
                    continue
                cres = self.match_function(cfn[0])
                if cres.next_rva is None:
                    continue
                n_cfn = self.next_idx.enclosing_function(cres.next_rva)
                if n_cfn is None:
                    continue
                nf_caller = self.next_idx.get_fn_features(*n_cfn)
                # Find call site inside n_cfn matching local window around `cr`
                best_ntgt: int | None = None
                best_lsc = 0.0
                second_lsc = 0.0
                for nsite, ntgt in nf_caller.call_sites:
                    # Only inspect calls targeting a plausible function (in existing cands or similar size)
                    nt_fn = self.next_idx.enclosing_function(ntgt)
                    if nt_fn is None:
                        continue
                    if ntgt not in cand_map:
                        nt_len = nt_fn[1] - nt_fn[0]
                        if abs(nt_len - p_len) > max(48, p_len // 2):
                            continue
                    lsc = self._local_window_score(cr, nsite, radius=32)
                    if lsc > best_lsc:
                        second_lsc = best_lsc
                        best_lsc = lsc
                        best_ntgt = ntgt
                    elif lsc > second_lsc:
                        second_lsc = lsc
                if best_ntgt is not None and best_lsc >= 0.72 and (best_lsc - second_lsc >= 0.04 or second_lsc == 0.0):
                    votes[best_ntgt] += 1

            if not votes:
                return existing_cands

            # Merge/boost candidates corroborated by callers
            updated: dict[int, CandidateMatch] = {c.rva: c for c in existing_cands}
            max_v = max(votes.values())
            for ntgt, vcnt in votes.items():
                nt_fn = self.next_idx.enclosing_function(ntgt)
                if nt_fn is None:
                    continue
                if ntgt not in updated:
                    sc, rsn = self._score_function_pair(p_feat, self.next_idx.get_fn_features(*nt_fn))
                    updated[ntgt] = CandidateMatch(rva=ntgt, score=sc, reason=rsn, fn_score=sc)
                base_c = updated[ntgt]
                # Only boost candidates that also match structurally!
                if base_c.fn_score >= 0.65:
                    boost = 0.14 * (vcnt / max_v)
                    new_sc = min(1.0, base_c.fn_score * 0.88 + boost)
                    updated[ntgt] = CandidateMatch(
                        rva=ntgt,
                        score=new_sc,
                        reason=f"{base_c.reason} caller_votes={vcnt}",
                        fn_score=base_c.fn_score,
                    )
            # Slightly dampen uncorroborated clones when another candidate has clear caller votes
            for rva, c in list(updated.items()):
                if rva not in votes and c.score >= 0.85:
                    updated[rva] = CandidateMatch(
                        rva=rva,
                        score=c.fn_score * 0.86,
                        reason=f"{c.reason} caller_votes=0",
                        fn_score=c.fn_score,
                    )
            out = sorted(updated.values(), key=lambda c: (-c.score, abs(c.rva - p_start)))
            return out
        finally:
            self._in_caller_corrob.discard(p_start)

    def _evaluate_fn_shortlist(
        self,
        p_start: int,
        p_feat: FnFeatures,
        shortlist: list[tuple[int, int]],
        already_scored: dict[int, CandidateMatch],
    ) -> list[CandidateMatch]:
        for n_start, n_end in shortlist:
            if n_start in already_scored:
                continue
            n_feat = self.next_idx.get_fn_features(n_start, n_end)
            sc, rsn = self._score_function_pair(p_feat, n_feat)
            already_scored[n_start] = CandidateMatch(rva=n_start, score=sc, reason=rsn, fn_score=sc)
        scored = [c for c in already_scored.values() if c.score >= 0.35]
        scored.sort(key=lambda c: (-c.score, abs(c.rva - p_start)))
        return scored

    def match_function(self, prev_rva: int) -> FnMatchResult:
        """Match a function entry RVA (or enclosing `.pdata` function) from prev_pe into next_pe."""
        prev_fn = self.prev_idx.enclosing_function(prev_rva)
        if prev_fn is None:
            return self._match_function_no_pdata(prev_rva)

        p_start, p_end = prev_fn
        cached = self._fn_match_cache.get(p_start)
        if cached is not None:
            return cached

        p_feat = self.prev_idx.get_fn_features(p_start, p_end)
        p_len = p_end - p_start
        cand_votes: Counter[tuple[int, int]] = Counter()
        scored_map: dict[int, CandidateMatch] = {}

        # Candidate generator 0: identical RVA in next_pe (instant UNCHANGED check)
        if p_start in self.next_idx.fn_start_set:
            n_fn = self.next_idx.enclosing_function(p_start)
            if n_fn is not None:
                cand_votes[n_fn] += 3

        # Candidate generator 1: .rdata string xrefs (O(log N) microseconds!)
        for s in sorted(p_feat.rdata_strings, key=len, reverse=True)[:10]:
            if len(s) < 5:
                continue
            srvas = self.next_idx.find_rdata_string_rvas(s, max_hits=4)
            if len(srvas) != 1:
                continue
            xrefs = self.next_idx.find_rdata_xrefs(srvas[0])
            if 1 <= len(xrefs) <= 40:
                weight = 6 if len(xrefs) <= 3 else 3
                for xr in xrefs:
                    n_fn = self.next_idx.enclosing_function(xr)
                    if n_fn is not None:
                        cand_votes[n_fn] += weight

        # Candidate generator 2: rare SDL DynAPI & IAT import callers (O(log N) microseconds!)
        for sidx in sorted(p_feat.called_sdl_indices):
            if self.next_idx.sdl_dynapi_base is not None and sidx < self.next_idx.sdl_dynapi_count:
                nslot = self.next_idx.sdl_dynapi_base + sidx * 8
                for nthunk in self.next_idx.slot_to_thunks.get(nslot, ()):
                    if nthunk not in self.next_idx.fn_start_set and (nthunk & 0xF) != 0:
                        continue
                    callers = self.next_idx.find_callers(nthunk)
                    if 1 <= len(callers) <= 40:
                        w = 5 if len(callers) <= 5 else 2
                        for cr in callers:
                            n_fn = self.next_idx.enclosing_function(cr)
                            if n_fn is not None:
                                cand_votes[n_fn] += w
        for sym in sorted(p_feat.called_imports):
            nslot = self.next_idx.symbol_to_iat.get(sym)
            if nslot is not None:
                for nthunk in self.next_idx.slot_to_thunks.get(nslot, ()):
                    callers = self.next_idx.find_callers(nthunk)
                    if 1 <= len(callers) <= 35:
                        for cr in callers:
                            n_fn = self.next_idx.enclosing_function(cr)
                            if n_fn is not None:
                                cand_votes[n_fn] += 3

        # Fast early-exit check after O(log N) semantic generators (avoids 28MB literal scans!)
        # Evaluate top-3 highest-voted candidates first to avoid decoding unrelated mega-functions.
        early_done = False
        if cand_votes:
            ranked_sem = [fn for fn, _ in cand_votes.most_common(12)]
            scored = self._evaluate_fn_shortlist(p_start, p_feat, ranked_sem[:3], scored_map)
            if scored and scored[0].score >= 0.86 and (len(scored) == 1 or scored[0].score - scored[1].score >= 0.12):
                early_done = True
            elif len(ranked_sem) > 3:
                # Filter out extreme size outliers (> 5x mismatch) on mega-functions before decoding
                filtered_rest = [
                    fn for fn in ranked_sem[3:]
                    if p_len < 2048 or (0.2 <= (fn[1] - fn[0]) / max(1, p_len) <= 5.0)
                ]
                scored = self._evaluate_fn_shortlist(p_start, p_feat, filtered_rest, scored_map)
                if scored and scored[0].score >= 0.86 and (len(scored) == 1 or scored[0].score - scored[1].score >= 0.12):
                    early_done = True

        # Candidate generator 3: incremental literal byte anchors (stop early once unique high-conf match found!)
        next_buf = self.next_idx.text_bytes
        next_va = self.next_idx.text_sec.va if self.next_idx.text_sec else 0
        if not early_done:
            for use_t2, min_len in ((False, 10), (False, 7), (True, 8)):
                anchors = _extract_literal_anchors(p_feat.insns, use_tier2=use_t2, min_len=min_len, max_anchors=5)
                for _off_rel, needle in anchors:
                    hits: list[int] = []
                    pos = 0
                    while len(hits) <= 50:
                        idx = next_buf.find(needle, pos)
                        if idx < 0:
                            break
                        hits.append(next_va + idx)
                        pos = idx + 1
                    if 1 <= len(hits) <= 50:
                        w = 5 if len(hits) <= 4 else (3 if len(hits) <= 15 else 1)
                        new_fns: list[tuple[int, int]] = []
                        for hr in hits:
                            n_fn = self.next_idx.enclosing_function(hr)
                            if n_fn is not None:
                                cand_votes[n_fn] += w
                                if n_fn[0] not in scored_map:
                                    new_fns.append(n_fn)
                        # Check if a unique rare anchor already nails it!
                        if new_fns and len(new_fns) <= 8:
                            scored = self._evaluate_fn_shortlist(p_start, p_feat, new_fns, scored_map)
                            if scored and scored[0].score >= 0.92 and (len(scored) == 1 or scored[0].score - scored[1].score >= 0.12):
                                early_done = True
                                break
                if early_done:
                    break

        # Candidate generator 4: size-bucket sweep for small functions (<= 96 bytes) if not early_done
        if not early_done and (p_len <= 96 or not cand_votes):
            lo_b = max(0, (p_len - 16) // 8)
            hi_b = (p_len + 24) // 8
            p_first = p_feat.tier2_tokens[0][:1] if p_feat.tier2_tokens else b""
            for bkt in range(lo_b, hi_b + 1):
                for n_fn in self.next_idx.fns_by_size_bucket.get(bkt, ()):
                    if n_fn in cand_votes:
                        continue
                    if p_first and self.next_idx.text_sec is not None:
                        rel0 = n_fn[0] - next_va
                        if 0 <= rel0 < len(next_buf) and next_buf[rel0 : rel0 + 1] != p_first:
                            continue
                    cand_votes[n_fn] += 1

        if not early_done:
            max_eval = 40 if p_len <= 96 else 24
            shortlist = [fn for fn, _ in cand_votes.most_common(max_eval)]
            scored = self._evaluate_fn_shortlist(p_start, p_feat, shortlist, scored_map)
        else:
            scored = sorted(
                (c for c in scored_map.values() if c.score >= 0.35),
                key=lambda c: (-c.score, abs(c.rva - p_start)),
            )

        # Candidate generator 5: caller-graph corroboration for tiny/unfound/tied functions!
        needs_caller_help = (
            not scored
            or scored[0].score < 0.72
            or (len(scored) > 1 and (scored[0].score - scored[1].score) < 0.05)
        )
        if needs_caller_help and p_len <= 1024:
            scored = self._caller_corroborate_function(p_start, p_feat, scored)

        if not scored:
            res = FnMatchResult(STATUS_NEEDS_MANUAL, p_start, None, 0.0, "no_candidates")
            self._fn_match_cache[p_start] = res
            return res

        best = scored[0]
        second = scored[1] if len(scored) > 1 else None
        margin = (best.score - second.score) if second is not None else 1.0

        if best.score >= 0.72 and (second is None or margin >= 0.05):
            st = STATUS_UNCHANGED if best.rva == p_start and best.score >= 0.90 else STATUS_AUTO_MATCHED
            res = FnMatchResult(st, p_start, best.rva, best.score, best.reason, scored[:5])
        elif best.score >= 0.55:
            why = f"close_runner_up(margin={margin:.3f})" if (second and margin < 0.05) else f"moderate_score({best.score:.2f})"
            res = FnMatchResult(STATUS_AMBIGUOUS, p_start, None, best.score, why, scored[:5])
        else:
            res = FnMatchResult(STATUS_NEEDS_MANUAL, p_start, None, best.score, f"low_score({best.score:.2f})", scored[:5])

        self._fn_match_cache[p_start] = res
        return res

    def _match_function_no_pdata(self, prev_rva: int) -> FnMatchResult:
        """Fallback function/window matcher for synthetic PEs without `.pdata`."""
        next_buf = self.next_idx.text_bytes
        if not next_buf or self.next_idx.text_sec is None:
            return FnMatchResult(STATUS_NEEDS_MANUAL, prev_rva, None, 0.0, "no_text_section")
        next_va = self.next_idx.text_sec.va
        raw = self.prev_idx.pe.read_rva(prev_rva, 48)
        if not raw:
            return FnMatchResult(STATUS_NEEDS_MANUAL, prev_rva, None, 0.0, "unreadable_prev")
        insns = decode_range(raw, 0, len(raw), prev_rva)
        if not insns:
            return FnMatchResult(STATUS_NEEDS_MANUAL, prev_rva, None, 0.0, "decode_failed")

        pat_len = min(len(raw), sum(i.length for i in insns[:8]))
        t1_b = b"".join(i.tier1_bytes for i in insns[:8])[:pat_len]
        t1_m = b"".join(i.tier1_mask() for i in insns[:8])[:pat_len]
        t2_b = b"".join(i.tier2_bytes for i in insns[:8])[:pat_len]
        t2_m = b"".join(i.tier2_mask() for i in insns[:8])[:pat_len]

        anchors = _extract_literal_anchors(insns[:8], use_tier2=True, min_len=3, max_anchors=4)
        cand_rvas: set[int] = set()
        if prev_rva >= next_va and (prev_rva - next_va) < len(next_buf):
            cand_rvas.add(prev_rva)
        for off_rel, needle in anchors:
            pos = 0
            while len(cand_rvas) < 200:
                idx = next_buf.find(needle, pos)
                if idx < 0:
                    break
                start_idx = idx - off_rel
                if 0 <= start_idx < len(next_buf):
                    cand_rvas.add(next_va + start_idx)
                pos = idx + 1

        scored: list[CandidateMatch] = []
        for crva in sorted(cand_rvas):
            off = crva - next_va
            if _masked_bytes_match(next_buf, off, t1_b, t1_m):
                sc = 1.0
                rsn = "tier1_masked_exact"
            elif _masked_bytes_match(next_buf, off, t2_b, t2_m):
                sc = 0.92
                rsn = "tier2_masked_exact"
            else:
                sc = self._local_window_score(prev_rva, crva, radius=32)
                rsn = f"window={sc:.2f}"
            if sc >= 0.55:
                scored.append(CandidateMatch(rva=crva, score=sc, reason=rsn, fn_score=sc))
        scored.sort(key=lambda c: (-c.score, abs(c.rva - prev_rva)))
        if not scored:
            return FnMatchResult(STATUS_NEEDS_MANUAL, prev_rva, None, 0.0, "no_window_match")
        best = scored[0]
        second = scored[1] if len(scored) > 1 else None
        margin = (best.score - second.score) if second is not None else 1.0
        if best.score >= 0.78 and (second is None or margin >= 0.05):
            st = STATUS_UNCHANGED if best.rva == prev_rva and best.score >= 0.95 else STATUS_AUTO_MATCHED
            return FnMatchResult(st, prev_rva, best.rva, best.score, best.reason, scored[:5])
        return FnMatchResult(STATUS_AMBIGUOUS, prev_rva, None, best.score, f"ambiguous(margin={margin:.3f})", scored[:5])

    def match_sdl_thunk(self, op: vpo.HookOp) -> SitePortResult:
        """Match a `48 FF 25 <rel32>` indirect thunk (`hook_sdl_thunk`) via IAT or SDL3 DynAPI."""
        assert op.expected_target is not None
        prev_rva = op.rva
        prev_slot = op.expected_target

        # Path 1: PE Import Directory (exact DLL!Symbol match)
        sym = self.prev_idx.iat_to_symbol.get(prev_slot)
        if sym is not None:
            next_slot = self.next_idx.symbol_to_iat.get(sym)
            if next_slot is None:
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                    STATUS_MISSING, reason=f"import_removed:{sym}",
                    prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva, 8, 16),
                )
            thunks = self.next_idx.slot_to_thunks.get(next_slot, [])
            if len(thunks) == 1:
                nt = thunks[0]
                st = STATUS_UNCHANGED if (nt == prev_rva and next_slot == prev_slot) else STATUS_AUTO_MATCHED
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                    st, next_rva=nt, next_target=next_slot, confidence=1.0,
                    reason=f"iat_symbol:{sym}",
                    candidates=[CandidateMatch(rva=nt, target_rva=next_slot, score=1.0, reason=f"iat:{sym}")],
                )
            if len(thunks) > 1:
                # Filter standalone entry thunks (exclude mid-function tail jumps)
                standalone = [t for t in thunks if t in self.next_idx.fn_start_set or (t & 0xF) == 0]
                if len(standalone) == 1:
                    nt = standalone[0]
                    st = STATUS_UNCHANGED if (nt == prev_rva and next_slot == prev_slot) else STATUS_AUTO_MATCHED
                    return SitePortResult(
                        op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                        st, next_rva=nt, next_target=next_slot, confidence=0.99,
                        reason=f"iat_symbol:{sym}+standalone",
                        candidates=[CandidateMatch(rva=nt, target_rva=next_slot, score=0.99, reason=f"iat:{sym}")],
                    )
                cands = [CandidateMatch(rva=t, target_rva=next_slot, score=0.85, reason=f"iat:{sym}") for t in thunks[:5]]
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                    STATUS_AMBIGUOUS, confidence=0.85, reason=f"multiple_thunks_for_import:{sym}",
                    candidates=cands,
                    prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva, 8, 16),
                )
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                STATUS_NEEDS_MANUAL, reason=f"no_thunk_for_import:{sym}",
                prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva, 8, 16),
            )

        # Path 2: SDL3 DynAPI jump table (verified by index + default-stub back-pointer & masked bytes)
        sidx = self.prev_idx.sdl_slot_index(prev_slot)
        if sidx is not None and self.next_idx.sdl_dynapi_base is not None:
            if sidx < self.next_idx.sdl_dynapi_count:
                next_slot = self.next_idx.sdl_dynapi_base + sidx * 8
                verified_stub = False
                n_stub_fn: tuple[int, int] | None = None
                p_stub_va = self.prev_idx.pe.read_u64_rva(prev_slot)
                n_stub_va = self.next_idx.pe.read_u64_rva(next_slot)
                if (
                    p_stub_va and n_stub_va
                    and p_stub_va >= self.prev_idx.pe.image_base
                    and n_stub_va >= self.next_idx.pe.image_base
                ):
                    p_stub_rva = p_stub_va - self.prev_idx.pe.image_base
                    n_stub_rva = n_stub_va - self.next_idx.pe.image_base
                    p_fn = self.prev_idx.enclosing_function(p_stub_rva)
                    n_fn = self.next_idx.enclosing_function(n_stub_rva)
                    n_stub_fn = n_fn
                    if p_fn and n_fn:
                        pf = self.prev_idx.get_fn_features(*p_fn)
                        nf = self.next_idx.get_fn_features(*n_fn)
                        stub_sim = _token_seq_sim(pf.tier1_tokens, nf.tier1_tokens)
                        jumps_back = any(ins.is_rip_indirect and ins.rip_target == next_slot for ins in nf.insns)
                        if stub_sim >= 0.85 and jumps_back:
                            verified_stub = True

                # Exclude the mid-function tail `jmp [slot]` inside `SDL_*_DEFAULT`!
                raw_thunks = self.next_idx.slot_to_thunks.get(next_slot, [])
                thunks = [
                    t for t in raw_thunks
                    if not (n_stub_fn is not None and n_stub_fn[0] <= t < n_stub_fn[1])
                ]
                if len(thunks) > 1:
                    aligned = [t for t in thunks if t in self.next_idx.fn_start_set or (t & 0xF) == 0]
                    if len(aligned) == 1:
                        thunks = aligned

                if verified_stub and len(thunks) == 1:
                    nt = thunks[0]
                    st = STATUS_UNCHANGED if (nt == prev_rva and next_slot == prev_slot) else STATUS_AUTO_MATCHED
                    return SitePortResult(
                        op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                        st, next_rva=nt, next_target=next_slot, confidence=0.99,
                        reason=f"sdl_dynapi_idx={sidx}+stub_verified",
                        candidates=[CandidateMatch(rva=nt, target_rva=next_slot, score=0.99, reason=f"sdl_idx={sidx}")],
                    )
                if raw_thunks:
                    cands = [CandidateMatch(rva=t, target_rva=next_slot, score=0.75, reason=f"sdl_idx={sidx}") for t in raw_thunks[:5]]
                    return SitePortResult(
                        op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                        STATUS_AMBIGUOUS, confidence=0.75,
                        reason=f"sdl_dynapi_idx={sidx}_unverified_or_multi(verified={verified_stub},n={len(thunks)})",
                        candidates=cands,
                        prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva, 8, 16),
                    )

        # Path 3: Fallback for synthetic PEs or standalone `48 FF 25` thunks without import/dynapi table
        raw_next = self.next_idx.pe.read_rva(prev_rva, 7)
        if raw_next is not None and raw_next[:3] == b"\x48\xff\x25":
            rel = struct.unpack_from("<i", raw_next, 3)[0]
            got_slot = (prev_rva + 7 + rel) & 0xFFFFFFFF
            if got_slot == prev_slot:
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                    STATUS_UNCHANGED, next_rva=prev_rva, next_target=got_slot, confidence=0.95,
                    reason="exact_same_rva_and_slot",
                )
        prev_callers = self.prev_idx.find_callers(prev_rva)
        if prev_callers:
            vote: Counter[tuple[int, int]] = Counter()
            for cr in prev_callers[:8]:
                fn_res = self.match_function(cr)
                if fn_res.next_rva is not None:
                    n_fn = self.next_idx.enclosing_function(fn_res.next_rva)
                    if n_fn:
                        nf = self.next_idx.get_fn_features(*n_fn)
                        for nsite, ntgt in nf.call_sites:
                            nslot = self.next_idx.thunk_to_slot.get(ntgt)
                            if nslot is not None:
                                if self._local_window_score(cr, nsite, radius=24) >= 0.72:
                                    vote[(ntgt, nslot)] += 1
            if vote:
                ranked = vote.most_common(5)
                best_pair, best_cnt = ranked[0]
                if len(ranked) == 1 or best_cnt > ranked[1][1]:
                    nt, ns = best_pair
                    st = STATUS_UNCHANGED if (nt == prev_rva and ns == prev_slot) else STATUS_AUTO_MATCHED
                    return SitePortResult(
                        op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
                        st, next_rva=nt, next_target=ns, confidence=0.88,
                        reason=f"caller_corroborated(votes={best_cnt})",
                        candidates=[CandidateMatch(rva=t, target_rva=s, score=0.88) for (t, s), _ in ranked],
                    )
        return SitePortResult(
            op.mod, op.file, op.kind, op.detail, prev_rva, op.length, prev_slot, None,
            STATUS_NEEDS_MANUAL, reason="thunk_unresolved",
            prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva, 8, 16),
        )

    def match_hook_call(self, op: vpo.HookOp) -> SitePortResult:
        """Double-lock match for an `E8`/`E9` call site (caller function + callee target + local window)."""
        assert op.expected_target is not None
        prev_rva = op.rva
        prev_tgt = op.expected_target

        # Stage 0: Fast exact-same-RVA check (with local context corroboration)
        raw_same = self.next_idx.pe.read_rva(prev_rva, 5)
        if raw_same is not None and raw_same[0] in (0xE8, 0xE9):
            rel = struct.unpack_from("<i", raw_same, 1)[0]
            got_tgt = (prev_rva + 5 + rel) & 0xFFFFFFFF
            if got_tgt == prev_tgt:
                lsc = self._local_window_score(prev_rva, prev_rva, radius=32)
                if lsc >= 0.88:
                    return SitePortResult(
                        op.mod, op.file, op.kind, op.detail, prev_rva, 5, prev_tgt, None,
                        STATUS_UNCHANGED, next_rva=prev_rva, next_target=prev_tgt,
                        confidence=lsc, reason=f"same_rva_and_target(win={lsc:.2f})",
                        candidates=[CandidateMatch(rva=prev_rva, target_rva=prev_tgt, score=lsc, local_score=lsc)],
                    )

        # Match callee target (can be a thunk OR a regular .pdata function)
        tgt_cands: dict[int, float] = {}
        prev_tgt_fn = self.prev_idx.enclosing_function(prev_tgt)
        if prev_tgt in self.prev_idx.thunk_to_slot:
            th_op = vpo.HookOp(op.mod, op.file, "hook_sdl_thunk", prev_tgt, 7, expected_target=self.prev_idx.thunk_to_slot[prev_tgt])
            th_res = self.match_sdl_thunk(th_op)
            if th_res.next_rva is not None:
                tgt_cands[th_res.next_rva] = th_res.confidence
            for c in th_res.candidates:
                tgt_cands[c.rva] = max(tgt_cands.get(c.rva, 0.0), c.score)
        else:
            tgt_fn_res = self.match_function(prev_tgt)
            if tgt_fn_res.next_rva is not None:
                tgt_cands[tgt_fn_res.next_rva] = tgt_fn_res.confidence
            for c in tgt_fn_res.candidates:
                tgt_cands[c.rva] = max(tgt_cands.get(c.rva, 0.0), c.score)

        # Match enclosing caller function
        prev_caller_fn = self.prev_idx.enclosing_function(prev_rva)
        caller_res = self.match_function(prev_rva)
        caller_cands: dict[tuple[int, int], float] = {}
        if caller_res.next_rva is not None:
            n_fn = self.next_idx.enclosing_function(caller_res.next_rva)
            if n_fn is not None:
                caller_cands[n_fn] = caller_res.confidence
        for c in caller_res.candidates[:4]:
            n_fn = self.next_idx.enclosing_function(c.rva)
            if n_fn is not None:
                caller_cands[n_fn] = max(caller_cands.get(n_fn, 0.0), c.score)

        prev_rel_pos = (
            (prev_rva - prev_caller_fn[0]) / max(1, prev_caller_fn[1] - prev_caller_fn[0])
            if prev_caller_fn is not None
            else 0.5
        )
        prev_fn_len = (prev_caller_fn[1] - prev_caller_fn[0]) if prev_caller_fn is not None else 64

        pair_meta: dict[tuple[int, int], tuple[float, float]] = {}

        # Source A: calls inside matched caller function(s)
        for n_fn, c_sc in caller_cands.items():
            nf = self.next_idx.get_fn_features(*n_fn)
            for nsite, ntgt in nf.call_sites:
                if ntgt in tgt_cands:
                    pair_meta[(nsite, ntgt)] = (c_sc, tgt_cands[ntgt])
                elif not tgt_cands and c_sc >= 0.78:
                    # Directly score candidate callee against prev_tgt_fn instead of using a blind placeholder!
                    t_sc = 0.0
                    nt_fn = self.next_idx.enclosing_function(ntgt)
                    if prev_tgt_fn is not None and nt_fn is not None:
                        pf_t = self.prev_idx.get_fn_features(*prev_tgt_fn)
                        nf_t = self.next_idx.get_fn_features(*nt_fn)
                        t_sc, _ = self._score_function_pair(pf_t, nf_t)
                    if t_sc >= 0.55:
                        pair_meta[(nsite, ntgt)] = (c_sc, t_sc)

        # Source B: callers of matched target(s) across .text (only when caller didn't already uniquely lock it)
        need_source_b = (not pair_meta) or (caller_res.next_rva is None)
        if need_source_b:
            for ntgt, t_sc in sorted(tgt_cands.items(), key=lambda kv: -kv[1])[:3]:
                if t_sc < 0.70:
                    continue
                callers = self.next_idx.find_callers(ntgt)
                if len(callers) <= 250:
                    for nsite in callers:
                        if (nsite, ntgt) in pair_meta:
                            continue
                        n_fn = self.next_idx.enclosing_function(nsite)
                        c_sc = caller_cands.get(n_fn, 0.0) if n_fn is not None else 0.0
                        if c_sc == 0.0 and n_fn is not None and prev_caller_fn is not None:
                            if len(callers) <= 40 or self._local_window_score(prev_rva, nsite, radius=24) >= 0.55:
                                pf = self.prev_idx.get_fn_features(*prev_caller_fn)
                                nf = self.next_idx.get_fn_features(*n_fn)
                                c_sc, _ = self._score_function_pair(pf, nf)
                        pair_meta[(nsite, ntgt)] = (c_sc, t_sc)

        # Source C: fallback for synthetic PEs without .pdata
        if prev_caller_fn is None and caller_res.next_rva is not None:
            raw_c = self.next_idx.pe.read_rva(caller_res.next_rva, 5)
            if raw_c and raw_c[0] in (0xE8, 0xE9):
                rel = struct.unpack_from("<i", raw_c, 1)[0]
                ntgt = (caller_res.next_rva + 5 + rel) & 0xFFFFFFFF
                t_sc = tgt_cands.get(ntgt, 0.75)
                pair_meta[(caller_res.next_rva, ntgt)] = (caller_res.confidence, t_sc)

        # Check for a mathematically unique 1-to-1 call-graph edge:
        # prev_caller_fn calls prev_tgt exactly once, and uniquely matched next_caller_fn calls
        # uniquely matched next_tgt exactly once.
        prev_calls_to_tgt = 0
        if prev_caller_fn is not None:
            pf_caller = self.prev_idx.get_fn_features(*prev_caller_fn)
            prev_calls_to_tgt = sum(1 for _s, t in pf_caller.call_sites if t == prev_tgt)

        unique_1to1_edge: tuple[int, int] | None = None
        if (
            prev_calls_to_tgt == 1
            and caller_res.next_rva is not None
            and caller_res.confidence >= 0.75
            and len(tgt_cands) >= 1
        ):
            top_ntgt, top_tsc = max(tgt_cands.items(), key=lambda kv: kv[1])
            n_caller_fn = self.next_idx.enclosing_function(caller_res.next_rva)
            if top_tsc >= 0.85 and n_caller_fn is not None:
                nf_caller = self.next_idx.get_fn_features(*n_caller_fn)
                matching_edges = [s for s, t in nf_caller.call_sites if t == top_ntgt]
                if len(matching_edges) == 1:
                    unique_1to1_edge = (matching_edges[0], top_ntgt)

        scored: list[CandidateMatch] = []
        for (nsite, ntgt), (c_sc, t_sc) in pair_meta.items():
            l_sc = self._local_window_score(prev_rva, nsite, radius=48)
            is_u11 = (unique_1to1_edge == (nsite, ntgt))
            if l_sc < 0.45 and not is_u11:
                continue
            n_fn = self.next_idx.enclosing_function(nsite)
            if n_fn is not None and prev_caller_fn is not None:
                n_rel_pos = (nsite - n_fn[0]) / max(1, n_fn[1] - n_fn[0])
                pos_sim = max(0.0, 1.0 - abs(prev_rel_pos - n_rel_pos) * (2.5 if prev_fn_len >= 256 else 1.5))
                total = 0.46 * l_sc + 0.24 * t_sc + 0.24 * c_sc + 0.06 * pos_sim
            else:
                total = 0.62 * l_sc + 0.38 * t_sc

            if tgt_cands and ntgt not in tgt_cands:
                total *= 0.72
            rsn = f"win={l_sc:.2f} caller={c_sc:.2f} target={t_sc:.2f}"
            if is_u11:
                rsn += " unique_1to1_edge"
            scored.append(
                CandidateMatch(
                    rva=nsite,
                    target_rva=ntgt,
                    score=total,
                    reason=rsn,
                    local_score=l_sc,
                    fn_score=c_sc,
                    target_score=t_sc,
                )
            )

        scored.sort(key=lambda c: (-c.score, abs(c.rva - prev_rva)))
        if not scored:
            st = STATUS_MISSING if (caller_res.next_rva is not None and tgt_cands) else STATUS_NEEDS_MANUAL
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, 5, prev_tgt, None,
                st, reason="no_matching_call_site_in_caller_or_target",
                prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
            )

        best = scored[0]
        second = scored[1] if len(scored) > 1 else None
        margin = (best.score - second.score) if second is not None else 1.0

        strong_auto = (
            best.score >= 0.74
            and best.local_score >= 0.64
            and best.target_score >= 0.65
            and (second is None or margin >= 0.045)
        )
        unique_call_in_fn = (
            best.fn_score >= 0.78
            and best.target_score >= 0.78
            and best.local_score >= 0.56
            and (second is None or (second.fn_score < 0.70 and margin >= 0.05) or margin >= 0.08)
        )
        unique_edge_lock = (
            unique_1to1_edge is not None
            and (best.rva, best.target_rva) == unique_1to1_edge
            and (second is None or second.fn_score < 0.70 or margin >= 0.12)
        )

        if strong_auto or unique_call_in_fn or unique_edge_lock:
            st = STATUS_UNCHANGED if (best.rva == prev_rva and best.target_rva == prev_tgt) else STATUS_AUTO_MATCHED
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, 5, prev_tgt, None,
                st, next_rva=best.rva, next_target=best.target_rva,
                confidence=best.score, reason=best.reason, candidates=scored[:5],
            )

        if best.score >= 0.56:
            why = f"ambiguous_call(top={best.score:.2f},margin={margin:.3f})"
            cand_dis = {f"0x{c.rva:X}": _disassemble_snippet(self.next_idx.pe, c.rva) for c in scored[:3]}
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, 5, prev_tgt, None,
                STATUS_AMBIGUOUS, confidence=best.score, reason=why, candidates=scored[:5],
                prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
                candidate_disasm=cand_dis,
            )

        return SitePortResult(
            op.mod, op.file, op.kind, op.detail, prev_rva, 5, prev_tgt, None,
            STATUS_NEEDS_MANUAL, confidence=best.score, reason=f"low_confidence({best.score:.2f})",
            candidates=scored[:5],
            prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
        )

    def match_hook_jump_or_patch(self, op: vpo.HookOp) -> SitePortResult:
        """Match a `hook_jump` or `patch_bytes` site, including intra-instruction byte patches."""
        assert op.expected_bytes is not None
        prev_rva = op.rva
        exp = op.expected_bytes
        exp_len = len(exp)
        exp_hex = exp.hex()

        # Stage 0: Fast exact-same-RVA check (with local window check)
        raw_same = self.next_idx.pe.read_rva(prev_rva, exp_len)
        if raw_same == exp:
            lsc = self._local_window_score(prev_rva, prev_rva, radius=32)
            if lsc >= 0.88:
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
                    STATUS_UNCHANGED, next_rva=prev_rva, next_expected_hex=exp_hex,
                    bytes_changed=False, confidence=lsc, reason=f"exact_same_rva(win={lsc:.2f})",
                    candidates=[CandidateMatch(rva=prev_rva, score=lsc, local_score=lsc, next_bytes_hex=exp_hex)],
                )

        prev_fn = self.prev_idx.enclosing_function(prev_rva)

        # Detect intra-instruction patch offsets (common for 1–4 byte immediate/displacement patch_bytes!)
        intra_off = 0
        anchor_rva = prev_rva
        if prev_fn is not None:
            pf = self.prev_idx.get_fn_features(*prev_fn)
            pos = bisect.bisect_right(pf.insn_rvas, prev_rva) - 1
            if 0 <= pos < len(pf.insns):
                enc_ins = pf.insns[pos]
                if enc_ins.rva < prev_rva < enc_ins.rva + enc_ins.length:
                    anchor_rva = enc_ins.rva
                    intra_off = prev_rva - enc_ins.rva

        span_len = exp_len + intra_off
        span_bytes = self.prev_idx.pe.read_rva(anchor_rva, span_len) or exp
        prev_insns = decode_range(span_bytes, 0, len(span_bytes), anchor_rva)
        t1_b = b"".join(i.tier1_bytes for i in prev_insns)[: len(span_bytes)]
        t1_m = b"".join(i.tier1_mask() for i in prev_insns)[: len(span_bytes)]
        t2_b = b"".join(i.tier2_bytes for i in prev_insns)[: len(span_bytes)]
        t2_m = b"".join(i.tier2_mask() for i in prev_insns)[: len(span_bytes)]

        fn_res = self.match_function(anchor_rva)
        fn_cands: list[tuple[tuple[int, int], float]] = []
        seen_fns: set[tuple[int, int]] = set()
        if fn_res.next_rva is not None:
            n_fn = self.next_idx.enclosing_function(fn_res.next_rva)
            if n_fn is not None:
                fn_cands.append((n_fn, fn_res.confidence))
                seen_fns.add(n_fn)
        for c in fn_res.candidates[:4]:
            n_fn = self.next_idx.enclosing_function(c.rva)
            if n_fn is not None and n_fn not in seen_fns:
                fn_cands.append((n_fn, c.score))
                seen_fns.add(n_fn)

        next_buf = self.next_idx.text_bytes
        next_va = self.next_idx.text_sec.va if self.next_idx.text_sec else 0

        prev_rel_pos = (
            (anchor_rva - prev_fn[0]) / max(1, prev_fn[1] - prev_fn[0])
            if prev_fn is not None
            else 0.5
        )
        prev_fn_len = (prev_fn[1] - prev_fn[0]) if prev_fn is not None else 64

        cand_sites: dict[int, float] = {}  # cand_anchor_rva -> fn_score
        p_ins0_t3 = prev_insns[0].tier3_tag if prev_insns else b""
        for n_fn, f_sc in fn_cands:
            nf = self.next_idx.get_fn_features(*n_fn)
            for ins in nf.insns:
                off = ins.rva - next_va
                if (
                    next_buf[off : off + len(span_bytes)] == span_bytes
                    or _masked_bytes_match(next_buf, off, t1_b, t1_m)
                    or _masked_bytes_match(next_buf, off, t2_b, t2_m)
                    or (p_ins0_t3 and ins.tier3_tag == p_ins0_t3)
                ):
                    cand_sites[ins.rva] = max(cand_sites.get(ins.rva, 0.0), f_sc)

        # Only do a 28MB full-.text exact-bytes fallback if enclosing function didn't already give candidates
        if not cand_sites and exp_len >= 6 and next_buf:
            direct_cands: list[int] = []
            pos = 0
            while len(direct_cands) <= 40:
                idx = next_buf.find(span_bytes, pos)
                if idx < 0:
                    break
                direct_cands.append(next_va + idx)
                pos = idx + 1
            if len(direct_cands) <= 40:
                for crva in direct_cands:
                    n_fn = self.next_idx.enclosing_function(crva)
                    f_sc = 0.0
                    if n_fn is not None and prev_fn is not None:
                        pf = self.prev_idx.get_fn_features(*prev_fn)
                        nf = self.next_idx.get_fn_features(*n_fn)
                        f_sc, _ = self._score_function_pair(pf, nf)
                    elif prev_fn is None:
                        f_sc = 0.85
                    cand_sites[crva] = f_sc

        # Synthetic PE without .pdata fallback
        if prev_fn is None and not cand_sites and next_buf:
            anchors = _extract_literal_anchors(prev_insns, use_tier2=True, min_len=2, max_anchors=3)
            for off_rel, needle in anchors:
                pos = 0
                hits = 0
                while hits < 100:
                    idx = next_buf.find(needle, pos)
                    if idx < 0:
                        break
                    s_off = idx - off_rel
                    if 0 <= s_off < len(next_buf) and _masked_bytes_match(next_buf, s_off, t2_b, t2_m):
                        cand_sites[next_va + s_off] = 0.85
                    hits += 1
                    pos = idx + 1

        scored: list[CandidateMatch] = []
        for cand_anchor, f_sc in cand_sites.items():
            off = cand_anchor - next_va
            ns = next_buf[off : off + len(span_bytes)]
            if len(ns) != len(span_bytes):
                continue
            cand_site = cand_anchor + intra_off
            nb = next_buf[off + intra_off : off + intra_off + exp_len]
            if len(nb) != exp_len:
                continue

            if ns == span_bytes:
                site_sc = 1.0
                tier_lbl = "exact"
            elif _masked_bytes_match(next_buf, off, t1_b, t1_m):
                site_sc = 0.96
                tier_lbl = "rel_rip_shifted"
            elif _masked_bytes_match(next_buf, off, t2_b, t2_m):
                site_sc = 0.92
                tier_lbl = "struct_disp_shifted"
            else:
                n_span = decode_range(ns, 0, len(ns), cand_anchor)
                t3_s = _token_seq_sim([i.tier3_tag for i in prev_insns], [i.tier3_tag for i in n_span])
                if intra_off > 0 and nb == exp and t3_s >= 0.85:
                    site_sc = 0.90
                    tier_lbl = "intra_insn_reg_shifted"
                else:
                    site_sc = 0.84 * t3_s
                    tier_lbl = "opcode_skeleton"

            if site_sc < 0.65:
                continue
            l_sc = self._local_window_score(anchor_rva, cand_anchor, radius=48)
            if l_sc < 0.48:
                continue

            n_fn = self.next_idx.enclosing_function(cand_anchor)
            if n_fn is not None and prev_fn is not None:
                n_rel = (cand_anchor - n_fn[0]) / max(1, n_fn[1] - n_fn[0])
                pos_sim = max(0.0, 1.0 - abs(prev_rel_pos - n_rel) * (2.5 if prev_fn_len >= 256 else 1.5))
                total = 0.36 * site_sc + 0.36 * l_sc + 0.22 * f_sc + 0.06 * pos_sim
            else:
                total = 0.50 * site_sc + 0.50 * l_sc

            scored.append(
                CandidateMatch(
                    rva=cand_site,
                    score=total,
                    reason=f"{tier_lbl} win={l_sc:.2f} fn={f_sc:.2f}",
                    local_score=l_sc,
                    fn_score=f_sc,
                    next_bytes_hex=nb.hex(),
                )
            )

        scored.sort(key=lambda c: (-c.score, abs(c.rva - prev_rva)))
        if not scored:
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
                STATUS_NEEDS_MANUAL, reason="no_matching_patch_site",
                prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
            )

        best = scored[0]
        second = scored[1] if len(scored) > 1 else None
        margin = (best.score - second.score) if second is not None else 1.0

        if best.score >= 0.78 and best.local_score >= 0.64 and (second is None or margin >= 0.045):
            nb_hex = best.next_bytes_hex or ""
            changed = (nb_hex != exp_hex)
            # A matching site can still have a different operand position or patch length.
            if changed and op.kind == "patch_bytes":
                return SitePortResult(
                    op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
                    STATUS_NEEDS_MANUAL, confidence=best.score, reason="changed_patch_bytes",
                    candidates=scored[:5], prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
                )
            st = STATUS_UNCHANGED if (best.rva == prev_rva and not changed) else STATUS_AUTO_MATCHED
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
                st, next_rva=best.rva, next_expected_hex=nb_hex, bytes_changed=changed,
                confidence=best.score, reason=best.reason, candidates=scored[:5],
            )

        if best.score >= 0.58:
            why = f"ambiguous_site(top={best.score:.2f},margin={margin:.3f})"
            cand_dis = {f"0x{c.rva:X}": _disassemble_snippet(self.next_idx.pe, c.rva) for c in scored[:3]}
            return SitePortResult(
                op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
                STATUS_AMBIGUOUS, confidence=best.score, reason=why, candidates=scored[:5],
                prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
                candidate_disasm=cand_dis,
            )

        return SitePortResult(
            op.mod, op.file, op.kind, op.detail, prev_rva, exp_len, None, exp_hex,
            STATUS_NEEDS_MANUAL, confidence=best.score, reason=f"low_confidence({best.score:.2f})",
            candidates=scored[:5],
            prev_disasm=_disassemble_snippet(self.prev_idx.pe, prev_rva),
        )

    def match_op(self, op: vpo.HookOp) -> SitePortResult:
        ckey = (op.kind, op.rva, op.length, op.expected_target, op.expected_bytes)
        cached = self._op_match_cache.get(ckey)
        if cached is not None:
            return SitePortResult(
                mod=op.mod,
                file=op.file,
                kind=op.kind,
                detail=op.detail,
                prev_rva=cached.prev_rva,
                prev_length=cached.prev_length,
                prev_target=cached.prev_target,
                prev_expected_hex=cached.prev_expected_hex,
                status=cached.status,
                next_rva=cached.next_rva,
                next_target=cached.next_target,
                next_expected_hex=cached.next_expected_hex,
                bytes_changed=cached.bytes_changed,
                confidence=cached.confidence,
                reason=cached.reason,
                candidates=list(cached.candidates),
                prev_disasm=list(cached.prev_disasm),
                candidate_disasm=dict(cached.candidate_disasm),
            )

        if op.kind == "hook_sdl_thunk":
            res = self.match_sdl_thunk(op)
        elif op.kind == "hook_call":
            res = self.match_hook_call(op)
        elif op.kind in ("hook_jump", "patch_bytes"):
            res = self.match_hook_jump_or_patch(op)
        else:
            res = SitePortResult(
                op.mod, op.file, op.kind, op.detail, op.rva, op.length, op.expected_target,
                op.expected_bytes.hex() if op.expected_bytes else None,
                STATUS_UNCHANGED, next_rva=op.rva, confidence=1.0, reason="non_code_op",
            )
        self._op_match_cache[ckey] = res
        return res

    def apply_collision_guard(self, results: list[SitePortResult]) -> None:
        """Prevent two distinct prev RVAs in the same (mod, file, kind) from silently collapsing onto one next RVA."""
        by_target: dict[tuple[str, str, str, int], list[SitePortResult]] = defaultdict(list)
        for r in results:
            if r.status in (STATUS_UNCHANGED, STATUS_AUTO_MATCHED) and r.next_rva is not None:
                by_target[(r.mod, r.file, r.kind, r.next_rva)].append(r)

        for _key, group in by_target.items():
            distinct_prevs = {r.prev_rva for r in group}
            if len(distinct_prevs) <= 1:
                continue

            def _strength(r: SitePortResult) -> tuple[float, float]:
                lsc = r.candidates[0].local_score if r.candidates else r.confidence
                return (lsc, r.confidence)

            group.sort(key=_strength, reverse=True)
            top = group[0]
            runner = group[1]
            top_l, top_c = _strength(top)
            run_l, run_c = _strength(runner)
            if top_l >= 0.85 and (top_l - run_l >= 0.12 or top_c - run_c >= 0.12):
                for weaker in group[1:]:
                    weaker.status = STATUS_MISSING if weaker.kind == "hook_call" else STATUS_NEEDS_MANUAL
                    weaker.reason = f"collision_with_0x{top.prev_rva:X}->0x{top.next_rva:X} ({weaker.reason})"
                    weaker.next_rva = None
                    weaker.next_target = None
                    weaker.prev_disasm = _disassemble_snippet(self.prev_idx.pe, weaker.prev_rva)
            else:
                for item in group:
                    item.status = STATUS_AMBIGUOUS
                    item.reason = f"multi_prev_collision_on_0x{item.next_rva:X} ({item.reason})"
                    item.next_rva = None
                    item.next_target = None
                    item.prev_disasm = _disassemble_snippet(self.prev_idx.pe, item.prev_rva)


# ---------------------------------------------------------------------------
# Host (`host/host.cpp`) profile parser & porter
# ---------------------------------------------------------------------------

def parse_host_profiles(build_id: str) -> tuple[list[vpo.HookOp], dict[str, object]]:
    """Parse host/host.cpp graphics + MOD SETTINGS hook ops and ModSettingsBuildTable for `build_id`."""
    host_ops: list[vpo.HookOp] = []
    if build_id in vpo.HOST_GRAPHICS_HOOKS:
        g_call, g_tgt = vpo.HOST_GRAPHICS_HOOKS[build_id]
        host_ops.append(vpo.HookOp("<host>", "host.cpp", "hook_call", g_call, 5, expected_target=g_tgt, detail="graphics_tail"))
    if build_id in vpo.HOST_MOD_SETTINGS_HOOKS:
        for lbl, h_call, h_tgt in vpo.HOST_MOD_SETTINGS_HOOKS[build_id]:
            host_ops.append(vpo.HookOp("<host>", "host.cpp", "hook_call", h_call, 5, expected_target=h_tgt, detail=lbl))

    host_cpp = ROOT / "host" / "host.cpp"
    table: dict[str, object] = {}
    if host_cpp.is_file():
        clean = vpo._strip_comments(host_cpp.read_text(encoding="utf-8", errors="ignore"))
        profiles = vpo._parse_profile_structs(clean, {})
        table = profiles.get(f"kModSettings{build_id}", {})
    return host_ops, table


def port_host_table(
    matcher: BinaryPortMatcher,
    prev_table: dict[str, object],
    host_op_results: list[SitePortResult],
) -> dict[str, dict[str, Any]]:
    """Port every field of `host/host.cpp`'s `ModSettingsBuildTable`."""
    out: dict[str, dict[str, Any]] = {}
    op_by_prev = {r.prev_rva: r for r in host_op_results}

    for fname, val in prev_table.items():
        if fname == "async_key_state" and isinstance(val, int):
            sym = matcher.prev_idx.iat_to_symbol.get(val)
            nslot = matcher.next_idx.symbol_to_iat.get(sym) if sym else None
            if nslot is not None:
                st = STATUS_UNCHANGED if nslot == val else STATUS_AUTO_MATCHED
                out[fname] = {"prev": val, "next": nslot, "status": st, "reason": f"iat:{sym}"}
            else:
                out[fname] = {"prev": val, "next": None, "status": STATUS_NEEDS_MANUAL, "reason": "iat_missing"}
        elif isinstance(val, list):
            arr_entries: list[dict[str, Any]] = []
            for rva in val:
                op_r = op_by_prev.get(int(rva))
                if op_r is not None:
                    arr_entries.append({"prev": int(rva), "next": op_r.next_rva, "status": op_r.status, "reason": op_r.reason})
                else:
                    fr = matcher.match_function(int(rva))
                    arr_entries.append({"prev": int(rva), "next": fr.next_rva, "status": fr.status, "reason": fr.reason})
            unchanged = arr_entries and all(
                e["status"] == STATUS_UNCHANGED and e["prev"] == e["next"] for e in arr_entries
            )
            out[fname] = {"prev": val, "next": [e["next"] for e in arr_entries], "entries": arr_entries,
                          "status": STATUS_UNCHANGED if unchanged else STATUS_NEEDS_MANUAL}
        elif isinstance(val, int):
            if val in op_by_prev:
                op_r = op_by_prev[val]
                out[fname] = {"prev": val, "next": op_r.next_rva, "status": op_r.status, "reason": op_r.reason}
            else:
                fr = matcher.match_function(val)
                out[fname] = {"prev": val, "next": fr.next_rva, "status": fr.status, "reason": fr.reason}
    return out


# ---------------------------------------------------------------------------
# Struct-offset contract verifier & immediate-displacement shift detector
# ---------------------------------------------------------------------------

def detect_displacement_shift(
    prev_idx: PeIndex,
    next_idx: PeIndex,
    prev_anchor_rva: int,
    next_anchor_rva: int,
    window_len: int,
    prev_offset: int,
    *,
    is_immediate: bool = False,
) -> tuple[str, int | None, str, list[int]]:
    """Compare decoded instructions referencing `prev_offset` in prev vs next windows to detect field/stride shifts."""
    p_fn = prev_idx.enclosing_function(prev_anchor_rva)
    n_fn = next_idx.enclosing_function(next_anchor_rva)
    p_len = max(window_len, p_fn[1] - p_fn[0]) if (p_fn and p_fn[0] == prev_anchor_rva and (p_fn[1] - p_fn[0]) <= 0x6000) else window_len
    n_len = max(window_len + 0x120, n_fn[1] - n_fn[0]) if (n_fn and n_fn[0] == next_anchor_rva and (n_fn[1] - n_fn[0]) <= 0x6000) else max(window_len + 0x120, window_len * 2)

    p_insns = prev_idx.decode_rva_range(prev_anchor_rva, p_len)
    n_insns = next_idx.decode_rva_range(next_anchor_rva, n_len)
    if not p_insns or not n_insns:
        return CONTRACT_NEEDS_MANUAL, None, "empty_window", []

    match_indices: list[int] = []
    for i, ins in enumerate(p_insns):
        if is_immediate:
            if ins.imm_value is not None and (ins.imm_value & 0xFFFFFFFF) == (prev_offset & 0xFFFFFFFF):
                match_indices.append(i)
        else:
            if ins.disp_value is not None and ins.disp_value == prev_offset:
                match_indices.append(i)

    if not match_indices:
        return CONTRACT_NEEDS_MANUAL, None, f"prev_offset_0x{prev_offset:X}_not_found_in_prev_window", []

    next_by_t2: dict[bytes, list[int]] = defaultdict(list)
    next_by_t3: dict[bytes, list[int]] = defaultdict(list)
    for j, nins in enumerate(n_insns):
        if is_immediate:
            if nins.imm_size > 0 and nins.length > nins.imm_size:
                next_by_t2[nins.tier2_bytes[: nins.length - nins.imm_size]].append(j)
                next_by_t3[nins.tier3_tag].append(j)
        else:
            if nins.disp_size > 0:
                next_by_t2[nins.tier2_bytes].append(j)
                next_by_t3[nins.tier3_tag].append(j)

    p_t2 = [ins.tier2_bytes for ins in p_insns]
    n_t2 = [ins.tier2_bytes for ins in n_insns]
    p_t3 = [ins.tier3_tag for ins in p_insns]
    n_t3 = [ins.tier3_tag for ins in n_insns]
    votes: Counter[int] = Counter()

    for pi in match_indices:
        pins = p_insns[pi]
        if is_immediate:
            key = pins.tier2_bytes[: pins.length - pins.imm_size]
            cand_js = list(dict.fromkeys([*next_by_t2.get(key, ()), *next_by_t3.get(pins.tier3_tag, ())]))
        else:
            cand_js = list(dict.fromkeys([*next_by_t2.get(pins.tier2_bytes, ()), *next_by_t3.get(pins.tier3_tag, ())]))

        if not cand_js:
            continue

        ctx_p_pre2 = p_t2[max(0, pi - 4) : pi]
        ctx_p_post2 = p_t2[pi + 1 : pi + 5]
        ctx_p_pre3 = p_t3[max(0, pi - 4) : pi]
        ctx_p_post3 = p_t3[pi + 1 : pi + 5]

        best_j = -1
        best_sc = -1.0
        second_sc = -1.0
        for nj in cand_js:
            nins = n_insns[nj]
            val = nins.imm_value if is_immediate else nins.disp_value
            if val is None or val < 0:
                continue
            if abs(val - prev_offset) > 0x4000:
                continue
            s_pre2 = _token_seq_sim(ctx_p_pre2, n_t2[max(0, nj - 4) : nj]) if (ctx_p_pre2 or nj > 0) else 1.0
            s_post2 = _token_seq_sim(ctx_p_post2, n_t2[nj + 1 : nj + 5]) if (ctx_p_post2 or nj + 1 < len(n_t2)) else 1.0
            s_pre3 = _token_seq_sim(ctx_p_pre3, n_t3[max(0, nj - 4) : nj]) if (ctx_p_pre3 or nj > 0) else 1.0
            s_post3 = _token_seq_sim(ctx_p_post3, n_t3[nj + 1 : nj + 5]) if (ctx_p_post3 or nj + 1 < len(n_t3)) else 1.0
            s_pre = max(s_pre2, 0.92 * s_pre3)
            s_post = max(s_post2, 0.92 * s_post3)
            pos_pen = abs(pi - nj) / max(len(p_insns), 32)
            exact_same = 0.08 if (not is_immediate and nins.tier2_bytes == pins.tier2_bytes) else 0.0
            sc = 0.46 * s_pre + 0.46 * s_post + exact_same - 0.05 * min(1.0, pos_pen)
            if sc > best_sc:
                second_sc = best_sc
                best_sc = sc
                best_j = nj
            elif sc > second_sc:
                second_sc = sc

        if best_j >= 0 and best_sc >= 0.62:
            nval = n_insns[best_j].imm_value if is_immediate else n_insns[best_j].disp_value
            if nval is not None:
                w = 2 if (best_sc - second_sc >= 0.06 or second_sc < 0) else 1
                votes[int(nval)] += w

    if not votes:
        return CONTRACT_NEEDS_MANUAL, None, "no_aligned_instruction_in_next_window", []

    ranked = votes.most_common(4)
    cands = [v for v, _ in ranked]
    top_val, top_w = ranked[0]
    if len(ranked) == 1 or top_w >= ranked[1][1] * 2:
        if top_val == prev_offset:
            return CONTRACT_UNCHANGED, top_val, f"verified(votes={top_w})", cands
        return CONTRACT_SHIFTED, top_val, f"shifted_{top_val - prev_offset:+#x}(votes={top_w})", cands
    return CONTRACT_AMBIGUOUS, None, f"conflicting_displacements:{[hex(v) for v in cands]}", cands


def _flag_role_changes(results: list[SitePortResult], cpu: dict[str, object]) -> None:
    # These optional routines can survive a build change even when the game must own cache updates.
    soil = {cpu.get("world_neighbor_wall"), cpu.get("world_ridge_factor")}
    uncertain_calls: dict[tuple[str, str, int | None], list[SitePortResult]] = defaultdict(list)
    for item in results:
        if item.kind == "hook_call" and item.status == STATUS_AMBIGUOUS and item.candidates:
            uncertain_calls[item.mod, item.file, item.prev_target].append(item)

    for item in results:
        if item.status != STATUS_AUTO_MATCHED or item.next_rva is None:
            continue
        if item.mod == "core-optimizations" and item.kind == "hook_jump" and item.prev_rva in soil:
            item.status = STATUS_NEEDS_MANUAL
            item.reason = "verify_terrain_cache_ownership"
        elif item.kind == "hook_call":
            # A shared callee cannot distinguish callers if their apparent order reverses.
            peers = uncertain_calls.get((item.mod, item.file, item.prev_target), ())
            if not any(
                peer.candidates[0].target_rva == item.next_target
                and (peer.prev_rva - item.prev_rva) * (peer.candidates[0].rva - item.next_rva) < 0
                for peer in peers
            ):
                continue
            item.status = STATUS_AMBIGUOUS
            item.reason = "uncertain_caller_order"
        else:
            continue
        item.next_rva = item.next_target = item.next_expected_hex = None
        item.bytes_changed = False


def _check_paired_fields(findings: list[StructOffsetFinding]) -> None:
    # An isolated match can select a nearby member when a block moves behind a pointer
    # or the compiler changes which voice state it reads.
    pairs = {
        "World::sampleGradeArea": ("off_world_grade_surfaces", "off_world_grade_cfg"),
        "SampleEngine": ("off_voice_rpm", "off_voice_rpm_target"),
    }
    by_field = {(f.contract, f.field_name): f for f in findings}
    for contract, names in pairs.items():
        fields = [by_field.get((contract, name)) for name in names]
        for finding, companion in zip(fields, reversed(fields)):
            if finding is None or finding.status != CONTRACT_SHIFTED:
                continue
            if companion is None or companion.delta != finding.delta:
                finding.status = CONTRACT_NEEDS_MANUAL
                finding.reason = "inconsistent_field_pair:" + ",".join(names)
                finding.next_value = finding.delta = None


def check_struct_offset_contracts(
    matcher: BinaryPortMatcher,
    prev_build: str,
    prev_profiles: dict[str, dict[str, object]],
    matched_ops: list[SitePortResult],
) -> list[StructOffsetFinding]:
    """Port and audit `verify_plugin_offsets.py`'s struct-offset contracts against `next_pe`."""
    findings: list[StructOffsetFinding] = []
    op_by_prev = {r.prev_rva: r for r in matched_ops if r.next_rva is not None}
    anchor_cache: dict[tuple[int, bool], int | None] = {}

    def resolve_anchor(prev_rva: int, is_site: bool = False) -> int | None:
        ckey = (prev_rva, is_site)
        if ckey in anchor_cache:
            return anchor_cache[ckey]
        ans: int | None = None
        if is_site and prev_rva in op_by_prev:
            ans = op_by_prev[prev_rva].next_rva
        else:
            fn = matcher.prev_idx.enclosing_function(prev_rva)
            if fn is not None and fn[0] == prev_rva:
                fr = matcher.match_function(prev_rva)
                ans = fr.next_rva
            elif fn is not None:
                fr = matcher.match_function(fn[0])
                if fr.next_rva is not None:
                    n_fn = matcher.next_idx.enclosing_function(fr.next_rva)
                    if n_fn is not None:
                        pf = matcher.prev_idx.get_fn_features(*fn)
                        nf = matcher.next_idx.get_fn_features(*n_fn)
                        pos = bisect.bisect_left(pf.insn_rvas, prev_rva)
                        p_tag = pf.insns[pos].tier3_tag if (pos < len(pf.insns) and pf.insns[pos].rva == prev_rva) else None
                        best_rva = None
                        best_sc = 0.0
                        for ins in nf.insns:
                            if p_tag is not None and ins.tier3_tag != p_tag:
                                continue
                            sc = matcher._local_window_score(prev_rva, ins.rva, radius=32)
                            if sc > best_sc:
                                best_sc = sc
                                best_rva = ins.rva
                        if best_rva is not None and best_sc >= 0.62:
                            ans = best_rva
        anchor_cache[ckey] = ans
        return ans

    def audit_field(
        contract: str,
        prof_key: str,
        field_name: str,
        prev_anchor: int,
        win_len: int,
        prev_val: int,
        *,
        anchor_offset: int = 0,
        is_site: bool = False,
        is_immediate: bool = False,
    ) -> None:
        base_next = resolve_anchor(prev_anchor, is_site=is_site)
        if base_next is None:
            findings.append(
                StructOffsetFinding(
                    contract, prof_key, field_name, prev_anchor + anchor_offset, None,
                    prev_val, None, None, CONTRACT_NEEDS_MANUAL, "anchor_not_matched",
                )
            )
            return
        p_anc = prev_anchor + anchor_offset
        n_anc = base_next + anchor_offset
        st, nval, rsn, cands = detect_displacement_shift(
            matcher.prev_idx, matcher.next_idx, p_anc, n_anc, win_len, prev_val, is_immediate=is_immediate
        )
        delta = (nval - prev_val) if nval is not None else None
        findings.append(
            StructOffsetFinding(
                contract, prof_key, field_name, p_anc, n_anc,
                prev_val, nval, delta, st, rsn, cands,
            )
        )

    cpu = prev_profiles.get(f"kCpuSim{prev_build}")
    terr = prev_profiles.get(f"kMpTerrain{prev_build}")
    cap = prev_profiles.get(f"kMpCap{prev_build}")
    chain = prev_profiles.get(f"kMpChainNet{prev_build}")
    gpu = prev_profiles.get(f"kGrainGpu{prev_build}")
    ghost = prev_profiles.get(f"kMpGhost{prev_build}")
    qh = prev_profiles.get(f"qh400-helicopter:kBuild{prev_build}")
    vf = prev_profiles.get(f"vehicle-framework:kBuild{prev_build}")
    es = prev_profiles.get(f"engine-sounds:kBuild{prev_build}")
    out = prev_profiles.get(f"outlines:kBuild{prev_build}")
    vopt = prev_profiles.get(f"vehicle-optimization:kBuild{prev_build}")

    if cpu:
        audit_field("Ground::flushBlock", "kCpuSim", "off_ground_terrain_revision", int(cpu["ground_flush_block"]), 0x360, int(cpu["off_ground_terrain_revision"]))  # type: ignore[arg-type]
        audit_field("World::readSurfaceHeight", "kCpuSim", "off_world_ground", int(cpu["world_read_surface"]), 0xC0, int(cpu["off_world_ground"]))  # type: ignore[arg-type]
        audit_field("World::readSurfaceHeight", "kCpuSim", "off_world_floor_heights", int(cpu["world_read_surface"]), 0xC0, int(cpu["off_world_floor_heights"]))  # type: ignore[arg-type]

    if terr:
        for fld in ("off_pkt0c_cells", "off_pkt0c_floats", "off_pkt0c_subvecs", "off_pkt0c_trailing"):
            audit_field("SerializePkt0C", "kMpTerrain", fld, int(terr["serialize_pkt0c"]), 0x2B0, int(terr[fld]))  # type: ignore[arg-type]
        audit_field("EnqueueWholeBlockDedup", "kMpTerrain", "off_world_water_enq", int(terr["enqueue_whole_block_dedup"]), 0x280, int(terr["off_world_water_enq"]))  # type: ignore[arg-type]
        if "off_world_terrain_enq" in terr:
            audit_field("EnqueueWholeBlockDedup", "kMpTerrain", "off_world_terrain_enq", int(terr["enqueue_whole_block_dedup"]), 0x580, int(terr["off_world_terrain_enq"]))  # type: ignore[arg-type]

    if chain:
        lp_site = int(chain["line_pull_owner_site"])  # type: ignore[arg-type]
        for fld in ("off_world_tick", "off_chain_sender_slot", "off_chain_pull_tick"):
            audit_field("ChainApplyLinePull", "kMpChainNet", fld, lp_site, 0x140, int(chain[fld]), anchor_offset=-0x90, is_site=True)  # type: ignore[arg-type]

    if gpu:
        wr = int(gpu["wait_readback"])  # type: ignore[arg-type]
        for lbl, val in (("grain_fence", 0x228), ("grain_cpu_grains", 0x4C8), ("grain_hwm", 0xC60), ("grain_mirror", 0xC65)):
            audit_field("GrainSystem::waitReadback", "kGrainGpu", lbl, wr, 0x400, val)

    if cap:
        audit_field("RebuildRosterTrees", "kMpCap", "off_world_local_slot", int(cap["rebuild_roster_trees"]), vpo.roster_window(prev_build), int(cap["off_world_local_slot"]))  # type: ignore[arg-type]

    if ghost:
        spb = int(ghost["steam_pending_bytes_fn"])  # type: ignore[arg-type]
        audit_field("SteamConnection::pendingBytes", "kMpGhost", "queue_a", spb, 0x24, 0x138)
        audit_field("SteamConnection::pendingBytes", "kMpGhost", "queue_b", spb, 0x24, 0x150)

    if out:
        audit_field("runFullscreenPass", "outlines:kBuild", "off_is_mirror_pass", int(out["outline_call_target"]), 0x260, int(out["off_is_mirror_pass"]))  # type: ignore[arg-type]
        if prev_build in vpo.POST_CHAIN_STARTS:
            for fld in ("off_lit_tex", "off_nd_tex", "off_outlined_tex", "off_point_sampler"):
                audit_field("PostChain", "outlines:kBuild", fld, vpo.POST_CHAIN_STARTS[prev_build], 0xB0, int(out[fld]))  # type: ignore[arg-type]

    if qh:
        if prev_build in vpo.VOLUME_SLIDERS:
            audit_field("SoundUI::volume", "qh400-helicopter:kBuild", "off_settings_volume", vpo.VOLUME_SLIDERS[prev_build], 0x68, int(qh["off_settings_volume"]))  # type: ignore[arg-type]

    if vopt:
        md = int(vopt["mesh_draw_target"])  # type: ignore[arg-type]
        audit_field("MeshDraw", "vehicle-optimization:kBuild", "off_renderer_debug_flags", md, 0x560, int(vopt["off_renderer_debug_flags"]))  # type: ignore[arg-type]
        audit_field("MeshDraw", "vehicle-optimization:kBuild", "off_world_draws", md, 0x560, int(vopt["off_world_draws"]))  # type: ignore[arg-type]

    if es:
        for field in ("off_voice_starter", "off_voice_rpm_target", "off_voice_idle_rpm"):
            audit_field("AudioVoice::targets", "engine-sounds:kBuild", field,
                        vpo.VOICE_WRITERS[prev_build], 0x110, int(es[field]))  # type: ignore[arg-type]
        for field in ("off_voice_rpm", "off_voice_starter", "off_voice_rpm_target", "off_voice_idle_rpm"):
            audit_field("SampleEngine", "engine-sounds:kBuild", field,
                        int(es["sample_engine_target"]), 0x180, int(es[field]))  # type: ignore[arg-type]
        if prev_build in vpo.MIX_WRAPPERS:
            mrva, mlen = vpo.MIX_WRAPPERS[prev_build]
            audit_field("AudioManager::MixWrap", "engine-sounds:kBuild", "off_audio_mutex", mrva, mlen, int(es["off_audio_mutex"]))  # type: ignore[arg-type]
        if prev_build in vpo.MUTED_READS:
            audit_field("AudioManager::MixBlock", "engine-sounds:kBuild", "off_audio_muted", vpo.MUTED_READS[prev_build], 0x30, int(es["off_audio_muted"]))  # type: ignore[arg-type]
        if prev_build in vpo.VOICE_SMOOTHING:
            vrva, vlen = vpo.VOICE_SMOOTHING[prev_build]
            audit_field("AudioVoice::smooth", "engine-sounds:kBuild", "off_voice_aim_l", vrva, vlen, int(es["off_voice_aim_l"]))  # type: ignore[arg-type]
            audit_field("AudioVoice::smooth", "engine-sounds:kBuild", "off_voice_aim_r", vrva, vlen, int(es["off_voice_aim_r"]))  # type: ignore[arg-type]
            audit_field("AudioVoice::smooth", "engine-sounds:kBuild", "voice_stride", vrva, vlen, int(es["voice_stride"]), is_immediate=True)  # type: ignore[arg-type]

    if vf:
        audit_field("World::computeSiteSignature", "vehicle-framework:kBuild", "off_world_site_dir", int(vf["world_compute_site_sig"]), 0x30, int(vf["off_world_site_dir"]))  # type: ignore[arg-type]
        audit_field("AvatarWorldStep", "vehicle-framework:kBuild", "off_avatar_anim_timer", int(vf["avatar_world_step_target"]), 0x320, int(vf["off_avatar_anim_timer"]))  # type: ignore[arg-type]
        if prev_build in vpo.BALANCE_READS:
            audit_field("World::balance", "vehicle-framework:kBuild", "off_world_credits", vpo.BALANCE_READS[prev_build], 0x28, int(vf["off_world_credits"]))  # type: ignore[arg-type]
        if "grain_set_tools_site" in vf:
            audit_field("World::step(setTools)", "vehicle-framework:kBuild", "off_world_grains", int(vf["grain_set_tools_site"]), 0x2C, int(vf["off_world_grains"]), anchor_offset=-vpo.SET_TOOLS_BACKTRACK.get(prev_build, 0x24), is_site=True)  # type: ignore[arg-type]
        if gpu and "call_wait_readback_a" in gpu and "off_world_tool_forces" in vf:
            cwa = int(gpu["call_wait_readback_a"])  # type: ignore[arg-type]
            audit_field("World::harvestGrains", "vehicle-framework:kBuild", "off_world_tool_forces", cwa, 0xC0, int(vf["off_world_tool_forces"]), anchor_offset=-0x76, is_site=True)  # type: ignore[arg-type]
            audit_field("World::harvestGrains", "vehicle-framework:kBuild", "off_world_tool_owners", cwa, 0xC0, int(vf["off_world_tool_owners"]), anchor_offset=-0x76, is_site=True)  # type: ignore[arg-type]
        if "build_light_clusters_target" in vf:
            blc = int(vf["build_light_clusters_target"])  # type: ignore[arg-type]
            audit_field("Renderer::buildLightClusters", "vehicle-framework:kBuild", "off_cluster_lamps", blc, 0x140, int(vf["off_cluster_lamps"]))  # type: ignore[arg-type]
            audit_field("Renderer::buildLightClusters", "vehicle-framework:kBuild", "off_lights0_cbuf", blc, 0x140, int(vf["off_lights0_cbuf"]))  # type: ignore[arg-type]
        if "wake_tree_on_roots" in vf:
            wtr = int(vf["wake_tree_on_roots"])  # type: ignore[arg-type]
            audit_field("World::wakeTreeOnRoots", "vehicle-framework:kBuild", "off_world_trees", wtr, 0x110, int(vf["off_world_trees"]))  # type: ignore[arg-type]
            audit_field("World::wakeTreeOnRoots", "vehicle-framework:kBuild", "off_world_species", wtr, 0x110, int(vf["off_world_species"]))  # type: ignore[arg-type]
        if "off_world_machine_active" in vf:
            audit_field("AvatarPosePrep", "vehicle-framework:kBuild", "off_world_machine_active", int(vf["avatar_pose_prep_target"]), vpo.pose_window(prev_build), int(vf["off_world_machine_active"]))  # type: ignore[arg-type]
        if "world_sample_grade_area" in vf:
            sga = int(vf["world_sample_grade_area"])  # type: ignore[arg-type]
            for fld in ("off_world_grade_surfaces", "off_world_grade_cfg", "off_world_on_grade_tol"):
                audit_field("World::sampleGradeArea", "vehicle-framework:kBuild", fld, sga, 0x460, int(vf[fld]))  # type: ignore[arg-type]
        if prev_build in vpo.CHAIN_TABLES and chain:
            wc_rva, cs_rva = vpo.CHAIN_TABLES[prev_build]
            audit_field("World::chains", "kMpChainNet", "off_world_chains_beg", wc_rva, 0x58, int(chain["off_world_chains_beg"]))  # type: ignore[arg-type]
            audit_field("ChainSolver", "vehicle-framework:kBuild", "off_chain_solver_entries", cs_rva, 0x30, int(vf["off_chain_solver_entries"]))  # type: ignore[arg-type]
            audit_field("ChainSolver", "vehicle-framework:kBuild", "chain_solver_entry_stride", cs_rva, 0x30, int(vf["chain_solver_entry_stride"]), is_immediate=True)  # type: ignore[arg-type]

    _check_paired_fields(findings)
    return findings


# ---------------------------------------------------------------------------
# Shader pack delta analyzer
# ---------------------------------------------------------------------------

def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def parse_stock_manifest_shaders(manifest_path: Path) -> dict[str, str]:
    """Parse `shaders/<stem>.dxil` entries from a `loader/stock-files*.sha256` manifest."""
    out: dict[str, str] = {}
    if not manifest_path.is_file():
        return out
    for raw_line in manifest_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        if len(parts) != 2:
            continue
        digest, rel = parts[0].lower(), parts[1].strip().replace("\\", "/")
        if rel.startswith("shaders/") and rel.lower().endswith(".dxil"):
            stem = Path(rel).stem
            out[stem] = digest
    return out


def load_shader_hashes(
    game_dir: Path | None,
    exe_path: Path | None,
    build_id: str | None,
    repo_root: Path = ROOT,
) -> tuple[dict[str, str], str]:
    """Load stock shader stem->SHA256 from game dir, sibling `shaders/`, or repo manifest."""
    candidates: list[Path] = []
    if game_dir is not None:
        candidates.append(game_dir / "shaders")
        candidates.append(game_dir)
    if exe_path is not None:
        candidates.append(exe_path.parent / "shaders")

    for cand in candidates:
        if cand.is_dir():
            dxils = sorted(cand.glob("*.dxil"))
            if dxils:
                return {p.stem: _sha256_file(p) for p in dxils}, str(cand)

    if build_id:
        manifest_candidates = [repo_root / "loader" / f"stock-files-{build_id}.sha256"]
        if build_id == "27184849":
            manifest_candidates.append(repo_root / "loader" / "stock-files.sha256")
        for mp in manifest_candidates:
            if mp.is_file():
                return parse_stock_manifest_shaders(mp), str(mp)

    return {}, "unavailable"


def discover_shader_pack_stems(repo_root: Path = ROOT) -> dict[str, set[str]]:
    """Extract owned shader stems directly from shader-pack mod sources."""
    pack_stems: dict[str, set[str]] = {}
    spec = (
        ("materials", "mods/materials/src/material_core.cpp", "classify_shader_stem"),
        ("heavy-shaders", "mods/heavy-shaders/src/heavy_core.cpp", "classify_shader_stem"),
        ("visual-overhaul", "mods/visual-overhaul/src/vo_core.cpp", "classify_shader_stem"),
        ("flowing-water", "mods/flowing-water/src/fw_core.cpp", "is_water_shader_stem"),
    )
    for mod, rel, fn_name in spec:
        path = repo_root / rel
        stems: set[str] = set()
        if path.is_file():
            text = vpo._strip_comments(path.read_text(encoding="utf-8", errors="ignore"))
            m = re.search(rf"\b{fn_name}\s*\([^)]*\)\s*\{{", text)
            if m:
                body, _ = vpo._extract_balanced(text, m.end() - 1, "{", "}")
                for sm in re.finditer(r'str_(?:eq_ci|ieq)\s*\(\s*stem\s*,\s*"([^"]+)"\s*\)', body):
                    stems.add(sm.group(1))
        pack_stems[mod] = stems
    return pack_stems


def analyze_shader_deltas(
    prev_shaders: dict[str, str],
    next_shaders: dict[str, str],
    pack_stems: dict[str, set[str]],
    *,
    prev_source: str = "",
    next_source: str = "",
) -> dict[str, Any]:
    """Compare stock shader SHA-256s and compute per-stem and per-pack carry-forward verdicts."""
    all_stems = sorted(set(prev_shaders) | set(next_shaders))
    stems_report: dict[str, dict[str, Any]] = {}
    counts: Counter[str] = Counter()

    for stem in all_stems:
        h_prev = prev_shaders.get(stem)
        h_next = next_shaders.get(stem)
        if h_prev is not None and h_next is not None:
            status = SHADER_CARRY_FORWARD if h_prev == h_next else SHADER_NEEDS_REPATCH
        elif h_prev is None:
            status = SHADER_NEW_IN_NEXT
        else:
            status = SHADER_REMOVED_IN_NEXT
        counts[status] += 1
        owners = sorted(m for m, sset in pack_stems.items() if stem in sset)
        stems_report[stem] = {
            "status": status,
            "prev_sha256": h_prev,
            "next_sha256": h_next,
            "packs": owners,
        }

    packs_summary: dict[str, dict[str, Any]] = {}
    for mod, owned in sorted(pack_stems.items()):
        carry = sorted(s for s in owned if stems_report.get(s, {}).get("status") == SHADER_CARRY_FORWARD)
        repatch = sorted(s for s in owned if stems_report.get(s, {}).get("status") == SHADER_NEEDS_REPATCH)
        removed = sorted(s for s in owned if stems_report.get(s, {}).get("status") == SHADER_REMOVED_IN_NEXT)
        missing_prev = sorted(s for s in owned if s not in prev_shaders and s not in next_shaders)
        added = sorted(s for s in owned if s in next_shaders and s not in prev_shaders)
        verdict = "CARRY_FORWARD_ALL" if owned and len(carry) == len(owned) else (
            "REPATCH_REQUIRED" if (repatch or removed) else "NO_SHADER_DATA"
        )
        packs_summary[mod] = {
            "verdict": verdict,
            "owned_count": len(owned),
            "carry_forward_count": len(carry),
            "needs_repatch_count": len(repatch),
            "removed_count": len(removed),
            "needs_repatch_stems": repatch,
            "removed_stems": removed,
            "missing_from_manifests": missing_prev,
            "new_stems": added,
        }

    return {
        "prev_source": prev_source,
        "next_source": next_source,
        "total_stems": len(all_stems),
        "counts": {
            SHADER_CARRY_FORWARD: counts[SHADER_CARRY_FORWARD],
            SHADER_NEEDS_REPATCH: counts[SHADER_NEEDS_REPATCH],
            SHADER_NEW_IN_NEXT: counts[SHADER_NEW_IN_NEXT],
            SHADER_REMOVED_IN_NEXT: counts[SHADER_REMOVED_IN_NEXT],
        },
        "packs": packs_summary,
        "stems": stems_report,
    }


# ---------------------------------------------------------------------------
# Accuracy evaluator (`--check-against-build`)
# ---------------------------------------------------------------------------

def evaluate_against_build(
    target_build: str,
    prev_results: list[SitePortResult],
    host_table_ported: dict[str, dict[str, Any]],
    struct_findings: list[StructOffsetFinding],
    mod_filter: set[str] | None = None,
) -> dict[str, Any]:
    """Compare predicted RVAs, targets, host table, and struct offsets against a committed build."""
    truth_ops_raw, truth_profiles, truth_errs = vpo.collect_plugin_ops(target_build)
    truth_host_ops, truth_host_table = parse_host_profiles(target_build)
    truth_ops = [o for o in truth_ops_raw if o.kind not in vpo._NON_CODE_OP_KINDS]
    if not mod_filter or "<host>" in mod_filter:
        truth_ops.extend(truth_host_ops)
    if mod_filter:
        truth_ops = [o for o in truth_ops if o.mod in mod_filter]

    prev_groups: dict[tuple[str, str, str], list[SitePortResult]] = defaultdict(list)
    truth_groups: dict[tuple[str, str, str], list[vpo.HookOp]] = defaultdict(list)
    for r in prev_results:
        prev_groups[(r.mod, r.file, r.kind)].append(r)
    for o in truth_ops:
        truth_groups[(o.mod, o.file, o.kind)].append(o)

    exact_matches = 0
    false_positives = 0
    ambiguous_with_truth = 0
    ambiguous_without_truth = 0
    true_removals = 0
    misses = 0
    bytes_match_count = 0
    bytes_mismatch_list: list[dict[str, Any]] = []
    fp_details: list[dict[str, Any]] = []
    miss_details: list[dict[str, Any]] = []
    ambig_details: list[dict[str, Any]] = []
    by_kind: dict[str, Counter[str]] = defaultdict(Counter)

    for key, p_list in sorted(prev_groups.items()):
        t_list = truth_groups.get(key, [])
        kind = key[2]

        if len(p_list) == len(t_list):
            for pr, to in zip(p_list, t_list):
                truth_rva = to.rva
                truth_tgt = to.expected_target
                by_kind[kind]["total"] += 1
                if pr.status in (STATUS_UNCHANGED, STATUS_AUTO_MATCHED):
                    tgt_ok = (truth_tgt is None) or (pr.next_target == truth_tgt)
                    if pr.next_rva == truth_rva and tgt_ok:
                        exact_matches += 1
                        by_kind[kind]["exact"] += 1
                        if to.expected_bytes is not None:
                            if pr.next_expected_hex == to.expected_bytes.hex():
                                bytes_match_count += 1
                            else:
                                bytes_mismatch_list.append({
                                    "mod": pr.mod, "file": pr.file, "rva": hex(truth_rva),
                                    "pred": pr.next_expected_hex, "truth": to.expected_bytes.hex(),
                                })
                    else:
                        false_positives += 1
                        by_kind[kind]["false_positive"] += 1
                        fp_details.append({
                            "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                            "prev_rva": hex(pr.prev_rva),
                            "pred_rva": hex(pr.next_rva) if pr.next_rva is not None else None,
                            "truth_rva": hex(truth_rva),
                            "pred_target": hex(pr.next_target) if pr.next_target is not None else None,
                            "truth_target": hex(truth_tgt) if truth_tgt is not None else None,
                            "reason": pr.reason,
                        })
                elif pr.status == STATUS_AMBIGUOUS:
                    in_top = any(
                        c.rva == truth_rva and (truth_tgt is None or c.target_rva == truth_tgt)
                        for c in pr.candidates
                    )
                    if in_top:
                        ambiguous_with_truth += 1
                        by_kind[kind]["ambig_hit"] += 1
                    else:
                        ambiguous_without_truth += 1
                        by_kind[kind]["ambig_miss"] += 1
                    ambig_details.append({
                        "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                        "prev_rva": hex(pr.prev_rva), "truth_rva": hex(truth_rva),
                        "in_top_k": in_top, "candidates": [hex(c.rva) for c in pr.candidates],
                        "reason": pr.reason,
                    })
                else:
                    misses += 1
                    by_kind[kind]["miss"] += 1
                    miss_details.append({
                        "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                        "prev_rva": hex(pr.prev_rva), "truth_rva": hex(truth_rva),
                        "status": pr.status, "reason": pr.reason,
                    })
        else:
            truth_pool = Counter((o.rva, o.expected_target) for o in t_list)
            remaining = Counter(truth_pool)
            unmatched_prev: list[SitePortResult] = []
            for pr in p_list:
                by_kind[kind]["total"] += 1
                if pr.status in (STATUS_UNCHANGED, STATUS_AUTO_MATCHED):
                    pair = (pr.next_rva, pr.next_target)
                    if remaining.get(pair, 0) > 0:
                        remaining[pair] -= 1
                        exact_matches += 1
                        by_kind[kind]["exact"] += 1
                    else:
                        false_positives += 1
                        by_kind[kind]["false_positive"] += 1
                        fp_details.append({
                            "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                            "prev_rva": hex(pr.prev_rva),
                            "pred_rva": hex(pr.next_rva) if pr.next_rva is not None else None,
                            "truth_rva": "not_in_remaining_truth_pool",
                            "reason": pr.reason,
                        })
                else:
                    unmatched_prev.append(pr)

            rem_truth_count = sum(remaining.values())
            rem_truth_pairs = {p for p, c in remaining.items() if c > 0}
            # Process AMBIGUOUS items before NEEDS_MANUAL/MISSING so top-k hits claim remaining truth first.
            ordered_unmatched = sorted(unmatched_prev, key=lambda r: 0 if r.status == STATUS_AMBIGUOUS else 1)
            for pr in ordered_unmatched:
                if pr.status == STATUS_AMBIGUOUS:
                    in_top = any((c.rva, c.target_rva) in rem_truth_pairs for c in pr.candidates)
                    if in_top:
                        ambiguous_with_truth += 1
                        by_kind[kind]["ambig_hit"] += 1
                        if rem_truth_count > 0:
                            rem_truth_count -= 1
                    elif rem_truth_count == 0:
                        true_removals += 1
                        by_kind[kind]["true_removal"] += 1
                    else:
                        ambiguous_without_truth += 1
                        by_kind[kind]["ambig_miss"] += 1
                        rem_truth_count -= 1
                    ambig_details.append({
                        "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                        "prev_rva": hex(pr.prev_rva), "truth_rva": "remaining_truth_pool",
                        "in_top_k": in_top, "candidates": [hex(c.rva) for c in pr.candidates],
                        "reason": pr.reason,
                    })
                else:
                    if rem_truth_count == 0:
                        true_removals += 1
                        by_kind[kind]["true_removal"] += 1
                    else:
                        misses += 1
                        by_kind[kind]["miss"] += 1
                        miss_details.append({
                            "mod": pr.mod, "file": pr.file, "kind": kind, "detail": pr.detail,
                            "prev_rva": hex(pr.prev_rva), "truth_rva": "remaining_truth_pool",
                            "status": pr.status, "reason": pr.reason,
                        })
                        rem_truth_count -= 1

    struct_exact = 0
    struct_fp = 0
    struct_unresolved = 0
    struct_details: list[dict[str, Any]] = []
    for sf in struct_findings:
        t_prof = truth_profiles.get(f"{sf.profile_key}{target_build}")
        if t_prof is None or sf.field_name not in t_prof:
            continue
        truth_val = int(t_prof[sf.field_name])  # type: ignore[arg-type]
        if sf.status in (CONTRACT_UNCHANGED, CONTRACT_SHIFTED):
            if sf.next_value == truth_val:
                struct_exact += 1
            else:
                struct_fp += 1
                struct_details.append({
                    "contract": sf.contract, "field": sf.field_name,
                    "prev": hex(sf.prev_value), "pred": hex(sf.next_value) if sf.next_value is not None else None,
                    "truth": hex(truth_val), "status": "FALSE_POSITIVE",
                })
        else:
            struct_unresolved += 1
            struct_details.append({
                "contract": sf.contract, "field": sf.field_name,
                "prev": hex(sf.prev_value), "pred": None, "truth": hex(truth_val),
                "status": sf.status, "reason": sf.reason,
            })

    host_exact = 0
    host_fp = 0
    host_unresolved = 0
    for fname, tval in truth_host_table.items():
        entry = host_table_ported.get(fname)
        if not entry:
            continue
        if isinstance(tval, list):
            preds = entry.get("entries", [])
            for p_e, tv in zip(preds, tval):
                if p_e["status"] in (STATUS_UNCHANGED, STATUS_AUTO_MATCHED):
                    if p_e["next"] == int(tv):
                        host_exact += 1
                    else:
                        host_fp += 1
                else:
                    host_unresolved += 1
        elif isinstance(tval, int):
            if entry["status"] in (STATUS_UNCHANGED, STATUS_AUTO_MATCHED):
                if entry["next"] == tval:
                    host_exact += 1
                else:
                    host_fp += 1
            else:
                host_unresolved += 1

    total_auto = exact_matches + false_positives
    existing_in_truth = exact_matches + false_positives + ambiguous_with_truth + ambiguous_without_truth + misses
    precision = (exact_matches / total_auto) if total_auto > 0 else 1.0
    recall = (exact_matches / existing_in_truth) if existing_in_truth > 0 else 1.0
    top_k_recall = ((exact_matches + ambiguous_with_truth) / existing_in_truth) if existing_in_truth > 0 else 1.0

    return {
        "target_build": target_build,
        "truth_parse_errors": truth_errs,
        "ops": {
            "total_prev_ops": len(prev_results),
            "existing_in_truth": existing_in_truth,
            "exact_matches": exact_matches,
            "false_positives": false_positives,
            "ambiguous_with_truth_in_top_k": ambiguous_with_truth,
            "ambiguous_without_truth": ambiguous_without_truth,
            "true_removals_caught": true_removals,
            "misses": misses,
            "precision": round(precision, 6),
            "recall": round(recall, 6),
            "top_k_recall": round(top_k_recall, 6),
            "expected_bytes_exact_matches": bytes_match_count,
            "expected_bytes_mismatches": bytes_mismatch_list,
            "by_kind": {k: dict(v) for k, v in sorted(by_kind.items())},
            "false_positive_details": fp_details,
            "ambiguous_details": ambig_details,
            "miss_details": miss_details,
        },
        "struct_offsets": {
            "evaluated": struct_exact + struct_fp + struct_unresolved,
            "exact_matches": struct_exact,
            "false_positives": struct_fp,
            "unresolved": struct_unresolved,
            "details": struct_details,
        },
        "host_mod_settings_table": {
            "evaluated": host_exact + host_fp + host_unresolved,
            "exact_matches": host_exact,
            "false_positives": host_fp,
            "unresolved": host_unresolved,
        },
    }


# ---------------------------------------------------------------------------
# Skeleton / delta checklist emitter (`--emit-skeleton`)
# ---------------------------------------------------------------------------

def emit_skeletons(
    out_dir: Path,
    prev_build: str,
    next_build: str,
    next_sha256: str,
    results: list[SitePortResult],
    host_table: dict[str, dict[str, Any]],
    struct_findings: list[StructOffsetFinding],
    shader_report: dict[str, Any],
) -> list[Path]:
    """Emit ready-to-review C++ profile snippets and a markdown delta checklist."""
    out_dir = out_dir.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []

    counts = Counter(r.status for r in results)
    lines = [
        f"# Dirt Town Build Port Checklist ({prev_build} -> {next_build})",
        "",
        f"- Incoming `dirttown.exe` SHA-256: `{next_sha256}`",
        f"- Code ops summary: `UNCHANGED={counts[STATUS_UNCHANGED]}`, "
        f"`AUTO_MATCHED={counts[STATUS_AUTO_MATCHED]}`, "
        f"`AMBIGUOUS={counts[STATUS_AMBIGUOUS]}`, "
        f"`NEEDS_MANUAL={counts[STATUS_NEEDS_MANUAL]}`, "
        f"`MISSING={counts[STATUS_MISSING]}`",
        "",
    ]

    shifted_structs = [s for s in struct_findings if s.status != CONTRACT_UNCHANGED]
    lines.append("## Struct-Offset & Stride Audit")
    lines.append("")
    if not shifted_structs:
        lines.append("All checked struct offsets and strides are unchanged.")
    else:
        lines.append("| Contract | Profile | Field | Prev | Next | Delta | Status |")
        lines.append("|---|---|---|---:|---:|---:|---|")
        for s in shifted_structs:
            nxt_s = f"`0x{s.next_value:X}`" if s.next_value is not None else "MANUAL"
            dlt_s = (f"`+0x{s.delta:X}`" if s.delta >= 0 else f"`-0x{-s.delta:X}`") if s.delta is not None else "-"
            lines.append(f"| {s.contract} | `{s.profile_key}` | `{s.field_name}` | `0x{s.prev_value:X}` | {nxt_s} | {dlt_s} | {s.status} |")
    lines.append("")

    review_items = [r for r in results if r.status in (STATUS_AMBIGUOUS, STATUS_NEEDS_MANUAL, STATUS_MISSING)]
    lines.append(f"## Sites Requiring Review ({len(review_items)})")
    lines.append("")
    for r in review_items:
        lines.append(f"### `{r.mod}/{r.file}` `{r.kind}` `0x{r.prev_rva:X}` ({r.detail}) — **{r.status}**")
        lines.append(f"- Reason: `{r.reason}`")
        if r.candidates:
            c_str = ", ".join(
                f"`0x{c.rva:X}`" + (f"->`0x{c.target_rva:X}`" if c.target_rva is not None else "") + f" ({c.score:.2f})"
                for c in r.candidates[:4]
            )
            lines.append(f"- Top candidates: {c_str}")
        if r.prev_disasm:
            lines.append("- Prev context:")
            lines.append("```asm")
            lines.extend(r.prev_disasm[:10])
            lines.append("```")
        lines.append("")

    changed_bytes = [r for r in results if r.bytes_changed and r.next_rva is not None]
    if changed_bytes:
        lines.append(f"## Expected-Byte Updates ({len(changed_bytes)})")
        lines.append("")
        lines.append("| Mod | File | Prev RVA | Next RVA | Detail | Old Bytes | New Bytes |")
        lines.append("|---|---|---:|---:|---|---|---|")
        for r in changed_bytes:
            lines.append(
                f"| `{r.mod}` | `{r.file}` | `0x{r.prev_rva:X}` | `0x{r.next_rva:X}` | `{r.detail}` | "
                f"`{r.prev_expected_hex}` | `{r.next_expected_hex}` |"
            )
        lines.append("")

    lines.append("## Shader Pack Delta Summary")
    lines.append("")
    sc = shader_report.get("counts", {})
    lines.append(
        f"- Stock shaders: `CARRY_FORWARD={sc.get(SHADER_CARRY_FORWARD, 0)}`, "
        f"`NEEDS_REPATCH={sc.get(SHADER_NEEDS_REPATCH, 0)}`, "
        f"`NEW_IN_NEXT={sc.get(SHADER_NEW_IN_NEXT, 0)}`, "
        f"`REMOVED_IN_NEXT={sc.get(SHADER_REMOVED_IN_NEXT, 0)}`"
    )
    for mod, info in sorted(shader_report.get("packs", {}).items()):
        lines.append(
            f"- `{mod}`: **{info['verdict']}** "
            f"(carry={info['carry_forward_count']}/{info['owned_count']}, "
            f"repatch={info['needs_repatch_count']}, removed={info['removed_count']})"
        )
        if info["needs_repatch_stems"]:
            lines.append(f"  - Repatch stems: `{', '.join(info['needs_repatch_stems'])}`")
    lines.append("")

    checklist = out_dir / "PORTING_CHECKLIST.md"
    checklist.write_text("\n".join(lines) + "\n", encoding="utf-8")
    written.append(checklist)

    by_mod: dict[str, list[SitePortResult]] = defaultdict(list)
    for r in results:
        by_mod[r.mod].append(r)

    safe_tag = re.sub(r"[^0-9A-Za-z_]", "_", next_build)
    for mod, items in sorted(by_mod.items()):
        slug = "host" if mod == "<host>" else mod
        cpp_lines = [
            f"// Auto-generated porting delta snippet for {mod} ({prev_build} -> {next_build})",
            f"// Target dirttown.exe SHA-256: {next_sha256}",
            "// Review AMBIGUOUS / NEEDS_MANUAL / MISSING entries before committing.",
            "",
        ]
        if mod == "<host>" and host_table:
            cpp_lines.append(f"// Suggested ModSettingsBuildTable kModSettings{safe_tag}:")
            cpp_lines.append(f"constexpr ModSettingsBuildTable kModSettings{safe_tag} = {{")
            for fname, info in host_table.items():
                if isinstance(info.get("prev"), list):
                    vals = [
                        f"0x{e['next']:X}u" if e["next"] is not None else f"0x0u /* TODO({e['status']}): prev=0x{e['prev']:X} */"
                        for e in info.get("entries", [])
                    ]
                    cpp_lines.append(f"    {{{', '.join(vals)}}}, // {fname}")
                else:
                    nxt = info.get("next")
                    st = info.get("status")
                    if nxt is not None:
                        cpp_lines.append(f"    0x{nxt:X}u, // {fname} ({st}, prev=0x{info['prev']:X})")
                    else:
                        cpp_lines.append(f"    0x0u, // TODO({st}): {fname} prev=0x{info['prev']:X}")
            cpp_lines.append("};")
            cpp_lines.append("")

        for r in items:
            if r.next_rva is not None:
                tgt_s = f" -> 0x{r.next_target:X}u" if r.next_target is not None else ""
                byte_s = f" bytes={r.next_expected_hex}" if r.bytes_changed else ""
                cpp_lines.append(
                    f"// [{r.status}] {r.file} {r.kind} ({r.detail}): 0x{r.prev_rva:X}u -> 0x{r.next_rva:X}u{tgt_s}{byte_s}"
                )
            else:
                cpp_lines.append(
                    f"// [{r.status}] TODO {r.file} {r.kind} ({r.detail}): prev=0x{r.prev_rva:X}u ({r.reason})"
                )
        dest = out_dir / f"{slug}_profile_{safe_tag}.inc.cpp"
        dest.write_text("\n".join(cpp_lines) + "\n", encoding="utf-8")
        written.append(dest)

    return written


# ---------------------------------------------------------------------------
# End-to-end orchestration & CLI
# ---------------------------------------------------------------------------

def _result_to_dict(r: SitePortResult) -> dict[str, Any]:
    d: dict[str, Any] = {
        "mod": r.mod,
        "file": r.file,
        "kind": r.kind,
        "detail": r.detail,
        "prev_rva": f"0x{r.prev_rva:X}",
        "prev_length": r.prev_length,
        "status": r.status,
        "next_rva": f"0x{r.next_rva:X}" if r.next_rva is not None else None,
        "confidence": round(r.confidence, 4),
        "reason": r.reason,
    }
    if r.prev_target is not None:
        d["prev_target"] = f"0x{r.prev_target:X}"
    if r.next_target is not None:
        d["next_target"] = f"0x{r.next_target:X}"
    if r.prev_expected_hex is not None:
        d["prev_expected_bytes"] = r.prev_expected_hex
    if r.next_expected_hex is not None:
        d["next_expected_bytes"] = r.next_expected_hex
    if r.bytes_changed:
        d["bytes_changed"] = True
    if r.status in (STATUS_AMBIGUOUS, STATUS_NEEDS_MANUAL, STATUS_MISSING):
        d["candidates"] = [
            {
                "rva": f"0x{c.rva:X}",
                "target_rva": f"0x{c.target_rva:X}" if c.target_rva is not None else None,
                "score": round(c.score, 4),
                "reason": c.reason,
            }
            for c in r.candidates[:5]
        ]
        if r.prev_disasm:
            d["prev_disasm"] = r.prev_disasm
        if r.candidate_disasm:
            d["candidate_disasm"] = r.candidate_disasm
    return d


def _layout_owner(key: str) -> str:
    if ":" in key:
        return key.split(":", 1)[0]
    if key.startswith("kMp"):
        return "multiplayer-optimizations"
    if key in {"kCpuSim", "kGrainGpu"}:
        return "core-optimizations"
    return "<unassigned>"


def compatibility_report(report: dict[str, Any], mods: list[str] | None = None) -> dict[str, Any]:
    """Group static evidence without treating matches as permission to execute."""
    selected = set(("<host>", *vpo.AUDITED_MODS) if mods is None else mods)
    if "host" in selected:
        selected.remove("host")
        selected.add("<host>")
    unknown = selected - {"<host>", *vpo.AUDITED_MODS}
    if unknown:
        raise ValueError(f"Unknown plugin filters: {sorted(unknown)}")
    baseline = vpo.SHA_TO_BUILD.get(report["prev_sha256"])
    target = vpo.SHA_TO_BUILD.get(report["next_sha256"])
    problems = []
    if not baseline or baseline != report["prev_build"]:
        problems.append("Use an exact stock baseline before interpreting site matches.")
    if target and target != report["next_build"]:
        problems.append("Target build label disagrees with the executable.")
    if report["parse_errors"]:
        problems.append("Resolve profile parse errors in the full report.")
    if any(_layout_owner(item["profile_key"]) == "<unassigned>" for item in report["struct_contracts"]):
        problems.append("Assign unrecognized field contracts before qualifying the build.")
    result = {}
    for mod in sorted(selected):
        manifest = {} if mod == "<host>" else json.loads((ROOT / "mods" / mod / "mod.json").read_text())
        operations = [item for item in report["ops"] if item["mod"] == mod]
        features = {}
        for source in sorted({item["file"] for item in operations}):
            sites = [item for item in operations if item["file"] == source]
            review = [item["prev_rva"] for item in sites
                      if item["status"] != STATUS_UNCHANGED or item.get("bytes_changed") or not item.get("next_rva")]
            features[source] = {"sites": dict(Counter(item["status"] for item in sites)), "review": review}
        fields = [item for item in report["struct_contracts"] if _layout_owner(item["profile_key"]) == mod]
        observations: dict[str, set[tuple[str, str | None]]] = defaultdict(set)
        for item in fields:
            key = item["profile_key"] + "." + item["field"]
            observations[key].add((item["status"], item.get("next_value")))
        layouts = {
            key: next(iter(values))[0] if len(values) == 1 else CONTRACT_NEEDS_MANUAL
            for key, values in observations.items()
        }
        shader = report["shaders"]["packs"].get(mod)
        steps = []
        if mod in vpo.HELD_RELEASE_MOD_IDS:
            steps.append("Keep distribution hold.")
        host_fields = {}
        if mod == "<host>":
            for key, field in report.get("host_mod_settings_table", {}).items():
                value = field.get("next")
                host_fields[key] = "MISSING" if value is None or (isinstance(value, list) and
                    (not value or None in value)) else field.get("status", "NEEDS_MANUAL")
            if not host_fields or any(status != STATUS_UNCHANGED for status in host_fields.values()):
                steps.append("Verify host settings calls, render order and UI layout.")
        if not operations:
            steps.append("Check provider services and confirm absence of direct game access.")
        if any(feature["review"] for feature in features.values()):
            steps.append("Verify changed sites, targets and calling conventions.")
        if any(status != CONTRACT_UNCHANGED for status in layouts.values()):
            steps.append("Validate field offsets against their readers and writers.")
        if (not shader and manifest.get("shader_pack")) or (shader and shader["verdict"] != "CARRY_FORWARD_ALL"):
            steps.append("Check missing inputs and regenerate changed shader deltas.")
        if not target or (mod != "<host>" and report["next_sha256"] not in manifest.get("supported_exe_sha256", [])):
            steps.append("No pinned target. Verify runtime discovery or port the required profiles.")
        result[mod] = {
            "version": manifest.get("version"), "requires": manifest.get("requires", []),
            "runtime_opt_in": manifest.get("allow_unknown_build", False),
            "features": features, "layouts": layouts, "shaders": shader, "actions": steps,
            **({"menu": host_fields} if mod == "<host>" else {}),
        }
    return {
        "schema": 1, "baseline": baseline, "target": target, "target_sha256": report["next_sha256"],
        "issues": problems, "plugins": result,
        "scope": "Static comparison only. Run the offset verifier and isolated feature tests before release.",
    }


def run_port_analysis(
    prev_exe: Path,
    next_exe: Path,
    *,
    prev_build: str | None = None,
    next_build: str | None = None,
    prev_game_dir: Path | None = None,
    next_game_dir: Path | None = None,
    mods_filter: list[str] | None = None,
    check_against_build: str | None = None,
    emit_skeleton_dir: Path | None = None,
) -> dict[str, Any]:
    """Run full cross-build binary, struct-offset, host, and shader delta analysis."""
    t0 = time.perf_counter()
    prev_pe = vpo.PeImage(prev_exe)
    next_pe = vpo.PeImage(next_exe)

    detected_prev = vpo.SHA_TO_BUILD.get(prev_pe.sha256)
    detected_next = vpo.SHA_TO_BUILD.get(next_pe.sha256)
    if prev_build and detected_prev and prev_build != detected_prev:
        raise ValueError(f"Baseline executable is build {detected_prev}, not {prev_build}.")
    if next_build and detected_next and next_build != detected_next:
        raise ValueError(f"Target executable is build {detected_next}, not {next_build}.")
    resolved_prev_build = prev_build or detected_prev
    if resolved_prev_build is None:
        raise ValueError(
            f"Could not auto-detect --prev-build from SHA-256 {prev_pe.sha256}; pass --prev-build explicitly."
        )
    resolved_next_build = next_build or detected_next or "incoming"

    t_idx0 = time.perf_counter()
    prev_idx = PeIndex(prev_pe)
    next_idx = PeIndex(next_pe)
    t_idx1 = time.perf_counter()

    ops_raw, prev_profiles, parse_errors = vpo.collect_plugin_ops(resolved_prev_build)
    host_ops, prev_host_table = parse_host_profiles(resolved_prev_build)

    mod_set = None if mods_filter is None else {"<host>" if m == "host" else m for m in mods_filter}
    code_ops = [o for o in ops_raw if o.kind not in vpo._NON_CODE_OP_KINDS]
    if mod_set is not None:
        code_ops = [o for o in code_ops if o.mod in mod_set]
        if "<host>" in mod_set:
            code_ops.extend(host_ops)
    else:
        code_ops.extend(host_ops)

    t_match0 = time.perf_counter()
    matcher = BinaryPortMatcher(prev_idx, next_idx)
    results: list[SitePortResult] = [matcher.match_op(op) for op in code_ops]
    matcher.apply_collision_guard(results)
    _flag_role_changes(results, prev_profiles.get(f"kCpuSim{resolved_prev_build}", {}))
    host_results = [r for r in results if r.mod == "<host>"]
    host_table_ported = port_host_table(matcher, prev_host_table, host_results) if (
        mod_set is None or "<host>" in mod_set
    ) else {}
    t_match1 = time.perf_counter()

    t_struct0 = time.perf_counter()
    struct_findings = check_struct_offset_contracts(matcher, resolved_prev_build, prev_profiles, results)
    if mod_set is not None:
        struct_findings = [
            s for s in struct_findings
            if _layout_owner(s.profile_key) in mod_set
        ]
    t_struct1 = time.perf_counter()

    t_sh0 = time.perf_counter()
    prev_sh, prev_sh_src = load_shader_hashes(prev_game_dir, prev_exe, resolved_prev_build)
    next_sh, next_sh_src = load_shader_hashes(next_game_dir, next_exe, detected_next)
    pack_stems = discover_shader_pack_stems()
    shader_report = analyze_shader_deltas(
        prev_sh, next_sh, pack_stems, prev_source=prev_sh_src, next_source=next_sh_src
    )
    t_sh1 = time.perf_counter()

    eval_report: dict[str, Any] | None = None
    if check_against_build:
        eval_report = evaluate_against_build(
            check_against_build, results, host_table_ported, struct_findings, mod_set
        )

    skeleton_files: list[str] = []
    if emit_skeleton_dir is not None:
        written = emit_skeletons(
            emit_skeleton_dir, resolved_prev_build, resolved_next_build, next_pe.sha256,
            results, host_table_ported, struct_findings, shader_report,
        )
        skeleton_files = [p.name for p in written]

    elapsed = time.perf_counter() - t0
    status_counts = Counter(r.status for r in results)
    struct_counts = Counter(s.status for s in struct_findings)

    return {
        "prev_build": resolved_prev_build,
        "next_build": resolved_next_build,
        "prev_sha256": prev_pe.sha256,
        "next_sha256": next_pe.sha256,
        "parse_errors": parse_errors,
        "timing_seconds": {
            "total": round(elapsed, 3),
            "pe_index": round(t_idx1 - t_idx0, 3),
            "op_matching": round(t_match1 - t_match0, 3),
            "struct_contracts": round(t_struct1 - t_struct0, 3),
            "shaders": round(t_sh1 - t_sh0, 3),
        },
        "summary": {
            "total_ops": len(results),
            STATUS_UNCHANGED: status_counts[STATUS_UNCHANGED],
            STATUS_AUTO_MATCHED: status_counts[STATUS_AUTO_MATCHED],
            STATUS_AMBIGUOUS: status_counts[STATUS_AMBIGUOUS],
            STATUS_NEEDS_MANUAL: status_counts[STATUS_NEEDS_MANUAL],
            STATUS_MISSING: status_counts[STATUS_MISSING],
            "bytes_changed_count": sum(1 for r in results if r.bytes_changed),
            "struct_contracts": {
                "total": len(struct_findings),
                CONTRACT_UNCHANGED: struct_counts[CONTRACT_UNCHANGED],
                CONTRACT_SHIFTED: struct_counts[CONTRACT_SHIFTED],
                CONTRACT_AMBIGUOUS: struct_counts[CONTRACT_AMBIGUOUS],
                CONTRACT_NEEDS_MANUAL: struct_counts[CONTRACT_NEEDS_MANUAL],
            },
            "sdl_dynapi": {
                "prev_base": f"0x{prev_idx.sdl_dynapi_base:X}" if prev_idx.sdl_dynapi_base else None,
                "next_base": f"0x{next_idx.sdl_dynapi_base:X}" if next_idx.sdl_dynapi_base else None,
                "prev_entries": prev_idx.sdl_dynapi_count,
                "next_entries": next_idx.sdl_dynapi_count,
            },
        },
        "ops": [_result_to_dict(r) for r in results],
        "host_mod_settings_table": {
            k: {
                "prev": [f"0x{x:X}" for x in v["prev"]] if isinstance(v["prev"], list) else f"0x{v['prev']:X}",
                "next": (
                    [f"0x{x:X}" if x is not None else None for x in v["next"]]
                    if isinstance(v.get("next"), list)
                    else (f"0x{v['next']:X}" if v.get("next") is not None else None)
                ),
                "status": v.get("status", "ARRAY"),
            }
            for k, v in host_table_ported.items()
        },
        "struct_contracts": [
            {
                "contract": s.contract,
                "profile_key": s.profile_key,
                "field": s.field_name,
                "prev_anchor": f"0x{s.prev_anchor_rva:X}",
                "next_anchor": f"0x{s.next_anchor_rva:X}" if s.next_anchor_rva is not None else None,
                "prev_value": f"0x{s.prev_value:X}",
                "next_value": f"0x{s.next_value:X}" if s.next_value is not None else None,
                "delta": (f"+0x{s.delta:X}" if s.delta >= 0 else f"-0x{-s.delta:X}") if s.delta is not None else None,
                "status": s.status,
                "reason": s.reason,
                "candidates": [f"0x{value:X}" for value in s.candidates],
            }
            for s in struct_findings
        ],
        "shaders": shader_report,
        "evaluation": eval_report,
        "skeleton_files": skeleton_files,
    }


def _print_summary(report: dict[str, Any]) -> None:
    s = report["summary"]
    t = report["timing_seconds"]
    print(
        f"Porting analysis: {report['prev_build']} -> {report['next_build']} "
        f"(elapsed={t['total']:.2f}s | index={t['pe_index']:.2f}s match={t['op_matching']:.2f}s "
        f"structs={t['struct_contracts']:.2f}s shaders={t['shaders']:.2f}s)"
    )
    print(
        f"  Code ops ({s['total_ops']}): "
        f"UNCHANGED={s[STATUS_UNCHANGED]} AUTO_MATCHED={s[STATUS_AUTO_MATCHED]} "
        f"AMBIGUOUS={s[STATUS_AMBIGUOUS]} NEEDS_MANUAL={s[STATUS_NEEDS_MANUAL]} "
        f"MISSING={s[STATUS_MISSING]} (bytes_changed={s['bytes_changed_count']})"
    )
    sc = s["struct_contracts"]
    print(
        f"  Struct contracts ({sc['total']}): "
        f"UNCHANGED={sc[CONTRACT_UNCHANGED]} SHIFTED={sc[CONTRACT_SHIFTED]} "
        f"AMBIGUOUS={sc[CONTRACT_AMBIGUOUS]} NEEDS_MANUAL={sc[CONTRACT_NEEDS_MANUAL]}"
    )
    for item in report["struct_contracts"]:
        if item["status"] != CONTRACT_UNCHANGED:
            print(
                f"    [{item['status']}] {item['contract']} {item['field']}: "
                f"{item['prev_value']} -> {item['next_value']} ({item['delta'] or item['reason']})"
            )

    sh = report["shaders"]
    shc = sh["counts"]
    print(
        f"  Shaders ({sh['total_stems']}): "
        f"CARRY_FORWARD={shc[SHADER_CARRY_FORWARD]} NEEDS_REPATCH={shc[SHADER_NEEDS_REPATCH]} "
        f"NEW_IN_NEXT={shc[SHADER_NEW_IN_NEXT]} REMOVED_IN_NEXT={shc[SHADER_REMOVED_IN_NEXT]}"
    )
    for mod, info in sorted(sh["packs"].items()):
        print(
            f"    pack {mod}: {info['verdict']} "
            f"(carry={info['carry_forward_count']}/{info['owned_count']}, repatch={info['needs_repatch_count']})"
        )

    ev = report.get("evaluation")
    if ev:
        eo = ev["ops"]
        es = ev["struct_offsets"]
        eh = ev["host_mod_settings_table"]
        print(f"  Evaluation vs committed build {ev['target_build']}:")
        print(
            f"    Ops: exact={eo['exact_matches']}/{eo['existing_in_truth']} "
            f"false_positives={eo['false_positives']} byte_mismatches={len(eo['expected_bytes_mismatches'])} "
            f"ambig_hit={eo['ambiguous_with_truth_in_top_k']} ambig_miss={eo['ambiguous_without_truth']} "
            f"true_removals={eo['true_removals_caught']} misses={eo['misses']} | "
            f"precision={eo['precision']*100:.2f}% recall={eo['recall']*100:.2f}% top_k={eo['top_k_recall']*100:.2f}%"
        )
        print(
            f"    Struct offsets: exact={es['exact_matches']}/{es['evaluated']} "
            f"false_positives={es['false_positives']} unresolved={es['unresolved']}"
        )
        print(
            f"    Host ModSettings table: exact={eh['exact_matches']}/{eh['evaluated']} "
            f"false_positives={eh['false_positives']} unresolved={eh['unresolved']}"
        )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prev-exe", type=Path, required=True, help="Path to previous build dirttown.exe")
    parser.add_argument("--next-exe", type=Path, required=True, help="Path to incoming build dirttown.exe")
    parser.add_argument("--prev-build", type=str, help="Previous build ID (auto-detected from SHA-256 if omitted)")
    parser.add_argument("--next-build", type=str, help="Incoming build label (e.g. 27290801 or incoming)")
    parser.add_argument("--prev-game-dir", type=Path, help="Optional previous game dir containing shaders/")
    parser.add_argument("--next-game-dir", type=Path, help="Optional incoming game dir containing shaders/")
    parser.add_argument("--mod", dest="mods", action="append", help="Optional mod ID filter (repeatable)")
    parser.add_argument("--json", dest="json_out", type=Path, help="Optional output path for structured JSON report")
    parser.add_argument("--compatibility-json", type=Path, help="Write feature-level static review actions without disassembly")
    parser.add_argument("--emit-skeleton", type=Path, help="Optional output directory for C++ skeletons and checklist")
    parser.add_argument(
        "--check-against-build",
        type=str,
        choices=sorted(vpo.BUILD_SHAS),
        help="Evaluate predictions against an already-committed build profile",
    )
    args = parser.parse_args(argv)

    report = run_port_analysis(
        args.prev_exe.expanduser().resolve(),
        args.next_exe.expanduser().resolve(),
        prev_build=args.prev_build,
        next_build=args.next_build,
        prev_game_dir=args.prev_game_dir.expanduser().resolve() if args.prev_game_dir else None,
        next_game_dir=args.next_game_dir.expanduser().resolve() if args.next_game_dir else None,
        mods_filter=args.mods,
        check_against_build=args.check_against_build,
        emit_skeleton_dir=args.emit_skeleton,
    )
    _print_summary(report)

    if args.json_out:
        out_path = args.json_out.expanduser().resolve()
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"  Wrote JSON report: {out_path}")

    if args.compatibility_json:
        summary = compatibility_report(report, args.mods)
        destination = args.compatibility_json.expanduser().resolve()
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        if summary["issues"]:
            return 1

    if args.emit_skeleton:
        print(f"  Emitted {len(report['skeleton_files'])} skeleton/checklist files in {args.emit_skeleton}")

    ev = report.get("evaluation")
    if ev and (
        ev["truth_parse_errors"] or ev["ops"]["expected_bytes_mismatches"]
        or any(ev[group]["false_positives"] for group in ("ops", "struct_offsets", "host_mod_settings_table"))
    ):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
