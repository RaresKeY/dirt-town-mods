#!/usr/bin/env python3
"""Offline PE, hook/patch byte, collision, and struct-offset verifier for Dirt Town plugins.

Clean-room developer tool: parses multi-build C++ profile structs and
hook/patch call sites directly from plugin sources, verifies every byte, rel32 target, hook
budget, overlap boundary, and critical struct-offset disassembly contract against a local
dirttown.exe binary.

Usage:
  python3 scripts/verify_plugin_offsets.py --self-test
  python3 scripts/verify_plugin_offsets.py --exe /path/to/dirttown.exe
  python3 scripts/verify_plugin_offsets.py --exe /path/to/dirttown.exe --build 27184849 --allow-partial-sha
  python3 scripts/verify_plugin_offsets.py --write-hook-catalog loader/native-hook-catalog.json
      --release-tag v0.6.8 --release-dist /path/to/dist --exe /path/to/dirttown.exe [--exe ...]
      [--carry-forward-catalog /path/to/prior-native-hook-catalog.json]
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
from typing import BinaryIO
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from release_policy import HELD_RELEASE_MOD_IDS, PARTIAL_SUPPORT_BUILDS

sys.path.insert(0, str(ROOT / "loader"))
from verify import KNOWN_STOCK_BUILDS

BUILD_SHAS = {bid: digest for digest, (bid, _) in KNOWN_STOCK_BUILDS.items()}
SHA_TO_BUILD: dict[str, str] = {v: k for k, v in BUILD_SHAS.items()}

# Partial-build allowlist sourced from scripts/release_policy.py.
PARTIAL_PROFILES = PARTIAL_SUPPORT_BUILDS


def audited_mods(build_id: str) -> tuple[str, ...]:
    return tuple(mod for mod in AUDITED_MODS if mod in PARTIAL_PROFILES.get(build_id, AUDITED_MODS))


WORKSHOP_BUILDS = frozenset({"27700264", "27634278", "27601761", "27535554", "27489676", "27427751", "27397682", "27366926"})
SLOT_PATCH_BUILDS = {
    "patch_staging_slot_bytes": frozenset({"27314317", "27290801", "27267753"}),
    "patch_v02_slot_bytes": WORKSHOP_BUILDS - {"27700264", "27634278", "27601761", "27535554"},
    "patch_27397682_slot_bytes": frozenset({"27397682"}),
    "patch_27427751_slot_bytes": frozenset({"27427751"}),
    "patch_27489676_slot_bytes": frozenset({"27489676"}),
}
EXPANDED_BUILDS = WORKSHOP_BUILDS | SLOT_PATCH_BUILDS["patch_staging_slot_bytes"]

# Share instruction boundaries with the porting tool so the next update
# checks the same fields as the release audit.
SET_TOOLS_BACKTRACK = {"27535554": 0x14, "27700264": 0x20, "27634278": 0x20, "27601761": 0x20, "27489676": 0x20, "27427751": 0x20, "27397682": 0x23, "27366926": 0x21}
VOLUME_SLIDERS = {
    "27535554": 0x13388EA,
    "27700264": 0x1209DF0,
    "27634278": 0x12E19C2,
    "27601761": 0x12BF982,
    "27489676": 0x1397517,
    "27427751": 0x13818D7,
    "27397682": 0x1367E57,
    "27366926": 0x12DA957,
    "27314317": 0x1272E27,
    "27290801": 0x1264520,
    "27267753": 0x1222160,
    "27184849": 0x12D9184,
    "27140130": 0x1266D60,
}
POST_CHAIN_STARTS = {
    "27700264": 0xBF69D0,
    "27634278": 0xC4FCB0,
    "27601761": 0xC4A070,
    "27535554": 0xCA4230,
    "27489676": 0xCC9530,
    "27427751": 0xCBEE70,
    "27397682": 0xCAF530,
    "27366926": 0xC470B0,
    "27314317": 0xBEB570,
    "27290801": 0xBD3730,
    "27267753": 0xB997B0,
    "27184849": 0xC11570,
    "27140130": 0xBCBC90,
}
BALANCE_READS = {
    "27535554": 0x976E4F,
    "27700264": 0x1237363,
    "27634278": 0x95DD16,
    "27601761": 0x96072F,
    "27489676": 0x990CA8,
    "27427751": 0x986577,
    "27397682": 0x978105,
    "27366926": 0x9147ED,
    "27314317": 0x8BE639,
    "27290801": 0x8A6839,
    "27267753": 0x86F2A1,
    "27184849": 0x7CF830,
}
VOICE_WRITERS = {
    "27535554": 0xB919ED,
    "27140130": 0xA0E2B0, "27184849": 0xA4AC70, "27267753": 0xA8BD70,
    "27290801": 0xAC5400, "27314317": 0xADD240, "27366926": 0xB317E0,
    "27397682": 0xB97A60, "27427751": 0xBA7180, "27489676": 0xBB1AE0, "27601761": 0xB3A6B0,
    "27634278": 0xB41130,
    "27700264": 0xADF5F0,
}
MIX_WRAPPERS = {
    "27535554": (0xBB173B, 0x82),
    "27700264": (0xAFF7E2, 0xA6),
    "27634278": (0xB5FC63, 0xA0),
    "27601761": (0xB59153, 0xA0),
    "27489676": (0xBC18E3, 0xA0),
    "27427751": (0xBB6F43, 0xA0),
    "27397682": (0xBA7863, 0xA0),
    "27366926": (0xB415E3, 0xA0),
    "27314317": (0xAED023, 0xA0),
    "27290801": (0xAD51E3, 0xA0),
    "27267753": (0xA9BB33, 0xA0),
    "27184849": (0xA5C020, 0x80),
}
MUTED_READS = {
    "27535554": 0xBAD4EB,
    "27700264": 0xAFB479,
    "27634278": 0xB5BA10,
    "27601761": 0xB54F00,
    "27489676": 0xBBD3DB,
    "27427751": 0xBB2A4B,
    "27397682": 0xBA335B,
    "27366926": 0xB3D0DB,
    "27314317": 0xAE8B00,
    "27290801": 0xAD0CC0,
    "27267753": 0xA97610,
    "27184849": 0xA59000,
}
VOICE_SMOOTHING = {
    "27535554": (0xBAF0D5, 0x68),
    "27700264": (0xAFCC78, 0xE8),
    "27634278": (0xB5D605, 0x68),
    "27601761": (0xB56AF5, 0x68),
    "27489676": (0xBBF16D, 0x68),
    "27427751": (0xBB47CD, 0x68),
    "27397682": (0xBA50ED, 0x68),
    "27366926": (0xB3EE6D, 0x68),
    "27314317": (0xAEA8AD, 0x68),
    "27290801": (0xAD2A6D, 0x68),
    "27267753": (0xA993BD, 0x68),
    # The preceding JNE spans 0xA5A2D5..0xA5A2DA; decode from VMOVSS.
    "27184849": (0xA5A2DB, 0x38),
}
CHAIN_TABLES = {
    "27535554": (0xE1A645, 0x13EE580),
    "27700264": (0xD1EBEE, 0x12C0FA8),
    "27634278": (0xD86BE0, 0x139C778),
    "27601761": (0xDAA4F0, 0x137A738),
    "27489676": (0xDDCC1A, 0x144A07A),
    "27427751": (0xDD109A, 0x143443A),
    "27397682": (0xDC03DA, 0x1412B3A),
    "27366926": (0xD48BDA, 0x13721FA),
    "27314317": (0xCED13A, 0x130AFBA),
    "27290801": (0xCE15DA, 0x12FC6BA),
    "27267753": (0xCA6CBA, 0x12BD13A),
}


def roster_window(build_id: str) -> int:
    return 0x470 if build_id in ("27700264", "27634278", "27601761", "27535554", "27489676", "27427751", "27397682") else 0x350


def pose_window(build_id: str) -> int:
    return 0x6800 if build_id in ("27700264", "27634278", "27601761", "27535554", "27489676", "27427751", "27397682") else 0x5400


HOST_MAX_HOOKS = 1024
HOST_MAX_GRAPHICS_ROWS = 128
HOST_MAX_MOD_SETTINGS = 64
HOST_MAX_SERVICES = 64
HOST_MAX_POST_INIT = 256
HOST_MAX_TX_WRITES_PER_PLUGIN = 256

HOST_GRAPHICS_HOOKS: dict[str, tuple[int, int]] = {
    "27700264": (0x120A8E4, 0x1247890),
    "27634278": (0x12E2287, 0x1321A10),
    "27601761": (0x12C0247, 0x12FF9D0),
    "27535554": (0x13391A7, 0x137C210),
    "27489676": (0x1398007, 0x13DCA50),
    "27427751": (0x13823C7, 0x13C6E10),
    "27397682": (0x1368947, 0x13A5810),
    "27366926": (0x12DB447, 0x1304E90),
    "27314317": (0x1273917, 0x129D750),
    "27290801": (0x1265017, 0x128EE50),
    "27267753": (0x1222C57, 0x124E650),
    "27184849": (0x12D99E7, 0x130A2A0),
    "27140130": (0x12675AE, 0x1297860),
}

HOST_MOD_SETTINGS_HOOKS: dict[str, tuple[tuple[str, int, int], ...]] = {
    "27700264": (
        ("render_site_0", 0x905A21, 0x17515B0),
        ("render_site_1", 0x92560A, 0x17515B0),
        ("render_site_2", 0x968265, 0x17515B0),
        ("render_site_3", 0x984EC0, 0x17515B0),
        ("title_site", 0x11B1DE9, 0x171DFC0),
        ("pause_end_card_site", 0x1189A2F, 0x1244FE0),
    ),
    "27634278": (
        ("render_site_0", 0x92A11E, 0x182BD70),
        ("render_site_1", 0x95BB86, 0x182BD70),
        ("render_site_2", 0x9A760E, 0x182BD70),
        ("render_site_3", 0x9BFDC0, 0x182BD70),
        ("title_site", 0x1286299, 0x17F8780),
        ("pause_end_card_site", 0x1260199, 0x131F220),
    ),
    "27601761": (
        ("render_site_0", 0x9222DE, 0x1809D30),
        ("render_site_1", 0x954066, 0x1809D30),
        ("render_site_2", 0x99FD6E, 0x1809D30),
        ("render_site_3", 0x9B8310, 0x1809D30),
        ("title_site", 0x12643D9, 0x17D6740),
        ("pause_end_card_site", 0x123E491, 0x12FD1E0),
    ),
    "27535554": (
        ("render_site_0", 0x945B9E, 0x187C9B0),
        ("render_site_1", 0x9750D6, 0x187C9B0),
        ("render_site_2", 0x9DCDA1, 0x187C9B0),
        ("render_site_3", 0x9F4100, 0x187C9B0),
        ("title_site", 0x12E78E6, 0x18493C0),
        ("pause_end_card_site", 0x12B5A91, 0x1379A20),
    ),
    "27489676": (
        ("render_site_0", 0x959B7D, 0x18DC830),
        ("render_site_1", 0x98F226, 0x18DC830),
        ("render_site_2", 0x9F5463, 0x18DC830),
        ("render_site_3", 0xA0C6C0, 0x18DC830),
        ("title_site", 0x1350320, 0x18A9240),
        ("pause_end_card_site", 0x131F564, 0x13DA260),
    ),
    "27427751": (
        ("render_site_0", 0x94ED7D, 0x18C6470),
        ("render_site_1", 0x984AF6, 0x18C6470),
        ("render_site_2", 0x9EABE3, 0x18C6470),
        ("render_site_3", 0xA01E40, 0x18C6470),
        ("title_site", 0x133A6E0, 0x1892E80),
        ("pause_end_card_site", 0x1309964, 0x13C4620),
    ),
    "27397682": (
        ("render_site_0", 0x94119D, 0x18A4B70),
        ("render_site_1", 0x976686, 0x18A4B70),
        ("render_site_2", 0x9DC1A3, 0x18A4B70),
        ("render_site_3", 0x9F3400, 0x18A4B70),
        ("title_site", 0x1320E20, 0x1871580),
        ("pause_end_card_site", 0x12F00A4, 0x13A3020),
    ),
    "27366926": (
        ("render_site_0", 0x8F18DD, 0x1803730),
        ("render_site_1", 0x912CC6, 0x1803730),
        ("render_site_2", 0x9764A3, 0x1803730),
        ("render_site_3", 0x98D5B0, 0x1803730),
        ("title_site", 0x1295ED8, 0x17D0140),
        ("pause_end_card_site", 0x1267264, 0x13026A0),
    ),
    "27314317": (
        ("render_site_0", 0x8A18E9, 0x179C4F0),
        ("render_site_1", 0x8BF416, 0x179C4F0),
        ("render_site_2", 0x9238A3, 0x179C4F0),
        ("render_site_3", 0x93A930, 0x179C4F0),
        ("title_site", 0x1233F69, 0x1768F00),
        ("pause_end_card_site", 0x1208EE4, 0x129AF60),
    ),
    "27290801": (
        ("render_site_0", 0x889AE9, 0x178DBF0),
        ("render_site_1", 0x8A7616, 0x178DBF0),
        ("render_site_2", 0x90BA63, 0x178DBF0),
        ("render_site_3", 0x922AD0, 0x178DBF0),
        ("title_site", 0x12257A9, 0x175A600),
        ("pause_end_card_site", 0x11FA724, 0x128C660),
    ),
    "27267753": (
        ("render_site_0", 0x8509A9, 0x174E670),
        ("render_site_1", 0x86B476, 0x174E670),
        ("render_site_2", 0x8D22E3, 0x174E670),
        ("render_site_3", 0x8E9420, 0x174E670),
        ("title_site", 0x11E564E, 0x171B080),
        ("pause_end_card_site", 0x11BE564, 0x124BE60),
    ),
    "27184849": (
        ("render_site_0", 0x7BF612, 0x18152F0),
        ("render_site_1", 0x7CB05A, 0x18152F0),
        ("render_site_2", 0x82FF5E, 0x18152F0),
        ("render_site_3", 0x842363, 0x18152F0),
        ("title_site", 0x128F9CB, 0x17E1D00),
        ("pause_end_card_site", 0x125CAEC, 0x1307AE0),
    ),
    "27140130": (
        ("render_site_0", 0x78E8F2, 0x17A1FB0),
        ("render_site_1", 0x798BDA, 0x17A1FB0),
        ("render_site_2", 0x7F7508, 0x17A1FB0),
        ("render_site_3", 0x8083B3, 0x17A1FB0),
        ("title_site", 0x121D922, 0x176E9C0),
        ("pause_end_card_site", 0x11F17FC, 0x12950A0),
    ),
}

AUDITED_MODS: tuple[str, ...] = (
    "asset-overlay",
    "baja-buggy",
    "core-optimizations",
    "multiplayer-optimizations",
    "dlss",
    "fsr",
    "materials",
    "ingame-control",
    "outlines",
    "resolution-picker",
    "s70-skidsteer",
    "tx240-trencher",
    "engine-sounds",
    "vehicle-framework",
    "qh400-helicopter",
    "heavy-shaders",
    "visual-overhaul",
    "flowing-water",
    "vehicle-optimization",
    "ridge10-glider",
)

NON_CONFLICTING_STACKS: dict[str, tuple[str, ...]] = {
    "dlss-full": tuple(m for m in AUDITED_MODS if m not in ("fsr", "heavy-shaders", "visual-overhaul")),
    "fsr-full": tuple(m for m in AUDITED_MODS if m not in ("dlss", "heavy-shaders", "visual-overhaul")),
    "dlss-heavy": tuple(m for m in AUDITED_MODS if m not in ("fsr", "materials", "visual-overhaul")),
    "fsr-heavy": tuple(m for m in AUDITED_MODS if m not in ("dlss", "materials", "visual-overhaul")),
    "dlss-visual": tuple(m for m in AUDITED_MODS if m not in ("fsr", "materials", "heavy-shaders")),
    "fsr-visual": tuple(m for m in AUDITED_MODS if m not in ("dlss", "materials", "heavy-shaders")),
}


@dataclass(frozen=True)
class PeSection:
    name: str
    vsize: int
    va: int
    rsize: int
    ra: int


class PeImage:
    def __init__(self, path: Path, raw: bytes | None = None) -> None:
        self.path = path
        self.raw = raw if raw is not None else path.read_bytes()
        self.sha256 = hashlib.sha256(self.raw).hexdigest()
        if self.raw[:2] != b"MZ":
            raise ValueError(f"{path}: not a PE image")
        e_lfanew = struct.unpack_from("<I", self.raw, 0x3C)[0]
        if self.raw[e_lfanew : e_lfanew + 4] != b"PE\0\0":
            raise ValueError(f"{path}: invalid PE signature")
        num_sec = struct.unpack_from("<H", self.raw, e_lfanew + 6)[0]
        opt_sz = struct.unpack_from("<H", self.raw, e_lfanew + 20)[0]
        self.image_base = struct.unpack_from("<Q", self.raw, e_lfanew + 24 + 24)[0]
        sec_off = e_lfanew + 24 + opt_sz
        self.sections: list[PeSection] = []
        for i in range(num_sec):
            o = sec_off + i * 40
            name = self.raw[o : o + 8].rstrip(b"\0").decode("ascii", "replace")
            vsz, va, rsz, ra = struct.unpack_from("<IIII", self.raw, o + 8)
            self.sections.append(PeSection(name, vsz, va, rsz, ra))

    def rva_to_off(self, rva: int) -> int | None:
        for sec in self.sections:
            if sec.va <= rva < sec.va + max(sec.vsize, sec.rsize):
                off = sec.ra + (rva - sec.va)
                if off < sec.ra + sec.rsize:
                    return off
        return None

    def read_rva(self, rva: int, n: int) -> bytes | None:
        off = self.rva_to_off(rva)
        if off is None or off + n > len(self.raw):
            return None
        return self.raw[off : off + n]

    def read_u64_rva(self, rva: int) -> int | None:
        b = self.read_rva(rva, 8)
        if b is None:
            return None
        return struct.unpack_from("<Q", b, 0)[0]

    def section_for_rva(self, rva: int) -> str | None:
        for sec in self.sections:
            if sec.va <= rva < sec.va + max(sec.vsize, sec.rsize):
                return sec.name
        return None


def _strip_comments(text: str) -> str:
    text = re.sub(r"//.*", "", text)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return text


def _extract_balanced(s: str, open_idx: int, open_ch: str = "(", close_ch: str = ")") -> tuple[str, int]:
    depth = 0
    for i in range(open_idx, len(s)):
        c = s[i]
        if c == open_ch:
            depth += 1
        elif c == close_ch:
            depth -= 1
            if depth == 0:
                return s[open_idx + 1 : i], i
    raise ValueError(f"Unbalanced {open_ch}{close_ch} at index {open_idx}")


def _split_top_level(s: str) -> list[str]:
    out: list[str] = []
    cur: list[str] = []
    depth = 0
    for ch in s:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            item = "".join(cur).strip()
            if item:
                out.append(item)
            cur = []
        else:
            cur.append(ch)
    tail = "".join(cur).strip()
    if tail:
        out.append(tail)
    return out


def _eval_int(expr: str, scalars: dict[str, int]) -> int:
    e = expr.strip()
    if e in scalars:
        return scalars[e]
    if e == "true":
        return 1
    if e == "false":
        return 0
    if "+" in e:
        return sum(_eval_int(p, scalars) for p in e.split("+"))
    m_sizeof = re.match(r"^sizeof\s*\(\s*([\w.->]+)\s*\)$", e)
    if m_sizeof:
        raise KeyError(f"sizeof:{m_sizeof.group(1)}")
    e_num = re.sub(r"[uUlL]+$", "", e)
    return int(e_num, 0)


def _parse_profile_structs(clean: str, scalars: dict[str, int]) -> dict[str, dict[str, object]]:
    """Parse `struct Foo(Profile|BuildTable) { ... };` and matching constexpr build tables."""
    struct_fields: dict[str, list[tuple[str, str, int | None]]] = {}
    for sm in re.finditer(r"struct\s+(\w+(?:Profile|BuildTable))\s*\{", clean):
        sname = sm.group(1)
        body, _ = _extract_balanced(clean, sm.end() - 1, "{", "}")
        fields: list[tuple[str, str, int | None]] = []
        for stmt in body.split(";"):
            stmt = stmt.strip()
            if not stmt:
                continue
            fm = re.match(r"^(uint32_t|int32_t|uint64_t|size_t|uint8_t|bool)\s+(\w+)(?:\[(\d+)\])?$", stmt)
            if fm:
                ftype, fname, arr_n = fm.group(1), fm.group(2), fm.group(3)
                fields.append((ftype, fname, int(arr_n) if arr_n else None))
        struct_fields[sname] = fields

    profiles: dict[str, dict[str, object]] = {}
    for vm in re.finditer(r"constexpr\s+(\w+(?:Profile|BuildTable))\s+(\w+)\s*=\s*\{", clean):
        sname, vname = vm.group(1), vm.group(2)
        if sname not in struct_fields:
            continue
        body, _ = _extract_balanced(clean, vm.end() - 1, "{", "}")
        items = _split_top_level(body)
        fields = struct_fields[sname]
        if len(items) != len(fields):
            raise ValueError(
                f"Profile {vname} ({sname}) initializer count {len(items)} != field count {len(fields)}"
            )
        entry: dict[str, object] = {}
        for (ftype, fname, arr_n), raw_val in zip(fields, items):
            if arr_n is not None:
                inner = raw_val.strip()
                assert inner.startswith("{") and inner.endswith("}")
                elems = [_eval_int(x, scalars) for x in _split_top_level(inner[1:-1])]
                entry[fname] = bytes(elems) if ftype == "uint8_t" else elems
            else:
                entry[fname] = _eval_int(raw_val, scalars)
        profiles[vname] = entry
    return profiles


def _parse_file_consts(clean: str, extra_scalars: dict[str, int] | None = None):
    scalars = dict(extra_scalars or {})
    byte_arrays: dict[str, bytes] = {}
    u32_arrays: dict[str, list[int]] = {}
    for m in re.finditer(r"constexpr\s+(?:uint32_t|uintptr_t|size_t)\s+(\w+)\s*=\s*([^;]+);", clean):
        try:
            scalars[m.group(1)] = _eval_int(m.group(2), scalars)
        except Exception:
            pass
    for m in re.finditer(r"(?:constexpr|const)\s+uint8_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
        vals = [_eval_int(x, scalars) for x in m.group(2).split(",") if x.strip()]
        byte_arrays[m.group(1)] = bytes(vals)
    # Single-byte const uint8_t declarations (e.g., `const uint8_t d0_exp = 4u, d0_new = 5u;`)
    for m in re.finditer(r"(?:constexpr|const)\s+uint8_t\s+([^;{]+);", clean):
        decl = m.group(1)
        if "[" in decl or "*" in decl:
            continue
        for part in decl.split(","):
            pm = re.match(r"^\s*(\w+)\s*=\s*([^,]+)$", part.strip())
            if pm:
                try:
                    byte_arrays[pm.group(1)] = bytes([_eval_int(pm.group(2), scalars) & 0xFF])
                except Exception:
                    pass
    for m in re.finditer(r"constexpr\s+uint32_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
        vals = [_eval_int(x, scalars) for x in m.group(2).split(",") if x.strip()]
        u32_arrays[m.group(1)] = vals
    profiles = _parse_profile_structs(clean, scalars)
    return scalars, byte_arrays, u32_arrays, profiles


@dataclass(frozen=True)
class HookOp:
    mod: str
    file: str
    kind: str  # patch_bytes, hook_jump, hook_call, hook_sdl_thunk, register_graphics_row
    rva: int
    length: int
    expected_bytes: bytes | None = None
    expected_target: int | None = None
    replacement_bytes: bytes | None = None
    detail: str = ""


_PROF_PREFIXES = ("p.", "g_gpu_prof->", "g_chain_net_prof->", "tbl->", "g_build->")


def collect_plugin_ops(build_id: str) -> tuple[list[HookOp], dict[str, dict[str, object]], list[str]]:
    """Collect every expanded hook/patch operation for `build_id` from all audited native plugins."""
    ops: list[HookOp] = []
    all_profiles: dict[str, dict[str, object]] = {}
    parse_errors: list[str] = []

    for mod in audited_mods(build_id):
        mod_scalars: dict[str, int] = {}
        for hp in sorted((ROOT / "mods" / mod / "src").glob("*.h")):
            clean = _strip_comments(hp.read_text(encoding="utf-8", errors="ignore"))
            sc, _, _, _ = _parse_file_consts(clean, mod_scalars)
            mod_scalars.update(sc)

        for cp in sorted((ROOT / "mods" / mod / "src").glob("*.cpp")):
            fname = cp.name
            clean = _strip_comments(cp.read_text(encoding="utf-8", errors="ignore"))
            scalars, byte_arrays, u32_arrays, profiles = _parse_file_consts(clean, mod_scalars)
            for pname, pval in profiles.items():
                if pname.startswith("kBuild"):
                    all_profiles[f"{mod}:{pname}"] = pval
                else:
                    all_profiles[pname] = pval

            # Select active profile for this build (if file defines a *27184849 / *27140130 profile/table)
            active_prof: dict[str, object] = {}
            for pname, pval in profiles.items():
                if pname.endswith(build_id):
                    active_prof = pval
                    break

            def _cond_is_true(cond_expr: str) -> bool:
                c = cond_expr.strip()
                m_flag = re.fullmatch(r"(?:is|g_flat_edit_map)\w*", c)
                if m_flag:
                    if c == "g_flat_edit_map":
                        return build_id == "27700264"
                    m_b = re.fullmatch(r"is_(\d{8})", c)
                    if m_b and build_id == m_b.group(1):
                        return True
                    # Honor local `const bool is_<name> = (...BuildX... || ...BuildY...);`
                    m_decl = re.search(rf"const\s+bool\s+{re.escape(c)}\s*=\s*([^;]+);", clean)
                    if m_decl:
                        return bool(re.search(rf"Build{build_id}\b", m_decl.group(1)))
                    return False
                m_enum = re.fullmatch(
                    r"(?:g_mp_ctx\.build\s*==\s*MpGameBuild::Build(\d+)|g_core_ctx\.build\s*==\s*GameBuild::Build(\d+))",
                    c,
                )
                if m_enum:
                    return build_id == (m_enum.group(1) or m_enum.group(2))
                if "||" in c:
                    return any(_cond_is_true(part) for part in c.split("||"))
                return False

            def _split_ternary(expr: str) -> tuple[str, str, str] | None:
                depth = 0
                q_idx = -1
                for i, ch in enumerate(expr):
                    if ch in "([{":
                        depth += 1
                    elif ch in ")]}":
                        depth -= 1
                    elif depth == 0:
                        if ch == "?" and q_idx == -1:
                            q_idx = i
                        elif ch == ":" and q_idx != -1:
                            return expr[:q_idx].strip(), expr[q_idx + 1 : i].strip(), expr[i + 1 :].strip()
                return None

            def resolve_scalar(expr: str) -> int:
                e = expr.strip()
                while e.startswith("(") and e.endswith(")"):
                    inner, end_i = _extract_balanced(e, 0, "(", ")")
                    if end_i != len(e) - 1:
                        break
                    e = inner.strip()
                parts = _split_ternary(e)
                if parts:
                    cond, true_expr, false_expr = parts
                    return resolve_scalar(true_expr if _cond_is_true(cond) else false_expr)
                if e.startswith(_PROF_PREFIXES):
                    field = e.split(".")[-1].split("->")[-1]
                    val = active_prof[field]
                    assert isinstance(val, int)
                    return val
                if "+" in e:
                    return sum(resolve_scalar(p) for p in e.split("+"))
                return _eval_int(e, scalars)

            # Resolve local const scalar aliases (e.g., `const uint32_t td = tbl->sdl_thunk_delta;`, `vuni = 0x135E720u + td;`)
            for sm in re.finditer(r"const\s+(?:uint32_t|uintptr_t|size_t)\s+(\w+)\s*=\s*([^;]+);", clean):
                vname, rhs = sm.group(1), sm.group(2).strip()
                if vname in scalars:
                    continue
                try:
                    scalars[vname] = resolve_scalar(rhs)
                except Exception:
                    pass

            # Detect local profile reference variables (`p.`, `tbl->`, `g_build->`, etc.)
            loop_var_arrays: dict[tuple[int, int], tuple[str, list[int]]] = {}
            for lm in re.finditer(
                r"for\s*\(\s*(?:const\s+)?uint32_t\s+(\w+)\s*:\s*([\w.>-]+)\s*\)\s*\{",
                clean,
            ):
                var, arr_expr = lm.group(1), lm.group(2)
                _, end_idx = _extract_balanced(clean, lm.end() - 1, "{", "}")
                arr_vals: list[int] | None = None
                if arr_expr in u32_arrays:
                    arr_vals = u32_arrays[arr_expr]
                elif arr_expr.startswith(_PROF_PREFIXES):
                    field = arr_expr.split(".")[-1].split("->")[-1]
                    if field in active_prof and isinstance(active_prof[field], list):
                        arr_vals = active_prof[field]  # type: ignore[assignment]
                if arr_vals is not None:
                    loop_var_arrays[(lm.start(), end_idx)] = (var, arr_vals)

            # Track build-specific helper function and `if/else if (is_<build>)` block ranges
            # so build-exclusive local byte arrays and calls never leak into other builds.
            build_fn_ranges: list[tuple[int, int, str]] = []
            for bm in re.finditer(r"static\s+uint32_t\s+(install_(?:(\d{8})_)?\w+)\s*\([^)]*\)\s*\{", clean):
                _, end_idx = _extract_balanced(clean, bm.end() - 1, "{", "}")
                build_fn_ranges.append((bm.start(), end_idx, bm.group(2) or ""))
            build_branch_ranges: list[tuple[int, int, str]] = []
            for bm in re.finditer(r"(?:else\s+)?if\s*\(\s*is_(\d{8})\s*\)\s*\{", clean):
                _, end_idx = _extract_balanced(clean, bm.end() - 1, "{", "}")
                build_branch_ranges.append((bm.start(), end_idx, bm.group(1)))
            for bm in re.finditer(r"(?:else\s+)?if\s*\(\s*g_profile\s*==\s*&kOverlay(\d{8})\s*\)\s*\{", clean):
                _, end_idx = _extract_balanced(clean, bm.end() - 1, "{", "}")
                build_branch_ranges.append((bm.start(), end_idx, bm.group(1)))

            def local_byte_arrays(pos: int) -> dict[str, bytes]:
                for s, end_i, fn_build in (*build_fn_ranges, *build_branch_ranges):
                    if s <= pos <= end_i and (not fn_build or fn_build == build_id):
                        scoped = dict(byte_arrays)
                        _, fn_bytes, _, _ = _parse_file_consts(clean[s : end_i + 1], scalars)
                        scoped.update(fn_bytes)
                        return scoped
                return byte_arrays

            def in_other_build_fn(pos: int) -> bool:
                for s, end_i, fn_build in (*build_fn_ranges, *build_branch_ranges):
                    if s <= pos <= end_i and fn_build and fn_build != build_id:
                        return True
                return False

            # Resolve local `const uint8_t* ptr = (cond) ? arrA : arrB;` aliases.
            for pm in re.finditer(
                r"const\s+uint8_t\s*\*\s*(\w+)\s*=\s*\(?([^;?]+?)\)?\s*\?\s*(\w+)\s*:\s*(\w+)\s*;",
                clean,
            ):
                ptr_name, cond, true_arr, false_arr = pm.group(1), pm.group(2).strip(), pm.group(3), pm.group(4)
                cond_builds = re.findall(r"(?:is_|Build)(\d{8})", cond)
                if cond_builds and true_arr in byte_arrays and false_arr in byte_arrays:
                    byte_arrays[ptr_name] = byte_arrays[true_arr if build_id in cond_builds else false_arr]

            def resolve_bytes(expr: str, pos: int = -1) -> bytes:
                e = expr.strip()
                while e.startswith("(") and e.endswith(")"):
                    inner, end_i = _extract_balanced(e, 0, "(", ")")
                    if end_i != len(e) - 1:
                        break
                    e = inner.strip()
                parts = _split_ternary(e)
                if parts:
                    cond, true_expr, false_expr = parts
                    return resolve_bytes(true_expr if _cond_is_true(cond) else false_expr, pos)
                if e.startswith("&"):
                    e = e[1:].strip()
                if e.startswith(_PROF_PREFIXES):
                    field = e.split(".")[-1].split("->")[-1]
                    val = active_prof[field]
                    assert isinstance(val, bytes)
                    return val
                table = local_byte_arrays(pos) if pos >= 0 else byte_arrays
                return table[e]

            def resolve_rvas(expr: str, pos: int) -> list[int]:
                e = expr.strip()
                idx_m = re.match(r"^([\w.>-]+)\s*\[\s*(\w+)\s*\]$", e)
                if idx_m:
                    base, idx_tok = idx_m.group(1), idx_m.group(2)
                    arr_vals: list[int] | None = None
                    if base in u32_arrays:
                        arr_vals = u32_arrays[base]
                    elif base.startswith(_PROF_PREFIXES):
                        field = base.split(".")[-1].split("->")[-1]
                        val = active_prof[field]
                        assert isinstance(val, list)
                        arr_vals = val
                    if arr_vals is not None:
                        if idx_tok.isdigit():
                            return [arr_vals[int(idx_tok)]]
                        return arr_vals
                for (s, end_i), (var, vals) in loop_var_arrays.items():
                    if s <= pos <= end_i and e == var:
                        return vals
                return [resolve_scalar(e)]

            # Also check inline `uint32_t foo[N] = { p.a, p.b, ... };` local arrays!
            for am in re.finditer(r"constexpr\s+uint32_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
                if am.group(1) not in u32_arrays:
                    try:
                        u32_arrays[am.group(1)] = [resolve_scalar(x) for x in _split_top_level(am.group(2))]
                    except Exception:
                        pass
            for am in re.finditer(r"const\s+uint32_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
                try:
                    u32_arrays[am.group(1)] = [resolve_scalar(x) for x in _split_top_level(am.group(2))]
                except Exception:
                    pass
            # Re-scan loops that reference newly populated `const uint32_t` local arrays
            for lm in re.finditer(
                r"for\s*\(\s*(?:const\s+)?uint32_t\s+(\w+)\s*:\s*([\w.>-]+)\s*\)\s*\{",
                clean,
            ):
                var, arr_expr = lm.group(1), lm.group(2)
                _, end_idx = _extract_balanced(clean, lm.end() - 1, "{", "}")
                if (lm.start(), end_idx) not in loop_var_arrays and arr_expr in u32_arrays:
                    loop_var_arrays[(lm.start(), end_idx)] = (var, u32_arrays[arr_expr])

            for m in re.finditer(
                r"(?:(?:api->|tow\.)(patch_bytes|hook_jump|hook_call|hook_sdl_thunk|register_graphics_row"
                r"|register_mod_settings_section|register_service|register_post_init)"
                r"|(\bpatch_(?:staging|v02|27397682|27427751|27489676)_slot_bytes))\s*\(",
                clean,
            ):
                if in_other_build_fn(m.start()):
                    continue
                staging_slot_patch = m.group(2) is not None
                kind = m.group(1) or "patch_bytes"
                argstr, _ = _extract_balanced(clean, m.end() - 1, "(", ")")
                args = _split_top_level(argstr)
                if staging_slot_patch:
                    if build_id not in SLOT_PATCH_BUILDS[m.group(2)] or args[0].strip() != "api":
                        continue
                    args = args[1:]
                try:
                    if kind == "patch_bytes":
                        rva_expr, exp_expr, rep_expr, len_expr = args
                        exp_b = resolve_bytes(exp_expr, m.start())
                        rep_b: bytes | None = None
                        try:
                            rep_b = resolve_bytes(rep_expr, m.start())
                        except Exception:
                            if staging_slot_patch:
                                raise
                            rep_b = None
                        try:
                            n = resolve_scalar(len_expr)
                        except KeyError:
                            n = len(exp_b)
                        exp_b = exp_b[:n]
                        if rep_b is not None:
                            rep_b = rep_b[:n]
                        if staging_slot_patch and (not exp_b or rep_b is None or len(rep_b) != len(exp_b)):
                            raise ValueError("Staging slot patch requires matching expected and replacement byte lengths")
                        for rva in resolve_rvas(rva_expr, m.start()):
                            if rva == 0:
                                if staging_slot_patch:
                                    raise ValueError("Staging slot patch is missing its profile address")
                                # Only allow the verified count-vector builds with omitted steam_dial dirty-cap site.
                                if (
                                    build_id in ("27700264", "27634278", "27601761", "27535554")
                                    and mod == "multiplayer-optimizations"
                                    and fname == "mp_terrain_opt.cpp"
                                    and rva_expr.strip() == "rva"
                                    and resolve_scalar("p.dirty_cap_steam_dial") == 0
                                    and resolve_scalar("p.dirty_cap_socket_accept") != 0
                                    and resolve_scalar("p.dirty_cap_steam_accept") != 0
                                ):
                                    continue
                                raise ValueError(
                                    f"Unexpected zero patch_bytes RVA in {mod}/{fname} ({rva_expr.strip()}) for build {build_id}"
                                )
                            ops.append(
                                HookOp(
                                    mod,
                                    fname,
                                    kind,
                                    rva,
                                    len(exp_b),
                                    expected_bytes=exp_b,
                                    replacement_bytes=rep_b,
                                    detail=exp_expr,
                                )
                            )
                    elif kind == "hook_jump":
                        rva_expr, exp_expr, len_expr, _rep_expr, _cont_expr = args
                        # Staging 3, 4 & 5 fold the standalone Steam ID lookup into read2.
                        if (mod == "multiplayer-optimizations" and build_id in ("27700264", "27634278", "27601761", "27535554", "27489676", "27427751", "27397682")
                                and rva_expr.strip() == "p.steam_id_lookup_guard"
                                and resolve_scalar(rva_expr) == 0):
                            continue
                        exp_b = resolve_bytes(exp_expr, m.start())
                        try:
                            n = resolve_scalar(len_expr)
                        except KeyError:
                            n = len(exp_b)
                        exp_b = exp_b[:n]
                        for rva in resolve_rvas(rva_expr, m.start()):
                            if rva == 0:
                                # The stock ridge function has a fifth cache argument on these builds.
                                if (
                                    build_id in ("27700264", "27634278", "27601761", "27535554")
                                    and mod == "core-optimizations"
                                    and fname == "cpu_sim_opt.cpp"
                                    and (rva_expr.strip() == "p.world_ridge_factor"
                                         or (build_id == "27535554" and rva_expr.strip() == "p.world_neighbor_wall"))
                                ):
                                    continue
                                raise ValueError(
                                    f"Unexpected zero hook_jump RVA in {mod}/{fname} ({rva_expr.strip()}) for build {build_id}"
                                )
                            ops.append(HookOp(mod, fname, kind, rva, len(exp_b), expected_bytes=exp_b, detail=exp_expr))
                    elif kind == "hook_call":
                        call_expr, target_expr, _rep_expr, _orig_expr = args
                        tgt = resolve_scalar(target_expr)
                        for rva in resolve_rvas(call_expr, m.start()):
                            if rva == 0:
                                continue  # Build-guarded optional/unused slot (e.g. site != 0u / < count)
                            ops.append(HookOp(mod, fname, kind, rva, 5, expected_target=tgt, detail=f"->0x{tgt:X}"))
                    elif kind == "hook_sdl_thunk":
                        thunk_expr, slot_expr, _rep_expr, _orig_expr = args
                        slot = resolve_scalar(slot_expr)
                        for rva in resolve_rvas(thunk_expr, m.start()):
                            ops.append(HookOp(mod, fname, kind, rva, 7, expected_target=slot, detail=f"slot=0x{slot:X}"))
                    elif kind in ("register_graphics_row", "register_mod_settings_section", "register_service", "register_post_init"):
                        ops.append(HookOp(mod, fname, kind, 0, 0, detail=args[0] if args else ""))
                except Exception as exc:
                    parse_errors.append(f"{mod}/{fname} {kind}({argstr[:80]}): {exc}")

            # Also parse build-specific helper wrappers `install_jump_<build>(api, rva, exp, len, ...)`
            # (used in multiplayer-optimizations/src/mp_cap_16p.cpp for build-specific SteamID jumps).
            if build_id in EXPANDED_BUILDS or build_id == "27184849":
                helper_name = f"install_jump_{build_id}"
                for m in re.finditer(rf"\b{helper_name}\s*\(", clean):
                    argstr, _ = _extract_balanced(clean, m.end() - 1, "(", ")")
                    args = _split_top_level(argstr)
                    if len(args) < 4 or args[0].strip() != "api":
                        continue  # Skip helper function definition
                    try:
                        _api_expr, rva_expr, exp_expr, len_expr = args[:4]
                        exp_b = resolve_bytes(exp_expr)
                        try:
                            n = resolve_scalar(len_expr)
                        except KeyError:
                            n = len(exp_b)
                        exp_b = exp_b[:n]
                        for rva in resolve_rvas(rva_expr, m.start()):
                            ops.append(HookOp(mod, fname, "hook_jump", rva, len(exp_b), expected_bytes=exp_b, detail=exp_expr))
                    except Exception as exc:
                        parse_errors.append(f"{mod}/{fname} {helper_name}({argstr[:80]}): {exc}")

    calls = {op.rva for op in ops if op.kind == "hook_call" and op.mod == "asset-overlay"}
    expected_overlay_calls = 7 if build_id == "27700264" else 6
    if len(calls) != expected_overlay_calls or len(host_hook_ops(build_id)) != 7:
        parse_errors.append(
            f"Expected {expected_overlay_calls} distinct overlay calls and seven host hooks (got {len(calls)} and {len(host_hook_ops(build_id))})"
        )
    elif build_id == "27700264" and 0x1276B47 not in calls:
        parse_errors.append("Expected asset-overlay clone read_entry hook 0x1276B47 on build 27700264")
    parse_errors.extend(check_ui_translate_profiles(build_id, all_profiles))
    return ops, all_profiles, parse_errors


def check_ui_translate_profiles(build_id: str, profiles: dict[str, dict[str, object]]) -> list[str]:
    """Check that the audited profiles for this build use the same UI translation routine."""
    users_by_rva: dict[int, list[str]] = {}
    for mod in audited_mods(build_id):
        field = "ui_translate" if mod == "qh400-helicopter" else "translate"
        rva = profiles.get(f"{mod}:kBuild{build_id}", {}).get(field)
        if isinstance(rva, int):
            users_by_rva.setdefault(rva, []).append(f"{mod}.{field}")
    if len(users_by_rva) <= 1:
        return []
    targets = ", ".join(f"0x{rva:X} ({', '.join(users)})" for rva, users in sorted(users_by_rva.items()))
    return [f"Shared UI translate RVA mismatch on build {build_id}: {targets}"]


_NON_CODE_OP_KINDS = frozenset({
    "register_graphics_row",
    "register_mod_settings_section",
    "register_service",
    "register_post_init",
})


def host_hook_ops(build_id: str | None) -> list[HookOp]:
    """Return the known host-owned graphics and MOD SETTINGS call sites."""
    if build_id is None:
        return []
    hooks = list(HOST_MOD_SETTINGS_HOOKS.get(build_id, ()))
    if build_id in HOST_GRAPHICS_HOOKS:
        hooks.insert(0, ("graphics_tail", *HOST_GRAPHICS_HOOKS[build_id]))
    return [
        HookOp("<host>", "host.cpp", "hook_call", site, 5, expected_target=target, detail=label)
        for label, site, target in hooks
    ]


def check_stack_overlaps_and_budget(
    ops: list[HookOp],
    stack_name: str,
    stack_mods: tuple[str, ...],
    build_id: str | None = None,
) -> tuple[list[str], dict[str, int]]:
    """Verify zero illegal byte-range collisions & host caps across a non-conflicting mod stack."""
    errors: list[str] = []
    stack_set = set(stack_mods)
    s_ops = [o for o in ops if o.mod in stack_set]

    code_ops = [o for o in s_ops if o.kind not in _NON_CODE_OP_KINDS]
    # Include host-owned graphics-tail & MOD SETTINGS call hooks so plugin overlaps or target
    # mismatches against host.cpp are caught statically too!
    code_ops.extend(host_hook_ops(build_id))

    sorted_ops = sorted(code_ops, key=lambda o: (o.rva, o.length, o.mod))
    for i, a in enumerate(sorted_ops):
        for b in sorted_ops[i + 1 :]:
            if b.rva >= a.rva + a.length:
                break
            # Exact-RVA legal multi-mod sharing rules (matching host/host.cpp & host/host_core.h):
            if a.rva == b.rva and a.length == b.length:
                if a.kind == "hook_call" and b.kind == "hook_call":
                    if a.expected_target != b.expected_target:
                        errors.append(
                            f"[{stack_name}] CHAIN TARGET MISMATCH @ 0x{a.rva:X}: "
                            f"{a.mod}->0x{a.expected_target:X} vs {b.mod}->0x{b.expected_target:X}"
                        )
                    continue
                if a.kind == "hook_sdl_thunk" and b.kind == "hook_sdl_thunk":
                    if a.expected_target != b.expected_target:
                        errors.append(
                            f"[{stack_name}] THUNK SLOT MISMATCH @ 0x{a.rva:X}: "
                            f"{a.mod}->0x{a.expected_target:X} vs {b.mod}->0x{b.expected_target:X}"
                        )
                    continue
                if a.kind == "patch_bytes" and b.kind == "patch_bytes":
                    if (a.expected_bytes is not None and a.expected_bytes == b.expected_bytes
                            and a.replacement_bytes is not None and a.replacement_bytes == b.replacement_bytes):
                        continue
            errors.append(
                f"[{stack_name}] OVERLAP {a.mod}/{a.file} {a.kind} [0x{a.rva:X}..0x{a.rva+a.length:X}) vs "
                f"{b.mod}/{b.file} {b.kind} [0x{b.rva:X}..0x{b.rva+b.length:X})"
            )

    uniq_call = len({o.rva for o in code_ops if o.kind == "hook_call"})
    uniq_jump = len({o.rva for o in s_ops if o.kind == "hook_jump"})
    uniq_thunk = len({o.rva for o in s_ops if o.kind == "hook_sdl_thunk"})
    n_patch = len({o.rva for o in s_ops if o.kind == "patch_bytes"})
    n_gfx = sum(1 for o in s_ops if o.kind == "register_graphics_row")
    n_mod_settings = sum(1 for o in s_ops if o.kind == "register_mod_settings_section")
    n_services = sum(1 for o in s_ops if o.kind == "register_service")
    n_post_init = sum(1 for o in s_ops if o.kind == "register_post_init")
    if uniq_call > HOST_MAX_HOOKS:
        errors.append(f"[{stack_name}] unique hook_call count {uniq_call} exceeds host cap {HOST_MAX_HOOKS}")
    if uniq_jump > HOST_MAX_HOOKS:
        errors.append(f"[{stack_name}] unique hook_jump count {uniq_jump} exceeds host cap {HOST_MAX_HOOKS}")
    if uniq_thunk > HOST_MAX_HOOKS:
        errors.append(f"[{stack_name}] unique hook_sdl_thunk count {uniq_thunk} exceeds host cap {HOST_MAX_HOOKS}")
    if n_patch > HOST_MAX_HOOKS:
        errors.append(f"[{stack_name}] unique patch_bytes count {n_patch} exceeds host cap {HOST_MAX_HOOKS}")
    if n_gfx > HOST_MAX_GRAPHICS_ROWS:
        errors.append(f"[{stack_name}] graphics rows {n_gfx} exceeds host cap {HOST_MAX_GRAPHICS_ROWS}")
    if n_mod_settings > HOST_MAX_MOD_SETTINGS:
        errors.append(f"[{stack_name}] mod settings sections {n_mod_settings} exceeds host cap {HOST_MAX_MOD_SETTINGS}")
    if n_services > HOST_MAX_SERVICES:
        errors.append(f"[{stack_name}] services {n_services} exceeds host cap {HOST_MAX_SERVICES}")
    if n_post_init > HOST_MAX_POST_INIT:
        errors.append(f"[{stack_name}] post_init callbacks {n_post_init} exceeds host cap {HOST_MAX_POST_INIT}")

    # Per-plugin transaction write budget check (host/host_core.h kMaxTxWrites = 256)
    per_mod_writes: dict[str, int] = {}
    for o in s_ops:
        if o.kind not in _NON_CODE_OP_KINDS:
            per_mod_writes[o.mod] = per_mod_writes.get(o.mod, 0) + 1
    for mname, wcnt in sorted(per_mod_writes.items()):
        if wcnt > HOST_MAX_TX_WRITES_PER_PLUGIN:
            errors.append(
                f"[{stack_name}] plugin '{mname}' performs {wcnt} code writes, exceeding host tx cap {HOST_MAX_TX_WRITES_PER_PLUGIN}"
            )

    return errors, {
        "call": uniq_call,
        "jump": uniq_jump,
        "thunk": uniq_thunk,
        "patch": n_patch,
        "gfx_rows": n_gfx,
        "mod_settings": n_mod_settings,
        "services": n_services,
        "post_init": n_post_init,
    }


def check_other_plugin_collisions(ops: list[HookOp]) -> list[str]:
    """Ensure zero byte-range collisions with any unaudited plugin directories under mods/."""
    mods_dir = ROOT / "mods"
    other_rvas: dict[str, set[int]] = {}
    for entry in sorted(mods_dir.iterdir()):
        if not entry.is_dir() or entry.name in AUDITED_MODS:
            continue
        rset: set[int] = set()
        for src in entry.rglob("*"):
            if src.suffix in (".cpp", ".h", ".c", ".S"):
                txt = src.read_text(encoding="utf-8", errors="ignore")
                for hm in re.finditer(r"0x([0-9A-Fa-f]{5,7})u?", txt):
                    val = int(hm.group(1), 16)
                    if 0x1000 <= val <= 0x2000000:
                        rset.add(val)
        if rset:
            other_rvas[entry.name] = rset

    collisions: list[str] = []
    for op in ops:
        if op.kind in _NON_CODE_OP_KINDS:
            continue
        r0, r1 = op.rva, op.rva + op.length
        chainable = op.kind in ("hook_call", "hook_sdl_thunk")
        for mod_name, rset in other_rvas.items():
            for rv in rset:
                if r0 <= rv < r1:
                    # Exact-site hook_call / hook_sdl_thunk sharing is chained by the host;
                    # flag non-chainable ops (hook_jump, patch_bytes) and any mid-instruction overlap.
                    if chainable and rv == r0:
                        continue
                    collisions.append(
                        f"COLLISION {op.mod}/{op.file} {op.kind} [0x{r0:X}..0x{r1:X}) vs {mod_name} 0x{rv:X}"
                    )
    return collisions


def verify_disassembly_struct_contracts(
    pe: PeImage,
    build_id: str,
    profiles: dict[str, dict[str, object]],
) -> tuple[list[str], list[str]]:
    """Verify critical struct offsets & wire layouts directly in disassembly."""
    objdump = shutil.which("llvm-objdump") or shutil.which("objdump")
    if not objdump:
        return ["llvm-objdump/objdump required to verify struct offsets"], []

    def dis(rva: int, length: int) -> str:
        s = pe.image_base + rva
        e = s + length
        cmd = [objdump, "-d"]
        if Path(objdump).name == "llvm-objdump":
            cmd.append("--no-show-raw-insn")
        cmd.extend([f"--start-address=0x{s:x}", f"--stop-address=0x{e:x}", str(pe.path)])
        out = subprocess.check_output(cmd, text=True)
        return out

    errors: list[str] = []
    passed: list[str] = []

    def expect_dis(label: str, rva: int, length: int, checks: list[tuple[str, str]]) -> None:
        text = dis(rva, length)
        missing = [desc for desc, pat in checks if not re.search(pat, text, re.I)]
        if missing:
            errors.append(f"DISASM CONTRACT FAIL {label} @ 0x{rva:X}: missing {missing}")
        else:
            passed.append(label)

    # 11b. Outlines Renderer offsets (is_mirror_pass, lit_tex, nd_tex, outlined_tex, point_sampler)
    out_prof = profiles.get(f"outlines:kBuild{build_id}")
    if out_prof:
        om = int(out_prof["off_is_mirror_pass"])  # type: ignore[arg-type]
        ol = int(out_prof["off_lit_tex"])  # type: ignore[arg-type]
        ond = int(out_prof["off_nd_tex"])  # type: ignore[arg-type]
        oo = int(out_prof["off_outlined_tex"])  # type: ignore[arg-type]
        op = int(out_prof["off_point_sampler"])  # type: ignore[arg-type]
        expect_dis(
            f"runFullscreenPass is_mirror_pass=+0x{om:X} render_w/h=+0x140/+0x144",
            int(out_prof["outline_call_target"]),  # type: ignore[arg-type]
            0x260,
            [
                ("render_w +0x140", r"0x140\("),
                ("render_h +0x144", r"0x144\("),
                (f"is_mirror_pass +0x{om:x}", rf"0x{om:x}\("),
            ],
        )
        post_chain_start = POST_CHAIN_STARTS[build_id]
        expect_dis(
            f"PostChain lit=+0x{ol:X} nd=+0x{ond:X} outlined=+0x{oo:X} pt_smp=+0x{op:X}",
            post_chain_start,
            0xB0,
            [
                (f"lit_tex +0x{ol:x}", rf"0x{ol:x}\("),
                (f"nd_tex +0x{ond:x}", rf"0x{ond:x}\("),
                (f"outlined_tex +0x{oo:x}", rf"0x{oo:x}\("),
                (f"point_sampler +0x{op:x}", rf"0x{op:x}\("),
            ],
        )

    renderer_checks = {
        "27700264": (0xBF8730, 0xBF8600, 0xBEA0B0),
        "27634278": (0xC61320, 0xC611D8, 0xC46AF0),
        "27601761": (0xC5B690, 0xC5B548, 0xC40EB0),
        "27535554": (0xCB4860, 0xCB46FA, 0xC9BDDD),
        "27489676": (0xCDE5C6, 0xCDE451, 0xCC0B9D),
        "27427751": (0xCD3EF9, 0xCD3D9B, 0xCB64DD),
        "27397682": (0xCC45B9, 0xCC445B, 0xCA6B9D),
        "27366926": (0xC5C261, 0xC5C0FA, 0xC3E71D),
        "27314317": (0xC00721, 0xC005BA, 0xBE2BDD),
    }
    if build_id in renderer_checks:
        grass, terrain, clod_distance = renderer_checks[build_id]
        for mod in ("materials", "heavy-shaders", "visual-overhaul"):
            profile = profiles[f"{mod}:kBuild{build_id}"]
            delta = int(profile["renderer_look_delta"])  # type: ignore[arg-type]
            clods = int(profile["off_renderer_clods_reach"])  # type: ignore[arg-type]
            expect_dis(
                f"{mod} grass near and radius", grass, 0x30 if build_id == "27700264" else 0x24,
                [(name, rf"0x{base + delta:x}\(") for name, base in
                 (("quality", 0x870), ("near", 0x598), ("radius", 0x5B8))],
            )
            expect_dis(f"{mod} terrain LOD", terrain, 0x34,
                       [("LOD scale", rf"0x{0x780 + delta:x}\(")])
            expect_dis(f"{mod} clod distance", clod_distance, 0x50,
                       [("clods", rf"0x{clods:x}\(")])

    if build_id == "27535554":
        for mod in ("dlss", "fsr"):
            temporal = profiles.get(f"{mod}:kBuild{build_id}")
            if not temporal:
                continue
            expect_dis(f"{mod} primary shadow draw", int(temporal["draw_site_0"]) - 0x14, 0x19, [
                ("shadow pass", r"movl\s+\$0x1,\s*0x30\(%rsp\)"),
            ])
            scale = int(temporal["off_settings_render_scale"])
            draws = int(temporal["off_world_draws"])
            skin = int(temporal["off_world_skin_draws"])
            expect_dis(f"{mod} Graphics row", int(temporal["graphics_ui_site"]), 0x20, [
                ("render scale", rf"movl\s+0x{scale:x}\(%rbx\),\s*%eax"),
                ("row height", r"vmulss\s+0xcc\(%rsp\)"),
            ])
            expect_dis(f"{mod} TOML iterator", int(temporal["read_settings_site"]), 0x57, [
                ("end iterator", r"cmpq\s+%rsi,\s*%rax"),
                ("node value", r"movq\s+0x60\(%rax\),\s*%rcx"),
                ("render scale", rf"movl\s+\$0x4b,\s*0x{scale:x}\(%rbx\)"),
            ])
            expect_dis(f"{mod} settings writer", int(temporal["write_settings_site"]) - 0x37, 0x37, [
                ("open file", r"movq\s+%r15,\s*%rcx"),
                ("fprintf", rf"callq?\s+(?:0x)?{pe.image_base + int(temporal['fprintf_fn']):x}\b"),
            ])
            expect_dis(f"{mod} camera", int(temporal["jitter_site"]) - 0x3A, 0x41, [
                ("view register", r"movq\s+0x70\(%rsp\),\s*%rdi"),
                ("renderer reload", r"movq\s+0x9050\(%rbx\),\s*%rax"),
            ])
            expect_dis(f"{mod} mesh draw stride", 0xC9548E, 0xF, [
                ("record index", r"leaq\s+\(%r15,%r15,8\),\s*%rsi"),
                ("record stride", r"shlq\s+\$0x5,\s*%rsi"),
                ("draw vector", rf"addq\s+0x{draws:x}\(%rdi\),\s*%rsi"),
            ])
            expect_dis(f"{mod} tow loop", int(temporal["tow_end_site"]), 0x4B, [
                ("increment", r"addq\s+\$0x1,\s*0xb8\(%rsp\)"),
                ("record stride", r"imulq\s+\$0x420,\s*0xb8\(%rsp\),\s*%rax"),
                ("tow vector", r"addq\s+0x10f70\(%r12\),\s*%rax"),
                ("draw count", rf"movq\s+0x{draws + 8:x}\(%r12\),\s*%rcx"),
            ])
            for tow_kind, site in (("straight", 0x124A9EA), ("curved", 0x124AA30)):
                data = int(temporal[f"off_world_tow_{tow_kind}"])
                expect_dis(f"{mod} {tow_kind} tow ranges", site, 0x40, [
                    ("range count", rf"cmpq\s+0x{data + 8:x}\(%rbx\),\s*%rdx"),
                    ("range stride", r"shlq\s+\$0x4,\s*%rdx"),
                    ("range data", rf"addq\s+0x{data:x}\(%rbx\),\s*%rdx"),
                    ("draw vector", rf"0x{draws:x}\(%rbx\)"),
                ])
            tail = int(temporal["off_renderer_tail"])
            expect_dis(f"{mod} FXAA input and output", int(temporal["fxaa_pass_site"]) - 0x42, 0x42, [
                ("composite", rf"0x{0xB50 + tail:x}\(%rbx\)"),
                ("linear sampler", rf"0x{0xB90 + tail:x}\(%rbx\)"),
                ("pipeline", rf"0x{0xC60 + tail:x}\(%rbx\)"),
                ("output", r"0x138\(%rbx\)"),
            ])
            expect_dis(f"{mod} avatar draw vector", 0xEAB937, 0x4C, [
                ("count", rf"movq\s+0x{skin + 8:x}\(%rsi\),\s*%rax"),
                ("stride", r"shlq\s+\$0x5,\s*%rdx"),
                ("data", rf"addq\s+0x{skin:x}\(%rsi\),\s*%rdx"),
            ])
        expect_dis("Graphics settings and row height pointer", 0x13391A4, 0x46, [
            ("settings register", r"movl\s+%eax,\s*0x2c\(%rbx\)"),
            ("height pointer", r"movq\s+0x188\(%rsp\),\s*%rax"),
            ("height load", r"vinsertps\s+\$0x10,\s*\(%rax\)"),
        ])

    cpu = profiles[f"kCpuSim{build_id}"]
    terr = profiles[f"kMpTerrain{build_id}"]
    cap = profiles[f"kMpCap{build_id}"]
    ghost = profiles[f"kMpGhost{build_id}"]
    chain = profiles[f"kMpChainNet{build_id}"]
    gpu = profiles[f"kGrainGpu{build_id}"]

    # 1. Ground::terrain_revision offset inside Ground::flushBlock (caught 0x928 -> 0x940 drift!)
    rev_off = int(cpu["off_ground_terrain_revision"])  # type: ignore[arg-type]
    expect_dis(
        f"Ground::flushBlock terrain_revision=+0x{rev_off:X}",
        int(cpu["ground_flush_block"]),  # type: ignore[arg-type]
        0x360,
        [(f"terrain_revision 0x{rev_off:x}", rf"0x{rev_off:x}\(")],
    )

    # 1b. GroundLayout (core_opt_common.h) exact match vs Ground::readCell & ground_flag_pack_orig
    # (caught 27601761 flag_base/b/c/d shifting +0x08 above ground.blocks -> 0xc0000005 reading 0x100!)
    core_common_src = (ROOT / "mods/core-optimizations/src/core_opt_common.h").read_text(encoding="utf-8")
    m_gl = re.search(
        rf"case\s+GameBuild::Build{build_id}:\s*(?:case\s+GameBuild::Build\d+:\s*)*"
        r"return\s*\{\s*([^}]+)\s*\};",
        core_common_src,
    )
    if not m_gl:
        m_gl = re.search(r"default:\s*return\s*\{\s*([^}]+)\s*\};", core_common_src)
    if not m_gl:
        errors.append(f"core_opt_common.h missing ground_layout entry for Build{build_id}")
    else:
        gl_vals = [int(tok.strip().rstrip("uUlL"), 0) for tok in m_gl.group(1).split(",")]
        if len(gl_vals) != 7:
            errors.append(f"core_opt_common.h ground_layout for Build{build_id} expected 7 fields, got {len(gl_vals)}")
        else:
            gl_dim, gl_cells, gl_blocks, gl_fb, gl_fc_b, gl_fc_c, gl_fc_d = gl_vals
            read_cell_checks = [
                (f"width +0x{0x9C + gl_dim:x}", rf"0x{0x9C + gl_dim:x}\(%rcx\)"),
                (f"blocks_x +0x{0xA4 + gl_dim:x}", rf"0x{0xA4 + gl_dim:x}\(%rcx\)"),
                (f"base_cells +0x{0xE8 + gl_cells:x}", rf"0x{0xE8 + gl_cells:x}\(%r(?:cx|8)\)"),
                (f"block_edit_count +0x{0x708 + gl_blocks:x}", rf"0x{0x708 + gl_blocks:x}\(%r(?:cx|8)\)"),
                (f"block_cpu_gen +0x{0x818 + gl_blocks:x}", rf"0x{0x818 + gl_blocks:x}\(%rcx\)"),
                (f"block_gpu_gen +0x{0x830 + gl_blocks:x}", rf"0x{0x830 + gl_blocks:x}\(%r(?:cx|8)\)"),
            ]
            if build_id != "27700264":
                read_cell_checks.insert(3, (f"edit_map_size +0x{0x148 + gl_cells:x}", rf"0x{0x148 + gl_cells:x}\(%rcx\)"))
            expect_dis(
                f"Ground::readCell GroundLayout(dim=+0x{gl_dim:X},cells=+0x{gl_cells:X},blocks=+0x{gl_blocks:X})",
                int(cpu["ground_read_cell"]),  # type: ignore[arg-type]
                0xD0,
                read_cell_checks,
            )
            fp_reg = "%rbx" if build_id == "27700264" else "%r15"
            expect_dis(
                f"ground_flag_pack GroundLayout(0x{gl_fb:X},0x{gl_fc_b:X},0x{gl_fc_c:X},0x{gl_fc_d:X})",
                int(gpu["ground_flag_pack_site"]),  # type: ignore[arg-type]
                0x20,
                [
                    (f"flag_base +0x{gl_fb:x}", rf"0x{gl_fb:x}\({fp_reg}\)"),
                    (f"flag_b +0x{gl_fc_b:x}", rf"0x{gl_fc_b:x}\({fp_reg}\)"),
                    (f"flag_c +0x{gl_fc_c:x}", rf"0x{gl_fc_c:x}\({fp_reg}\)"),
                    (f"flag_d +0x{gl_fc_d:x}", rf"0x{gl_fc_d:x}\({fp_reg}\)"),
                ],
            )

    # 2. World->ground and World->floorHeights inside World::readSurfaceHeight & World::ridgeFactor
    wg = int(cpu["off_world_ground"])  # type: ignore[arg-type]
    wf = int(cpu["off_world_floor_heights"])  # type: ignore[arg-type]
    if build_id == "27700264":
        expect_dis(
            f"World::readSurfaceHeight ground=+0x{wg:X}",
            int(cpu["world_read_surface"]),  # type: ignore[arg-type]
            0xC0,
            [(f"world->ground 0x{wg:x}", rf"0x{wg:x}\(")],
        )
        expect_dis(
            f"World::floorHeights double-indirection *(World+0x{wf:X})+0x130",
            0xDFB11D,
            0x30,
            [(f"world->scratch 0x{wf:x}", rf"0x{wf:x}\("), ("floor_heights +0x130", r"0x130\(")],
        )
    else:
        expect_dis(
            f"World::readSurfaceHeight ground=+0x{wg:X} floor=+0x{wf:X}",
            int(cpu["world_read_surface"]),  # type: ignore[arg-type]
            0xC0,
            [(f"world->ground 0x{wg:x}", rf"0x{wg:x}\("), (f"world->floorHeights 0x{wf:x}", rf"0x{wf:x}\(")],
        )

    # 3. Packet 0x0C BlockSyncEntry wire header & vector offsets (caught +0x10 u32 drift!)
    p0c_cells = int(terr["off_pkt0c_cells"])  # type: ignore[arg-type]
    p0c_floats = int(terr["off_pkt0c_floats"])  # type: ignore[arg-type]
    p0c_subvecs = int(terr["off_pkt0c_subvecs"])  # type: ignore[arg-type]
    p0c_trail = int(terr["off_pkt0c_trailing"])  # type: ignore[arg-type]
    staging = build_id in EXPANDED_BUILDS
    p0c_reg = "%r12" if build_id == "27700264" else ("%rdi" if build_id in ("27634278", "27601761", "27535554") else ("%r14" if staging else "%r12"))
    p0c_checks = [
        (f"cells +0x{p0c_cells:x}", rf"0x{p0c_cells:x}\({p0c_reg}\)"),
        (f"floats +0x{p0c_floats:x}", rf"0x{p0c_floats:x}\({p0c_reg}\)"),
        (f"subvecs +0x{p0c_subvecs:x}", rf"0x{p0c_subvecs:x}\({p0c_reg}\)"),
        (f"trailing +0x{p0c_trail:x}", rf"0x{p0c_trail:x}\({p0c_reg}\)"),
    ]
    if int(terr["pkt0c_hdr_bytes"]) == 17:  # type: ignore[arg-type]
        hdr_op = r"(?:leaq|movl)" if build_id in ("27700264", "27634278", "27601761", "27535554") else r"leaq"
        p0c_checks.append(("extra u32 header field +0x10", rf"{hdr_op}\s+0x10\({p0c_reg}\)"))
    expect_dis(
        f"SerializePkt0C hdr={terr['pkt0c_hdr_bytes']}B cells=+0x{p0c_cells:X} trail=+0x{p0c_trail:X}",
        int(terr["serialize_pkt0c"]),  # type: ignore[arg-type]
        0x3A0 if build_id == "27700264" else (0x360 if build_id in ("27634278", "27601761", "27535554") else 0x2B0),
        p0c_checks,
    )

    # 4. World->terrain_enq / water_enq in EnqueueWholeBlockDedup
    peer_set, peer_queue = (0x2A0, 0x140) if build_id in WORKSHOP_BUILDS else (0x290, 0x130)
    we_w = int(terr["off_world_water_enq"])  # type: ignore[arg-type]
    expect_dis(
        f"EnqueueWholeBlockDedup water_enq=+0x{we_w:X}",
        int(terr["enqueue_whole_block_dedup"]),  # type: ignore[arg-type]
        0x280,
        [(f"world->water_enq 0x{we_w:x}", rf"0x{we_w:x}\("),
         (f"uset +0x{peer_set:x}", rf"0x{peer_set:x}\("), (f"queue +0x{peer_queue:x}", rf"0x{peer_queue:x}\(")],
    )

    # 5. ChainApplyLinePull world_tick + sender_slot + pull_tick + 0x5a max_age
    wt = int(chain["off_world_tick"])  # type: ignore[arg-type]
    sender_off = int(chain["off_chain_sender_slot"])  # type: ignore[arg-type]
    pull_off = int(chain["off_chain_pull_tick"])  # type: ignore[arg-type]
    expect_dis(
        f"ChainApplyLinePull world_tick=+0x{wt:X} sender=+0x{sender_off:X} pull=+0x{pull_off:X} max_age=0x5A",
        int(chain["line_pull_owner_site"]) - 0x90,  # type: ignore[operator]
        0x140,
        [
            (f"world->tick 0x{wt:x}", rf"0x{wt:x}\("),
            (f"sender_slot +0x{sender_off:x}", rf"0x{sender_off:x}\("),
            (f"pull_tick +0x{pull_off:x}", rf"0x{pull_off:x}\("),
            ("max_age 0x5a", r"\$0x5a"),
        ],
    )

    # 6. GrainSystem offsets in WaitReadback & HullDedup
    hwm_off, mirror_off = (0xCA8, 0xCAD) if build_id == "27700264" else (0xC60, 0xC65)
    expect_dis(
        f"GrainSystem WaitReadback +0x228/+0x4C8/+0x{hwm_off:X}/+0x{mirror_off:X}",
        int(gpu["wait_readback"]),  # type: ignore[arg-type]
        0x400,
        [
            ("fence +0x228", r"0x228\("),
            ("cpu_grains +0x4c8", r"0x4c8\("),
            (f"hwm +0x{hwm_off:x}", rf"0x{hwm_off:x}\("),
            (f"mirror +0x{mirror_off:x}", rf"0x{mirror_off:x}\("),
        ],
    )

    # 7. RebuildRosterTrees local_slot & 0x78 entry stride
    ls = int(cap["off_world_local_slot"])  # type: ignore[arg-type]
    expect_dis(
        f"RebuildRosterTrees local_slot=+0x{ls:X}",
        int(cap["rebuild_roster_trees"]),  # type: ignore[arg-type]
        roster_window(build_id),
        [(f"local_slot 0x{ls:x}", rf"0x{ls:x}\("), ("stride 0x78", r"\$0x78"), ("src_root +0x58", r"0x58\(")],
    )

    # 7b. mp_cap_16p avatar_reset_off must equal loop_init_off - stride because the
    # continuation after avatar_loop_check adds stride before reading the cursor.
    # (Caught 27601761 setting 0x10D18 instead of 0x10BE0 -> slot 15 read OOB at 0x116D8.)
    av_chk = int(cap["avatar_loop_check"])  # type: ignore[arg-type]
    av_len = int(cap["avatar_loop_len"])  # type: ignore[arg-type]
    av_reset = int(cap["avatar_reset_off"])  # type: ignore[arg-type]
    av_next_dis = dis(av_chk + av_len, 0x20)
    m_av_add = re.search(r"addq?\s+\$(0x[0-9a-f]+),\s*(%\w+)", av_next_dis, re.I)
    if not m_av_add:
        errors.append(
            f"DISASM CONTRACT FAIL mp_cap_16p avatar_reset_off @ 0x{av_chk + av_len:X}: "
            "missing cursor add $stride, %reg"
        )
    else:
        av_stride = int(m_av_add.group(1), 16)
        av_reg = m_av_add.group(2)
        av_pre_dis = dis(av_chk - 0x600, 0x600)
        av_leas = re.findall(
            rf"leaq?\s+(0x[0-9a-f]+)\((%\w+)\),\s*{re.escape(av_reg)}\b",
            av_pre_dis,
            re.I,
        )
        if not av_leas:
            errors.append(
                f"DISASM CONTRACT FAIL mp_cap_16p avatar_reset_off @ 0x{av_chk:X}: "
                f"missing loop init lea off(%base), {av_reg}"
            )
        else:
            av_init_off = int(av_leas[-1][0], 16)
            expected_reset = av_init_off - av_stride
            if av_reset != expected_reset:
                errors.append(
                    f"DISASM CONTRACT FAIL mp_cap_16p avatar_reset_off=0x{av_reset:X} "
                    f"!= loop_init(0x{av_init_off:X}) - stride(0x{av_stride:X}) = 0x{expected_reset:X}"
                )
            else:
                passed.append(
                    f"mp_cap_16p avatar_reset_off=+0x{av_reset:X} (init=0x{av_init_off:X}, stride=0x{av_stride:X})"
                )

    # 7c. mp_cap_16p call_set_avatar_name must target 2-arg SetMachineName(Machine+0x8, StdString*),
    # NOT 3-arg add_machine(World*, Machine*, MachineSpec*) which clobbers %r8.
    san_site = int(cap["call_set_avatar_name"])  # type: ignore[arg-type]
    san_tgt = int(cap["set_machine_name"])  # type: ignore[arg-type]
    san_back = 0x07 if build_id == "27700264" else 0x0C
    san_dis = dis(san_site - san_back, san_back + 5)
    if (
        not re.search(r"leaq?\s+0x8\(%\w+\),\s*%rcx\b", san_dis, re.I)
        or re.search(r",\s*%r8\b", san_dis, re.I)
        or not re.search(rf"callq?\s+0x{pe.image_base + san_tgt:x}\b", san_dis, re.I)
    ):
        errors.append(
            f"DISASM CONTRACT FAIL mp_cap_16p call_set_avatar_name @ 0x{san_site:X} -> 0x{san_tgt:X}: "
            "expected 2-arg SetMachineName(lea 0x8(%reg), %rcx) without %r8"
        )
    else:
        passed.append(f"mp_cap_16p call_set_avatar_name @ 0x{san_site:X} -> 0x{san_tgt:X}")

    # 7d. 27601761 mp_cap_16p SID2 not_host, SID3 World* %rsi, and BedReconcile %ebp/%edi contracts.
    if build_id == "27601761":
        expect_dis(
            "mp_cap_16p SID2 not_host branch target (0xBBD0FF)",
            0xBBD1D8,
            0x20,
            [(f"je 0x{pe.image_base + 0xBBD0FF:x}", rf"je\s+0x{pe.image_base + 0xBBD0FF:x}\b")],
        )
        expect_dis(
            "mp_cap_16p SID3 peer_status World* in %rsi (+0x13D70)",
            0xBD3BA0,
            0x20,
            [("World::steam_ids 0x13d70(%rsi,%rdx,8)", r"0x13d70\(%rsi,%rdx,8\)")],
        )
        expect_dis(
            "mp_cap_16p BedReconcile world->tick +0x14E44 -> %ebp & seq -> %edi",
            int(cap["bed_reconcile_stock_lo"]),  # type: ignore[arg-type]
            0x18,
            [("world->tick +0x14e44 -> %ebp", r"movl\s+0x14e44\(%rcx\),\s*%ebp"), ("bed_seq -> %edi", r"movl\s+\(%r8,%rax,4\),\s*%edi")],
        )

    if build_id == "27535554":
        expect_dis(
            "mp_cap_16p SID2 not_host branch target (0xC15D3F)",
            0xC15E40,
            0x20,
            [(f"je 0x{pe.image_base + 0xC15D3F:x}", rf"je\s+0x{pe.image_base + 0xC15D3F:x}\b")],
        )
        expect_dis(
            "mp_cap_16p SID3 peer_status World* in %rsi (+0x15F10)",
            0xC2C868,
            0x20,
            [("World::steam_ids 0x15f10(%rsi,%rdx,8)", r"0x15f10\(%rsi,%rdx,8\)")],
        )
        expect_dis(
            "mp_cap_16p BedReconcile world->tick +0x174BC -> %ebp & seq -> %edi",
            int(cap["bed_reconcile_stock_lo"]),  # type: ignore[arg-type]
            0x18,
            [("world->tick +0x174bc -> %ebp", r"movl\s+0x174bc\(%rcx\),\s*%ebp"), ("bed_seq -> %edi", r"movl\s+\(%r8,%rax,4\),\s*%edi")],
        )

    # 7e. mp_cap_16p bed_reconcile_cont_hi must land AFTER the stock deposit_seq load
    # so the extended slot's deposit_seq is not clobbered and %rax (heap pointer) is
    # not dereferenced as an array index.
    bed_lo = int(cap["bed_reconcile_stock_lo"])  # type: ignore[arg-type]
    bed_hi = int(cap["bed_reconcile_cont_hi"])  # type: ignore[arg-type]
    bed_seq_reg = "%edi" if build_id in ("27535554", "27601761", "27634278", "27700264") else "%ebp"
    if bed_hi <= bed_lo:
        errors.append(
            f"DISASM CONTRACT FAIL mp_cap_16p bed_reconcile_cont_hi=0x{bed_hi:X} "
            f"<= bed_reconcile_stock_lo=0x{bed_lo:X}"
        )
    else:
        bed_pre_dis = dis(bed_lo, bed_hi - bed_lo)
        bed_hi_dis = dis(bed_hi, 0x10)
        if not re.search(rf"movl?\s+\(%r8,%rax,4\),\s*{re.escape(bed_seq_reg)}\b", bed_pre_dis, re.I):
            errors.append(
                f"DISASM CONTRACT FAIL mp_cap_16p bed_reconcile_cont_hi @ 0x{bed_hi:X}: "
                f"missing stock deposit_seq load into {bed_seq_reg} in [0x{bed_lo:X}, 0x{bed_hi:X})"
            )
        elif re.search(r"\(%r8,%rax,4\)", bed_hi_dis, re.I):
            errors.append(
                f"DISASM CONTRACT FAIL mp_cap_16p bed_reconcile_cont_hi @ 0x{bed_hi:X}: "
                "lands on or before stock deposit_seq load (%r8,%rax,4)"
            )
        else:
            passed.append(
                f"mp_cap_16p bed_reconcile_cont_hi @ 0x{bed_hi:X} (after {bed_seq_reg} deposit_seq load)"
            )

    # 7f. mp_cap_16p hold_hp2_match must land at the matched continuation, NOT a slot-0 cmp branch.
    hp2_match = int(cap["hold_hp2_match"])  # type: ignore[arg-type]
    hp2_dis = dis(hp2_match, 0x18)
    hp2_lines = [ln.strip() for ln in hp2_dis.splitlines() if re.search(r"^\s*[0-9a-f]+:\s", ln, re.I)]
    hp2_first = hp2_lines[0] if hp2_lines else ""
    if not hp2_first or re.search(r"\bcmp[blqw]?\b", hp2_first, re.I):
        errors.append(
            f"DISASM CONTRACT FAIL mp_cap_16p hold_hp2_match @ 0x{hp2_match:X}: "
            f"lands on comparison branch ({hp2_first or 'empty'}) instead of matched continuation"
        )
    elif build_id in ("27535554", "27601761", "27634278", "27700264") and (
        not re.search(r"addq?\s+\$0x1,\s*%rsi\b", hp2_first, re.I)
        or not re.search(r"movq?\s+(?:0x0)?\(%r13\),\s*%rax\b", hp2_dis, re.I)
    ):
        errors.append(
            f"DISASM CONTRACT FAIL mp_cap_16p hold_hp2_match @ 0x{hp2_match:X}: "
            "expected matched continuation (add $0x1, %rsi; mov (%r13), %rax)"
        )
    else:
        passed.append(f"mp_cap_16p hold_hp2_match @ 0x{hp2_match:X}")

    # The upper-slot replay path reserves Win64 shadow space before reading the wire sequence.
    if build_id in ("27535554", "27634278", "27700264"):
        mp_src = (ROOT / "mods/multiplayer-optimizations/src/mp_cap_16p.cpp").read_text(encoding="utf-8")
        for channel in range(4):
            impl = "27601761" if build_id == "27535554" and channel < 3 else build_id
            replay = re.search(
                rf"emit_dt_cap_replay dt_cap_replay_ch{channel}_{impl}_asm,\s*\w+,\s*(%\w+),\s*{channel},\s*(0x[\da-f]+),",
                mp_src, re.I,
            )
            if not replay:
                errors.append(f"mp_cap_16p missing replay trampoline for build {build_id} channel {channel}")
                continue
            slot = replay.group(1)
            disp = int(replay.group(2), 0) - 0x20
            expect_dis(
                f"mp_cap_16p replay channel {channel} slot and sequence",
                int(cap[f"replay_ch{channel}_check"]),  # type: ignore[arg-type]
                0x20,
                [("slot", rf"cmpl\s+\$0x7,\s*{slot}\b"),
                 ("wire sequence", rf"movl\s+0x{disp:x}\(%rsp\),\s*%edx\b")],
            )

    if build_id == "27535554":
        expect_dis(
            "mp_ghost_state peers count vector",
            int(ghost["update_ghost_backoff"]),  # type: ignore[arg-type]
            0x20,
            [("data", r"movq\s+0x1460\(%rcx\),\s*%rbx"),
             ("count", r"movq\s+0x1468\(%rcx\),\s*%rax"),
             ("end", r"leaq\s+\(%rbx,%rax,8\),\s*%rsi")],
        )

    # 8. sim_hz float == 60.0f
    hz_bytes = pe.read_rva(int(ghost["sim_hz_float"]), 4)  # type: ignore[arg-type]
    if hz_bytes is None or struct.unpack("<f", hz_bytes)[0] != 60.0:
        errors.append(f"sim_hz_float @ 0x{ghost['sim_hz_float']:X} != 60.0f")
    else:
        passed.append("sim_hz_float==60.0f")

    # 9. SteamConnection::pendingBytes devirtualization offsets (+0x138 / +0x150)
    expect_dis(
        "SteamConnection::pendingBytes +0x138/+0x150",
        int(ghost["steam_pending_bytes_fn"]),  # type: ignore[arg-type]
        0x20,
        [("queue_a +0x138", r"0x138\("), ("queue_b +0x150", r"0x150\(")],
    )

    # 10. QH-400 Controls confirmed Reset-All site clears 0x138 (27267753..27397682) / 0x130 (27700264, 27634278, 27601761, 27535554, 27489676, 27427751, 27184849, 27140130) after reset call
    qh_prof = profiles[f"qh400-helicopter:kBuild{build_id}"]
    reset_flag_off = 0x138 if (staging and build_id not in ("27427751", "27489676", "27535554", "27601761", "27634278", "27700264")) else 0x130
    expect_dis(
        f"Controls confirmed reset-all call site (+0x{reset_flag_off:X})",
        int(qh_prof["controls_reset_confirm_site"]),  # type: ignore[arg-type]
        0x20,
        [(f"reset flag write +0x{reset_flag_off:x}", rf"0x{reset_flag_off:x}\(")],
    )

    # 11. QH-400 ImGui::PopID RVA (0x1799CB0 + imgui_delta) must decrement IDStack.Size (+0x148), NOT PopFont!
    qh_id = int(qh_prof["imgui_delta"])  # type: ignore[arg-type]
    expect_dis(
        "ImGui::PopID CurrentWindow(+0x1620)->IDStack.Size(+0x148)",
        0x1799CB0 + qh_id,
        0x28,
        [("CurrentWindow +0x1620", r"0x1620\("), ("IDStack.Size +0x148", r"0x148\("), ("dec size", r"subl\s+\$0x1")],
    )

    # 11a. Live Settings::volume reader across all 4 audio mods (qh400-helicopter, engine-sounds, vehicle-framework, ridge10-glider)
    rp_prof = profiles.get(f"resolution-picker:kBuild{build_id}")
    if rp_prof and out_prof and build_id in ("27489676", "27535554", "27634278", "27700264"):
        fullscreen = int(rp_prof["settings_fullscreen_offset"])
        sync_window = pe.image_base + 0x135F690 + int(out_prof["sdl_thunk_delta"])
        expect_dis("Resolution Picker settings capture", int(rp_prof["settings_call_site"]), 0xB0, [
            ("settings", r"movq\s+%rax,\s*%rbx"),
            ("fullscreen flag", rf"movzbl\s+0x{fullscreen:x}\(%rbx\),\s*%e(?:si|di)"),
            ("window", r"movq\s+%rbp,\s*%rcx"),
            ("SDL_SyncWindow", rf"callq?\s+(?:0x)?{sync_window:x}\b"),
        ])
    for mod_label, prof in (
        ("qh400-helicopter", qh_prof),
        ("engine-sounds", profiles.get(f"engine-sounds:kBuild{build_id}")),
        ("vehicle-framework", profiles.get(f"vehicle-framework:kBuild{build_id}")),
        ("ridge10-glider", profiles.get(f"ridge10-glider:kBuild{build_id}")),
    ):
        if not prof:
            continue
        gs_rva = int(prof["get_settings"])  # type: ignore[arg-type]
        vol_off = int(prof["off_settings_volume"])  # type: ignore[arg-type]
        if rp_prof and gs_rva != int(rp_prof["settings_call_target"]):  # type: ignore[arg-type]
            errors.append(
                f"{mod_label} get_settings 0x{gs_rva:X} != resolution-picker settings_call_target 0x{int(rp_prof['settings_call_target']):X}"
            )
        else:
            vol_slider_rva = VOLUME_SLIDERS[build_id]
            expect_dis(
                f"{mod_label} Settings::volume +0x{vol_off:X} in Sound UI slider",
                vol_slider_rva,
                0x68,
                [
                    (f"read volume +0x{vol_off:x}", rf"0x{vol_off:x}\("),
                    ("write volume vmovss", rf"vmovss\s+%xmm\d+,\s*0x{vol_off:x}\("),
                ],
            )

    # 12..19. Vehicle Framework & Engine Sounds binary struct, .refptr indirection, & return-ABI contracts
    vf_prof = profiles.get(f"vehicle-framework:kBuild{build_id}")
    es_prof = profiles.get(f"engine-sounds:kBuild{build_id}")
    if vf_prof:
        if (vf_prof["off_world_ground"] != wg
                or vf_prof["ground_read_cell"] != cpu["ground_read_cell"]
                or vf_prof["ground_write_cell"] != cpu["ground_write_cell"]):
            errors.append("Vehicle cutter and Core disagree on Ground access")
        # The stock water sampler independently reads all six members of the cutter's grid.
        grid = wg + int(vf_prof["off_ground_width"])  # type: ignore[arg-type]
        expect_dis(
            "Vehicle Framework terrain grid dimensions and origin",
            int(vf_prof["query_water"]),  # type: ignore[arg-type]
            0x220,
            [(f"{name} +0x{grid + delta:x}", rf"0x{grid + delta:x}\(")
             for name, delta in (("width", 0), ("height", 4), ("chunk columns", 8),
                                 ("cell size", 16), ("origin x", 32), ("origin z", 36))],
        )
        # Verify Jolt .refptr indirection levels for BOTH vehicle-framework and qh400-helicopter!
        for label, field, target_sec, check_vtable_slot0 in (
            ("JPH StaticCompoundShapeSettings vtable .refptr", "jph_static_compound_vtable_ptr", ".rdata", True),
            ("JPH CompoundShapeSettings base vtable .refptr", "jph_compound_base_vtable_ptr", ".rdata", True),
            ("JPH::Free .refptr -> .bss function-pointer slot", "jph_free_fn_ptr", ".bss", False),
        ):
            ref_rva = int(vf_prof[field])  # type: ignore[arg-type]
            ref_sec = pe.section_for_rva(ref_rva)
            ptr_va = pe.read_u64_rva(ref_rva)
            if ref_sec != ".rdata" or ptr_va is None or ptr_va < pe.image_base:
                errors.append(f"DISASM DRIFT [{label}]: expected .rdata .refptr at 0x{ref_rva:X}, got sec={ref_sec} val={ptr_va}")
            else:
                tgt_rva = ptr_va - pe.image_base
                got_sec = pe.section_for_rva(tgt_rva)
                if got_sec != target_sec:
                    errors.append(
                        f"DISASM DRIFT [{label}]: .refptr 0x{ref_rva:X} points to 0x{tgt_rva:X} in '{got_sec}', expected '{target_sec}'"
                    )
                elif check_vtable_slot0:
                    slot0_va = pe.read_u64_rva(tgt_rva + 0x10)
                    slot0_sec = pe.section_for_rva(slot0_va - pe.image_base) if (slot0_va and slot0_va >= pe.image_base) else None
                    if slot0_sec != ".text":
                        errors.append(
                            f"DISASM DRIFT [{label}]: vtable *ptr+0x10 slot0 points to '{slot0_sec}', expected '.text'"
                        )
                    else:
                        passed.append(label)
                else:
                    passed.append(label)

    # The starter clears at ignition. Continued playback depends on the target and idle reference.
    if es_prof:
        starter = int(es_prof["off_voice_starter"])
        rpm = int(es_prof["off_voice_rpm"])
        target = int(es_prof["off_voice_rpm_target"])
        idle = int(es_prof["off_voice_idle_rpm"])
        expect_dis(
            "AudioVoice starter and RPM targets",
            VOICE_WRITERS[build_id], 0x110,
            [
                ("idle reference", rf"vmovlps\s+%xmm0,\s*0x{idle:x}\(%rdx\)"),
                ("target RPM", rf"vmovss\s+%xmm2,\s*0x{target:x}\(%rdx\)"),
                ("starter target", rf"vmovss\s+%xmm0,\s*0x{starter:x}\(%rdx\)"),
                ("cranking state", r"cmpb?\s+\$0x1,\s*%al"),
                ("running state", r"cmpb?\s+\$0x2,\s*%al"),
            ],
        )
        expect_dis(
            "SampleEngine starter and RPM smoothing",
            int(es_prof["sample_engine_target"]), 0x180,
            [
                (f"read {name}", rf"vmovss\s+0x{offset:x}\(%r[bd]x\),\s*%xmm\d+")
                for name, offset in (("rpm", rpm), ("target RPM", target), ("idle reference", idle), ("starter", starter))
            ] + [("write smoothed RPM", rf"vmovss\s+%xmm\d+,\s*0x{rpm:x}\(%r[bd]x\)")],
        )

    if (staging or build_id == "27184849") and vf_prof and es_prof:
        bal_off = int(vf_prof["off_world_credits"])  # type: ignore[arg-type]
        bal_rva = BALANCE_READS[build_id]
        if build_id in ("27700264", "27634278"):
            cred_ptr = int(vf_prof["off_world_credits_ptr"])  # type: ignore[arg-type]
            expect_dis(
                f"World::balance UI *(World+0x{cred_ptr:X})+0x{bal_off:X} (not Rb_tree)",
                bal_rva,
                0x28,
                [
                    (f"credits ptr +0x{cred_ptr:x}", rf"movq\s+0x{cred_ptr:x}\("),
                    (f"vmovsd balance +0x{bal_off:x}", rf"vmovsd\s+0x{bal_off:x}\("),
                ],
            )
        else:
            expect_dis(
                f"World::balance UI +0x{bal_off:X} (not Rb_tree)",
                bal_rva,
                0x28,
                [(f"vmovsd balance +0x{bal_off:x}", rf"vmovsd\s+0x{bal_off:x}\(")],
            )
        mtx_off = int(es_prof["off_audio_mutex"])  # type: ignore[arg-type]
        muted_off = int(es_prof["off_audio_muted"])  # type: ignore[arg-type]
        mix_wrap_rva, mix_wrap_len = MIX_WRAPPERS[build_id]
        mtx_lock_va = pe.image_base + int(es_prof["audio_mutex_lock"])  # type: ignore[arg-type]
        mtx_unlock_va = pe.image_base + int(es_prof["audio_mutex_unlock"])  # type: ignore[arg-type]
        mix_block_va = pe.image_base + int(es_prof["audio_mix_block_target"])  # type: ignore[arg-type]
        expect_dis(
            f"AudioManager MixBlock mutex +0x{mtx_off:X} lock/unlock & float peak return",
            mix_wrap_rva,
            mix_wrap_len,
            [
                (f"mutex +0x{mtx_off:x}", rf"0x{mtx_off:x}\("),
                ("mutex_lock", rf"callq\s+0x{mtx_lock_va:x}\b"),
                ("mutex_unlock", rf"(?:callq|jmp)\s+0x{mtx_unlock_va:x}\b"),
                ("mix_block", rf"callq\s+0x{mix_block_va:x}\b"),
                ("float peak vmaxss", r"vmaxss\s+.*%xmm0"),
            ],
        )
        muted_rva = MUTED_READS[build_id]
        expect_dis(
            f"AudioManager::MixBlock muted flag +0x{muted_off:X}",
            muted_rva,
            0x30,
            [(f"muted byte +0x{muted_off:x}", rf"0x{muted_off:x}\(")],
        )
        aim_l = int(es_prof["off_voice_aim_l"])  # type: ignore[arg-type]
        aim_r = int(es_prof["off_voice_aim_r"])  # type: ignore[arg-type]
        v_stride = int(es_prof["voice_stride"])  # type: ignore[arg-type]
        voice_rva, voice_len = VOICE_SMOOTHING[build_id]
        voice_checks = [
            (f"cur_L +0x{aim_l - 4:x}", rf"0x{aim_l - 4:x}\("),
            (f"aim_L +0x{aim_l:x}", rf"0x{aim_l:x}\("),
            (f"alpha_L +0x{aim_l + 4:x}", rf"0x{aim_l + 4:x}\("),
            (f"cur_R +0x{aim_r - 4:x}", rf"0x{aim_r - 4:x}\("),
            (f"aim_R +0x{aim_r:x}", rf"0x{aim_r:x}\("),
            (f"alpha_R +0x{aim_r + 4:x}", rf"0x{aim_r + 4:x}\("),
        ]
        if staging:
            voice_checks.append((f"voice_stride +0x{v_stride:x}", rf"\$0x{v_stride:x}"))
        expect_dis(
            f"AudioVoice stereo gain smoothing +0x{aim_l - 4:X}..+0x{aim_r + 4:X}",
            voice_rva,
            voice_len,
            voice_checks,
        )
        expect_dis(
            "SerializeSave SaveData site std::string +0x00/+0x08/+0x20",
            int(vf_prof["serialize_save_target"]) + (0x70 if build_id in ("27700264", "27634278", "27601761", "27535554") else 0xB0),  # type: ignore[operator]
            0x60,
            [("site_uid +0x20", r"0x20\(%r(?:ax|13)\)"), ("site_len +0x8", r"0x8\(%r(?:ax|13)\)")],
        )
        site_sig_rva = int(vf_prof["world_compute_site_sig"])  # type: ignore[arg-type]
        site_dir_off = int(vf_prof["off_world_site_dir"])  # type: ignore[arg-type]
        if site_sig_rva == 0 or site_dir_off == 0:
            if build_id == "27140130" and site_sig_rva == 0 and site_dir_off == 0:
                passed.append("World::computeSiteSignature intentionally absent on build 27140130")
            else:
                errors.append(
                    f"vehicle-framework missing world_compute_site_sig (0x{site_sig_rva:X}) "
                    f"or off_world_site_dir (0x{site_dir_off:X}) in kBuild{build_id}"
                )
        else:
            expect_dis(
                f"World::computeSiteSignature loads World+0x{site_dir_off:X}",
                site_sig_rva,
                0x30,
                [(f"site_dir +0x{site_dir_off:x}", rf"0x{site_dir_off:x}\(")],
            )
        expect_dis(
            "ImGui::SetNextWindowPos takes ImVec2 by ref + cond",
            int(vf_prof["ui_set_next_window_pos"]),  # type: ignore[arg-type]
            0x38,
            [("pos ref (%rcx)", r"movq\s+\(%rcx\)"), ("pivot ref (%r8)", r"movq\s+\(%r8\)")],
        )

    # 20. Vehicle Optimization MeshDraw struct-offset contract (Renderer LOD arrays + World::draws + DrawRec)
    vopt_prof = profiles.get(f"vehicle-optimization:kBuild{build_id}")
    if vopt_prof:
        dbg_off = int(vopt_prof["off_renderer_debug_flags"])  # type: ignore[arg-type]
        wd_off = int(vopt_prof["off_world_draws"])  # type: ignore[arg-type]
        near, far, shadow, preset = (
            int(vopt_prof[f"off_renderer_{name}"])  # type: ignore[arg-type]
            for name in ("coarse_m", "coarse_far_m", "coarse_shadow", "quality_preset")
        )
        if far != near + 16 or shadow != far + 16:
            errors.append("MeshDraw LOD arrays must be three consecutive groups of four floats")
        expect_dis(
            f"MeshDraw Renderer LOD +0x{near:X}/+0x{far:X}/+0x{shadow:X}/+0x{preset:X}/+0x{dbg_off:X} & World::draws +0x{wd_off:X}",
            int(vopt_prof["mesh_draw_target"]),  # type: ignore[arg-type]
            0xB00 if build_id in ("27700264", "27634278") else 0x560,
            [
                (f"quality_preset +0x{preset:x}", rf"0x{preset:x}\("),
                (f"debug_flags +0x{dbg_off:x}", rf"0x{dbg_off:x}\("),
                (f"coarse_shadow +0x{shadow:x}", rf"0x{shadow:x}\("),
                (f"World::draws.begin +0x{wd_off:x}", rf"0x{wd_off:x}\("),
                (f"World::draws.end +0x{wd_off + 8:x}", rf"0x{wd_off + 8:x}\("),
                ("DrawRec::group_id +0x98", r"0x98\("),
                ("DrawRec::type +0x6c", r"0x6c\("),
            ],
        )

    # 21. Rideable mods stock World::step fixed-tick & live engine render_interp_alpha contracts
    r10_prof = profiles.get(f"ridge10-glider:kBuild{build_id}")
    rideable_profs = (
        ("ridge10-glider", r10_prof),
        ("vehicle-framework", vf_prof),
        ("qh400-helicopter", qh_prof),
    )
    alpha_rvas: set[int] = set()
    fdt_rvas: set[int] = set()
    for mod_label, prof in rideable_profs:
        if not prof:
            continue
        a_rva = int(prof["render_interp_alpha"])  # type: ignore[arg-type]
        fdt_rva = int(prof["fixed_dt"])  # type: ignore[arg-type]
        anim_off = int(prof["off_avatar_anim_timer"])  # type: ignore[arg-type]
        alpha_rvas.add(a_rva)
        fdt_rvas.add(fdt_rva)

        a_sec = pe.section_for_rva(a_rva)
        if a_sec != ".data":
            errors.append(f"{mod_label} render_interp_alpha 0x{a_rva:X} in '{a_sec}', expected '.data'")
        else:
            passed.append(f"{mod_label} render_interp_alpha (.data)")

        fdt_bytes = pe.read_rva(fdt_rva, 4)
        fdt_val = struct.unpack("<f", fdt_bytes)[0] if fdt_bytes is not None else -1.0
        if abs(fdt_val - (1.0 / 60.0)) > 1e-6:
            errors.append(f"{mod_label} fixed_dt @ 0x{fdt_rva:X} == {fdt_val!r} != 1/60")
        else:
            passed.append(f"{mod_label} fixed_dt==1/60")

        aws_target = int(prof["avatar_world_step_target"])  # type: ignore[arg-type]
        aws_checks = [
            (f"anim_timer vaddss +0x{anim_off:x}", rf"vaddss\s+0x{anim_off:x}\("),
            (f"anim_timer vmovss +0x{anim_off:x}", rf"vmovss\s+%xmm\d+,\s*0x{anim_off:x}\("),
        ]
        if "jolt_get_body_interface" in prof and "jolt_body_is_active" in prof:
            bi_fn = pe.image_base + int(prof["jolt_get_body_interface"])  # type: ignore[arg-type]
            act_fn = pe.image_base + int(prof["jolt_body_is_active"])  # type: ignore[arg-type]
            aws_checks.extend([
                (f"jolt_get_body_interface 0x{bi_fn:x}", rf"callq\s+0x{bi_fn:x}\b"),
                ("BodyInterface +0xf8", r"(?:addq\s+\$0xf8,|leaq\s+0xf8\()"),
                (f"jolt_body_is_active 0x{act_fn:x}", rf"callq\s+0x{act_fn:x}\b"),
            ])
        expect_dis(
            f"{mod_label} avatar_world_step anim_timer=+0x{anim_off:X}",
            aws_target,
            0x320,
            aws_checks,
        )

    if len(alpha_rvas) != 1:
        errors.append(f"Rideable mods disagree on render_interp_alpha RVA: {[hex(x) for x in sorted(alpha_rvas)]}")
    elif staging or build_id == "27184849":
        alpha_ref_rva = {
            "27700264": 0x1CF9A50,
            "27634278": 0x1E6B430,
            "27601761": 0x1E43F30,
            "27535554": 0x1F1C5E0,
            "27489676": 0x1F1C3C0,
            "27427751": 0x1F04100,
            "27397682": 0x1EDF3C0,
            "27366926": 0x1E202A0,
            "27314317": 0x1DAFA00,
            "27290801": 0x1D9E7A0,
            "27267753": 0x1D5A1E0,
            "27184849": 0x1D5D0B0,
        }[build_id]
        ref_va = pe.read_u64_rva(alpha_ref_rva)
        exp_va = pe.image_base + next(iter(alpha_rvas))
        if ref_va != exp_va:
            errors.append(f"render_interp_alpha .refptr @ 0x{alpha_ref_rva:X} == {hex(ref_va) if ref_va else None}, expected {hex(exp_va)}")
        else:
            passed.append(f"render_interp_alpha .refptr 0x{alpha_ref_rva:X}")
    if len(fdt_rvas) != 1:
        errors.append(f"Rideable mods disagree on fixed_dt RVA: {[hex(x) for x in sorted(fdt_rvas)]}")

    # 21b. Cross-plugin rideable avatar_seat_sync, Controls EDIT, and phys_destroy_body contracts
    seat_sync_rvas = {
        mod_label: int(prof["avatar_seat_sync"])  # type: ignore[arg-type]
        for mod_label, prof in rideable_profs
        if prof and "avatar_seat_sync" in prof
    }
    if len(set(seat_sync_rvas.values())) > 1:
        errors.append(
            "Rideable mods disagree on avatar_seat_sync RVA: "
            + ", ".join(f"{k}=0x{v:X}" for k, v in sorted(seat_sync_rvas.items()))
        )
    elif seat_sync_rvas:
        passed.append(f"Rideable avatar_seat_sync agreement (0x{next(iter(seat_sync_rvas.values())):X})")

    if vf_prof and qh_prof:
        for fld in (
            "controls_scroll_end_site",
            "controls_scroll_end_target",
            "controls_auto_showing_site",
            "controls_auto_showing_target",
            "phys_destroy_body",
            "phys_set_body_xform",
        ):
            if fld in vf_prof and fld in qh_prof and int(vf_prof[fld]) != int(qh_prof[fld]):  # type: ignore[arg-type]
                errors.append(
                    f"VF vs QH-400 disagree on {fld}: VF=0x{int(vf_prof[fld]):X} != QH-400=0x{int(qh_prof[fld]):X}"
                )
        if int(qh_prof.get("controls_scroll_end_site", 0)) == int(qh_prof.get("controls_auto_showing_site", 0)):  # type: ignore[arg-type]
            errors.append("QH-400 controls_scroll_end_site == controls_auto_showing_site")
        else:
            passed.append("VF/QH-400 Controls EDIT & phys_destroy_body agreement")

        if build_id in ("27535554", "27634278", "27700264"):
            # The adjacent float transform accepts the same argument count.
            checks = [("four doubles", r"vmovupd\s+\(%r8\),\s*%ymm")]
            if build_id == "27535554":
                checks = [("position pointer", r"movq\s+%r8,\s*%rdi"),
                          ("four doubles", r"vmovdqu\s+\(%rdi\),\s*%ymm")]
            expect_dis("Physics body transform position ABI", int(vf_prof["phys_set_body_xform"]), 0xA0, checks)

    # 22. Vehicle Framework GrainSystem dual-build contracts (setTools, spawnDedup, spawnRaw, World offsets)
    if vf_prof and "grain_set_tools_site" in vf_prof:
        gs_off = int(vf_prof["off_world_grains"])  # type: ignore[arg-type]
        tf_off = int(vf_prof["off_world_tool_forces"])  # type: ignore[arg-type]
        to_off = int(vf_prof["off_world_tool_owners"])  # type: ignore[arg-type]
        dedup_rva = int(vf_prof["grain_spawn_dedup"])  # type: ignore[arg-type]
        raw_rva = int(vf_prof["grain_spawn_raw"])  # type: ignore[arg-type]
        set_tools_site = int(vf_prof["grain_set_tools_site"])  # type: ignore[arg-type]
        expect_dis(
            f"World::step loads World::grains +0x{gs_off:X} before GrainSystem::setTools",
            set_tools_site - SET_TOOLS_BACKTRACK.get(build_id, 0x24),
            0x2C,
            [(f"leaq grains +0x{gs_off:x}", rf"0x{gs_off:x}\(")],
        )
        expect_dis(
            "GrainSystem::spawnGrainDedup dedup table +0x2C8/+0x2D0",
            dedup_rva,
            0x220 if build_id == "27700264" else (0xE0 if build_id in ("27634278", "27601761", "27535554") else 0x40),
            [("dedup_end +0x2d0", r"0x2d0\("), ("dedup_begin +0x2c8", r"0x2c8\(")],
        )
        expect_dis(
            "GrainSystem::spawnGrainRaw pending_spawns +0x310/+0x318 & free_stack +0x300",
            raw_rva,
            0x90 if build_id in ("27700264", "27634278", "27601761", "27535554") else 0x48,
            [("spawns_end +0x318", r"0x318\("), ("spawns_begin +0x310", r"0x310\("), ("free_end +0x300", r"0x300\(")],
        )
        core_prof = profiles.get(f"core-optimizations:kGrainGpu{build_id}")
        if core_prof and "call_wait_readback_a" in core_prof:
            harv_rva = int(core_prof["call_wait_readback_a"]) - 0x76  # type: ignore[operator]
            to_ptr = int(vf_prof.get("off_world_tool_owners_ptr", 0))  # type: ignore[arg-type]
            harv_checks = [
                (f"grains +0x{gs_off:x}", rf"0x{gs_off:x}\("),
                (f"tool_forces +0x{tf_off:x}", rf"0x{tf_off:x}\("),
                (f"tool_owners +0x{to_off:x}", rf"0x{to_off:x}\("),
            ]
            if to_ptr:
                harv_checks.append((f"tool_owners_ptr +0x{to_ptr:x}", rf"0x{to_ptr:x}\("))
            expect_dis(
                f"World::harvestGrains loads World::grains +0x{gs_off:X}, tool_forces_out +0x{tf_off:X} & tool_owners +0x{to_off:X}",
                harv_rva,
                0xC0,
                harv_checks,
            )
        # Verify all direct-call function RVAs in VehicleFrameworkBuildTable reside in .text
        for fn_field in (
            "query_terrain", "query_water", "phys_add_body", "phys_destroy_body",
            "phys_set_body_xform", "phys_npq_cast_ray", "phys_raycast",
            "ground_read_cell", "ground_write_cell", "world_on_ground_modified",
            "world_deposit_circle", "grain_spawn_dedup", "grain_spawn_raw",
            "jph_bi_activate", "jph_bi_set_shape", "jph_bi_get_position",
            "jph_bi_get_rotation", "jph_bi_set_lin_ang_vel", "jph_bi_get_lin_ang_vel",
            "jph_bi_add_impulse_pt", "jph_bi_add_ang_impulse", "jph_offset_com_create",
            "build_light_clusters_target", "wake_tree_on_roots",
            "cut_tree_roots_through", "split_buck_log", "remove_whole_log",
        ):
            rva_val = int(vf_prof.get(fn_field, 0))  # type: ignore[arg-type]
            if rva_val != 0:
                sec = pe.section_for_rva(rva_val)
                if sec != ".text":
                    errors.append(f"VF direct-call RVA {fn_field}=0x{rva_val:X} in '{sec}', expected '.text'")
        passed.append("VF direct-call RVAs in .text")

        terrain_rva = int(vf_prof["query_terrain"])  # type: ignore[arg-type]
        normal_arg_load = r"movq?\s+0xf0\(%rsp\),\s*%rax"
        normal_output_store = r"vmovups\s+%xmm4,\s*\(%rax\)"
        if vf_prof["terrain_writes_normal"]:
            expect_dis(
                "Terrain sampler takes a fifth argument and writes a 16-byte normal",
                terrain_rva,
                0x222,
                [("fifth argument", normal_arg_load), ("normal output", normal_output_store)],
            )
        else:
            terrain_dis = dis(terrain_rva, 0x1AB)
            if re.search(normal_arg_load, terrain_dis, re.I) or re.search(normal_output_store, terrain_dis, re.I):
                errors.append(f"DISASM CONTRACT FAIL Height-only terrain sampler @ 0x{terrain_rva:X}: unexpected normal output")
            else:
                passed.append("Terrain sampler uses the height-only ABI")

    # 23. Vehicle Framework 2.0 Jolt Dynamic BodyInterface & OffsetCenterOfMassShapeSettings ABI contracts
    if vf_prof and "jph_offset_com_create" in vf_prof:
        expect_dis(
            "JPH::OffsetCenterOfMassShapeSettings::Create ABI",
            int(vf_prof["jph_offset_com_create"]),  # type: ignore[arg-type]
            0x90,
            [
                ("cached state +0x38", r"movzbl\s+0x38\(%rdx\)"),
                ("OffsetCenterOfMass subtype 0xb", r"movl\s+\$0xb,\s*%edx"),
                ("mOffset +0x50", r"vmovdqu\s+0x50\(%rbx\)"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::SetShape ABI",
            int(vf_prof["jph_bi_set_shape"]),  # type: ignore[arg-type]
            0x130,
            [
                ("BodyID invalid check", r"cmpl\s+\$-0x1,\s*%eax"),
                ("BodyID index mask 0x7fffff", r"0x7fffff"),
                ("Body::mShape +0x50", r"0x50\(%rbx\)"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::GetPosition sret ABI",
            int(vf_prof["jph_bi_get_position"]),  # type: ignore[arg-type]
            0xD0,
            [
                ("BodyID in (%r8) (rcx=sret)", r"movl\s+\(%r8\),\s*%eax"),
                ("BodyID index mask 0x7fffff", r"0x7fffff"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::GetRotation sret ABI",
            int(vf_prof["jph_bi_get_rotation"]),  # type: ignore[arg-type]
            0xD0,
            [
                ("BodyID in (%r8) (rcx=sret)", r"movl\s+\(%r8\),\s*%edx"),
                ("BodyID index mask 0x7fffff", r"0x7fffff"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::AddImpulse(pt) ABI",
            int(vf_prof["jph_bi_add_impulse_pt"]),  # type: ignore[arg-type]
            0xB0,
            [
                ("BodyID in (%rdx)", r"movl\s+\(%rdx\),\s*%eax"),
                ("impulse Vec3 in (%r8)", r"movq\s+\(%r8\)"),
                ("BodyID index mask 0x7fffff", r"0x7fffff"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::AddAngularImpulse ABI",
            int(vf_prof["jph_bi_add_ang_impulse"]),  # type: ignore[arg-type]
            0x50,
            [
                ("BodyID in (%rdx)", r"movl\s+\(%rdx\),\s*%eax"),
                ("ang_impulse Vec3 in (%r8)", r"vmovdqu\s+\(%r8\)"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::SetLinearAndAngularVelocity ABI",
            int(vf_prof["jph_bi_set_lin_ang_vel"]),  # type: ignore[arg-type]
            0x40,
            [
                ("BodyID in (%rdx)", r"movl\s+\(%rdx\),\s*%eax"),
                ("lin Vec3 in (%r8)", r"movq\s+\(%r8\)"),
                ("ang Vec3 in (%r9)", r"movq\s+\(%r9\)"),
            ],
        )
        expect_dis(
            "JPH::BodyInterface::GetLinearAndAngularVelocity ABI",
            int(vf_prof["jph_bi_get_lin_ang_vel"]),  # type: ignore[arg-type]
            0x50,
            [
                ("BodyID in (%rdx)", r"movl\s+\(%rdx\),\s*%eax"),
                ("BodyID invalid check", r"cmpl\s+\$-0x1,\s*%eax"),
            ],
        )

    # 24. Vehicle Framework Clustered Forward+ Lights_0 contract (buildLightClusters)
    if vf_prof and "build_light_clusters_target" in vf_prof:
        lamps_off = int(vf_prof["off_cluster_lamps"])  # type: ignore[arg-type]
        cbuf_off = int(vf_prof["off_lights0_cbuf"])  # type: ignore[arg-type]
        cluster_checks = [
            (f"cluster_lamps.begin/data +0x{lamps_off:x}", rf"0x{lamps_off:x}\("),
            (f"cluster_lamps.end/size +0x{lamps_off + 8:x}", rf"0x{lamps_off + 8:x}\("),
            (f"Lights_0.lampN +0x{cbuf_off:x}", rf"0x{cbuf_off:x}\("),
            (f"Lights_0.lightCells +0x{cbuf_off + 0x1810:x}", rf"0x{cbuf_off + 0x1810:x}\("),
            (f"Lights_0.lightIdx +0x{cbuf_off + 0x3C10:x}", rf"0x{cbuf_off + 0x3C10:x}\("),
        ]
        if int(vf_prof.get("vec_size_abi", 0)) == 0:  # type: ignore[arg-type]
            cluster_checks.insert(2, ("DtClusterLamp 0x30B stride divisor", r"0xaaaaaaaaaaaaaaab"))
        expect_dis(
            f"Renderer::buildLightClusters cluster_lamps=+0x{lamps_off:X} Lights_0=+0x{cbuf_off:X}",
            int(vf_prof["build_light_clusters_target"]),  # type: ignore[arg-type]
            0xA20 if build_id in ("27700264", "27634278", "27601761", "27535554") else 0x140,
            cluster_checks,
        )

    # 25. Vehicle Framework World::trees & TreeSpecies layout contracts
    if vf_prof and "cut_tree_roots_through" in vf_prof:
        wt_off = int(vf_prof["off_world_trees"])  # type: ignore[arg-type]
        ws_off = int(vf_prof["off_world_species"])  # type: ignore[arg-type]
        tree_v2 = build_id in ("27700264", "27634278", "27601761")
        tree_stride_lbl = "Tree stride 0x300" if tree_v2 else "Tree stride 0x2e0"
        tree_stride_pat = r"(?:\$0x300|shlq\s+\$0x8,)" if tree_v2 else r"\$0x2e0"
        t_torn = 0x114 if tree_v2 else 0xF4
        t_awake = 0x164 if tree_v2 else 0x144
        t_is_log = 0x101 if tree_v2 else 0xE1
        t_log_t0 = 0x104 if tree_v2 else 0xE4
        t_log_t1 = 0x108 if tree_v2 else 0xE8
        expect_dis(
            f"World::wakeTreeOnRoots trees=+0x{wt_off:X} species=+0x{ws_off:X}",
            int(vf_prof["wake_tree_on_roots"]),  # type: ignore[arg-type]
            0x110,
            [
                (tree_stride_lbl, tree_stride_pat),
                (f"World::trees +0x{wt_off:x}", rf"0x{wt_off:x}\("),
                ("TreeSpecies stride 0x138", r"\$0x138"),
                (f"World::species +0x{ws_off:x}", rf"0x{ws_off:x}\("),
            ],
        )
        expect_dis(
            f"World::cutTreeRootsThrough trees=+0x{wt_off:X} torn=+0x{t_torn:X} awake=+0x{t_awake:X}",
            int(vf_prof["cut_tree_roots_through"]),  # type: ignore[arg-type]
            0xB0 if build_id == "27700264" else 0x70,
            [
                (tree_stride_lbl, tree_stride_pat),
                (f"World::trees +0x{wt_off:x}", rf"0x{wt_off:x}\("),
                (f"Tree::torn +0x{t_torn:x} = 1.0f", rf"\$0x3f800000,\s*0x{t_torn:x}\("),
                (f"Tree::awake_on_roots +0x{t_awake:x}", rf"0x{t_awake:x}\("),
            ],
        )
        expect_dis(
            f"World::splitBuckLog trees=+0x{wt_off:X} species=+0x{ws_off:X} is_log=+0x{t_is_log:X} log_t0/t1=+0x{t_log_t0:X}/+0x{t_log_t1:X}",
            int(vf_prof["split_buck_log"]),  # type: ignore[arg-type]
            0xA0 if build_id == "27535554" else 0x90,
            [
                (tree_stride_lbl, tree_stride_pat),
                (f"World::trees +0x{wt_off:x}", rf"0x{wt_off:x}\("),
                ("TreeSpecies stride 0x138", r"\$0x138"),
                (f"World::species +0x{ws_off:x}", rf"0x{ws_off:x}\("),
                (f"Tree::is_log +0x{t_is_log:x}", rf"0x{t_is_log:x}\("),
                (f"Tree::log_t0 +0x{t_log_t0:x}", rf"0x{t_log_t0:x}\("),
                (f"Tree::log_t1 +0x{t_log_t1:x}", rf"0x{t_log_t1:x}\("),
            ],
        )
        expect_dis(
            f"World::removeWholeLog trees=+0x{wt_off:X} species=+0x{ws_off:X} is_log=+0x{t_is_log:X}",
            int(vf_prof["remove_whole_log"]),  # type: ignore[arg-type]
            0x90,
            [
                (tree_stride_lbl, tree_stride_pat),
                (f"World::trees +0x{wt_off:x}", rf"0x{wt_off:x}\("),
                ("TreeSpecies stride 0x138", r"\$0x138"),
                (f"World::species +0x{ws_off:x}", rf"0x{ws_off:x}\("),
                (f"Tree::is_log +0x{t_is_log:x}", rf"0x{t_is_log:x}\("),
            ],
        )

    # 26. Vehicle Framework 16p remote avatar machine_active offset in avatar_pose_prep
    if vf_prof and "off_world_machine_active" in vf_prof:
        ma_off = int(vf_prof["off_world_machine_active"])  # type: ignore[arg-type]
        expect_dis(
            f"AvatarPosePrep World::machine_active=+0x{ma_off:X}",
            int(vf_prof["avatar_pose_prep_target"]),  # type: ignore[arg-type]
            pose_window(build_id),
            [(f"World::machine_active +0x{ma_off:x}", rf"0x{ma_off:x}\(")],
        )

    # 27. Vehicle Framework Wave 4 Grade-Grid evaluator & on_grade_tol layout contracts
    if vf_prof and "world_sample_grade_area" in vf_prof:
        ga_off = int(vf_prof["off_world_grade_areas"])  # type: ignore[arg-type]
        gs_off = int(vf_prof["off_world_grade_surfaces"])  # type: ignore[arg-type]
        gc_off = int(vf_prof["off_world_grade_cfg"])  # type: ignore[arg-type]
        tol_off = int(vf_prof["off_world_on_grade_tol"])  # type: ignore[arg-type]
        gp_off = int(vf_prof.get("off_world_grade_ptr", 0))  # type: ignore[arg-type]
        if gp_off:
            expect_dis(
                f"World::sampleGradeArea ptr=+0x{gp_off:X} areas=+0x{ga_off:X} surf=+0x{gs_off:X} cfg=+0x{gc_off:X} tol=+0x{tol_off:X}",
                int(vf_prof["world_sample_grade_area"]),  # type: ignore[arg-type]
                0x60,
                [
                    (f"grade_ptr +0x{gp_off:x}", rf"movq\s+0x{gp_off:x}\(%rcx\)"),
                    (f"grade_areas +0x{ga_off:x}", rf"0x{ga_off:x}\(%rax"),
                    (f"grade_surfaces +0x{gs_off:x}", rf"0x{gs_off:x}\(%rax"),
                    (f"grade_cfg +0x{gc_off:x}", rf"0x{gc_off:x}\(%rax\)"),
                ],
            )
        else:
            expect_dis(
                f"World::sampleGradeArea areas=+0x{ga_off:X} surf=+0x{gs_off:X} cfg=+0x{gc_off:X} tol=+0x{tol_off:X}",
                int(vf_prof["world_sample_grade_area"]),  # type: ignore[arg-type]
                0x460,
                [
                    (f"grade_areas.sticks +0x{ga_off + 8:x}", rf"0x{ga_off + 8:x}\("),
                    (f"grade_surfaces +0x{gs_off:x}", rf"0x{gs_off:x}\("),
                    (f"grade_cfg +0x{gc_off:x}", rf"0x{gc_off:x}\("),
                    (f"on_grade_tol +0x{tol_off:x}", rf"0x{tol_off:x}\("),
                ],
            )

    # 28. Vehicle Framework Wave 4 Main/Cab Shadow MeshDraw call-site stack ABI contract
    if vf_prof and "main_shadow_draw_site" in vf_prof and "cab_shadow_draw_site" in vf_prof:
        for lbl, fld in (("MainShadow MeshDraw", "main_shadow_draw_site"), ("CabShadow MeshDraw", "cab_shadow_draw_site")):
            site = int(vf_prof[fld])  # type: ignore[arg-type]
            expect_dis(
                f"{lbl} call-site stack ABI @ 0x{site:X}",
                site - 0x60,
                0x68,
                [
                    ("arg5 light_vp +0x20(%rsp)", r"0x20\(%rsp\)"),
                    ("arg6 cam_pos +0x28(%rsp)", r"0x28\(%rsp\)"),
                    ("arg7 is_shadow=1 +0x30(%rsp)", r"\$0x1,\s*0x30\(%rsp\)"),
                ],
            )

    # 29. TowRecord / ChainSolver stride agreement and Gen-2 tow-chain contracts
    tow_prof = profiles.get(f"core-optimizations:kBuild{build_id}")
    if vf_prof and qh_prof:
        vf_stride = int(vf_prof["world_chain_stride"])  # type: ignore[arg-type]
        qh_stride = int(qh_prof["world_chain_stride"])  # type: ignore[arg-type]
        mp_stride = int(chain["chain_entry_stride"])  # type: ignore[arg-type]
        if not (mp_stride == vf_stride == qh_stride):
            errors.append(
                f"TowRecord stride mismatch: mp=0x{mp_stride:X} vf=0x{vf_stride:X} qh=0x{qh_stride:X}"
            )
        else:
            passed.append(f"TowRecord stride 0x{mp_stride:X} cross-mod agreement")

        vf_cs_stride = int(vf_prof["chain_solver_entry_stride"])  # type: ignore[arg-type]
        qh_cs_stride = int(qh_prof["chain_solver_entry_stride"])  # type: ignore[arg-type]
        vf_cs_off = int(vf_prof["off_chain_solver_entries"])  # type: ignore[arg-type]
        qh_cs_off = int(qh_prof["off_chain_solver_entries"])  # type: ignore[arg-type]
        if vf_cs_stride != qh_cs_stride or vf_cs_off != qh_cs_off:
            errors.append(
                f"ChainSolver layout mismatch: vf=(0x{vf_cs_stride:X},+0x{vf_cs_off:X}) "
                f"vs qh=(0x{qh_cs_stride:X},+0x{qh_cs_off:X})"
            )
        else:
            passed.append(f"ChainSolver stride 0x{vf_cs_stride:X} +0x{vf_cs_off:X} cross-mod agreement")

        if staging:
            world_chains_rva, solver_entries_rva = CHAIN_TABLES[build_id]
            wc_off = int(vf_prof["off_world_chains"])  # type: ignore[arg-type]
            wc_ptr = int(vf_prof.get("off_world_chains_ptr", 0))  # type: ignore[arg-type]
            if (wc_ptr if wc_ptr else wc_off) != chain["off_world_chains_beg"]:
                errors.append("World::chains offset differs between vehicle and multiplayer profiles")
            if wc_ptr:
                expect_dis(
                    f"World::chains *(World+0x{wc_ptr:X})+0x{wc_off:X} TowRecord stride 0x{mp_stride:X}",
                    world_chains_rva,
                    0x28,
                    [
                        ("chains ptr deref", r"addq\s+\(%r[cd]x\),\s*%rax"),
                        (f"TowRecord stride 0x{mp_stride:x}", rf"0x{mp_stride:x}"),
                    ],
                )
                chains_ptr_rva = {"27700264": 0xD1EBEE, "27634278": 0xD933F0}[build_id]
                expect_dis(
                    f"World::chains heap ptr World+0x{wc_ptr:X}",
                    chains_ptr_rva,
                    0x20,
                    [(f"chains ptr +0x{wc_ptr:x}", rf"0x{wc_ptr:x}\(")],
                )
            else:
                expect_dis(
                    f"World::chains TowRecord stride 0x{mp_stride:X} @ +0x{wc_off:X}",
                    world_chains_rva,
                    0x58,
                    [
                        (f"World::chains +0x{wc_off:x}", rf"0x{wc_off:x}\("),
                        (f"TowRecord stride 0x{mp_stride:x}", rf"0x{mp_stride:x}"),
                    ],
                )
            expect_dis(
                f"ChainSolver entry stride 0x{vf_cs_stride:X} & entries +0x{vf_cs_off:X}",
                solver_entries_rva,
                0x30,
                [
                    (f"ChainSolver stride 0x{vf_cs_stride:x}", rf"\$0x{vf_cs_stride:x}"),
                    (f"ChainSolver entries +0x{vf_cs_off:x}", rf"0x{vf_cs_off:x}\("),
                ],
            )

    if tow_prof and int(tow_prof.get("is_gen2", 0)) == 1:  # type: ignore[arg-type]
        gen2_factor_rva = int(tow_prof.get("gen2_factor_target", 0))  # type: ignore[arg-type]
        if gen2_factor_rva == 0:
            if build_id in ("27700264", "27634278", "27601761", "27535554"):
                passed.append(f"Tow Gen-2 block4_factor intentionally absent/inlined on build {build_id}")
            else:
                errors.append(f"core-optimizations missing gen2_factor_target in kBuild{build_id}")
        else:
            expect_dis(
                "Tow Gen-2 block4_factor Mat4d 128B stride",
                gen2_factor_rva,
                0x90,
                [("Mat4d 128B sarq $0x7", r"sarq\s+\$0x7,")],
            )
        expect_dis(
            "Tow Gen-2 block4_solve Mat4d 128B stride",
            int(tow_prof["gen2_solve_target"]),  # type: ignore[arg-type]
            0x150 if build_id in ("27700264", "27634278", "27601761", "27535554") else 0x60,
            [("Mat4d 128B stride shift $0x7", r"(?:sarq|shlq)\s+\$0x7,")],
        )
        gen2_sort_rva = int(tow_prof["gen2_sort_inplace_target"])  # type: ignore[arg-type]
        if gen2_sort_rva == 0:
            if build_id == "27700264":
                passed.append("Tow Gen-2 gen2_sort_inplace_target intentionally absent/shared on build 27700264")
            else:
                errors.append(f"core-optimizations missing gen2_sort_inplace_target in kBuild{build_id}")
        else:
            expect_dis(
                "Tow Gen-2 NodeContact 256B stable sort stride",
                gen2_sort_rva,
                0x50,
                [("NodeContact 256B shlq $0x8", r"shlq\s+\$0x8,"), ("NodeContact 256B sarq $0x8", r"sarq\s+\$0x8,")],
            )

    # 30. Seated Walker/Machine vtable slot contracts (get_seat_pose & get_seat_count)
    pose_disasm_cache: dict[int, str] = {}
    seat_pose_offs: dict[str, int] = {}
    for mod_label, prof in (
        ("vehicle-framework", vf_prof),
        ("qh400-helicopter", qh_prof),
        ("ridge10-glider", r10_prof),
    ):
        if not prof:
            continue
        if "off_vtable_get_seat_pose" not in prof:
            errors.append(f"{mod_label} missing off_vtable_get_seat_pose in kBuild{build_id}")
            continue
        sp_off = int(prof["off_vtable_get_seat_pose"])  # type: ignore[arg-type]
        seat_pose_offs[mod_label] = sp_off
        if sp_off == 0 or (sp_off % 8) != 0 or sp_off >= 128 * 8:
            errors.append(f"{mod_label} invalid off_vtable_get_seat_pose=0x{sp_off:X} in kBuild{build_id}")
            continue
        pose_rva = int(prof["avatar_pose_prep_target"])  # type: ignore[arg-type]
        if pose_rva not in pose_disasm_cache:
            pose_disasm_cache[pose_rva] = dis(pose_rva, 0xF000)
        pose_pat = rf"callq?\s+\*0x{sp_off:x}\(%[a-z0-9]+\)"
        if not re.search(pose_pat, pose_disasm_cache[pose_rva], re.I):
            errors.append(
                f"DISASM CONTRACT FAIL {mod_label} off_vtable_get_seat_pose=+0x{sp_off:X} "
                f"in avatar_pose_prep @ 0x{pose_rva:X}: missing call *0x{sp_off:x}(%reg)"
            )
        else:
            passed.append(f"{mod_label} off_vtable_get_seat_pose=+0x{sp_off:X}")
    if len(set(seat_pose_offs.values())) > 1:
        errors.append(
            "Rideable mods disagree on off_vtable_get_seat_pose: "
            + ", ".join(f"{k}=0x{v:X}" for k, v in seat_pose_offs.items())
        )

    if r10_prof:
        if "off_vtable_get_seat_count" not in r10_prof:
            errors.append(f"ridge10-glider missing off_vtable_get_seat_count in kBuild{build_id}")
        else:
            sc_off = int(r10_prof["off_vtable_get_seat_count"])  # type: ignore[arg-type]
            if sc_off == 0 or (sc_off % 8) != 0 or sc_off >= 128 * 8:
                errors.append(f"ridge10-glider invalid off_vtable_get_seat_count=0x{sc_off:X} in kBuild{build_id}")
            else:
                aws_rva = int(r10_prof["avatar_world_step_target"])  # type: ignore[arg-type]
                expect_dis(
                    f"ridge10-glider off_vtable_get_seat_count=+0x{sc_off:X} in avatar_world_step",
                    aws_rva,
                    0x200,
                    [(
                        f"get_seat_count vtable dispatch +0x{sc_off:x}",
                        rf"(?:movq?\s+0x{sc_off:x}\(%(?!rsp)[a-z0-9]+\),\s*%[a-z0-9]+|callq?\s+\*0x{sc_off:x}\(%[a-z0-9]+\))",
                    )],
                )

        # 31. The stock input writer addresses the active machine's record. Its
        # debug formatter independently identifies the three on-foot action bytes.
        input_stride = int(r10_prof.get("walker_input_stride", 0))  # type: ignore[arg-type]
        if not input_stride:
            errors.append(f"ridge10-glider missing walker_input_stride in kBuild{build_id}")
        else:
            writer_rva, record_stack, action_formatter_rva = {
                "27140130": (0x79A827, 0x36F0, 0x10A12B2),
                "27184849": (0x7CC107, 0x2880, 0x10FF4EA),
                "27267753": (0x86C84F, 0x2DA0, 0x1077142),
                "27700264": (0x928130, 0x27B0, 0x10641A0),
                "27634278": (0x95E4CF, 0x2870, 0x1121262),
                "27535554": (0x9775FE, 0x2C50, 0x1171BD9),
                "27601761": (0x9565A8, 0x2CB0, 0x10FAB0E),
                "27489676": (0x99146F, 0x2C70, 0x11D3956),
                "27427751": (0x986D3F, 0x2C60, 0x11BED1D),
                "27397682": (0x9788CF, 0x2C30, 0x11A505A),
                "27366926": (0x914FBF, 0x2D90, 0x111BC75),
                "27314317": (0x8BC6FF, 0x2DA0, 0x10C03A0),
                "27290801": (0x8A48FF, 0x2DA0, 0x10B1C60),
            }[build_id]
            inputs_offset = int(r10_prof["off_world_inputs"])  # type: ignore[arg-type]
            active_offset = int(r10_prof["off_world_active_machine"])  # type: ignore[arg-type]
            movement_stack = record_stack + input_stride - 0xC
            r10_checks = [
                ("World input vector", rf"(?:movq?|addq?)\s+0x{inputs_offset:x}\(%[a-z0-9]+\),"),
                ("World active machine index", rf"movslq\s+0x{active_offset:x}\(%[a-z0-9]+\),"),
                ("record stride", rf"imulq?\s+\$0x{input_stride:x},"),
                (
                    "source record",
                    rf"vmov(?:dqu|ups)\s+0x{record_stack + (0x20 if build_id == '27700264' else 0):x}\(%rsp\),\s*%ymm",
                ),
                (
                    "world X/Z movement pair",
                    rf"(?:vmovlps\s+%xmm\d+|movq\s+%[a-z0-9]+),\s*0x{movement_stack:x}\(%rsp\)",
                ),
            ]
            expect_dis(
                "RIDGE 10 active WalkerInput record and movement pair",
                writer_rva,
                0xE0 if build_id in ("27700264", "27634278", "27601761", "27535554") else 0x80,
                r10_checks,
            )
            expect_dis(
                "RIDGE 10 WalkerInput run, sprint, and jump bytes",
                action_formatter_rva,
                0x50,
                [
                    (name, rf"movzbl\s+0x{input_stride - from_end:x}\(%[a-z0-9]+\),")
                    for name, from_end in (("run", 4), ("sprint", 3), ("jump", 2))
                ],
            )

    return errors, [f"Verified {len(passed)} disassembly struct contracts"]


def verify_exe(exe_path: Path, forced_build: str | None = None, allow_partial_sha: bool = False) -> int:
    pe = PeImage(exe_path)
    build_id = SHA_TO_BUILD.get(pe.sha256)
    if build_id is None:
        if forced_build and allow_partial_sha and forced_build in BUILD_SHAS:
            build_id = forced_build
            print(f"[WARN] SHA-256 {pe.sha256[:16]}... is not stock; verifying against forced build {build_id}")
        else:
            print(f"[FAIL] Unknown dirttown.exe SHA-256: {pe.sha256}")
            return 2
    elif forced_build and forced_build != build_id:
        print(f"[FAIL] Binary SHA matches build {build_id}, not --build {forced_build}")
        return 2

    print(f"Verifying {exe_path.name} (build={build_id}, sha256={pe.sha256[:16]}...)")
    ops, profiles, parse_errors = collect_plugin_ops(build_id)
    errors: list[str] = list(parse_errors)

    # Check host Graphics-row tail hook and 6 MOD SETTINGS hooks
    for op in host_hook_ops(build_id):
        h_bytes = pe.read_rva(op.rva, op.length)
        if h_bytes is None or h_bytes[0] not in (0xE8, 0xE9):
            errors.append(f"HOST {op.detail} hook @ 0x{op.rva:X}: bad opcode {h_bytes.hex() if h_bytes else None}")
        else:
            rel = struct.unpack_from("<i", h_bytes, 1)[0]
            got = (op.rva + op.length + rel) & 0xFFFFFFFF
            if got != op.expected_target:
                errors.append(f"HOST {op.detail} hook @ 0x{op.rva:X}: expected 0x{op.expected_target:X} got 0x{got:X}")

    # Verify every hook/patch/SDL-thunk op across all audited plugins against PE bytes
    for op in ops:
        if op.kind in _NON_CODE_OP_KINDS:
            continue
        actual = pe.read_rva(op.rva, op.length)
        if op.kind in ("patch_bytes", "hook_jump"):
            assert op.expected_bytes is not None
            if op.kind == "hook_jump" and not (5 <= op.length <= 32):
                errors.append(f"BAD LEN {op.mod}/{op.file} hook_jump 0x{op.rva:X}: len={op.length}")
            if actual != op.expected_bytes:
                errors.append(
                    f"MISMATCH {op.mod}/{op.file} {op.kind} 0x{op.rva:X} ({op.detail}): "
                    f"exp={op.expected_bytes.hex()} got={actual.hex() if actual else None}"
                )
        elif op.kind == "hook_call":
            assert op.expected_target is not None
            if actual is None or actual[0] not in (0xE8, 0xE9):
                errors.append(f"BAD OPCODE {op.mod}/{op.file} hook_call 0x{op.rva:X}: got={actual.hex() if actual else None}")
            else:
                rel = struct.unpack_from("<i", actual, 1)[0]
                got_tgt = (op.rva + 5 + rel) & 0xFFFFFFFF
                if got_tgt != op.expected_target:
                    errors.append(
                        f"MISMATCH {op.mod}/{op.file} hook_call 0x{op.rva:X}: "
                        f"exp=0x{op.expected_target:X} got=0x{got_tgt:X}"
                    )
        elif op.kind == "hook_sdl_thunk":
            assert op.expected_target is not None
            if actual is None or actual[:3] != b"\x48\xff\x25":
                errors.append(
                    f"BAD THUNK {op.mod}/{op.file} hook_sdl_thunk 0x{op.rva:X}: got={actual.hex() if actual else None}"
                )
            else:
                rel = struct.unpack_from("<i", actual, 3)[0]
                got_slot = (op.rva + 7 + rel) & 0xFFFFFFFF
                if got_slot != op.expected_target:
                    errors.append(
                        f"MISMATCH {op.mod}/{op.file} hook_sdl_thunk 0x{op.rva:X}: "
                        f"exp_slot=0x{op.expected_target:X} got_slot=0x{got_slot:X}"
                    )

    # Multi-mod stack overlap & host-budget checks across all non-conflicting full stacks
    stack_summaries: list[str] = []
    for sname, smods in NON_CONFLICTING_STACKS.items():
        s_errs, counts = check_stack_overlaps_and_budget(ops, sname, smods, build_id=build_id)
        errors.extend(s_errs)
        stack_summaries.append(
            f"{sname}[call={counts['call']}/{HOST_MAX_HOOKS},jump={counts['jump']}/{HOST_MAX_HOOKS},"
            f"thunk={counts['thunk']}/{HOST_MAX_HOOKS},patch={counts['patch']}/{HOST_MAX_HOOKS},"
            f"gfx={counts['gfx_rows']}/{HOST_MAX_GRAPHICS_ROWS},ui={counts['mod_settings']}/{HOST_MAX_MOD_SETTINGS},"
            f"svc={counts['services']}/{HOST_MAX_SERVICES}]"
        )

    # Unaudited plugin collision check
    errors.extend(check_other_plugin_collisions(ops))

    # Disassembly struct-offset contract checks
    dis_errs, dis_notes = verify_disassembly_struct_contracts(pe, build_id, profiles)
    errors.extend(dis_errs)

    print(
        f"  mods={len(audited_mods(build_id))} ops={len(ops)} | {' '.join(stack_summaries)} | {'; '.join(dis_notes)}"
    )
    if errors:
        for e in errors:
            print(f"  [ERR] {e}")
        return 1
    print(f"  [PASS] Build {build_id}: verified plugins={len(audited_mods(build_id))} — 0 byte/target/thunk mismatches, 0 illegal overlaps, 0 applicable contract failures.")
    return 0


def run_self_test() -> int:
    """Offline CI self-test (no game binary required): validate all audited plugins' profile parsing, counts, overlaps, and host budgets."""
    rc = 0
    for build_id in BUILD_SHAS:
        ops, profiles, parse_errors = collect_plugin_ops(build_id)
        errs = list(parse_errors)
        for sname, smods in NON_CONFLICTING_STACKS.items():
            s_errs, _ = check_stack_overlaps_and_budget(ops, sname, smods, build_id=build_id)
            errs.extend(s_errs)
        errs.extend(check_other_plugin_collisions(ops))
        minimum = 70 if build_id in PARTIAL_PROFILES else 200
        if len(ops) < minimum:
            errs.append(f"Expected >= {minimum} ops across all {len(audited_mods(build_id))} plugins for build {build_id}, got {len(ops)}")
        expected_profiles = {
            f"kOverlay{build_id}",
            f"kGrainGpu{build_id}",
            f"kCpuSim{build_id}",
            f"kMpCap{build_id}",
            f"kMpTerrain{build_id}",
            f"kMpGhost{build_id}",
            f"kMpChainNet{build_id}",
            f"dlss:kBuild{build_id}",
            f"fsr:kBuild{build_id}",
            f"materials:kBuild{build_id}",
            f"ingame-control:kBuild{build_id}",
            f"outlines:kBuild{build_id}",
            f"resolution-picker:kBuild{build_id}",
            f"core-optimizations:kBuild{build_id}",
            f"engine-sounds:kBuild{build_id}",
            f"vehicle-framework:kBuild{build_id}",
            f"qh400-helicopter:kBuild{build_id}",
            f"heavy-shaders:kBuild{build_id}",
            f"visual-overhaul:kBuild{build_id}",
            f"flowing-water:kBuild{build_id}",
            f"vehicle-optimization:kBuild{build_id}",
            f"ridge10-glider:kBuild{build_id}",
        }
        if build_id in PARTIAL_PROFILES:
            enabled = PARTIAL_PROFILES[build_id]
            expected_profiles = {
                f"kOverlay{build_id}" if mod == "asset-overlay" else f"{mod}:kBuild{build_id}"
                for mod in enabled
            }
            if {op.mod for op in ops} != enabled:
                errs.append(f"Unexpected plugin coverage for {build_id}")
            for mod in AUDITED_MODS:
                meta = json.loads((ROOT / "mods" / mod / "mod.json").read_text(encoding="utf-8"))
                if (build_id in meta["supported_steam_builds"]) != (mod in enabled):
                    errs.append(f"Manifest and audited support disagree for {mod} on {build_id}")
        missing = sorted(expected_profiles - set(profiles.keys()))
        if missing:
            errs.append(f"Missing profiles for {build_id}: {missing}")
        vf_prof = profiles.get(f"vehicle-framework:kBuild{build_id}")
        if vf_prof:
            req_vf_fields = (
                "off_ground_width", "off_world_ground", "ground_read_cell", "ground_write_cell",
                "build_light_clusters_site", "build_light_clusters_target",
                "off_cluster_lamps", "off_lights0_cbuf",
                "off_world_trees", "off_world_species",
                "wake_tree_on_roots", "cut_tree_roots_through",
                "split_buck_log", "remove_whole_log",
                "off_world_machine_active",
                "controls_panel_site", "controls_panel_target",
                "controls_showing_begin_site", "controls_showing_end_site",
                "controls_before_filter_site", "controls_scroll_end_site",
                "controls_scroll_end_target", "controls_auto_showing_site",
                "controls_auto_showing_target", "controls_reset_confirm_site",
                "controls_reset_confirm_target",
                "world_sample_grade_area", "off_world_grade_areas",
                "off_world_grade_surfaces", "off_world_grade_revision",
                "off_world_grade_cfg", "off_world_on_grade_tol",
                "shadow_mesh_draw_target", "main_shadow_draw_site", "cab_shadow_draw_site",
                "off_vtable_get_seat_pose",
            )
            missing_vf = [f for f in req_vf_fields if int(vf_prof.get(f, 0)) == 0]  # type: ignore[arg-type]
            if missing_vf:
                errs.append(f"Missing/zero VF fields for {build_id}: {missing_vf}")
            else:
                for site_f, tgt_f in (
                    ("build_light_clusters_site", "build_light_clusters_target"),
                    ("main_shadow_draw_site", "shadow_mesh_draw_target"),
                    ("cab_shadow_draw_site", "shadow_mesh_draw_target"),
                    ("controls_panel_site", "controls_panel_target"),
                    ("controls_scroll_end_site", "controls_scroll_end_target"),
                    ("controls_auto_showing_site", "controls_auto_showing_target"),
                    ("controls_reset_confirm_site", "controls_reset_confirm_target"),
                ):
                    s_rva = int(vf_prof[site_f])  # type: ignore[arg-type]
                    t_rva = int(vf_prof[tgt_f])  # type: ignore[arg-type]
                    if not any(
                        o.mod == "vehicle-framework"
                        and o.kind == "hook_call"
                        and o.rva == s_rva
                        and o.expected_target == t_rva
                        for o in ops
                    ):
                        errs.append(
                            f"Missing VF hook_call op for {site_f} 0x{s_rva:X}->0x{t_rva:X} ({build_id})"
                        )
        vtable_pose_vals: dict[str, int] = {}
        terrain_writes_normal = int(build_id in EXPANDED_BUILDS)
        for mod_name in ("vehicle-framework", "qh400-helicopter", "ridge10-glider"):
            prof = profiles.get(f"{mod_name}:kBuild{build_id}")
            if not prof:
                continue
            if prof.get("terrain_writes_normal") != terrain_writes_normal:
                errs.append(f"Wrong terrain_writes_normal in {mod_name} ({build_id})")
            if vf_prof and any(prof.get(field) != vf_prof.get(field) for field in ("query_terrain", "query_water")):
                errs.append(f"Terrain/water sampler RVAs differ from Vehicle Framework in {mod_name} ({build_id})")
            sp_off = int(prof.get("off_vtable_get_seat_pose", 0))  # type: ignore[arg-type]
            if sp_off == 0 or (sp_off % 8) != 0 or sp_off >= 128 * 8:
                errs.append(f"Invalid/missing off_vtable_get_seat_pose=0x{sp_off:X} in {mod_name} ({build_id})")
            else:
                vtable_pose_vals[mod_name] = sp_off
        if len(set(vtable_pose_vals.values())) > 1:
            errs.append(
                f"off_vtable_get_seat_pose mismatch across rideable mods ({build_id}): "
                + ", ".join(f"{k}=0x{v:X}" for k, v in vtable_pose_vals.items())
            )
        r10_prof = profiles.get(f"ridge10-glider:kBuild{build_id}")
        if r10_prof:
            walker_input_stride = 0xE8 if build_id in ("27700264", "27634278", "27601761") else (0xE4 if build_id in EXPANDED_BUILDS else 0x68)
            if r10_prof.get("walker_input_stride") != walker_input_stride:
                errs.append(f"Expected RIDGE 10 walker_input_stride=0x{walker_input_stride:X} for {build_id}")
        for up_mod in ("dlss", "fsr"):
            up_prof = profiles.get(f"{up_mod}:kBuild{build_id}")
            if up_prof and int(up_prof.get("save_machine_settings", 0)) == 0 and build_id != "27700264":  # type: ignore[arg-type]
                errs.append(f"{up_mod}:kBuild{build_id} save_machine_settings unexpectedly 0")
        if build_id == "27535554":
            for cv_mod in ("vehicle-framework", "qh400-helicopter"):
                table = profiles.get(f"{cv_mod}:kBuild{build_id}", {})
                for field, count in (("chain_validate_sites", 10), ("chain_endpoint_offset_sites", 4)):
                    sites = table.get(field, [])
                    if not isinstance(sites, list) or len(set(sites) - {0}) != count:
                        errs.append(f"{cv_mod}:kBuild{build_id} expected {count} unique {field}")
        if build_id == "27700264":
            for cv_mod in ("vehicle-framework", "qh400-helicopter"):
                cv_prof = profiles.get(f"{cv_mod}:kBuild27700264")
                cv_sites = cv_prof.get("chain_validate_sites") if cv_prof else None
                if not isinstance(cv_sites, list) or len(cv_sites) != 12 or cv_sites != sorted(cv_sites):
                    errs.append(f"{cv_mod}:kBuild27700264 expected 12 sorted chain_validate_sites, got {cv_sites!r}")
            vf_2770 = profiles.get("vehicle-framework:kBuild27700264")
            if not vf_2770 or vf_2770.get("off_world_tool_owners_ptr") != 0x14A38 or vf_2770.get("off_world_tool_owners") != 0x4E8:
                errs.append("vehicle-framework:kBuild27700264 expected off_world_tool_owners_ptr=0x14A38, off_world_tool_owners=0x4E8")
        if r10_prof:
            sc_off = int(r10_prof.get("off_vtable_get_seat_count", 0))  # type: ignore[arg-type]
            if sc_off == 0 or (sc_off % 8) != 0 or sc_off >= 128 * 8:
                errs.append(f"Invalid/missing off_vtable_get_seat_count=0x{sc_off:X} in ridge10-glider ({build_id})")
        if errs:
            print(f"[FAIL] self-test build {build_id}:")
            for e in errs:
                print(f"  {e}")
            rc = 1
        else:
            print(f"[PASS] self-test build {build_id}: {len(ops)} ops across {len(audited_mods(build_id))} plugins parsed, 0 illegal overlaps.")
    return rc


