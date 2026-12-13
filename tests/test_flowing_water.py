"""Unit tests for Dirt Town Flowing Water manifest, C++ ASan core/texture suite, freestanding DLL, and loader coexistence."""

from __future__ import annotations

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
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import dxilpatch  # noqa: E402
from verify import sha256_bytes  # noqa: E402


def _make_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


class TestFlowingWater(unittest.TestCase):
    def test_manifest_schema_v2_and_zero_conflicts(self) -> None:
        fw_dir = ROOT / "mods" / "flowing-water"
        meta = json.loads((fw_dir / "mod.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["schema"], 2)
        self.assertEqual(meta["id"], "flowing-water")
        self.assertEqual(meta["name"], "Dirt Town Flowing Water")
        self.assertEqual(meta["plugin"]["dll"], "flowing_water.dll")
        self.assertEqual(meta["plugin"]["abi_version"], 1)
        self.assertEqual(meta["plugin"]["priority"], 36)
        self.assertEqual(meta["shader_pack"]["patches_dir"], "patches")
        self.assertEqual(meta["conflicts"], [])
        self.assertIn("27184849", meta["supported_steam_builds"])
        self.assertIn("27140130", meta["supported_steam_builds"])
        # Must NOT ship a mod.toml so external-pack scanners never treat it as a materials sub-pack
        self.assertFalse((fw_dir / "mod.toml").exists())

    def test_cpp_core_and_texture_asan(self) -> None:
        cxx_override = os.environ.get("CXX")
        if cxx_override:
            cxx = shutil.which(cxx_override)
        else:
            cxx = shutil.which("clang++") or shutil.which("g++") or shutil.which("c++")
        if cxx is None:
            if cxx_override:
                self.fail(f"Requested CXX compiler is unavailable: {cxx_override}")
            self.skipTest("Host C++20 compiler required for flowing-water C++ unit tests")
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
                link_flags.append("-Wl,--stack,8388608")
        else:
            platform_flags.extend(["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
            link_flags.append("-lm")
        fw_dir = ROOT / "mods" / "flowing-water"
        with tempfile.TemporaryDirectory(prefix="dt-fw-asan-") as td:
            exe = Path(td) / ("test_fw.exe" if is_win else "test_fw")
            comp = subprocess.run(
                [
                    cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                    *platform_flags,
                    str(fw_dir / "tests/test_flowing_water.cpp"),
                    str(fw_dir / "src/fw_core.cpp"),
                    *link_flags, "-o", str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(
                comp.returncode,
                0,
                f"flowing-water compile failed ({comp.returncode}):\n{comp.stdout}\n{comp.stderr}",
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                res.returncode,
                0,
                f"flowing-water C++ test failed ({res.returncode}):\n{res.stdout}\n{res.stderr}",
            )
            self.assertIn("ALL flowing-water C++ tests PASSED!", res.stdout)

    def test_freestanding_win64_dll_build(self) -> None:
        tools = ("clang++", "lld-link", "llvm-dlltool", "llvm-objdump")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD cross-toolchain required for Win64 freestanding DLL check")
        fw_dir = ROOT / "mods" / "flowing-water"
        with tempfile.TemporaryDirectory(prefix="dt-fw-dll-") as td:
            out_dll = Path(td) / "flowing_water.dll"
            subprocess.run(
                [sys.executable, str(fw_dir / "build.py"), "--out", str(out_dll)],
                check=True,
            )
            self.assertTrue(out_dll.is_file())
            dump = subprocess.run(
                ["llvm-objdump", "-p", str(out_dll)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout
            imports = {m.lower() for m in re.findall(r"DLL Name:\s*(\S+)", dump)}
            self.assertEqual(imports, {"kernel32.dll"})
            self.assertIn("dt_mod_init", dump)
            m_pdata = re.search(r"Entry 3\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+Exception Directory", dump)
            self.assertIsNotNone(m_pdata)
            self.assertGreater(int(m_pdata.group(1), 16), 0)

    def test_loader_import_deploy_coexistence_with_visual_overhaul(self) -> None:
        stock_exe = b"SYNTH_STOCK_EXE_FW_" + bytes(range(64))
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_wf = b"DXBC" + bytes((i * 13 + 7) & 0xFF for i in range(512))
        stock_wp = b"DXBC" + bytes((i * 23 + 9) & 0xFF for i in range(512))
        stock_wc = b"DXBC" + bytes((i * 31 + 11) & 0xFF for i in range(512))
        stock_mesh = b"DXBC" + bytes((i * 17 + 3) & 0xFF for i in range(512))

        mod_wf = b"DXBC" + b"MOD_WATER_FS____" + stock_wf[20:]
        mod_wp = b"DXBC" + b"MOD_WATER_PATCH_" + stock_wp[20:]
        mod_wc = b"DXBC" + b"MOD_WATER_CULV__" + stock_wc[20:]
        mod_mesh = b"DXBC" + b"MOD_VO_MESH_FS__" + stock_mesh[20:]

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(_make_win64_dll(b"HOST"))

            game_dir = root / "Dirt Town"
            (game_dir / "shaders").mkdir(parents=True)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "shaders/water_fs.dxil").write_bytes(stock_wf)
            (game_dir / "shaders/water_patch_fs.dxil").write_bytes(stock_wp)
            (game_dir / "shaders/water_patch_culvert_fs.dxil").write_bytes(stock_wc)
            (game_dir / "shaders/mesh_fs.dxil").write_bytes(stock_mesh)
            data_dir = root / "data"

            fw_manifest = {
                "schema": 2,
                "id": "flowing-water",
                "name": "Dirt Town Flowing Water",
                "version": "1.0.0",
                "summary": "2D Flowing Water",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "flowing_water.dll", "abi_version": 1, "priority": 36},
                "shader_pack": {"patches_dir": "patches", "priority": 115},
                "conflicts": [],
                "providers": [],
            }
            fw_zip = root / "flowing-water.zip"
            with zipfile.ZipFile(fw_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(fw_manifest, indent=2))
                zf.writestr("flowing_water.dll", _make_win64_dll(b"FW_RT"))
                zf.writestr("patches/water_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_wf, mod_wf))
                zf.writestr("patches/water_patch_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_wp, mod_wp))
                zf.writestr("patches/water_patch_culvert_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_wc, mod_wc))

            vo_manifest = {
                "schema": 2,
                "id": "visual-overhaul",
                "name": "Dirt Town Visual Overhaul",
                "version": "1.0.0",
                "summary": "Visual Overhaul",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "visual_overhaul.dll", "abi_version": 1, "priority": 38},
                "shader_pack": {"patches_dir": "patches", "priority": 110},
                "conflicts": ["materials", "heavy-shaders"],
                "providers": [],
            }
            vo_zip = root / "visual-overhaul.zip"
            with zipfile.ZipFile(vo_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(vo_manifest, indent=2))
                zf.writestr("visual_overhaul.dll", _make_win64_dll(b"VO_RT"))
                zf.writestr("patches/mesh_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_mesh, mod_mesh))

            pkg_fw = core.import_mod_zip(fw_zip, data_dir)
            pkg_vo = core.import_mod_zip(vo_zip, data_dir)
            self.assertTrue(pkg_fw.is_plugin and pkg_fw.is_shader_pack)
            self.assertTrue(pkg_vo.is_plugin and pkg_vo.is_shader_pack)

            mods = {m.id: m for m in core.discover_mods(kit_dir, data_dir)}
            self.assertIn("flowing-water", mods)
            self.assertIn("visual-overhaul", mods)

            # Deploy BOTH simultaneously and verify zero conflicts + reconstructed DXILs!
            state = core.deploy_to_steam(
                game_dir,
                [mods["visual-overhaul"], mods["flowing-water"]],
                kit_dir,
                data_dir,
                LOADER_DIR,
                verify_depot=False,
            )
            self.assertEqual(set(state["enabled_mods"]), {"visual-overhaul", "flowing-water"})
            self.assertEqual((game_dir / "mods/flowing-water/shaders/water_fs.dxil").read_bytes(), mod_wf)
            self.assertEqual((game_dir / "mods/flowing-water/shaders/water_patch_fs.dxil").read_bytes(), mod_wp)
            self.assertEqual((game_dir / "mods/flowing-water/shaders/water_patch_culvert_fs.dxil").read_bytes(), mod_wc)
            self.assertEqual((game_dir / "mods/visual-overhaul/shaders/mesh_fs.dxil").read_bytes(), mod_mesh)
            dt_mods_txt = (game_dir / "dt_mods.toml").read_text(encoding="utf-8")
            self.assertIn('"flowing-water" = true', dt_mods_txt)
            self.assertIn('"visual-overhaul" = true', dt_mods_txt)

            # Clean uninstall removes all deployed files
            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((game_dir / "mods/flowing-water").exists())
            self.assertFalse((game_dir / "version.dll").exists())


if __name__ == "__main__":
    unittest.main()
