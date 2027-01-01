"""Unit tests for scripts/port_staging_build.py using synthetic PE64 binaries and mock shader manifests."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

import port_staging_build as psb  # noqa: E402
import verify_plugin_offsets as vpo  # noqa: E402


def _align(val: int, boundary: int) -> int:
    return (val + boundary - 1) & ~(boundary - 1)


def _pack_rel32(site_rva: int, insn_len: int, target_rva: int) -> bytes:
    rel = target_rva - (site_rva + insn_len)
    return struct.pack("<i", rel)


def _build_idata_section(
    idata_rva: int,
    imports: list[tuple[str, list[str]]],
) -> tuple[bytes, dict[str, int]]:
    """Build a valid PE32+ `.idata` section with descriptors, ILT, IAT, and name tables."""
    if not imports:
        return b"", {}

    desc_size = (len(imports) + 1) * 20
    cursor = _align(desc_size, 8)
    ilt_rvas: list[int] = []
    iat_rvas: list[int] = []
    dll_name_rvas: list[int] = []
    hint_name_rvas: list[list[int]] = []

    for _dll, funcs in imports:
        ilt_rvas.append(idata_rva + cursor)
        cursor += (len(funcs) + 1) * 8
        iat_rvas.append(idata_rva + cursor)
        cursor += (len(funcs) + 1) * 8

    for dll, _funcs in imports:
        dll_name_rvas.append(idata_rva + cursor)
        cursor += len(dll.encode("ascii")) + 1
        cursor = _align(cursor, 2)

    for _dll, funcs in imports:
        f_rvas: list[int] = []
        for fn in funcs:
            f_rvas.append(idata_rva + cursor)
            cursor += 2 + len(fn.encode("ascii")) + 1
            cursor = _align(cursor, 2)
        hint_name_rvas.append(f_rvas)

    buf = bytearray(_align(cursor, 16))
    sym_to_iat: dict[str, int] = {}

    for i, (dll, funcs) in enumerate(imports):
        struct.pack_into(
            "<IIIII",
            buf,
            i * 20,
            ilt_rvas[i],
            0,
            0,
            dll_name_rvas[i],
            iat_rvas[i],
        )
        dll_off = dll_name_rvas[i] - idata_rva
        dll_b = dll.encode("ascii") + b"\x00"
        buf[dll_off : dll_off + len(dll_b)] = dll_b

        for j, fn in enumerate(funcs):
            hn_rva = hint_name_rvas[i][j]
            struct.pack_into("<Q", buf, (ilt_rvas[i] - idata_rva) + j * 8, hn_rva)
            struct.pack_into("<Q", buf, (iat_rvas[i] - idata_rva) + j * 8, hn_rva)
            hn_off = hn_rva - idata_rva
            fn_b = fn.encode("ascii") + b"\x00"
            struct.pack_into("<H", buf, hn_off, j)
            buf[hn_off + 2 : hn_off + 2 + len(fn_b)] = fn_b
            sym_to_iat[f"{dll.lower()}!{fn}"] = iat_rvas[i] + j * 8

    return bytes(buf), sym_to_iat


def build_synthetic_pe64(
    *,
    text: bytes,
    rdata: bytes = b"",
    data: bytes = b"",
    pdata_entries: list[tuple[int, int]] | None = None,
    imports: list[tuple[str, list[str]]] | None = None,
    image_base: int = 0x140000000,
    text_rva: int = 0x1000,
    rdata_rva: int = 0x10000,
    data_rva: int = 0x20000,
    pdata_rva: int = 0x30000,
    idata_rva: int = 0x40000,
) -> tuple[bytes, dict[str, int]]:
    """Construct a valid minimal PE32+ executable with optional .rdata/.data/.pdata/.idata."""
    sections_spec: list[tuple[str, int, bytes, int]] = []
    sections_spec.append((".text", text_rva, text, 0x60000020))
    if rdata:
        sections_spec.append((".rdata", rdata_rva, rdata, 0x40000040))
    if data:
        sections_spec.append((".data", data_rva, data, 0xC0000040))

    pdata_bytes = b""
    if pdata_entries:
        pb = bytearray()
        for b, e in sorted(pdata_entries):
            pb.extend(struct.pack("<III", b, e, 0))
        pdata_bytes = bytes(pb)
        sections_spec.append((".pdata", pdata_rva, pdata_bytes, 0x40000040))

    idata_bytes, sym_to_iat = _build_idata_section(idata_rva, imports or [])
    if idata_bytes:
        sections_spec.append((".idata", idata_rva, idata_bytes, 0xC0000040))

    pe_off = 0x80
    opt_size = 0xF0
    headers_end = pe_off + 24 + opt_size + len(sections_spec) * 40
    first_raw = _align(headers_end, 0x200)

    raw_offsets: list[int] = []
    cur_raw = first_raw
    for _name, _va, payload, _chars in sections_spec:
        raw_offsets.append(cur_raw)
        cur_raw += _align(max(1, len(payload)), 0x200)

    buf = bytearray(cur_raw)
    buf[0:2] = b"MZ"
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off : pe_off + 4] = b"PE\0\0"
    # COFF FileHeader: Machine=AMD64, NumberOfSections, ..., SizeOfOptionalHeader, Characteristics
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, len(sections_spec), 0, 0, 0, opt_size, 0x0022)
    # OptionalHeader (PE32+)
    opt_off = pe_off + 24
    struct.pack_into("<H", buf, opt_off, 0x20B)
    struct.pack_into("<Q", buf, opt_off + 24, image_base)
    struct.pack_into("<I", buf, opt_off + 32, 0x1000)  # SectionAlignment
    struct.pack_into("<I", buf, opt_off + 36, 0x200)   # FileAlignment
    struct.pack_into("<I", buf, opt_off + 56, _align(sections_spec[-1][1] + max(0x1000, len(sections_spec[-1][2])), 0x1000))
    struct.pack_into("<I", buf, opt_off + 60, first_raw)
    struct.pack_into("<I", buf, opt_off + 0x6C, 16)  # NumberOfRvaAndSizes

    if idata_bytes:
        struct.pack_into("<II", buf, opt_off + 0x78, idata_rva, len(idata_bytes))  # Import Table
    if pdata_bytes:
        struct.pack_into("<II", buf, opt_off + 0x88, pdata_rva, len(pdata_bytes))  # Exception Table

    sec_off = opt_off + opt_size
    for i, (name, va, payload, chars) in enumerate(sections_spec):
        ra = raw_offsets[i]
        rsize = _align(max(1, len(payload)), 0x200)
        name_b = name.encode("ascii").ljust(8, b"\x00")[:8]
        o = sec_off + i * 40
        buf[o : o + 8] = name_b
        struct.pack_into("<IIIIIIHHI", buf, o + 8, len(payload), va, rsize, ra, 0, 0, 0, 0, chars)
        buf[ra : ra + len(payload)] = payload

    return bytes(buf), sym_to_iat


class TestX86Decoder(unittest.TestCase):
    def test_decoder_rel32_rip_struct_disp_and_tier3_reg_swap(self):
        # 1. E8 call rel32: site 0x1000 -> target 0x1200
        call_raw = b"\xe8" + _pack_rel32(0x1000, 5, 0x1200)
        ins_call = psb.decode_x86_64_insn(call_raw, 0, 0x1000)
        self.assertEqual(ins_call.length, 5)
        self.assertTrue(ins_call.is_call)
        self.assertEqual(ins_call.call_target, 0x1200)
        self.assertEqual(ins_call.tier1_bytes, b"\xe8\x00\x00\x00\x00")

        # 2. RIP-relative LEA: 48 8D 0D <disp32> targeting 0x10040
        lea_raw = b"\x48\x8d\x0d" + _pack_rel32(0x1010, 7, 0x10040)
        ins_lea = psb.decode_x86_64_insn(lea_raw, 0, 0x1010)
        self.assertEqual(ins_lea.length, 7)
        self.assertEqual(ins_lea.rip_target, 0x10040)
        self.assertFalse(ins_lea.is_rip_indirect)
        self.assertEqual(ins_lea.tier1_bytes, b"\x48\x8d\x0d\x00\x00\x00\x00")

        # 3. Indirect RIP JMP thunk: 48 FF 25 <disp32> targeting 0x40100
        th_raw = b"\x48\xff\x25" + _pack_rel32(0x1020, 7, 0x40100)
        ins_th = psb.decode_x86_64_insn(th_raw, 0, 0x1020)
        self.assertEqual(ins_th.length, 7)
        self.assertEqual(ins_th.rip_target, 0x40100)
        self.assertTrue(ins_th.is_rip_indirect)

        # 4. Struct disp32 + register reallocation:
        # leaq 0x4a50(%r15), %rcx  vs  leaq 0x4a70(%rbx), %rcx
        a_raw = bytes.fromhex("498d8f504a0000")
        b_raw = bytes.fromhex("488d8b704a0000")
        ins_a = psb.decode_x86_64_insn(a_raw, 0, 0x2000)
        ins_b = psb.decode_x86_64_insn(b_raw, 0, 0x2000)
        self.assertEqual(ins_a.length, 7)
        self.assertEqual(ins_b.length, 7)
        self.assertEqual(ins_a.disp_value, 0x4A50)
        self.assertEqual(ins_b.disp_value, 0x4A70)
        self.assertNotEqual(ins_a.tier2_bytes, ins_b.tier2_bytes)
        self.assertEqual(ins_a.tier3_tag, ins_b.tier3_tag)

        # 5. VEX3 AVX instruction with SIB + disp32:
        # c4 a1 7a 11 84 88 18 03 00 00 (vmovss %xmm0, 0x318(%r8,%rcx,4))
        avx_raw = bytes.fromhex("c4a17a11848818030000")
        ins_avx = psb.decode_x86_64_insn(avx_raw, 0, 0x3000)
        self.assertEqual(ins_avx.length, 10)
        self.assertEqual(ins_avx.disp_value, 0x318)

        # 6. Group 3 F7 /0 (test imm32) vs F7 /3 (neg r/m, no imm)
        test_raw = bytes.fromhex("f7c0ff000000")  # test $0xff, %eax
        neg_raw = bytes.fromhex("f7d8")           # neg %eax
        self.assertEqual(psb.decode_x86_64_insn(test_raw, 0, 0x4000).length, 6)
        self.assertEqual(psb.decode_x86_64_insn(neg_raw, 0, 0x4000).length, 2)


class TestSyntheticPeMatching(unittest.TestCase):
    def _make_pe(self, raw: bytes, name: str = "synthetic.exe") -> psb.PeIndex:
        pe = vpo.PeImage(Path(name), raw=raw)
        return psb.PeIndex(pe)

    def test_unchanged_and_shifted_call_jump_patch_and_intra_insn(self):
        # Build prev_pe and next_pe:
        # - Function A at 0x1000 stays UNCHANGED in next_pe (calls helper at 0x1100)
        # - Function B at 0x1200 shifts to 0x1600, calls helper_b (0x1300 -> 0x1800),
        #   has a hook_jump with struct disp32 0x15EF0 -> 0x15F10 (+0x20),
        #   and an intra-instruction patch_bytes (`movl $4, 0x28(%rsp)` patching imm byte at +4).
        rdata = b"FunctionA_UniqueTag\x00FunctionB_WorldTag\x00HelperB_Tag\x00"
        str_a = 0x10000
        str_b = 0x10000 + len(b"FunctionA_UniqueTag\x00")
        str_hb = str_b + len(b"FunctionB_WorldTag\x00")

        def make_helper(rva: int, tag_rva: int) -> bytes:
            code = bytearray()
            code += b"\x53\x48\x83\xec\x20"                             # push rbx; sub rsp, 0x20
            code += b"\x48\x8d\x0d" + _pack_rel32(rva + len(code), 7, tag_rva)
            code += b"\x48\x89\xcb\x48\x01\xd8\x48\x83\xc4\x20\x5b\xc3"
            return bytes(code)

        def make_fn_a(rva: int, callee_rva: int) -> tuple[bytes, int, int]:
            code = bytearray()
            code += b"\x55\x57\x48\x83\xec\x28"
            code += b"\x48\x8d\x0d" + _pack_rel32(rva + len(code), 7, str_a)
            jump_off = len(code)
            code += b"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10"         # 10-byte hook_jump site
            call_off = len(code)
            code += b"\xe8" + _pack_rel32(rva + len(code), 5, callee_rva)
            code += b"\x48\x83\xc4\x28\x5f\x5d\xc3"
            return bytes(code), rva + call_off, rva + jump_off

        def make_fn_b(rva: int, callee_rva: int, struct_disp: int) -> tuple[bytes, int, int, int]:
            code = bytearray()
            code += b"\x41\x57\x41\x56\x53\x48\x83\xec\x30"
            code += b"\x48\x8d\x0d" + _pack_rel32(rva + len(code), 7, str_b)
            # Struct-disp32 hook_jump: mov [r13 + r8*8 + struct_disp], rsi (8 bytes)
            jump_off = len(code)
            code += b"\x49\x89\xb4\xc5" + struct.pack("<I", struct_disp)
            # Intra-instruction patch_bytes: movl $4, 0x28(%rsp) -> c7 44 24 28 [04] 00 00 00
            patch_insn_off = len(code)
            code += b"\xc7\x44\x24\x28\x04\x00\x00\x00"
            # Call to helper_b
            call_off = len(code)
            code += b"\xe8" + _pack_rel32(rva + len(code), 5, callee_rva)
            code += b"\x48\x83\xc4\x30\x5b\x41\x5e\x41\x5f\xc3"
            return bytes(code), rva + call_off, rva + jump_off, rva + patch_insn_off + 4

        # Assemble prev .text
        prev_text = bytearray(0x1000)
        ha_b = make_helper(0x1100, str_a)
        fa_b, prev_call_a, prev_jump_a = make_fn_a(0x1000, 0x1100)
        hb_prev = make_helper(0x1300, str_hb)
        fb_prev, prev_call_b, prev_jump_b, prev_patch_b = make_fn_b(0x1200, 0x1300, 0x15EF0)

        prev_text[0x000 : len(fa_b)] = fa_b
        prev_text[0x100 : 0x100 + len(ha_b)] = ha_b
        prev_text[0x200 : 0x200 + len(fb_prev)] = fb_prev
        prev_text[0x300 : 0x300 + len(hb_prev)] = hb_prev
        prev_raw, _ = build_synthetic_pe64(
            text=bytes(prev_text),
            rdata=rdata,
            pdata_entries=[
                (0x1000, 0x1000 + len(fa_b)),
                (0x1100, 0x1100 + len(ha_b)),
                (0x1200, 0x1200 + len(fb_prev)),
                (0x1300, 0x1300 + len(hb_prev)),
            ],
        )

        # Assemble next .text (A stays at 0x1000; B shifts to 0x1600, helper_b to 0x1800, disp +0x20)
        next_text = bytearray(0x1200)
        hb_next = make_helper(0x1800, str_hb)
        fb_next, next_call_b, next_jump_b, next_patch_b = make_fn_b(0x1600, 0x1800, 0x15F10)
        next_text[0x000 : len(fa_b)] = fa_b
        next_text[0x100 : 0x100 + len(ha_b)] = ha_b
        next_text[0x600 : 0x600 + len(fb_next)] = fb_next
        next_text[0x800 : 0x800 + len(hb_next)] = hb_next
        next_raw, _ = build_synthetic_pe64(
            text=bytes(next_text),
            rdata=rdata,
            pdata_entries=[
                (0x1000, 0x1000 + len(fa_b)),
                (0x1100, 0x1100 + len(ha_b)),
                (0x1600, 0x1600 + len(fb_next)),
                (0x1800, 0x1800 + len(hb_next)),
            ],
        )

        matcher = psb.BinaryPortMatcher(self._make_pe(prev_raw, "prev.exe"), self._make_pe(next_raw, "next.exe"))

        # Unchanged call & jump
        r_ca = matcher.match_op(vpo.HookOp("m", "f.cpp", "hook_call", prev_call_a, 5, expected_target=0x1100))
        self.assertEqual(r_ca.status, psb.STATUS_UNCHANGED)
        self.assertEqual(r_ca.next_rva, prev_call_a)
        self.assertEqual(r_ca.next_target, 0x1100)

        r_ja = matcher.match_op(
            vpo.HookOp("m", "f.cpp", "hook_jump", prev_jump_a, 10, expected_bytes=b"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10")
        )
        self.assertEqual(r_ja.status, psb.STATUS_UNCHANGED)
        self.assertFalse(r_ja.bytes_changed)

        # Shifted hook_call
        r_cb = matcher.match_op(vpo.HookOp("m", "f.cpp", "hook_call", prev_call_b, 5, expected_target=0x1300))
        self.assertEqual(r_cb.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(r_cb.next_rva, next_call_b)
        self.assertEqual(r_cb.next_target, 0x1800)

        # Shifted hook_jump with +0x20 struct displacement change
        exp_jb_prev = b"\x49\x89\xb4\xc5" + struct.pack("<I", 0x15EF0)
        exp_jb_next = b"\x49\x89\xb4\xc5" + struct.pack("<I", 0x15F10)
        r_jb = matcher.match_op(vpo.HookOp("m", "f.cpp", "hook_jump", prev_jump_b, 8, expected_bytes=exp_jb_prev))
        self.assertEqual(r_jb.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(r_jb.next_rva, next_jump_b)
        self.assertTrue(r_jb.bytes_changed)
        self.assertEqual(r_jb.next_expected_hex, exp_jb_next.hex())

        # Shifted intra-instruction 1-byte patch_bytes
        r_pb = matcher.match_op(vpo.HookOp("m", "f.cpp", "patch_bytes", prev_patch_b, 1, expected_bytes=b"\x04"))
        self.assertEqual(r_pb.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(r_pb.next_rva, next_patch_b)
        self.assertFalse(r_pb.bytes_changed)

        changed_raw = next_raw.replace(fb_next, fb_next.replace(b"\x28\x04", b"\x28\x05"))
        changed = psb.BinaryPortMatcher(matcher.prev_idx, self._make_pe(changed_raw, "changed.exe"))
        result = changed.match_op(vpo.HookOp("m", "f.cpp", "patch_bytes", prev_patch_b, 1, expected_bytes=b"\x04"))
        self.assertEqual(result.status, psb.STATUS_NEEDS_MANUAL)
        self.assertEqual(result.reason, "changed_patch_bytes")
        self.assertIsNone(result.next_rva)

        span = matcher.match_op(vpo.HookOp("m", "f.cpp", "patch_bytes", prev_jump_b, 8, expected_bytes=exp_jb_prev))
        self.assertEqual(span.reason, "changed_patch_bytes")
        self.assertIsNone(span.next_rva)

    def test_evaluation_fails_on_byte_or_host_mismatch_and_unreadable_truth(self):
        evaluation = {
            "truth_parse_errors": [],
            "ops": {"false_positives": 0, "expected_bytes_mismatches": []},
            "struct_offsets": {"false_positives": 0},
            "host_mod_settings_table": {"false_positives": 0},
        }
        with patch.object(psb, "run_port_analysis", return_value={"evaluation": evaluation}), patch.object(psb, "_print_summary"):
            args = ["--prev-exe", "a", "--next-exe", "b", "--check-against-build", next(iter(vpo.BUILD_SHAS))]
            self.assertEqual(psb.main(args), 0)
            for target, key, value in (
                (evaluation["ops"], "expected_bytes_mismatches", [{}]),
                (evaluation["host_mod_settings_table"], "false_positives", 1),
                (evaluation, "truth_parse_errors", ["invalid profile"]),
            ):
                with patch.dict(target, {key: value}):
                    self.assertEqual(psb.main(args), 1)

    def test_terrain_cache_and_crossed_call_roles_stay_unassigned(self):
        soil = psb.SitePortResult("core-optimizations", "cpu.cpp", "hook_jump", "", 10, 5, None, None,
                                  psb.STATUS_AUTO_MATCHED, next_rva=20, next_expected_hex="ab")
        call = psb.SitePortResult("m", "a.cpp", "hook_call", "", 30, 5, 100, None,
                                  psb.STATUS_AUTO_MATCHED, next_rva=60, next_target=120)
        peer = psb.SitePortResult("m", "a.cpp", "hook_call", "", 40, 5, 100, None,
                                  psb.STATUS_AMBIGUOUS, candidates=[psb.CandidateMatch(50, 0.7, 120)])
        safe = psb.SitePortResult("m", "a.cpp", "hook_call", "", 25, 5, 100, None,
                                  psb.STATUS_AUTO_MATCHED, next_rva=45, next_target=120)
        psb._flag_role_changes([call, safe, soil, peer], {"world_neighbor_wall": 10})
        self.assertEqual(soil.status, psb.STATUS_NEEDS_MANUAL)
        self.assertIsNone(soil.next_rva)
        self.assertIsNone(soil.next_expected_hex)
        self.assertEqual(call.status, psb.STATUS_AMBIGUOUS)
        self.assertIsNone(call.next_rva)
        self.assertIsNone(call.next_target)
        self.assertEqual(safe.next_rva, 45)

    def test_paired_fields_require_consistent_movement(self):
        def shifted(name, delta):
            return psb.StructOffsetFinding("SampleEngine", "audio", name, 1, 2, 100, 100 + delta,
                                           delta, psb.CONTRACT_SHIFTED, candidates=[100 + delta])

        rpm = shifted("off_voice_rpm", 16)
        target = shifted("off_voice_rpm_target", 16)
        psb._check_paired_fields([rpm, target])
        self.assertEqual(rpm.next_value, 116)
        self.assertEqual(target.next_value, 116)
        other = shifted("off_voice_rpm_target", 32)
        psb._check_paired_fields([rpm, other])
        for field in (rpm, other):
            self.assertEqual(field.status, psb.CONTRACT_NEEDS_MANUAL)
            self.assertIsNone(field.next_value)
            self.assertIsNone(field.delta)
            self.assertTrue(field.candidates)

        surface = shifted("off_world_grade_surfaces", 24)
        surface.contract = "World::sampleGradeArea"
        psb._check_paired_fields([surface])
        self.assertEqual(surface.status, psb.CONTRACT_NEEDS_MANUAL)

    def test_iat_thunk_matching_and_removed_import(self):
        # Build prev_pe with 2 imports and thunks at 0x1000, 0x1010; next_pe shifts .idata and drops 2nd import
        prev_imports = [("kernel32.dll", ["CreateFileW", "CloseHandle"])]
        next_imports = [("kernel32.dll", ["ReadFile", "CreateFileW"])]

        # Build dummy first to learn exact IAT slot RVAs
        _, p_iat = _build_idata_section(0x40000, prev_imports)
        _, n_iat = _build_idata_section(0x44000, next_imports)

        p_text = bytearray(0x200)
        p_text[0x00:0x07] = b"\x48\xff\x25" + _pack_rel32(0x1000, 7, p_iat["kernel32.dll!CreateFileW"])
        p_text[0x10:0x17] = b"\x48\xff\x25" + _pack_rel32(0x1010, 7, p_iat["kernel32.dll!CloseHandle"])

        n_text = bytearray(0x400)
        n_text[0x240:0x247] = b"\x48\xff\x25" + _pack_rel32(0x1240, 7, n_iat["kernel32.dll!CreateFileW"])

        prev_raw, _ = build_synthetic_pe64(text=bytes(p_text), imports=prev_imports, idata_rva=0x40000)
        next_raw, _ = build_synthetic_pe64(text=bytes(n_text), imports=next_imports, idata_rva=0x44000)
        matcher = psb.BinaryPortMatcher(self._make_pe(prev_raw, "p.exe"), self._make_pe(next_raw, "n.exe"))

        r_ok = matcher.match_op(
            vpo.HookOp("m", "f.cpp", "hook_sdl_thunk", 0x1000, 7, expected_target=p_iat["kernel32.dll!CreateFileW"])
        )
        self.assertEqual(r_ok.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(r_ok.next_rva, 0x1240)
        self.assertEqual(r_ok.next_target, n_iat["kernel32.dll!CreateFileW"])

        r_gone = matcher.match_op(
            vpo.HookOp("m", "f.cpp", "hook_sdl_thunk", 0x1010, 7, expected_target=p_iat["kernel32.dll!CloseHandle"])
        )
        self.assertEqual(r_gone.status, psb.STATUS_MISSING)
        self.assertIsNone(r_gone.next_rva)

    def test_sdl_dynapi_thunk_matching_excludes_default_stub_tail(self):
        # Synthetic SDL3 DynAPI layout:
        # - .rdata has "SDL_DYNAPI_entry\0"
        # - SDL_InitDynamicAPI references that string, loads jump_table_base in .data, and movl $0x400, %r8d
        # - jump_table[0..7] point to .text default stubs; entry #3 default stub ends with tail `48 FF 25` -> slot #3
        # - Standalone aligned thunk ALSO has `48 FF 25` -> slot #3
        image_base = 0x140000000
        rdata = b"SDL_DYNAPI_entry\x00"

        def build_dynapi_pe(text_shift: int, data_rva: int) -> tuple[bytes, int, int]:
            text = bytearray(0x1000)
            init_rva = 0x1000 + text_shift
            stub_base = 0x1100 + text_shift
            thunk_rva = 0x1400 + text_shift
            slot3_rva = data_rva + 3 * 8

            # SDL_InitDynamicAPI
            ic = bytearray()
            ic += b"\x48\x83\xec\x28"
            ic += b"\x48\x8d\x15" + _pack_rel32(init_rva + len(ic), 7, 0x10000)          # leaq "SDL_DYNAPI_entry"
            ic += b"\x48\x8d\x1d" + _pack_rel32(init_rva + len(ic), 7, data_rva)         # leaq jump_table
            ic += b"\x41\xb8" + struct.pack("<I", 0x400)                                 # movl $0x400, %r8d
            ic += b"\x48\x83\xc4\x28\xc3"
            text[init_rva - 0x1000 : init_rva - 0x1000 + len(ic)] = ic

            data = bytearray(0x400)
            pdata = [(init_rva, init_rva + len(ic))]
            for i in range(8):
                srva = stub_base + i * 0x20
                slot_i = data_rva + i * 8
                struct.pack_into("<Q", data, i * 8, image_base + srva)
                sc = bytearray()
                sc += b"\x56\x53\x48\x83\xec\x28\x48\x83\xc4\x28\x5b\x5e"
                # Tail indirect jump back to slot_i (must NOT cause ambiguity!)
                sc += b"\x48\xff\x25" + _pack_rel32(srva + len(sc), 7, slot_i)
                text[srva - 0x1000 : srva - 0x1000 + len(sc)] = sc
                pdata.append((srva, srva + len(sc)))

            # Standalone 16-byte aligned thunk for slot #3
            th_bytes = b"\x48\xff\x25" + _pack_rel32(thunk_rva, 7, slot3_rva) + b"\x90"
            text[thunk_rva - 0x1000 : thunk_rva - 0x1000 + len(th_bytes)] = th_bytes
            pdata.append((thunk_rva, thunk_rva + len(th_bytes)))

            raw, _ = build_synthetic_pe64(
                text=bytes(text),
                rdata=rdata,
                data=bytes(data),
                pdata_entries=pdata,
                data_rva=data_rva,
                image_base=image_base,
            )
            return raw, thunk_rva, slot3_rva

        prev_raw, p_thunk, p_slot = build_dynapi_pe(0x0, 0x20000)
        next_raw, n_thunk, n_slot = build_dynapi_pe(0x200, 0x24000)

        prev_idx = self._make_pe(prev_raw, "prev_sdl.exe")
        next_idx = self._make_pe(next_raw, "next_sdl.exe")
        self.assertEqual(prev_idx.sdl_dynapi_base, 0x20000)
        self.assertEqual(next_idx.sdl_dynapi_base, 0x24000)

        matcher = psb.BinaryPortMatcher(prev_idx, next_idx)
        res = matcher.match_op(vpo.HookOp("materials", "m.cpp", "hook_sdl_thunk", p_thunk, 7, expected_target=p_slot))
        self.assertEqual(res.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(res.next_rva, n_thunk)
        self.assertEqual(res.next_target, n_slot)

    def test_ambiguous_clones_never_false_positive(self):
        # Two identical functions in next_pe with zero callers must stay AMBIGUOUS (zero false positives)
        body = (
            b"\x53\x48\x83\xec\x20\x48\x89\xcb\x48\x8b\x43\x10"
            b"\x48\x83\xc0\x08\x48\x83\xc4\x20\x5b\xc3"
        )
        p_text = bytearray(0x200)
        p_text[0x00 : len(body)] = body
        n_text = bytearray(0x400)
        n_text[0x100 : 0x100 + len(body)] = body
        n_text[0x200 : 0x200 + len(body)] = body

        prev_raw, _ = build_synthetic_pe64(text=bytes(p_text), pdata_entries=[(0x1000, 0x1000 + len(body))])
        next_raw, _ = build_synthetic_pe64(
            text=bytes(n_text),
            pdata_entries=[(0x1100, 0x1100 + len(body)), (0x1200, 0x1200 + len(body))],
        )
        matcher = psb.BinaryPortMatcher(self._make_pe(prev_raw), self._make_pe(next_raw))
        fres = matcher.match_function(0x1000)
        self.assertEqual(fres.status, psb.STATUS_AMBIGUOUS)
        self.assertIsNone(fres.next_rva)
        self.assertEqual({c.rva for c in fres.candidates[:2]}, {0x1100, 0x1200})

        jres = matcher.match_op(vpo.HookOp("m", "f.cpp", "hook_jump", 0x1005, 7, expected_bytes=body[5:12]))
        self.assertEqual(jres.status, psb.STATUS_AMBIGUOUS)
        self.assertIsNone(jres.next_rva)
        self.assertEqual({c.rva for c in jres.candidates[:2]}, {0x1105, 0x1205})

    def test_register_reallocation_and_unique_1to1_call_edge(self):
        # Caller swaps %r15 -> %rbx and edits instructions around a unique 1-to-1 call to target
        rdata = b"MegaFunc_Marker_A\x00MegaFunc_Marker_B\x00MegaFunc_Marker_C\x00MegaFunc_Marker_D\x00Callee_Unique\x00"
        s0 = 0x10000
        s1 = s0 + len(b"MegaFunc_Marker_A\x00")
        s2 = s1 + len(b"MegaFunc_Marker_B\x00")
        s3 = s2 + len(b"MegaFunc_Marker_C\x00")
        sc = s3 + len(b"MegaFunc_Marker_D\x00")

        def make_callee(rva: int) -> bytes:
            b = bytearray(b"\x55\x48\x83\xec\x20")
            b += b"\x48\x8d\x0d" + _pack_rel32(rva + len(b), 7, sc)
            b += b"\x48\x83\xc4\x20\x5d\xc3"
            return bytes(b)

        def make_caller(rva: int, callee_rva: int, use_rbx: bool, edit_around_call: bool) -> tuple[bytes, int]:
            b = bytearray(b"\x41\x57\x53\x48\x83\xec\x30")
            for sr in (s0, s1, s2, s3):
                b += b"\x48\x8d\x0d" + _pack_rel32(rva + len(b), 7, sr)
                if use_rbx:
                    b += b"\x48\x8d\x8b\x70\x4a\x00\x00"       # leaq 0x4a70(%rbx), %rcx
                    b += b"\xc6\x83\xf8\x4d\x02\x00\x01"       # movb $1, 0x24df8(%rbx)
                else:
                    b += b"\x49\x8d\x8f\x50\x4a\x00\x00"       # leaq 0x4a50(%r15), %rcx
                    b += b"\x41\xc6\x87\xd8\x4d\x02\x00\x01"   # movb $1, 0x24dd8(%r15)
            if edit_around_call:
                b += b"\xba\x0a\x00\x00\x00\x48\x89\xd9"
            else:
                b += b"\x31\xd2\x4c\x89\xf9"
            call_off = len(b)
            b += b"\xe8" + _pack_rel32(rva + len(b), 5, callee_rva)
            if edit_around_call:
                b += b"\x85\xc0\x74\x02\x31\xc0"
            b += b"\x48\x83\xc4\x30\x5b\x41\x5f\xc3"
            return bytes(b), rva + call_off

        p_text = bytearray(0x800)
        pc = make_callee(0x1300)
        pf, p_call = make_caller(0x1000, 0x1300, use_rbx=False, edit_around_call=False)
        p_text[0x000 : len(pf)] = pf
        p_text[0x300 : 0x300 + len(pc)] = pc

        n_text = bytearray(0x900)
        nc = make_callee(0x1500)
        nf, n_call = make_caller(0x1100, 0x1500, use_rbx=True, edit_around_call=True)
        n_text[0x100 : 0x100 + len(nf)] = nf
        n_text[0x500 : 0x500 + len(nc)] = nc

        prev_raw, _ = build_synthetic_pe64(text=bytes(p_text), rdata=rdata, pdata_entries=[(0x1000, 0x1000 + len(pf)), (0x1300, 0x1300 + len(pc))])
        next_raw, _ = build_synthetic_pe64(text=bytes(n_text), rdata=rdata, pdata_entries=[(0x1100, 0x1100 + len(nf)), (0x1500, 0x1500 + len(nc))])

        matcher = psb.BinaryPortMatcher(self._make_pe(prev_raw), self._make_pe(next_raw))
        res = matcher.match_op(vpo.HookOp("core-optimizations", "g.cpp", "hook_call", p_call, 5, expected_target=0x1300))
        self.assertEqual(res.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(res.next_rva, n_call)
        self.assertEqual(res.next_target, 0x1500)

    def test_collision_guard_downgrades_duplicate_collapse(self):
        p_raw, _ = build_synthetic_pe64(text=b"\x90" * 64)
        matcher = psb.BinaryPortMatcher(self._make_pe(p_raw), self._make_pe(p_raw))

        r_strong = psb.SitePortResult(
            "m", "f.cpp", "hook_call", "a", 0x1000, 5, 0x2000, None,
            psb.STATUS_AUTO_MATCHED, next_rva=0x1500, next_target=0x2500, confidence=0.95,
            candidates=[psb.CandidateMatch(rva=0x1500, target_rva=0x2500, score=0.95, local_score=0.96)],
        )
        r_weak = psb.SitePortResult(
            "m", "f.cpp", "hook_call", "b", 0x1080, 5, 0x2000, None,
            psb.STATUS_AUTO_MATCHED, next_rva=0x1500, next_target=0x2500, confidence=0.76,
            candidates=[psb.CandidateMatch(rva=0x1500, target_rva=0x2500, score=0.76, local_score=0.68)],
        )
        matcher.apply_collision_guard([r_strong, r_weak])
        self.assertEqual(r_strong.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(r_strong.next_rva, 0x1500)
        self.assertEqual(r_weak.status, psb.STATUS_MISSING)
        self.assertIsNone(r_weak.next_rva)

    def test_displacement_shift_detector_struct_and_stride(self):
        # Build prev & next snippets with:
        # - unchanged disp32 +0x228
        # - shifted disp32 +0x3970 -> +0x3990 (+0x20)
        # - shifted disp8 +0x54 -> +0x6C (+0x18) across reg swap (%r15 -> %rbx)
        # - shifted imm32 stride 0x1B00 -> 0x1B20 (+0x20)
        prev_code = (
            b"\x53\x48\x83\xec\x20"
            + b"\x48\x8b\x81" + struct.pack("<I", 0x228)             # mov 0x228(%rcx), %rax
            + b"\x48\x8d\x91" + struct.pack("<I", 0x3970)            # lea 0x3970(%rcx), %rdx
            + b"\x41\x8b\x47\x54"                                    # mov 0x54(%r15), %eax
            + b"\x48\x81\xc6" + struct.pack("<I", 0x1B00)            # add $0x1b00, %rsi
            + b"\x48\x83\xc4\x20\x5b\xc3"
        )
        next_code = (
            b"\x53\x48\x83\xec\x20"
            + b"\x48\x8b\x81" + struct.pack("<I", 0x228)             # unchanged +0x228
            + b"\x48\x8d\x91" + struct.pack("<I", 0x3990)            # shifted +0x3990
            + b"\x8b\x43\x6c"                                        # reg-swapped mov 0x6c(%rbx), %eax
            + b"\x48\x81\xc6" + struct.pack("<I", 0x1B20)            # shifted stride $0x1b20
            + b"\x48\x83\xc4\x20\x5b\xc3"
        )
        p_raw, _ = build_synthetic_pe64(text=prev_code, pdata_entries=[(0x1000, 0x1000 + len(prev_code))])
        n_raw, _ = build_synthetic_pe64(text=next_code, pdata_entries=[(0x1000, 0x1000 + len(next_code))])
        p_idx, n_idx = self._make_pe(p_raw), self._make_pe(n_raw)

        st, val, _r, _c = psb.detect_displacement_shift(p_idx, n_idx, 0x1000, 0x1000, len(prev_code), 0x228)
        self.assertEqual((st, val), (psb.CONTRACT_UNCHANGED, 0x228))

        st, val, _r, _c = psb.detect_displacement_shift(p_idx, n_idx, 0x1000, 0x1000, len(prev_code), 0x3970)
        self.assertEqual((st, val), (psb.CONTRACT_SHIFTED, 0x3990))

        st, val, _r, _c = psb.detect_displacement_shift(p_idx, n_idx, 0x1000, 0x1000, len(prev_code), 0x54)
        self.assertEqual((st, val), (psb.CONTRACT_SHIFTED, 0x6C))

        st, val, _r, _c = psb.detect_displacement_shift(p_idx, n_idx, 0x1000, 0x1000, len(prev_code), 0x1B00, is_immediate=True)
        self.assertEqual((st, val), (psb.CONTRACT_SHIFTED, 0x1B20))

    def test_no_pdata_fallback_matching(self):
        # Minimal PE64 with NO .pdata section still matches shifted hook_jump via masked anchor search
        snippet = b"\x55\x48\x89\xe5\x48\x83\xec\x20\x48\x8b\x87\x40\x12\x00\x00\x48\x01\xc0\x48\x83\xc4\x20\x5d\xc3"
        p_text = bytearray(0x100)
        p_text[0x10 : 0x10 + len(snippet)] = snippet
        n_text = bytearray(0x200)
        n_text[0x90 : 0x90 + len(snippet)] = snippet

        p_raw, _ = build_synthetic_pe64(text=bytes(p_text), pdata_entries=None)
        n_raw, _ = build_synthetic_pe64(text=bytes(n_text), pdata_entries=None)
        matcher = psb.BinaryPortMatcher(self._make_pe(p_raw), self._make_pe(n_raw))
        res = matcher.match_op(vpo.HookOp("m", "f.cpp", "hook_jump", 0x1018, 7, expected_bytes=snippet[8:15]))
        self.assertEqual(res.status, psb.STATUS_AUTO_MATCHED)
        self.assertEqual(res.next_rva, 0x1098)


class TestShaderDeltasAndSkeletons(unittest.TestCase):
    def test_shader_delta_classification_and_pack_rollup(self):
        with tempfile.TemporaryDirectory(prefix="dt-port-shaders-") as td:
            root = Path(td)
            prev_sh = root / "prev" / "shaders"
            next_sh = root / "next" / "shaders"
            prev_sh.mkdir(parents=True)
            next_sh.mkdir(parents=True)

            # Same shader -> CARRY_FORWARD
            (prev_sh / "water_fs.dxil").write_bytes(b"DXBC_WATER_V1")
            (next_sh / "water_fs.dxil").write_bytes(b"DXBC_WATER_V1")
            # Changed shader -> NEEDS_REPATCH
            (prev_sh / "terrain_fs.dxil").write_bytes(b"DXBC_TERRAIN_V1")
            (next_sh / "terrain_fs.dxil").write_bytes(b"DXBC_TERRAIN_V2")
            # Removed shader -> REMOVED_IN_NEXT
            (prev_sh / "legacy_fs.dxil").write_bytes(b"DXBC_OLD")
            # Added shader -> NEW_IN_NEXT
            (next_sh / "future_cs.dxil").write_bytes(b"DXBC_NEW")

            p_hashes, _ = psb.load_shader_hashes(root / "prev", None, None)
            n_hashes, _ = psb.load_shader_hashes(root / "next", None, None)
            self.assertEqual(p_hashes["water_fs"], hashlib.sha256(b"DXBC_WATER_V1").hexdigest())

            pack_stems = {
                "flowing-water": {"water_fs"},
                "materials": {"terrain_fs"},
            }
            report = psb.analyze_shader_deltas(p_hashes, n_hashes, pack_stems)
            self.assertEqual(report["counts"][psb.SHADER_CARRY_FORWARD], 1)
            self.assertEqual(report["counts"][psb.SHADER_NEEDS_REPATCH], 1)
            self.assertEqual(report["counts"][psb.SHADER_NEW_IN_NEXT], 1)
            self.assertEqual(report["counts"][psb.SHADER_REMOVED_IN_NEXT], 1)
            self.assertEqual(report["packs"]["flowing-water"]["verdict"], "CARRY_FORWARD_ALL")
            self.assertEqual(report["packs"]["materials"]["verdict"], "REPATCH_REQUIRED")
            self.assertEqual(report["packs"]["materials"]["needs_repatch_stems"], ["terrain_fs"])

    def test_repo_shader_pack_stem_discovery_and_host_profiles(self):
        stems = psb.discover_shader_pack_stems(ROOT)
        self.assertEqual(set(stems.keys()), set(psb.SHADER_PACK_MODS))
        self.assertEqual(stems["flowing-water"], {"water_fs", "water_patch_fs", "water_patch_culvert_fs"})
        self.assertIn("terrain_fs", stems["materials"])
        self.assertIn("outline_fs", stems["heavy-shaders"])
        self.assertIn("outline_fs", stems["visual-overhaul"])

        for build_id in vpo.BUILD_SHAS:
            h_ops, h_tbl = psb.parse_host_profiles(build_id)
            self.assertEqual(len(h_ops), 7, f"Expected 7 host hooks for {build_id}")
            self.assertIn("stock_render", h_tbl)
            self.assertIn("async_key_state", h_tbl)

    def test_emit_skeletons_outputs_checklist_and_cpp(self):
        results = [
            psb.SitePortResult(
                "<host>", "host.cpp", "hook_call", "graphics_tail",
                0x1222C57, 5, 0x124E650, None, psb.STATUS_AUTO_MATCHED,
                next_rva=0x1265017, next_target=0x128EE50, confidence=0.99, reason="exact",
            ),
            psb.SitePortResult(
                "dlss", "plugin_main.cpp", "hook_jump", "tbl->read_settings_exp",
                0xA7C488, 5, None, "e86361fe00", psb.STATUS_AUTO_MATCHED,
                next_rva=0xAB5B08, next_expected_hex="e823c3fe00", bytes_changed=True, confidence=0.96,
            ),
            psb.SitePortResult(
                "dlss", "plugin_main.cpp", "hook_call", "->0x844000",
                0x84472D, 5, 0x844000, None, psb.STATUS_AMBIGUOUS,
                confidence=0.95, reason="ambiguous_call",
                candidates=[psb.CandidateMatch(rva=0x87D82D, target_rva=0x87D000, score=0.95)],
                prev_disasm=["0x84472D: e8ce000000"],
            ),
        ]
        host_tbl = {
            "stock_render": {"prev": 0x174E670, "next": 0x178DBF0, "status": psb.STATUS_AUTO_MATCHED},
            "render_sites": {
                "prev": [0x8509A9],
                "next": [0x889AE9],
                "entries": [{"prev": 0x8509A9, "next": 0x889AE9, "status": psb.STATUS_AUTO_MATCHED}],
            },
        }
        structs = [
            psb.StructOffsetFinding(
                "World::readSurfaceHeight", "kCpuSim", "off_world_ground",
                0x1000, 0x1200, 0x3970, 0x3990, 0x20, psb.CONTRACT_SHIFTED, "shifted_+0x20",
            ),
        ]
        sh_report = psb.analyze_shader_deltas({"water_fs": "aa" * 32}, {"water_fs": "aa" * 32}, {"flowing-water": {"water_fs"}})

        with tempfile.TemporaryDirectory(prefix="dt-port-skel-") as td:
            written = psb.emit_skeletons(
                Path(td), "27267753", "incoming", "ab" * 32, results, host_tbl, structs, sh_report
            )
            names = {p.name for p in written}
            self.assertIn("PORTING_CHECKLIST.md", names)
            self.assertIn("host_profile_incoming.inc.cpp", names)
            self.assertIn("dlss_profile_incoming.inc.cpp", names)

            md = (Path(td) / "PORTING_CHECKLIST.md").read_text(encoding="utf-8")
            self.assertIn("off_world_ground", md)
            self.assertIn("+0x20", md)
            self.assertIn("0x84472D", md)
            self.assertIn("e823c3fe00", md)

            host_cpp = (Path(td) / "host_profile_incoming.inc.cpp").read_text(encoding="utf-8")
            self.assertIn("kModSettingsincoming", host_cpp)
            self.assertIn("0x178DBF0u", host_cpp)

    def test_parse_stock_manifest_shaders(self):
        with tempfile.TemporaryDirectory(prefix="dt-port-manifest-") as td:
            mp = Path(td) / "stock-files-test.sha256"
            mp.write_text(
                "# comment\n"
                + ("1" * 64) + "  dirttown.exe\n"
                + ("a" * 64) + "  shaders/water_fs.dxil\n"
                + ("b" * 64) + "  shaders/terrain_fs.dxil\n",
                encoding="utf-8",
            )
            parsed = psb.parse_stock_manifest_shaders(mp)
            self.assertEqual(parsed, {"water_fs": "a" * 64, "terrain_fs": "b" * 64})
            # Verify JSON serialization works cleanly
            encoded = json.dumps(parsed)
            self.assertIn("water_fs", encoded)

    def test_pure_python_index_fallback_without_numpy(self):
        rdata = b"PurePythonFallback_String\x00"
        code = bytearray(b"\x53\x48\x83\xec\x20")
        code += b"\x48\x8d\x0d" + _pack_rel32(0x1000 + len(code), 7, 0x10000)
        call_rva = 0x1000 + len(code)
        code += b"\xe8" + _pack_rel32(call_rva, 5, 0x1100)
        code += b"\x48\x83\xc4\x20\x5b\xc3"
        callee = b"\x48\x83\xec\x20\x48\x83\xc4\x20\xc3"

        text = bytearray(0x200)
        text[0x00 : len(code)] = code
        text[0x100 : 0x100 + len(callee)] = callee
        raw, _ = build_synthetic_pe64(
            text=bytes(text),
            rdata=rdata,
            pdata_entries=[(0x1000, 0x1000 + len(code)), (0x1100, 0x1100 + len(callee))],
        )
        orig_np = psb.np
        try:
            psb.np = None
            idx = psb.PeIndex(vpo.PeImage(Path("no_np.exe"), raw=raw))
            self.assertEqual(idx.find_callers(0x1100), [call_rva])
            self.assertEqual(len(idx.find_rdata_xrefs(0x10000)), 1)
        finally:
            psb.np = orig_np


if __name__ == "__main__":
    unittest.main(verbosity=2)
