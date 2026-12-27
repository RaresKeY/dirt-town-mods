"""Verify all standalone native plugins compile & link freestanding Win64 COFF DLLs cleanly."""

from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))

import verify  # noqa: E402


def make_stub_dxil(stage: int) -> bytes:
    """Minimal syntactically valid DXBC/DXIL 6.2 container for freestanding link verification."""
    part = b"DXIL" + struct.pack("<I", 4) + bytes((0x62, 0, stage, 0))
    total_size = 32 + 4 + len(part)
    header = b"DXBC" + (b"\x00" * 16) + struct.pack("<III", 1, total_size, 1) + struct.pack("<I", 36)
    return header + part


def load_builder(slug: str):
    path = ROOT / "mods" / slug / "build.py"
    spec = importlib.util.spec_from_file_location(f"dt_test_build_{slug.replace('-', '_')}", path)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def compute_pe_checksum(data: bytes) -> int:
    pe_off, = struct.unpack_from("<I", data, 0x3C)
    csum_off = pe_off + 24 + 64
    acc = 0
    padded = data + (b"\x00" if len(data) & 1 else b"")
    for off in range(0, len(padded), 2):
        if off == csum_off or off == csum_off + 2:
            continue
        word, = struct.unpack_from("<H", padded, off)
        acc += word
        acc = (acc & 0xFFFF) + (acc >> 16)
    acc = (acc & 0xFFFF) + (acc >> 16)
    return (acc + len(data)) & 0xFFFFFFFF


def inspect_pe_metadata(dll_path: Path) -> dict[str, object]:
    data = dll_path.read_bytes()
    pe_off, = struct.unpack_from("<I", data, 0x3C)
    _, nsec, ts, _, _, opt_sz, _ = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    opt = pe_off + 24
    maj_img, min_img = struct.unpack_from("<HH", data, opt + 44)
    size_of_image, _, checksum = struct.unpack_from("<III", data, opt + 56)
    sec_off = opt + opt_sz
    sections: dict[str, tuple[int, int]] = {}
    for i in range(nsec):
        s = sec_off + i * 40
        name = data[s:s + 8].rstrip(b"\x00").decode("ascii", errors="replace")
        vsize, _, rsize, _ = struct.unpack_from("<IIII", data, s + 8)
        sections[name] = (vsize, rsize)
    return {
        "file_size": len(data),
        "size_of_image": size_of_image,
        "checksum": checksum,
        "computed_checksum": compute_pe_checksum(data),
        "timestamp": ts,
        "major_image_version": maj_img,
        "minor_image_version": min_img,
        "sections": sections,
    }