def _release_stream_sha256(stream: BinaryIO) -> str:
    digest = hashlib.sha256()
    while chunk := stream.read(1 << 20):
        digest.update(chunk)
    return digest.hexdigest()


def _release_file_sha256(path: Path) -> str:
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"Expected a regular release input: {path.name}")
    with path.open("rb") as stream:
        return _release_stream_sha256(stream)


def _release_checksums(text: str) -> dict[str, str]:
    result: dict[str, str] = {}
    names: set[str] = set()
    for line in text.splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
        if match is None:
            raise ValueError("Malformed release checksum line")
        digest, name = match.groups()
        path = PurePosixPath(name)
        if (not path.parts or path.is_absolute() or ".." in path.parts or path.as_posix() != name
                or any(mark in name for mark in "\\:") or name.casefold() in names):
            raise ValueError(f"Unsafe or repeated release member: {name!r}")
        names.add(name.casefold())
        result[name] = digest
    if not result:
        raise ValueError("Empty release checksum list")
    return result


def _verify_release_archive(archive: zipfile.ZipFile) -> dict[str, str]:
    names: set[str] = set()
    for member in archive.infolist():
        name = member.filename
        if name.casefold() in names or member.is_dir() or stat.S_ISLNK(member.external_attr >> 16):
            raise ValueError(f"Unexpected release archive member: {name!r}")
        names.add(name.casefold())
    checksums = _release_checksums(archive.read("SHA256SUMS").decode("utf-8"))
    if {name.casefold() for name in checksums} != names - {"sha256sums"}:
        raise ValueError("Release archive members and checksum entries differ")
    for name, digest in checksums.items():
        with archive.open(name) as stream:
            if _release_stream_sha256(stream) != digest:
                raise ValueError(f"Release member checksum mismatch: {name}")
    return checksums


