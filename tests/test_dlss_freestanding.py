"""Verify DLSS runtime plugin (dlss.dll) compiles & links freestanding Win64 COFF cleanly."""

from __future__ import annotations

from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DLSS_DIR = ROOT / "mods/dlss"
sys.path.insert(0, str(DLSS_DIR))
sys.path.insert(0, str(ROOT / "loader"))

import build as dlss_build  # noqa: E402
import verify  # noqa: E402


def make_stub_dxil(stage: int) -> bytes:
    """Minimal syntactically valid DXBC/DXIL 6.2 container for freestanding link verification."""
    part = b"DXIL" + struct.pack("<I", 4) + bytes((0x62, 0, stage, 0))
    total_size = 32 + 4 + len(part)
    header = b"DXBC" + (b"\x00" * 16) + struct.pack("<III", 1, total_size, 1) + struct.pack("<I", 36)
    return header + part


class TestDlssFreestanding(unittest.TestCase):
    def test_win64_freestanding_dll_compile_and_link(self):
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-objdump")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD cross-toolchain required for Win64 freestanding plugin check")

        with tempfile.TemporaryDirectory(prefix="dt-dlss-check-") as td:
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

            out_dll = work / "dlss.dll"
            dlss_build.build_dlss_dll(out_dll, shaders, dlss_preset="m")
            verify.verify_win64_dll(out_dll)

            dump = subprocess.run(
                ["llvm-objdump", "-p", str(out_dll)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout
            imports = {m.lower() for m in re.findall(r"DLL Name:\s*(\S+)", dump)}
            self.assertEqual(imports, {"kernel32.dll"}, f"Unexpected dlss.dll imports: {imports}")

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
            self.assertEqual(exports, {"dt_mod_init"}, f"Unexpected dlss.dll exports: {exports}")
            # Confirm 2.7 MiB history buffers stay virtual (.bss), keeping raw DLL compact (< 256 KiB).
            self.assertLess(out_dll.stat().st_size, 256 * 1024)


if __name__ == "__main__":
    unittest.main(verbosity=2)