def inspect_pe(dll_path: Path) -> tuple[set[str], set[str], int]:
    dump = subprocess.run(
        ["llvm-objdump", "-p", str(dll_path)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    imports = {m.lower() for m in re.findall(r"DLL Name:\s*(\S+)", dump)}
    exports: set[str] = set()
    pdata_size = 0
    in_exp = False
    for line in dump.splitlines():
        m_pdata = re.match(r"^\s*Entry 3\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+Exception Directory", line)
        if m_pdata:
            pdata_size = int(m_pdata.group(1), 16)
        if "Export Table:" in line:
            in_exp = True
            continue
        if in_exp:
            if line.strip() == "" and exports:
                break
            m = re.match(r"^\s*\d+\s+0x[0-9a-fA-F]+\s+(\S+)\s*$", line)
            if m:
                exports.add(m.group(1))
    return imports, exports, pdata_size


class TestAllPluginsFreestanding(unittest.TestCase):
    def test_all_mod_manifests_valid_schema_v2(self):
        mods_root = ROOT / "mods"
        found = sorted(p.name for p in mods_root.iterdir() if p.is_dir() and (p / "mod.json").is_file())
        expected_core = {
            "asset-overlay", "baja-buggy", "core-optimizations", "dlss", "engine-sounds", "flowing-water", "fsr",
            "heavy-shaders", "ingame-control", "materials", "multiplayer-optimizations",
            "outlines", "qh400-helicopter", "resolution-picker", "ridge10-glider", "s70-skidsteer",
            "tx240-trencher", "vehicle-framework", "vehicle-optimization", "visual-overhaul",
        }
        self.assertTrue(expected_core <= set(found), f"Missing core mods: {expected_core - set(found)}")
        self.assertNotIn("tow-optimization", found)
        for slug in found:
            meta = json.loads((mods_root / slug / "mod.json").read_text(encoding="utf-8"))
            self.assertEqual(meta["schema"], 2)
            self.assertEqual(meta["id"], slug)
            if "plugin" in meta:
                self.assertEqual(meta["plugin"]["abi_version"], 1)
                self.assertTrue(meta["plugin"]["dll"].endswith(".dll"))
            if "shader_pack" in meta:
                sp = meta["shader_pack"]
                self.assertEqual(sp["patches_dir"], "patches")
                if "plugin" not in meta:
                    self.assertEqual(sp["mod_toml"], "mod.toml")
                    self.assertIn("material-runtime", meta.get("requires", []))
                    self.assertTrue((mods_root / slug / sp["mod_toml"]).is_file())
            else:
                self.assertIn("plugin", meta)
            if slug == "multiplayer-optimizations":
                self.assertIn("core-optimizations", meta.get("requires", []))
                self.assertNotIn("tow-optimization", meta.get("recommended", []))
            if slug == "core-optimizations":
                self.assertIn("tow-optimization", meta.get("conflicts", []))
                self.assertEqual(meta["multiplayer"]["scope"], "all_players")

    def test_all_plugins_compile_and_link_win64_freestanding(self):
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-rc", "llvm-objdump")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD cross-toolchain required for Win64 freestanding plugin checks")

        with tempfile.TemporaryDirectory(prefix="dt-plugins-check-") as td:
            work = Path(td)
            shaders = {
                "camera": work / "camera-motion.dxil",
                "rigid_vs": work / "rigid-vs.dxil",
                "rigid_ps": work / "rigid-ps.dxil",
                "skin_vs": work / "skin-motion.dxil",
            }
            shaders["camera"].write_bytes(make_stub_dxil(5))
            shaders["rigid_vs"].write_bytes(make_stub_dxil(1))
            shaders["rigid_ps"].write_bytes(make_stub_dxil(0))
            shaders["skin_vs"].write_bytes(make_stub_dxil(1))

            qh_shaders = {
                "vs_main": work / "qh400_vs.dxil",
                "ps_opaque": work / "qh400_ps_opaque.dxil",
                "ps_transparent": work / "qh400_ps_transparent.dxil",
            }
            qh_shaders["vs_main"].write_bytes(make_stub_dxil(1))
            qh_shaders["ps_opaque"].write_bytes(make_stub_dxil(0))
            qh_shaders["ps_transparent"].write_bytes(make_stub_dxil(0))

            vf_shaders = {
                **qh_shaders,
                "ps_cab_display": work / "vf_ps_cab_display.dxil",
            }
            vf_shaders["ps_cab_display"].write_bytes(make_stub_dxil(0))

            r10_shaders = {
                "vs_main": work / "r10_vs.dxil",
                "ps_opaque": work / "r10_ps_opaque.dxil",
                "ps_shadow": work / "r10_ps_shadow.dxil",
            }
            r10_shaders["vs_main"].write_bytes(make_stub_dxil(1))
            r10_shaders["ps_opaque"].write_bytes(make_stub_dxil(0))
            r10_shaders["ps_shadow"].write_bytes(make_stub_dxil(0))

            outline_shaders = {
                "fullscreen_vs": work / "outline_fullscreen_vs.dxil",
                "outline_off_hover_ps": work / "outline_off_hover_ps.dxil",
                "outline_on_no_hover_ps": work / "outline_on_no_hover_ps.dxil",
                "outline_on_no_hover_quad_ps": work / "outline_on_no_hover_quad_ps.dxil",
                "outline_on_hover_ps": work / "outline_on_hover_ps.dxil",
            }
            outline_shaders["fullscreen_vs"].write_bytes(make_stub_dxil(1))
            outline_shaders["outline_off_hover_ps"].write_bytes(make_stub_dxil(0))
            outline_shaders["outline_on_no_hover_ps"].write_bytes(make_stub_dxil(0))
            outline_shaders["outline_on_no_hover_quad_ps"].write_bytes(make_stub_dxil(0))
            outline_shaders["outline_on_hover_ps"].write_bytes(make_stub_dxil(0))

            heavy_shaders = {
                "gtao_main": work / "heavy_gtao_main.dxil",
                "gtao_bilateral": work / "heavy_gtao_bilateral.dxil",
                "fullscreen_vs": work / "heavy_fullscreen_vs.dxil",
                "heavy_post_apply": work / "heavy_post_apply.dxil",
            }
            heavy_shaders["gtao_main"].write_bytes(make_stub_dxil(5))
            heavy_shaders["gtao_bilateral"].write_bytes(make_stub_dxil(5))
            heavy_shaders["fullscreen_vs"].write_bytes(make_stub_dxil(1))
            heavy_shaders["heavy_post_apply"].write_bytes(make_stub_dxil(0))

            checks = (
                ("asset-overlay", "asset_overlay.dll", "none", 128 * 1024),
                ("baja-buggy", "baja_buggy.dll", "none", 64 * 1024),
                ("core-optimizations", "core_optimizations.dll", "none", 384 * 1024),
                ("dlss", "dlss.dll", "motion", 256 * 1024),
                ("engine-sounds", "engine_sounds.dll", "none", 288 * 1024),
                ("flowing-water", "flowing_water.dll", "none", 96 * 1024),
                ("fsr", "fsr.dll", "motion", 256 * 1024),
                ("heavy-shaders", "heavy_shaders.dll", "heavy", 192 * 1024),
                ("ingame-control", "ingame_control.dll", "none", 64 * 1024),
                ("materials", "materials.dll", "none", 96 * 1024),
                ("multiplayer-optimizations", "multiplayer_optimizations.dll", "none", 160 * 1024),
                ("outlines", "outlines.dll", "outlines", 96 * 1024),
                ("qh400-helicopter", "qh400_heli.dll", "qh400", 320 * 1024),
                ("resolution-picker", "resolution_picker.dll", "none", 64 * 1024),
                ("ridge10-glider", "ridge10_glider.dll", "ridge10", 256 * 1024),
                ("s70-skidsteer", "s70_skidsteer.dll", "none", 64 * 1024),
                ("tx240-trencher", "tx240_trencher.dll", "none", 64 * 1024),
                ("vehicle-framework", "vehicle_framework.dll", "vf", 832 * 1024),
                ("vehicle-optimization", "vehicle_optimization.dll", "none", 128 * 1024),
                ("visual-overhaul", "visual_overhaul.dll", "visual_overhaul", 224 * 1024),
            )
            for slug, dll_name, shader_kind, max_bytes in checks:
                with self.subTest(plugin=slug):
                    builder = load_builder(slug)
                    out_dll = work / slug / dll_name
                    if shader_kind == "motion":
                        if hasattr(builder, "build_dlss_dll"):
                            builder.build_dlss_dll(out_dll, shaders, dlss_preset="m")
                        else:
                            builder.build_fsr_dll(out_dll, shaders)
                    elif shader_kind == "heavy":
                        builder.build_heavy_shaders_dll(out_dll, heavy_shaders)
                    elif shader_kind == "visual_overhaul":
                        builder.build_visual_overhaul_dll(out_dll, heavy_shaders)
                    elif shader_kind == "qh400":
                        builder.build_qh400_dll(out_dll, qh_shaders)
                    elif shader_kind == "ridge10":
                        builder.build_ridge10_dll(out_dll, r10_shaders)
                    elif shader_kind == "vf":
                        builder.build_vehicle_framework_dll(out_dll, vf_shaders)
                    elif shader_kind == "outlines":
                        builder.build_outlines_dll(out_dll, outline_shaders)
                    else:
                        builder.build_plugin_dll(out_dll)
                    verify.verify_win64_dll(out_dll)
                    imports, exports, pdata_size = inspect_pe(out_dll)
                    expected_imports = set() if slug == "ingame-control" else {"kernel32.dll"}
                    self.assertEqual(imports, expected_imports, f"{slug}: unexpected imports {imports}")
                    self.assertEqual(exports, {"dt_mod_init"}, f"{slug}: unexpected exports {exports}")
                    self.assertGreater(pdata_size, 0, f"{slug}: missing Win64 .pdata unwind tables (-funwind-tables)")
                    self.assertLess(out_dll.stat().st_size, max_bytes, f"{slug}: unexpectedly large DLL")

                    pe = inspect_pe_metadata(out_dll)
                    self.assertGreater(pe["checksum"], 0, f"{slug}: PE CheckSum must be non-zero (/release)")
                    self.assertEqual(pe["checksum"], pe["computed_checksum"], f"{slug}: PE CheckSum mismatch")
                    self.assertGreaterEqual(
                        pe["timestamp"], 1767225600,
                        f"{slug}: TimeDateStamp must be realistic (>= 2026), got {pe['timestamp']}",
                    )
                    self.assertNotEqual(
                        (pe["major_image_version"], pe["minor_image_version"]), (0, 0),
                        f"{slug}: ImageVersion must be non-zero",
                    )
                    sections = pe["sections"]
                    self.assertIn(".rsrc", sections, f"{slug}: missing .rsrc VS_VERSION_INFO section")
                    self.assertGreater(sections[".rsrc"][0], 0, f"{slug}: empty .rsrc section")

    def test_qh400_helicopter_host_sim_and_audio(self):
        cxx = shutil.which("c++") or shutil.which("clang++") or shutil.which("g++")
        if cxx is None:
            self.skipTest("Host C++20 compiler required for QH-400 sim unit test")
        is_win = sys.platform == "win32"
        is_clang = "clang" in Path(cxx).name.lower()
        win_flags = ["-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-D_CRT_SECURE_NO_WARNINGS"] if (is_win and is_clang) else []
        with tempfile.TemporaryDirectory(prefix="dt-qh400-sim-test-") as td:
            exe = Path(td) / ("test_heli_sim.exe" if is_win else "test_heli_sim")
            src = ROOT / "mods/qh400-helicopter/tests/test_heli_sim.cpp"
            subprocess.run(
                [cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", *win_flags, f"-I{ROOT / 'sdk'}", str(src), "-o", str(exe)],
                check=True,
            )
            res = subprocess.run([str(exe)], cwd=str(ROOT / "mods/qh400-helicopter"), check=True, capture_output=True, text=True)
            self.assertIn("ALL QH-400 SIM, CONTROLS & AUDIO UNIT TESTS PASSED!", res.stdout)

    def _run_host_suite(self, suite_name: str) -> None:
        cxx_override = os.environ.get("CXX")
        if cxx_override:
            cxx = shutil.which(cxx_override)
        else:
            cxx = shutil.which("clang++") or shutil.which("g++") or shutil.which("c++")
        if cxx is None:
            if cxx_override:
                self.fail(f"Requested CXX compiler is unavailable: {cxx_override}")
            self.skipTest("Host C++20 compiler required for core/MP optimization unit tests")
        is_win = sys.platform == "win32"
        is_clang = "clang" in Path(cxx).name.lower()
        platform_flags: list[str] = []
        link_flags: list[str] = []
        if is_win:
            if is_clang:
                platform_flags.extend([
                    "-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH",
                    "-D_CRT_SECURE_NO_WARNINGS",
                ])
                link_flags.append("-Wl,/STACK:8388608")
            else:
                platform_flags.append("-pthread")
                link_flags.extend(["-pthread", "-Wl,--stack,8388608"])
        else:
            platform_flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
            link_flags.extend(["-lpthread", "-lm"])
        suites = (
            (
                "asset_overlay",
                ROOT / "mods/asset-overlay/src",
                ROOT / "mods/asset-overlay/tests/test_asset_overlay.cpp",
                [],
            ),
            (
                "grain_gpu_opt",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_grain_gpu_opt.cpp",
                ["-mavx2", "-DDT_CORE_OPT_HOST_TEST"],
            ),
            (
                "cpu_sim_opt",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_cpu_sim_opt.cpp",
                ["-DDT_CORE_OPT_HOST_TEST"],
            ),
            (
                "shader_compile_opt",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_shader_compile_opt.cpp",
                ["-DDT_CORE_OPT_HOST_TEST"],
            ),
            (
                "mp_terrain_opt",
                ROOT / "mods/multiplayer-optimizations/src",
                ROOT / "mods/multiplayer-optimizations/tests/test_mp_terrain_opt.cpp",
                ["-DDT_MP_OPT_HOST_TEST"],
            ),
            (
                "mp_cap_and_ghost",
                ROOT / "mods/multiplayer-optimizations/src",
                ROOT / "mods/multiplayer-optimizations/tests/test_mp_cap_and_ghost.cpp",
                ["-mf16c", "-DDT_MP_OPT_HOST_TEST"],
            ),
            (
                "mp_chain_net_opt",
                ROOT / "mods/multiplayer-optimizations/src",
                ROOT / "mods/multiplayer-optimizations/tests/test_mp_chain_net_opt.cpp",
                ["-DDT_MP_OPT_HOST_TEST"],
            ),
            (
                "tow_pipeline",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_tow_pipeline.cpp",
                ["-mavx2", "-mfma"],
            ),
            (
                "tow_gen2",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_gen2_solver.cpp",
                ["-mavx2", "-mfma"],
            ),
            (
                "core_tow_partial_skip",
                ROOT / "mods/core-optimizations/src",
                ROOT / "mods/core-optimizations/tests/test_core_tow_partial_skip.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "outline_opt",
                ROOT / "mods/outlines/src",
                ROOT / "mods/outlines/tests/test_outline_opt.cpp",
                [],
            ),
            (
                "engine_sounds",
                ROOT / "mods/engine-sounds/src",
                ROOT / "mods/engine-sounds/tests/test_engine_sounds.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "vehicle_framework",
                ROOT / "mods/vehicle-framework/src",
                ROOT / "mods/vehicle-framework/tests/test_vehicle_framework.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "graphics_quality",
                ROOT / "sdk",
                ROOT / "tests/test_graphics_quality.cpp",
                [],
            ),
            (
                "avatar_tools",
                ROOT / "sdk",
                ROOT / "tests/test_avatar_tools.cpp",
                [],
            ),
            (
                "control_settings_file",
                ROOT / "sdk",
                ROOT / "tests/test_control_settings_file.cpp",
                [],
            ),
            (
                "vehicle_optimization",
                ROOT / "mods/vehicle-optimization/src",
                ROOT / "mods/vehicle-optimization/tests/test_vehicle_opt.cpp",
                [str(ROOT / "mods/vehicle-optimization/src/vehicle_opt_core.cpp"), f"-I{ROOT / 'sdk'}"],
            ),
            (
                "dlss_preset_policy",
                ROOT / "mods/dlss/src",
                ROOT / "mods/dlss/tests/test_dlss_preset_policy.cpp",
                [],
            ),
            (
                "dlss_math_and_opt",
                ROOT / "mods/dlss/src",
                ROOT / "mods/dlss/tests/test_dlss_math_and_opt.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "fsr_controls_and_mv",
                ROOT / "mods/fsr/src",
                ROOT / "mods/fsr/tests/test_fsr_controls_and_mv.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "resolution_picker",
                ROOT / "mods/resolution-picker/src",
                ROOT / "mods/resolution-picker/tests/test_resolution_picker.cpp",
                [],
            ),
            (
                "materials_core",
                ROOT / "mods/materials/src",
                ROOT / "mods/materials/tests/test_materials_core.cpp",
                [str(ROOT / "mods/materials/src/material_core.cpp"), f"-I{ROOT / 'sdk'}"],
            ),
            (
                "heavy_shaders",
                ROOT / "mods/heavy-shaders/src",
                ROOT / "mods/heavy-shaders/tests/test_heavy_shaders.cpp",
                [str(ROOT / "mods/heavy-shaders/src/heavy_core.cpp"), f"-I{ROOT / 'sdk'}"],
            ),
            (
                "visual_overhaul",
                ROOT / "mods/visual-overhaul/src",
                ROOT / "mods/visual-overhaul/tests/test_visual_overhaul.cpp",
                [str(ROOT / "mods/visual-overhaul/src/vo_core.cpp"), f"-I{ROOT / 'sdk'}"],
            ),
            (
                "flowing_water",
                ROOT / "mods/flowing-water/src",
                ROOT / "mods/flowing-water/tests/test_flowing_water.cpp",
                [str(ROOT / "mods/flowing-water/src/fw_core.cpp"), f"-I{ROOT / 'sdk'}"],
            ),
            (
                "ridge10_glider",
                ROOT / "mods/ridge10-glider/src",
                ROOT / "mods/ridge10-glider/tests/test_ridge10_glider.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
            (
                "tx240_trencher",
                ROOT / "mods/vehicle-framework/src",
                ROOT / "mods/tx240-trencher/tests/test_tx240_trencher.cpp",
                [f"-I{ROOT / 'sdk'}"],
            ),
        )
        selected = next((suite for suite in suites if suite[0] == suite_name), None)
        self.assertIsNotNone(selected, f"Unknown native host suite: {suite_name}")
        name, inc_dir, src, extra = selected
        with tempfile.TemporaryDirectory(prefix=f"dt-host-{name}-") as td:
            exe = Path(td) / (f"test_{name}.exe" if is_win else f"test_{name}")
            comp = subprocess.run(
                [
                    cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                    *platform_flags, *extra,
                    f"-I{inc_dir}", str(src), *link_flags, "-o", str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(
                comp.returncode,
                0,
                f"{name} compile failed ({comp.returncode}):\n{comp.stdout}\n{comp.stderr}",
            )
            run_cwd = str(src.parent.parent) if name in ("engine_sounds", "vehicle_framework", "ridge10_glider", "tx240_trencher") else None
            run_res = subprocess.run([str(exe)], cwd=run_cwd, capture_output=True, text=True)
            self.assertEqual(
                run_res.returncode,
                0,
                f"{name} test failed ({run_res.returncode}):\n{run_res.stdout}\n{run_res.stderr}",
            )

    # Separate unittest methods keep native failures and targeted reruns independent.
    def test_host_asset_overlay(self):
        self._run_host_suite("asset_overlay")

    def test_host_grain_gpu_opt(self):
        self._run_host_suite("grain_gpu_opt")

    def test_host_cpu_sim_opt(self):
        self._run_host_suite("cpu_sim_opt")

    def test_host_shader_compile_opt(self):
        self._run_host_suite("shader_compile_opt")

    def test_host_mp_terrain_opt(self):
        self._run_host_suite("mp_terrain_opt")

    def test_host_mp_cap_and_ghost(self):
        self._run_host_suite("mp_cap_and_ghost")

    def test_host_mp_chain_net_opt(self):
        self._run_host_suite("mp_chain_net_opt")

    def test_host_tow_pipeline(self):
        self._run_host_suite("tow_pipeline")

    def test_host_tow_gen2(self):
        self._run_host_suite("tow_gen2")

    def test_host_core_tow_partial_skip(self):
        self._run_host_suite("core_tow_partial_skip")

    def test_host_outline_opt(self):
        self._run_host_suite("outline_opt")

    def test_host_engine_sounds(self):
        self._run_host_suite("engine_sounds")

    def test_host_vehicle_framework(self):
        self._run_host_suite("vehicle_framework")

    def test_host_graphics_quality(self):
        self._run_host_suite("graphics_quality")

    def test_host_avatar_tools(self):
        self._run_host_suite("avatar_tools")

    def test_host_control_settings_file(self):
        self._run_host_suite("control_settings_file")

    def test_host_vehicle_optimization(self):
        self._run_host_suite("vehicle_optimization")

    def test_host_dlss_preset_policy(self):
        self._run_host_suite("dlss_preset_policy")

    def test_host_dlss_math_and_opt(self):
        self._run_host_suite("dlss_math_and_opt")

    def test_host_fsr_controls_and_mv(self):
        self._run_host_suite("fsr_controls_and_mv")

    def test_host_resolution_picker(self):
        self._run_host_suite("resolution_picker")

    def test_host_materials_core(self):
        self._run_host_suite("materials_core")

    def test_host_heavy_shaders(self):
        self._run_host_suite("heavy_shaders")

    def test_host_visual_overhaul(self):
        self._run_host_suite("visual_overhaul")

    def test_host_flowing_water(self):
        self._run_host_suite("flowing_water")

    def test_host_ridge10_glider(self):
        self._run_host_suite("ridge10_glider")

    def test_host_tx240_trencher(self):
        self._run_host_suite("tx240_trencher")

    def test_undefined_behavior_fails_host_suite(self):
        if sys.platform == "win32":
            self.skipTest("ASan/UBSan are enabled for the Linux host suites")
        with tempfile.TemporaryDirectory(prefix="dt-sanitizer-contract-") as td:
            fixture_root = Path(td)
            (fixture_root / "tests").mkdir()
            (fixture_root / "sdk").mkdir()
            source = fixture_root / "tests/test_graphics_quality.cpp"
            with patch(f"{__name__}.ROOT", fixture_root):
                source.write_text("int main() { return 0; }\n", encoding="utf-8")
                self._run_host_suite("graphics_quality")
                source.write_text(
                    "#include <limits>\n"
                    "int main() {\n"
                    "  volatile int value = std::numeric_limits<int>::max();\n"
                    "  volatile int result = value + 1;\n"
                    "  (void)result;\n"
                    "  return 0;\n"
                    "}\n",
                    encoding="utf-8",
                )
                with self.assertRaisesRegex(AssertionError, "graphics_quality test failed") as failure:
                    self._run_host_suite("graphics_quality")
                self.assertIn("runtime error:", str(failure.exception))
                self.assertIn("signed integer overflow", str(failure.exception))

    def test_optimization_cpu_kernel_pe_seh_and_isa_invariants(self):
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-objdump", "llvm-readobj")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD/llvm-readobj cross-toolchain required for CPU kernel PE invariant checks")

        opt_specs = (
            ("core-optimizations", "core_optimizations.dll", 128, True),
            ("multiplayer-optimizations", "multiplayer_optimizations.dll", 74, True),
            ("vehicle-optimization", "vehicle_optimization.dll", 90, True),
        )
        with tempfile.TemporaryDirectory(prefix="dt-cpu-kernel-pe-") as td:
            work = Path(td)
            for slug, dll_name, min_unwind, require_no_large_sub in opt_specs:
                with self.subTest(plugin=slug):
                    builder = load_builder(slug)
                    out_dll = work / slug / dll_name
                    builder.build_plugin_dll(out_dll)

                    hdr = subprocess.run(
                        ["llvm-readobj", "--file-headers", "--coff-exports", "--unwind", str(out_dll)],
                        check=True,
                        capture_output=True,
                        text=True,
                    ).stdout
                    self.assertIn("IMAGE_SUBSYSTEM_WINDOWS_GUI", hdr)
                    self.assertIn("IMAGE_DLL_CHARACTERISTICS_DYNAMIC_BASE", hdr)
                    self.assertIn("IMAGE_DLL_CHARACTERISTICS_HIGH_ENTROPY_VA", hdr)
                    self.assertIn("IMAGE_DLL_CHARACTERISTICS_NX_COMPAT", hdr)
                    unwind_cnt = sum(1 for line in hdr.splitlines() if "RuntimeFunction {" in line)
                    self.assertGreaterEqual(
                        unwind_cnt,
                        min_unwind,
                        f"{slug}: expected >= {min_unwind} Win64 .pdata unwind entries, got {unwind_cnt}",
                    )

                    # Extract ImageBase, AddressOfEntryPoint (DllMain), and dt_mod_init RVA.
                    m_base = re.search(r"ImageBase:\s*0x([0-9a-fA-F]+)", hdr)
                    m_ep = re.search(r"AddressOfEntryPoint:\s*0x([0-9a-fA-F]+)", hdr)
                    m_init = re.search(r"Name:\s*dt_mod_init\s*\n\s*RVA:\s*0x([0-9a-fA-F]+)", hdr)
                    self.assertIsNotNone(m_base)
                    self.assertIsNotNone(m_ep)
                    self.assertIsNotNone(m_init)
                    img_base = int(m_base.group(1), 16)
                    ep_va = img_base + int(m_ep.group(1), 16)
                    init_va = img_base + int(m_init.group(1), 16)

                    # Inspect disassembly of DllMain and dt_mod_init to guarantee baseline x86-64
                    # (zero VEX/AVX/FMA/F16C instructions before runtime CPUID+XGETBV guards).
                    dis = subprocess.run(
                        ["llvm-objdump", "-d", str(out_dll)],
                        check=True,
                        capture_output=True,
                        text=True,
                    ).stdout
                    lines = dis.splitlines()
                    for label, va in (("DllMain", ep_va), ("dt_mod_init", init_va)):
                        prefix = f"{va:x}:"
                        start_idx = next((i for i, l in enumerate(lines) if l.strip().startswith(prefix)), None)
                        self.assertIsNotNone(start_idx, f"{slug}: could not locate {label} at {prefix}")
                        fn_lines: list[str] = []
                        for l in lines[start_idx : start_idx + 220]:
                            fn_lines.append(l)
                            if re.search(r"\bretq?\b", l):
                                break
                        vex_hits = [l for l in fn_lines if re.search(r":\s+(?:c4|c5)\s+", l)]
                        self.assertEqual(
                            vex_hits,
                            [],
                            f"{slug}: VEX/AVX instruction leaked into baseline {label}:\n" + "\n".join(vex_hits),
                        )

                    if require_no_large_sub:
                        large_subs = [
                            int(m.group(1), 16)
                            for m in re.finditer(r"subq\s+\$0x([0-9a-fA-F]+),\s*%rsp", dis)
                            if int(m.group(1), 16) >= 4096
                        ]
                        self.assertEqual(
                            large_subs,
                            [],
                            f"{slug}: unprobed stack frame >= 4096 B detected: {large_subs}",
                        )

    def test_offline_plugin_offset_verifier_self_test(self):
        script = ROOT / "scripts" / "verify_plugin_offsets.py"
        self.assertTrue(script.is_file())
        proc = subprocess.run(
            [sys.executable, str(script), "--self-test"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(proc.returncode, 0, f"verify_plugin_offsets --self-test failed:\n{proc.stdout}\n{proc.stderr}")
        self.assertIn("self-test build 27489676", proc.stdout)
        self.assertIn("self-test build 27427751", proc.stdout)
        self.assertIn("self-test build 27397682", proc.stdout)
        self.assertIn("self-test build 27366926", proc.stdout)
        self.assertIn("self-test build 27314317", proc.stdout)
        self.assertIn("self-test build 27184849", proc.stdout)
        self.assertIn("self-test build 27140130", proc.stdout)

    def test_staging_recipient_slot_patch_byte_contract(self):
        script = ROOT / "scripts" / "verify_plugin_offsets.py"
        spec = importlib.util.spec_from_file_location("dt_test_verify_plugin_offsets", script)
        assert spec and spec.loader
        verifier = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, {spec.name: verifier}):
            spec.loader.exec_module(verifier)

        cap_sites = {
            0xB2EE8B: (5, 2, 14, b"\x0f\x87"),  # Welcome compares slot - 1.
            0xB52619: (2, 7, 15, b"\x0f\x87"),
            0xB5BA49: (3, 7, 15, b"\x0f\x87"),
            0xB51A53: (3, 7, 15, b"\x0f\x87"),
            0xB51A61: (2, 7, 15, b"\x0f\x87"),
            0xB51A6E: (2, 7, 15, b"\x0f\x87"),
            0xB51DE0: (2, 7, 15, b"\x0f\x87"),
            0xB51DF0: (2, 7, 15, b"\x0f\x87"),
            0xB51DFD: (2, 7, 15, b"\x0f\x87"),
            0xB51E0D: (6, 7, 15, b"\x0f\x87"),
            0xB528D4: (2, 7, 15, b"\x77"),
        }
        slots = (-1, 0, 1, 3, 4, 7, 8, 15, 16, 0xFFFFFFFF)
        patch_names = ("kExpWelcome", "kExpPeerIdentity", "kExpOwnership", "kExpRoster", "kExpEmptyReplay")
        for build, delta in (("27314317", 0x17E40), ("27290801", 0), ("27267753", -0x39FC0), ("27184849", None), ("27140130", None)):
            with self.subTest(build=build):
                all_ops, _, errors = verifier.collect_plugin_ops(build)
                self.assertEqual(errors, [])
                patches = [
                    op for op in all_ops
                    if op.mod == "multiplayer-optimizations" and op.file == "mp_cap_16p.cpp"
                    and op.detail.startswith(patch_names) and op.detail != "kExpRosterCmp"
                ]
                if delta is None:
                    self.assertEqual(patches, [])
                    continue

                self.assertEqual(len(patches), 14)
                by_rva = {op.rva - delta: op for op in patches}
                self.assertEqual(by_rva.keys(), cap_sites.keys() | {0xB2F218, 0xB51A87, 0xB591DF})
                for site in (0xB51BBA, 0xB527C1, 0xB2BC37):  # Stock replay, bed and roster-tree guards.
                    self.assertFalse(any(op.rva <= site + delta < op.rva + op.length for op in all_ops))

                for rva, op in by_rva.items():
                    with self.subTest(rva=f"0x{op.rva:X}"):
                        before = op.expected_bytes or b""
                        after = op.replacement_bytes or b""
                        self.assertEqual(op.kind, "patch_bytes")
                        self.assertEqual(len(before), op.length)
                        self.assertEqual(len(after), op.length)
                        changes = [(i, old, new) for i, (old, new) in enumerate(zip(before, after)) if old != new]

                        if rva == 0xB2F218:
                            self.assertEqual(changes, [(2, 4, 16)])
                            self.assertEqual(before[:2], b"\x41\xb8")
                            continue
                        if rva == 0xB51A87:
                            self.assertEqual(changes, [(3, 3, 15), (8, 4, 16)])
                            self.assertEqual(before[4:8], b"\x76\x15\x41\xb8")
                            self.assertEqual(int.from_bytes(after[8:], "little"), after[3] + 1)
                            for slot in slots:
                                self.assertEqual((slot & 0xFFFFFFFF) <= after[3], 0 <= slot <= 15, slot)
                            continue
                        if rva == 0xB591DF:
                            self.assertEqual(before, bytes.fromhex("83 f8 07 0f 86 b5 fe ff ff"))
                            self.assertEqual(after, bytes.fromhex("83 f8 0f 0f 86 ac fe ff ff"))
                            fallthrough = op.rva + op.length
                            self.assertEqual(fallthrough, 0xB591E8 + delta)
                            stock_destination = fallthrough + int.from_bytes(before[-4:], "little", signed=True)
                            hooked_destination = fallthrough + int.from_bytes(after[-4:], "little", signed=True)
                            self.assertEqual(stock_destination, 0xB5909D + delta)
                            self.assertEqual(hooked_destination, 0xB59094 + delta)
                            self.assertTrue(any(
                                hook.mod == op.mod and hook.kind == "hook_jump" and hook.rva == hooked_destination
                                for hook in all_ops
                            ))
                            for slot in slots:
                                self.assertEqual((slot & 0xFFFFFFFF) <= after[2], 0 <= slot <= 15, slot)
                            continue

                        offset, old_max, new_max, branch = cap_sites[rva]
                        self.assertEqual(changes, [(offset, old_max, new_max)])
                        self.assertEqual(before[offset + 1:offset + 1 + len(branch)], branch)
                        is_welcome = rva == 0xB2EE8B
                        if is_welcome:
                            self.assertEqual(before[:3], b"\x8d\x46\xff")
                        min_slot = 1 if is_welcome else 0
                        stock_max = 3 if is_welcome else 7
                        for slot in slots:
                            operand = (slot - min_slot) & 0xFFFFFFFF
                            self.assertEqual(operand <= before[offset], min_slot <= slot <= stock_max, slot)
                            self.assertEqual(operand <= after[offset], min_slot <= slot <= 15, slot)


if __name__ == "__main__":
    unittest.main(verbosity=2)