def _verify_catalog_sources(release_tag: str, expected_revision: str | None, *, candidate: bool = False) -> str:
    def git(*args: str) -> str:
        result = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, check=True)
        return result.stdout.decode("utf-8")

    if candidate:
        revision = git("rev-parse", "--verify", "HEAD^{commit}").strip()
        if not expected_revision or expected_revision != revision:
            raise ValueError("A pre-tag catalog needs the full current --source-revision")
        if git("tag", "--list", release_tag).strip():
            raise ValueError("A local release tag exists. Verify the tagged source instead.")
    else:
        revision = git("rev-parse", "--verify", f"refs/tags/{release_tag}^{{commit}}").strip()
    if expected_revision is not None and not revision.startswith(expected_revision):
        raise ValueError(f"The local {release_tag} tag differs from the supplied source revision")
    tracked = git("diff", "--name-only", "-z", revision, "--", "host", "mods", "sdk")
    untracked = git("ls-files", "--others", "--exclude-standard", "-z", "--", "host", "mods", "sdk")
    for name in (tracked + untracked).split("\0"):
        parts = PurePosixPath(name).parts
        test_only = parts[:2] == ("host", "tests") or len(parts) >= 4 and parts[0] == "mods" and parts[2] == "tests"
        if name and not test_only:
            raise ValueError(f"Native release source differs from {release_tag}: {name}")
    return revision


