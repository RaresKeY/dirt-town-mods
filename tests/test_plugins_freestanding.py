"""Verify all standalone native plugins compile & link freestanding Win64 COFF DLLs cleanly."""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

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


def inspect_pe(dll_path: Path) -> tuple[set[str], set[str]]:
    dump = subprocess.run(
        ["llvm-objdump", "-p", str(dll_path)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    imports = {m.lower() for m in re.findall(r"DLL Name:\s*(\S+)", dump)}
    exports: set[str] = set()
    in_exp = False
    for line in dump.splitlines():
        if "Export Table:" in line:
            in_exp = True
            continue
        if in_exp:
            if line.strip() == "" and exports:
                break
            m = re.match(r"^\s*\d+\s+0x[0-9a-fA-F]+\s+(\S+)\s*$", line)
            if m:
                exports.add(m.group(1))
    return imports, exports


class TestAllPluginsFreestanding(unittest.TestCase):
    def test_all_mod_manifests_valid_schema_v2(self):
        mods_root = ROOT / "mods"
        found = sorted(p.name for p in mods_root.iterdir() if p.is_dir() and (p / "mod.json").is_file())
        self.assertEqual(found, ["dlss", "fsr", "ingame-control", "outlines", "resolution-picker", "tow-optimization"])
        for slug in found:
            meta = json.loads((mods_root / slug / "mod.json").read_text(encoding="utf-8"))
            self.assertEqual(meta["schema"], 2)
            self.assertEqual(meta["id"], slug)
            self.assertEqual(meta["plugin"]["abi_version"], 1)
            self.assertTrue(meta["plugin"]["dll"].endswith(".dll"))

    def test_all_plugins_compile_and_link_win64_freestanding(self):
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-objdump")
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

            checks = (
                ("dlss", "dlss.dll", True, 256 * 1024),
                ("fsr", "fsr.dll", True, 256 * 1024),
                ("ingame-control", "ingame_control.dll", False, 64 * 1024),
                ("outlines", "outlines.dll", False, 64 * 1024),
                ("resolution-picker", "resolution_picker.dll", False, 64 * 1024),
                ("tow-optimization", "tow_optimization.dll", False, 256 * 1024),
            )
            for slug, dll_name, needs_shaders, max_bytes in checks:
                with self.subTest(plugin=slug):
                    builder = load_builder(slug)
                    out_dll = work / slug / dll_name
                    if needs_shaders:
                        if hasattr(builder, "build_dlss_dll"):
                            builder.build_dlss_dll(out_dll, shaders, dlss_preset="m")
                        else:
                            builder.build_fsr_dll(out_dll, shaders)
                    else:
                        builder.build_plugin_dll(out_dll)
                    verify.verify_win64_dll(out_dll)
                    imports, exports = inspect_pe(out_dll)
                    expected_imports = set() if slug == "ingame-control" else {"kernel32.dll"}
                    self.assertEqual(imports, expected_imports, f"{slug}: unexpected imports {imports}")
                    self.assertEqual(exports, {"dt_mod_init"}, f"{slug}: unexpected exports {exports}")
                    self.assertLess(out_dll.stat().st_size, max_bytes, f"{slug}: unexpectedly large DLL")


if __name__ == "__main__":
    unittest.main(verbosity=2)
