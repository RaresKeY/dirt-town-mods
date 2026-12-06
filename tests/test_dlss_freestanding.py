"""Verify all DLSS C++20/x86-64 hook sources compile freestanding with zero CRT or relocations."""

from __future__ import annotations

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DLSS_DIR = ROOT / "mods/dlss"
SRC_DIR = DLSS_DIR / "src"
sys.path.insert(0, str(DLSS_DIR))

import build as dlss_build  # noqa: E402


class TestDlssFreestanding(unittest.TestCase):
    def test_freestanding_compile_and_zero_relocations(self):
        if sys.platform != "linux" or not shutil.which("clang++") or not shutil.which("as") or not shutil.which("readelf"):
            self.skipTest("Linux clang++/binutils toolchain required for freestanding hook check")

        cxx_flags = [
            "clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
            "-ffreestanding", "-fno-exceptions", "-fno-unwind-tables",
            "-fno-asynchronous-unwind-tables", "-fno-stack-protector",
            "-DDT_PROBE_NGX", "-DDT_PRESENT_NGX", "-DDT_PRESENT_TEMPORAL",
            "-DDT_DLSS_PRESET=13u",
            "-DDT_TRACK_RIGID", "-DDT_REPLAY_RIGID", "-DDT_REPLAY_SKIN",
        ]
        asm_defs = [
            "--defsym", "DT_JITTER=1",
            "--defsym", "DT_COMPUTE=1",
            "--defsym", "DT_PRESENT_TEMPORAL=1",
            "--defsym", "DT_TRACK_RIGID=1",
            "--defsym", "DT_REPLAY_RIGID=1",
            "--defsym", "DT_REPLAY_SKIN=1",
        ]

        with tempfile.TemporaryDirectory(prefix="dt-dlss-check-") as td:
            work = Path(td)
            for asm_name in dlss_build.ASM_SOURCES:
                obj = work / f"{asm_name}.o"
                r = subprocess.run(
                    ["as", "--64", *asm_defs, "-o", str(obj), str(SRC_DIR / asm_name)],
                    capture_output=True, text=True, timeout=30,
                )
                self.assertEqual(r.returncode, 0, f"{asm_name} assembly failed:\n{r.stderr}")

            for cpp_name in dlss_build.CPP_SOURCES:
                obj = work / f"{cpp_name}.o"
                r = subprocess.run(
                    [*cxx_flags, "-c", str(SRC_DIR / cpp_name), "-o", str(obj)],
                    capture_output=True, text=True, timeout=30,
                )
                self.assertEqual(r.returncode, 0, f"{cpp_name} compile failed:\n{r.stderr}")

                sec = subprocess.run(["readelf", "-S", str(obj)], check=True, capture_output=True, text=True)
                bad_secs = [
                    line.strip() for line in sec.stdout.splitlines()
                    if any(tok in line for tok in (" .data", " .bss", " .got"))
                ]
                self.assertEqual(bad_secs, [], f"{cpp_name} emitted unrelocated sections: {bad_secs}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