def _release_dlls(dist: Path, release_tag: str, revision: str) -> dict[str, str]:
    """Bind each compiled identity to audited source and checksummed release bytes."""
    receipt = dist / "SHA256SUMS"
    if receipt.is_symlink() or not receipt.is_file():
        raise ValueError("Expected a regular release SHA256SUMS receipt")
    checksums = _release_checksums(receipt.read_text(encoding="utf-8"))
    mod_dlls: dict[str, tuple[str, str]] = {}
    host_hashes: dict[str, str] = {}
    bundles: dict[str, dict[str, str]] = {}
    catalogs: list[set[tuple[str, str]]] = []
    verified_runtime = False
    release = release_tag[1:]
    for name, digest in checksums.items():
        if len(PurePosixPath(name).parts) != 1:
            raise ValueError(f"Expected a file in the release dist directory: {name}")
        path = dist / name
        if _release_file_sha256(path) != digest:
            raise ValueError(f"Release asset checksum mismatch: {name}")
        if path.suffix != ".zip":
            continue
        with zipfile.ZipFile(path) as archive:
            members = _verify_release_archive(archive)
            host_digest = members.get("runtime/version.dll")
            if host_digest is not None:
                host_hashes[name] = host_digest
                if "loader/first-party-dlls.sha256" in members:
                    lines = archive.read("loader/first-party-dlls.sha256").decode("ascii").splitlines()
                    if any(not re.fullmatch(r"[0-9a-f]{64}  [^/\\]+\.dll", line) for line in lines):
                        raise ValueError(f"Invalid DLL pin in {name}")
                    catalogs.append({tuple(line.split("  ", 1)) for line in lines})
                if name.startswith(f"dirt-town-all-mods-bundle-{release}-b"):
                    bundles[name] = members
                elif name.startswith(f"dirt-town-native-mod-loader-runtime-{release}-b"):
                    readme = archive.read("README.md").decode("utf-8")
                    if f"/tree/{revision}/host)" not in readme:
                        raise ValueError(f"Runtime Only does not identify the audited host source: {name}")
                    verified_runtime = True
            if "mod.json" not in members:
                continue
            manifest = json.loads(archive.read("mod.json"))
            if not isinstance(manifest, dict):
                raise ValueError(f"Invalid standalone release manifest in {name}")
            mod_id = manifest.get("id")
            if mod_id in HELD_RELEASE_MOD_IDS:
                raise ValueError(f"Release packaging is held for {mod_id}: {name}")
            if mod_id not in AUDITED_MODS:
                continue
            if mod_id in mod_dlls:
                raise ValueError(f"Multiple release packages claim audited mod {mod_id}")
            plugin = manifest.get("plugin")
            dll_name = plugin.get("dll") if isinstance(plugin, dict) else None
            if not isinstance(dll_name, str) or dll_name not in members or not dll_name.lower().endswith(".dll"):
                raise ValueError(f"Missing checksummed plugin DLL in {name}")
            mod_root = ROOT / "mods" / mod_id
            shader_source_suffixes = {".hlsl", ".hlsli"}
            shader_sources = [
                src for folder in mod_root.glob("shaders*") if folder.is_dir()
                for src in folder.rglob("*") if src.is_file() and src.suffix.lower() in shader_source_suffixes
            ]
            native_sources = [src for src in (mod_root / "src").rglob("*") if src.is_file()]
            sources = {
                src.relative_to(mod_root).as_posix(): _release_file_sha256(src)
                for src in (*native_sources, *shader_sources)
            }
            archived_sources = {
                member: digest for member, digest in members.items()
                if member.startswith("src/")
                or member.startswith("shaders") and PurePosixPath(member).suffix.lower() in shader_source_suffixes
            }
            if not native_sources or archived_sources != sources:
                raise ValueError(f"Packaged native sources differ from audited sources: {mod_id}")
            mod_dlls[mod_id] = dll_name, members[dll_name]

    required_mods = set(AUDITED_MODS) - HELD_RELEASE_MOD_IDS
    if set(mod_dlls) != required_mods:
        raise ValueError("Missing standalone release ZIPs for: " + ", ".join(sorted(required_mods - mod_dlls.keys())))
    if (not verified_runtime or len(set(host_hashes.values())) != 1
            or {name.endswith("-windows-x64.zip") for name in bundles} != {False, True}):
        raise ValueError("Expected matching release host bytes in Runtime Only and both All-in-One bundles")
    host_digest = next(iter(host_hashes.values()))
    if not catalogs or any(catalog != catalogs[0] for catalog in catalogs):
        raise ValueError("Release packages do not share a consistent first-party DLL pin catalog")
    release_pins = {(digest, name) for name, digest in mod_dlls.values()}
    release_pins.add((host_digest, "version.dll"))
    if not release_pins <= catalogs[0]:
        raise ValueError("A release DLL digest is absent from the release's first-party pins")
    for name, members in bundles.items():
        bundle_ids = {PurePosixPath(member).parts[1] for member in members
                      if re.fullmatch(r"mods/[^/]+/mod\.json", member)}
        if not bundle_ids or not bundle_ids <= mod_dlls.keys():
            raise ValueError(f"Bundle has missing or unaudited mod manifests: {name}")
        for mod_id in bundle_ids:
            dll_name, digest = mod_dlls[mod_id]
            if members.get(f"mods/{mod_id}/{dll_name}") != digest:
                raise ValueError(f"Bundled {mod_id} DLL differs from the standalone release package: {name}")
    return {"<host>": host_digest, **{mod_id: digest for mod_id, (_, digest) in mod_dlls.items()}}


