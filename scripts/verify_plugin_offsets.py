#!/usr/bin/env python3
"""Offline PE, hook/patch byte, collision, and struct-offset verifier for Dirt Town plugins.

Clean-room developer tool: parses dual-build (27184849 & 27140130) C++ profile structs and
hook/patch call sites directly from plugin sources, verifies every byte, rel32 target, hook
budget, overlap boundary, and critical struct-offset disassembly contract against a local
dirttown.exe binary.

Usage:
  python3 scripts/verify_plugin_offsets.py --self-test
  python3 scripts/verify_plugin_offsets.py --exe /path/to/dirttown.exe
  python3 scripts/verify_plugin_offsets.py --exe /path/to/dirttown.exe --build 27184849 --allow-partial-sha
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]

BUILD_SHAS: dict[str, str] = {
    "27184849": "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140",
    "27140130": "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee",
}
SHA_TO_BUILD: dict[str, str] = {v: k for k, v in BUILD_SHAS.items()}

HOST_MAX_HOOKS = 128

HOST_GRAPHICS_HOOKS: dict[str, tuple[int, int]] = {
    "27184849": (0x12D99E7, 0x130A2A0),
    "27140130": (0x12675AE, 0x1297860),
}

AUDITED_MODS: tuple[str, ...] = (
    "core-optimizations",
    "multiplayer-optimizations",
)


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
    if "+" in e:
        return sum(_eval_int(p, scalars) for p in e.split("+"))
    m_sizeof = re.match(r"^sizeof\s*\(\s*([\w.->]+)\s*\)$", e)
    if m_sizeof:
        raise KeyError(f"sizeof:{m_sizeof.group(1)}")
    e_num = re.sub(r"[uUlL]+$", "", e)
    return int(e_num, 0)


def _parse_profile_structs(clean: str, scalars: dict[str, int]) -> dict[str, dict[str, object]]:
    """Parse `struct FooProfile { ... };` and `constexpr FooProfile kFoo27184849 = { ... };`."""
    struct_fields: dict[str, list[tuple[str, str, int | None]]] = {}
    for sm in re.finditer(r"struct\s+(\w+Profile)\s*\{", clean):
        sname = sm.group(1)
        body, _ = _extract_balanced(clean, sm.end() - 1, "{", "}")
        fields: list[tuple[str, str, int | None]] = []
        for stmt in body.split(";"):
            stmt = stmt.strip()
            if not stmt:
                continue
            fm = re.match(r"^(uint32_t|size_t|uint8_t)\s+(\w+)(?:\[(\d+)\])?$", stmt)
            if fm:
                ftype, fname, arr_n = fm.group(1), fm.group(2), fm.group(3)
                fields.append((ftype, fname, int(arr_n) if arr_n else None))
        struct_fields[sname] = fields

    profiles: dict[str, dict[str, object]] = {}
    for vm in re.finditer(r"constexpr\s+(\w+Profile)\s+(\w+)\s*=\s*\{", clean):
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
    for m in re.finditer(r"constexpr\s+uint8_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
        vals = [_eval_int(x, scalars) for x in m.group(2).split(",") if x.strip()]
        byte_arrays[m.group(1)] = bytes(vals)
    for m in re.finditer(r"constexpr\s+uint32_t\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]+)\}\s*;", clean):
        vals = [_eval_int(x, scalars) for x in m.group(2).split(",") if x.strip()]
        u32_arrays[m.group(1)] = vals
    profiles = _parse_profile_structs(clean, scalars)
    return scalars, byte_arrays, u32_arrays, profiles


@dataclass(frozen=True)
class HookOp:
    mod: str
    file: str
    kind: str  # patch_bytes, hook_jump, hook_call
    rva: int
    length: int
    expected_bytes: bytes | None = None
    expected_target: int | None = None
    detail: str = ""


def collect_plugin_ops(build_id: str) -> tuple[list[HookOp], dict[str, dict[str, object]], list[str]]:
    """Collect every expanded hook/patch operation for `build_id` from audited plugins."""
    ops: list[HookOp] = []
    all_profiles: dict[str, dict[str, object]] = {}
    parse_errors: list[str] = []

    shared_scalars: dict[str, int] = {}
    for mod in AUDITED_MODS:
        for hp in sorted((ROOT / "mods" / mod / "src").glob("*.h")):
            clean = _strip_comments(hp.read_text(encoding="utf-8"))
            sc, _, _, _ = _parse_file_consts(clean, shared_scalars)
            shared_scalars.update(sc)

    for mod in AUDITED_MODS:
        for cp in sorted((ROOT / "mods" / mod / "src").glob("*.cpp")):
            fname = cp.name
            clean = _strip_comments(cp.read_text(encoding="utf-8"))
            scalars, byte_arrays, u32_arrays, profiles = _parse_file_consts(clean, shared_scalars)
            all_profiles.update(profiles)

            # Select active profile for this build (if file defines a *27184849 / *27140130 profile)
            active_prof: dict[str, object] = {}
            for pname, pval in profiles.items():
                if pname.endswith(build_id):
                    active_prof = pval
                    break

            # Detect local profile reference variables (`p.` or `g_gpu_prof->`)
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
                elif arr_expr.startswith(("p.", "g_gpu_prof->", "g_chain_net_prof->")):
                    field = arr_expr.split(".")[-1].split("->")[-1]
                    if field in active_prof and isinstance(active_prof[field], list):
                        arr_vals = active_prof[field]  # type: ignore[assignment]
                if arr_vals is not None:
                    loop_var_arrays[(lm.start(), end_idx)] = (var, arr_vals)

            def resolve_scalar(expr: str) -> int:
                e = expr.strip()
                if e.startswith(("p.", "g_gpu_prof->", "g_chain_net_prof->")):
                    field = e.split(".")[-1].split("->")[-1]
                    val = active_prof[field]
                    assert isinstance(val, int)
                    return val
                return _eval_int(e, scalars)

            def resolve_bytes(expr: str) -> bytes:
                e = expr.strip()
                if e.startswith(("p.", "g_gpu_prof->", "g_chain_net_prof->")):
                    field = e.split(".")[-1].split("->")[-1]
                    val = active_prof[field]
                    assert isinstance(val, bytes)
                    return val
                return byte_arrays[e]

            def resolve_rvas(expr: str, pos: int) -> list[int]:
                e = expr.strip()
                # Handle p.arr[0] (literal index) vs p.arr[i] (loop variable)
                idx_m = re.match(r"^([\w.>-]+)\s*\[\s*(\w+)\s*\]$", e)
                if idx_m:
                    base, idx_tok = idx_m.group(1), idx_m.group(2)
                    arr_vals: list[int] | None = None
                    if base in u32_arrays:
                        arr_vals = u32_arrays[base]
                    elif base.startswith(("p.", "g_gpu_prof->", "g_chain_net_prof->")):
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

            for m in re.finditer(r"api->(patch_bytes|hook_jump|hook_call)\s*\(", clean):
                kind = m.group(1)
                argstr, _ = _extract_balanced(clean, m.end() - 1, "(", ")")
                args = _split_top_level(argstr)
                try:
                    if kind == "patch_bytes":
                        rva_expr, exp_expr, _rep_expr, len_expr = args
                        exp_b = resolve_bytes(exp_expr)
                        try:
                            n = resolve_scalar(len_expr)
                        except KeyError:
                            n = len(exp_b)
                        exp_b = exp_b[:n]
                        for rva in resolve_rvas(rva_expr, m.start()):
                            ops.append(HookOp(mod, fname, kind, rva, len(exp_b), expected_bytes=exp_b, detail=exp_expr))
                    elif kind == "hook_jump":
                        rva_expr, exp_expr, len_expr, _rep_expr, _cont_expr = args
                        exp_b = resolve_bytes(exp_expr)
                        try:
                            n = resolve_scalar(len_expr)
                        except KeyError:
                            n = len(exp_b)
                        exp_b = exp_b[:n]
                        for rva in resolve_rvas(rva_expr, m.start()):
                            ops.append(HookOp(mod, fname, kind, rva, len(exp_b), expected_bytes=exp_b, detail=exp_expr))
                    elif kind == "hook_call":
                        call_expr, target_expr, _rep_expr, _orig_expr = args
                        tgt = resolve_scalar(target_expr)
                        for rva in resolve_rvas(call_expr, m.start()):
                            ops.append(HookOp(mod, fname, kind, rva, 5, expected_target=tgt, detail=f"->0x{tgt:X}"))
                except Exception as exc:
                    parse_errors.append(f"{mod}/{fname} {kind}({argstr[:80]}): {exc}")

    return ops, all_profiles, parse_errors


def check_other_plugin_collisions(ops: list[HookOp]) -> list[str]:
    """Ensure zero byte-range collisions with all sibling plugins under mods/."""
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
        other_rvas[entry.name] = rset

    collisions: list[str] = []
    for op in ops:
        r0, r1 = op.rva, op.rva + op.length
        for mod_name, rset in other_rvas.items():
            for rv in rset:
                if r0 <= rv < r1:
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
        return [], ["llvm-objdump/objdump not found; skipped disassembly struct-offset audit"]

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

    cpu = profiles[f"kCpuSim{build_id}"]
    terr = profiles[f"kMpTerrain{build_id}"]
    cap = profiles[f"kMpCap{build_id}"]
    ghost = profiles[f"kMpGhost{build_id}"]
    chain = profiles[f"kMpChainNet{build_id}"]
    gpu = profiles[f"kGrainGpu{build_id}"]

    def expect_dis(label: str, rva: int, length: int, checks: list[tuple[str, str]]) -> None:
        text = dis(rva, length)
        missing = [desc for desc, pat in checks if not re.search(pat, text, re.I)]
        if missing:
            errors.append(f"DISASM CONTRACT FAIL {label} @ 0x{rva:X}: missing {missing}")
        else:
            passed.append(label)

    # 1. Ground::terrain_revision offset inside Ground::flushBlock (caught 0x928 -> 0x940 drift!)
    rev_off = int(cpu["off_ground_terrain_revision"])  # type: ignore[arg-type]
    expect_dis(
        f"Ground::flushBlock terrain_revision=+0x{rev_off:X}",
        int(cpu["ground_flush_block"]),  # type: ignore[arg-type]
        0x360,
        [(f"terrain_revision 0x{rev_off:x}", rf"0x{rev_off:x}\(")],
    )

    # 2. World->ground and World->floorHeights inside World::readSurfaceHeight & World::ridgeFactor
    wg = int(cpu["off_world_ground"])  # type: ignore[arg-type]
    wf = int(cpu["off_world_floor_heights"])  # type: ignore[arg-type]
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
    p0c_checks = [
        (f"cells +0x{p0c_cells:x}", rf"0x{p0c_cells:x}\(%r12\)"),
        (f"floats +0x{p0c_floats:x}", rf"0x{p0c_floats:x}\(%r12\)"),
        (f"subvecs +0x{p0c_subvecs:x}", rf"0x{p0c_subvecs:x}\(%r12\)"),
        (f"trailing +0x{p0c_trail:x}", rf"0x{p0c_trail:x}\(%r12\)"),
    ]
    if int(terr["pkt0c_hdr_bytes"]) == 17:  # type: ignore[arg-type]
        p0c_checks.append(("extra u32 header field +0x10", r"leaq\s+0x10\(%r12\)"))
    expect_dis(
        f"SerializePkt0C hdr={terr['pkt0c_hdr_bytes']}B cells=+0x{p0c_cells:X} trail=+0x{p0c_trail:X}",
        int(terr["serialize_pkt0c"]),  # type: ignore[arg-type]
        0x2B0,
        p0c_checks,
    )

    # 4. World->terrain_enq / water_enq in EnqueueWholeBlockDedup
    we_w = int(terr["off_world_water_enq"])  # type: ignore[arg-type]
    expect_dis(
        f"EnqueueWholeBlockDedup water_enq=+0x{we_w:X}",
        int(terr["enqueue_whole_block_dedup"]),  # type: ignore[arg-type]
        0x280,
        [(f"world->water_enq 0x{we_w:x}", rf"0x{we_w:x}\("), ("uset +0x290", r"0x290\("), ("queue +0x130", r"0x130\(")],
    )

    # 5. ChainApplyLinePull world_tick + 0x294 sender_slot + 0x29c pull_tick + 0x5a max_age
    wt = int(chain["off_world_tick"])  # type: ignore[arg-type]
    expect_dis(
        f"ChainApplyLinePull world_tick=+0x{wt:X} max_age=0x5A",
        int(chain["line_pull_owner_site"]) - 0x90,  # type: ignore[operator]
        0x140,
        [
            (f"world->tick 0x{wt:x}", rf"0x{wt:x}\("),
            ("sender_slot +0x294", r"0x294\("),
            ("pull_tick +0x29c", r"0x29c\("),
            ("max_age 0x5a", r"\$0x5a"),
        ],
    )

    # 6. GrainSystem offsets in WaitReadback & HullDedup
    expect_dis(
        "GrainSystem WaitReadback +0x228/+0x4C8/+0xC60/+0xC65",
        int(gpu["wait_readback"]),  # type: ignore[arg-type]
        0x400,
        [("fence +0x228", r"0x228\("), ("cpu_grains +0x4c8", r"0x4c8\("), ("hwm +0xc60", r"0xc60\("), ("mirror +0xc65", r"0xc65\(")],
    )

    # 7. RebuildRosterTrees local_slot & 0x78 entry stride
    ls = int(cap["off_world_local_slot"])  # type: ignore[arg-type]
    expect_dis(
        f"RebuildRosterTrees local_slot=+0x{ls:X}",
        int(cap["rebuild_roster_trees"]),  # type: ignore[arg-type]
        0x350,
        [(f"local_slot 0x{ls:x}", rf"0x{ls:x}\("), ("stride 0x78", r"\$0x78"), ("src_root +0x58", r"0x58\(")],
    )

    # 8. sim_hz float == 60.0f
    hz_bytes = pe.read_rva(int(ghost["sim_hz_float"]), 4)  # type: ignore[arg-type]
    if hz_bytes is None or struct.unpack("<f", hz_bytes)[0] != 60.0:
        errors.append(f"sim_hz_float @ 0x{ghost['sim_hz_float']:X} != 60.0f")
    else:
        passed.append("sim_hz_float==60.0f")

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

    # Check host Graphics-row tail hook
    g_call, g_tgt = HOST_GRAPHICS_HOOKS[build_id]
    g_bytes = pe.read_rva(g_call, 5)
    if g_bytes is None or g_bytes[0] not in (0xE8, 0xE9):
        errors.append(f"HOST graphics tail hook @ 0x{g_call:X}: bad opcode {g_bytes.hex() if g_bytes else None}")
    else:
        rel = struct.unpack_from("<i", g_bytes, 1)[0]
        got = (g_call + 5 + rel) & 0xFFFFFFFF
        if got != g_tgt:
            errors.append(f"HOST graphics tail hook @ 0x{g_call:X}: expected 0x{g_tgt:X} got 0x{got:X}")

    # Verify every hook/patch op against PE bytes
    for op in ops:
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

    # Internal overlap check
    sorted_ops = sorted(ops, key=lambda o: (o.rva, o.length))
    for a, b in zip(sorted_ops, sorted_ops[1:]):
        if a.rva + a.length > b.rva:
            errors.append(
                f"OVERLAP {a.mod}/{a.file} [0x{a.rva:X}..0x{a.rva+a.length:X}) vs "
                f"{b.mod}/{b.file} [0x{b.rva:X}..0x{b.rva+b.length:X})"
            )

    # Cross-plugin collision check
    errors.extend(check_other_plugin_collisions(ops))

    # Host hook limit check
    n_call = sum(1 for o in ops if o.kind == "hook_call")
    n_jump = sum(1 for o in ops if o.kind == "hook_jump")
    n_patch = sum(1 for o in ops if o.kind == "patch_bytes")
    if n_call > HOST_MAX_HOOKS:
        errors.append(f"hook_call count {n_call} exceeds host cap {HOST_MAX_HOOKS}")
    if n_jump > HOST_MAX_HOOKS:
        errors.append(f"hook_jump count {n_jump} exceeds host cap {HOST_MAX_HOOKS}")

    # Disassembly struct-offset contract checks
    dis_errs, dis_notes = verify_disassembly_struct_contracts(pe, build_id, profiles)
    errors.extend(dis_errs)

    print(
        f"  ops={len(ops)} (hook_call={n_call}/{HOST_MAX_HOOKS}, hook_jump={n_jump}/{HOST_MAX_HOOKS}, "
        f"patch_bytes={n_patch}) | {'; '.join(dis_notes)}"
    )
    if errors:
        for e in errors:
            print(f"  [ERR] {e}")
        return 1
    print(f"  [PASS] Build {build_id}: 0 byte/target mismatches, 0 overlaps, 0 cross-mod collisions, 0 struct-offset drifts.")
    return 0


def run_self_test() -> int:
    """Offline CI self-test (no game binary required): validate profile parsing, counts, overlaps, and collisions."""
    rc = 0
    for build_id in ("27184849", "27140130"):
        ops, profiles, parse_errors = collect_plugin_ops(build_id)
        errs = list(parse_errors)
        sorted_ops = sorted(ops, key=lambda o: (o.rva, o.length))
        for a, b in zip(sorted_ops, sorted_ops[1:]):
            if a.rva + a.length > b.rva:
                errs.append(f"OVERLAP {a.mod}/{a.file} 0x{a.rva:X} vs {b.mod}/{b.file} 0x{b.rva:X}")
        errs.extend(check_other_plugin_collisions(ops))
        if len(ops) < 100:
            errs.append(f"Expected >= 100 ops for build {build_id}, got {len(ops)}")
        expected_profiles = {
            f"kGrainGpu{build_id}",
            f"kCpuSim{build_id}",
            f"kMpCap{build_id}",
            f"kMpTerrain{build_id}",
            f"kMpGhost{build_id}",
            f"kMpChainNet{build_id}",
        }
        missing = sorted(expected_profiles - set(profiles.keys()))
        if missing:
            errs.append(f"Missing profiles for {build_id}: {missing}")
        if errs:
            print(f"[FAIL] self-test build {build_id}:")
            for e in errs:
                print(f"  {e}")
            rc = 1
        else:
            print(f"[PASS] self-test build {build_id}: {len(ops)} ops parsed, 0 overlaps, 0 cross-mod collisions.")
    return rc


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, action="append", help="Path to local dirttown.exe (repeatable)")
    parser.add_argument("--build", choices=sorted(BUILD_SHAS), help="Optional expected build ID")
    parser.add_argument("--allow-partial-sha", action="store_true", help="Allow testing non-stock binary against --build")
    parser.add_argument("--self-test", action="store_true", help="Run offline source/profile self-test (no game binary)")
    args = parser.parse_args(argv)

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