def _hook_signature(op: HookOp) -> str | None:
    if op.kind in ("hook_call", "hook_sdl_thunk") and op.expected_target is not None:
        return hashlib.sha256(struct.pack("<I", op.expected_target)).hexdigest()
    if (op.kind == "patch_bytes" and op.expected_bytes is not None and op.replacement_bytes is not None
            and len(op.expected_bytes) == len(op.replacement_bytes) == op.length):
        return hashlib.sha256(op.expected_bytes + op.replacement_bytes).hexdigest()
    return None


def host_call_roles(build_id: str) -> dict[str, list]:
    calls = host_hook_ops(build_id)
    roles = {op.detail: [op.rva, _hook_signature(op)] for op in calls}
    if (not roles or len(roles) != len(calls) or len({op.rva for op in calls}) != len(calls)
            or any(not op.detail or op.kind != "hook_call" or op.expected_target is None for op in calls)):
        raise ValueError(f"Missing or ambiguous host call identity on {build_id}")
    return roles


def _load_carry_forward_catalog(path: Path) -> dict[str, dict[str, object]]:
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"Expected a regular prior hook catalog: {path}")
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict) or data.get("schema") != 1 or not isinstance(data.get("builds"), dict):
        raise ValueError("Prior hook catalog must be a schema 1 object with a builds mapping")
    builds = data["builds"]
    for digest, entry in builds.items():
        if not isinstance(digest, str) or not isinstance(entry, dict):
            raise ValueError("Prior hook catalog contains a malformed build entry")
        if digest not in SHA_TO_BUILD:
            raise ValueError(f"Prior hook catalog contains an unknown build digest: {digest}")
        if entry.get("build_id") != SHA_TO_BUILD[digest]:
            raise ValueError(
                f"Prior hook catalog build_id mismatch for {digest}: "
                f"expected {SHA_TO_BUILD[digest]}, got {entry.get('build_id')!r}"
            )
    return builds


def _catalog_build_dlls(build_id: str, dlls: dict[str, str]) -> dict[str, str]:
    if build_id not in PARTIAL_PROFILES:
        return dict(sorted(dlls.items()))
    allowed = {"<host>", *(set(PARTIAL_PROFILES[build_id]) - HELD_RELEASE_MOD_IDS)}
    return {mod_id: digest for mod_id, digest in sorted(dlls.items()) if mod_id in allowed}


def _collect_build_catalog_sites(
    build_id: str,
    dlls: dict[str, str],
) -> tuple[dict[str, list], dict[str, list[list]]]:
    ops, _, errors = collect_plugin_ops(build_id)
    if errors:
        raise ValueError(f"Native profile collection failed for {build_id}")
    build_dlls = _catalog_build_dlls(build_id, dlls)
    sites: dict[str, set[tuple[int, int, str, str | None]]] = {mod_id: set() for mod_id in build_dlls}
    for op in (*ops, *host_hook_ops(build_id)):
        if op.mod in HELD_RELEASE_MOD_IDS:
            continue
        if op.kind not in _NON_CODE_OP_KINDS:
            sites[op.mod].add((op.rva, op.length, op.kind, _hook_signature(op)))
    normalized_sites = {
        mod_id: [list(item) for item in sorted(sites[mod_id], key=lambda item: (*item[:3], item[3] or ""))]
        for mod_id in sorted(build_dlls)
    }
    return host_call_roles(build_id), normalized_sites


def write_hook_catalog(output: Path, release_tag: str, release_dist: Path, executables: list[Path],
                       expected_revision: str | None = None,
                       carry_forward_catalog: Path | None = None, *, candidate: bool = False) -> None:
    if not re.fullmatch(r"v\d+\.\d+\.\d+(?:-rc\d+)?", release_tag):
        raise ValueError("Expected a Git release tag such as v0.6.8")
    if expected_revision is not None and not re.fullmatch(r"[0-9a-f]{7,40}", expected_revision):
        raise ValueError("Expected a hexadecimal source revision")
    revision = _verify_catalog_sources(release_tag, expected_revision, candidate=candidate)
    if not executables:
        raise ValueError("Expected at least one exact stock executable for verification")
    pinned: dict[str, Path] = {}
    for executable in executables:
        digest = _release_file_sha256(executable)
        if digest not in SHA_TO_BUILD or digest in pinned:
            raise ValueError("Expected one exact stock executable for each supported build")
        pinned[digest] = executable
    prior_builds: dict[str, dict[str, object]] | None = None
    if carry_forward_catalog is None:
        if set(pinned) != set(SHA_TO_BUILD):
            raise ValueError("Expected one exact stock executable for each supported build")
    else:
        prior_builds = _load_carry_forward_catalog(carry_forward_catalog)
    dlls = _release_dlls(release_dist, release_tag, revision)

    builds = {}
    verified_count = 0
    carried_count = 0
    for digest, build_id in sorted(SHA_TO_BUILD.items()):
        build_dlls = _catalog_build_dlls(build_id, dlls)
        if digest in pinned:
            if verify_exe(pinned[digest], forced_build=build_id) != 0:
                raise ValueError(f"Stock executable verification failed for {build_id}")
            roles, normalized_sites = _collect_build_catalog_sites(build_id, build_dlls)
            verified_count += 1
        else:
            assert prior_builds is not None
            prior_entry = prior_builds.get(digest)
            if prior_entry is None or prior_entry.get("build_id") != build_id:
                raise ValueError(f"Missing prior catalog entry for build {build_id} ({digest})")
            roles, normalized_sites = _collect_build_catalog_sites(build_id, build_dlls)
            prior_roles = prior_entry.get("host_call_roles")
            if (not isinstance(prior_roles, dict)
                    or json.dumps(prior_roles, sort_keys=True) != json.dumps(roles, sort_keys=True)):
                raise ValueError(f"Prior catalog host_call_roles mismatch for build {build_id}")
            prior_mods = prior_entry.get("mods")
            if not isinstance(prior_mods, dict) or set(prior_mods) != set(build_dlls):
                raise ValueError(f"Prior catalog mod set mismatch for build {build_id}")
            for mod_id in sorted(build_dlls):
                prior_mod = prior_mods[mod_id]
                if not isinstance(prior_mod, dict):
                    raise ValueError(f"Prior catalog mod entry malformed for {mod_id} on build {build_id}")
                prior_sites = prior_mod.get("sites")
                if (not isinstance(prior_sites, list)
                        or json.dumps(prior_sites, sort_keys=True)
                        != json.dumps(normalized_sites[mod_id], sort_keys=True)):
                    raise ValueError(f"Prior catalog sites mismatch for {mod_id} on build {build_id}")
            carried_count += 1
        builds[digest] = {
            "build_id": build_id,
            "host_call_roles": roles,
            "mods": {
                mod_id: {
                    "dll_sha256": dll,
                    "sites": normalized_sites[mod_id],
                }
                for mod_id, dll in sorted(build_dlls.items())
            },
        }

    catalog = {"schema": 1, "release": release_tag, "builds": builds}
    with tempfile.TemporaryDirectory(prefix=".hook-catalog-", dir=output.parent) as directory:
        temporary = Path(directory) / output.name
        with temporary.open("w", encoding="utf-8", newline="\n") as stream:
            json.dump(catalog, stream, indent=2)
            stream.write("\n")
        temporary.replace(output)
    if carry_forward_catalog is None:
        print(f"Wrote hook catalog for {release_tag} ({revision[:12]}), {len(builds)} builds and {len(dlls)} DLLs.")
    else:
        print(
            f"Wrote hook catalog for {release_tag} ({revision[:12]}), {len(builds)} builds "
            f"({verified_count} freshly exe-verified, {carried_count} exact-site carried forward) and {len(dlls)} DLLs."
        )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, action="append", help="Path to local dirttown.exe (repeatable)")
    parser.add_argument("--build", choices=sorted(BUILD_SHAS), help="Optional expected build ID")
    parser.add_argument("--allow-partial-sha", action="store_true", help="Allow testing non-stock binary against --build")
    parser.add_argument("--self-test", action="store_true", help="Run offline source/profile self-test (no game binary)")
    parser.add_argument("--write-hook-catalog", type=Path, help="Write a verified release hook catalog")
    parser.add_argument("--release-tag", help="Local Git tag for the catalog's release")
    parser.add_argument("--release-dist", type=Path, help="Checksummed release ZIP directory")
    parser.add_argument("--source-revision", help="Expected source revision of the release")
    parser.add_argument("--candidate", action="store_true",
                        help="Before tagging, bind the candidate to a full HEAD revision and its checksummed packages")
    parser.add_argument(
        "--carry-forward-catalog",
        type=Path,
        help="Prior verified hook catalog for supported builds without a local --exe",
    )
    args = parser.parse_args(argv)

    if args.write_hook_catalog is not None:
        if (args.self_test or args.allow_partial_sha or args.build or not args.release_tag
                or args.release_dist is None or not args.exe):
            parser.error("Catalog generation needs --release-tag, --release-dist and one --exe per stock build")
        try:
            write_hook_catalog(
                args.write_hook_catalog,
                args.release_tag,
                args.release_dist,
                args.exe,
                args.source_revision,
                args.carry_forward_catalog, candidate=args.candidate,
            )
        except (KeyError, OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
            print(f"[FAIL] Hook catalog: {error}", file=sys.stderr)
            return 1
        return 0
    if (args.candidate or args.release_tag or args.release_dist is not None or args.source_revision
            or args.carry_forward_catalog is not None):
        parser.error("Release arguments require --write-hook-catalog")
    if args.self_test:
        return run_self_test()
    if not args.exe:
        parser.error("Provide --exe <dirttown.exe> or --self-test")

    rc = 0
    for exe in args.exe:
        rc |= verify_exe(exe.expanduser().resolve(), args.build, args.allow_partial_sha)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
