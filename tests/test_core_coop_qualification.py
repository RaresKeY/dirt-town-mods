"""Focused ASan/UBSan/TSan and source-contract qualification tests for
core-optimizations (cold D3D12 PSO, integrated Gen-1/Gen-2 tow solver) and
multiplayer-optimizations (16-player co-op & upper-slot qualification).
"""

from __future__ import annotations

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


def _pick_cxx() -> str | None:
    for candidate in ("clang++", "g++"):
        path = shutil.which(candidate)
        if path:
            return path
    return None


class TestCoreCoopQualification(unittest.TestCase):
    def _compile_and_run(
        self,
        name: str,
        sources: list[Path],
        include_dirs: list[Path],
        extra_flags: list[str],
        sanitizers: str = "address,undefined",
    ) -> str:
        if sys.platform == "win32":
            self.skipTest("Linux sanitizer qualification runs on POSIX hosts")
        cxx = _pick_cxx()
        if cxx is None:
            self.skipTest("C++20 host compiler required")
        with tempfile.TemporaryDirectory(prefix=f"dt-core-coop-{name}-") as td:
            exe = Path(td) / name
            cmd = [
                cxx,
                "-std=c++20",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-fsanitize={sanitizers}",
                "-fno-sanitize-recover=all",
                *extra_flags,
                *(f"-I{inc}" for inc in include_dirs),
                *(str(src) for src in sources),
                "-lpthread",
                "-lm",
                "-o",
                str(exe),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(
                comp.returncode,
                0,
                f"{name} compile failed ({comp.returncode}):\n{comp.stdout}\n{comp.stderr}",
            )
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                run.returncode,
                0,
                f"{name} execution failed ({run.returncode}):\n{run.stdout}\n{run.stderr}",
            )
            return run.stdout

    def test_cold_pso_asan_ubsan(self):
        out = self._compile_and_run(
            "test_shader_compile_opt_asan",
            [ROOT / "mods/core-optimizations/tests/test_shader_compile_opt.cpp"],
            [ROOT / "mods/core-optimizations/src"],
            ["-DDT_CORE_OPT_HOST_TEST"],
            sanitizers="address,undefined",
        )
        self.assertIn("[PASS] test_shader_async_mode", out)
        self.assertIn("[PASS] test_cold_pso_modes_failure_and_uaf_safety", out)
        self.assertIn("ALL SHADER COMPILE OPT TESTS PASSED!", out)

    def test_cold_pso_tsan(self):
        if sys.platform == "win32" or shutil.which("clang++") is None:
            self.skipTest("clang++ on Linux required for TSan cold PSO verification")
        with tempfile.TemporaryDirectory(prefix="dt-core-coop-pso-tsan-") as td:
            exe = Path(td) / "test_shader_compile_opt_tsan"
            cmd = [
                "clang++",
                "-std=c++20",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-fsanitize=thread",
                "-DDT_CORE_OPT_HOST_TEST",
                f"-I{ROOT / 'mods/core-optimizations/src'}",
                str(ROOT / "mods/core-optimizations/tests/test_shader_compile_opt.cpp"),
                "-lpthread",
                "-o",
                str(exe),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(
                comp.returncode,
                0,
                f"TSan compile failed:\n{comp.stdout}\n{comp.stderr}",
            )
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                run.returncode,
                0,
                f"TSan run failed:\n{run.stdout}\n{run.stderr}",
            )
            self.assertIn("ALL SHADER COMPILE OPT TESTS PASSED!", run.stdout)

    def test_tow_loaded_multichain_gen1_and_handoff_asan(self):
        out = self._compile_and_run(
            "test_tow_load_and_handoff",
            [
                ROOT / "mods/core-optimizations/tests/test_tow_load_and_handoff.cpp",
                ROOT / "mods/core-optimizations/src/structured_solver.cpp",
                ROOT / "mods/core-optimizations/src/contact_and_pipeline.cpp",
            ],
            [ROOT / "mods/core-optimizations/src"],
            ["-mavx2", "-mfma"],
            sanitizers="address,undefined",
        )
        self.assertIn("[PASS] test_loaded_multichain_gen1_parity_and_schur_epoch_reset", out)

    def test_tow_pipeline_and_gen2_loaded_asan(self):
        out_pipe = self._compile_and_run(
            "test_tow_pipeline_asan",
            [ROOT / "mods/core-optimizations/tests/test_tow_pipeline.cpp"],
            [ROOT / "mods/core-optimizations/src"],
            ["-mavx2", "-mfma"],
            sanitizers="address,undefined",
        )
        self.assertIn("ALL tow_pipeline host tests PASSED.", out_pipe)

        out_gen2 = self._compile_and_run(
            "test_gen2_solver_asan",
            [ROOT / "mods/core-optimizations/tests/test_gen2_solver.cpp"],
            [ROOT / "mods/core-optimizations/src"],
            ["-mavx2", "-mfma"],
            sanitizers="address,undefined",
        )
        self.assertIn("ALL tow_optimization Gen-2 ASan+UBSan differential tests PASSED.", out_gen2)

        out_skip = self._compile_and_run(
            "test_core_tow_partial_skip_asan",
            [ROOT / "mods/core-optimizations/tests/test_core_tow_partial_skip.cpp"],
            [ROOT / "mods/core-optimizations/src", ROOT / "sdk"],
            [],
            sanitizers="address,undefined",
        )
        self.assertIn("Build 27601761 passed the tow preflight and installation tests (5 sites).", out_skip)

    def test_16p_coop_lifecycle_and_sync_asan(self):
        out = self._compile_and_run(
            "test_mp_cap_and_ghost_asan",
            [ROOT / "mods/multiplayer-optimizations/tests/test_mp_cap_and_ghost.cpp"],
            [ROOT / "mods/multiplayer-optimizations/src"],
            ["-mf16c", "-DDT_MP_OPT_HOST_TEST"],
            sanitizers="address,undefined",
        )
        self.assertIn("ALL 16P CAP, WIRE EXTENSION & GHOST/STATE TESTS PASSED!", out)

        out_chain = self._compile_and_run(
            "test_mp_chain_net_opt_asan",
            [ROOT / "mods/multiplayer-optimizations/tests/test_mp_chain_net_opt.cpp"],
            [ROOT / "mods/multiplayer-optimizations/src"],
            ["-DDT_MP_OPT_HOST_TEST"],
            sanitizers="address,undefined",
        )
        self.assertIn("ALL mp_chain_net_opt tests passed.", out_chain)

        out_terrain = self._compile_and_run(
            "test_mp_terrain_opt_asan",
            [ROOT / "mods/multiplayer-optimizations/tests/test_mp_terrain_opt.cpp"],
            [ROOT / "mods/multiplayer-optimizations/src"],
            ["-DDT_MP_OPT_HOST_TEST"],
            sanitizers="address,undefined",
        )
        self.assertIn("ALL mp_terrain_opt host tests PASSED.", out_terrain)

    def test_source_safety_and_27601761_contracts(self):
        shader_hdr = (ROOT / "mods/core-optimizations/src/shader_compile_opt.h").read_text(encoding="utf-8")
        shader_cpp = (ROOT / "mods/core-optimizations/src/shader_compile_opt.cpp").read_text(encoding="utf-8")
        self.assertIn("return ShaderAsyncMode::ComputeOnly;", shader_hdr)
        self.assertIn("end_wait_and_reclaim", shader_hdr)
        self.assertIn("rollback_reserved_async", shader_hdr)
        self.assertNotIn("WakeConditionVariable(&g_pipe_cv)", shader_cpp)
        self.assertIn("WakeAllConditionVariable(&g_pipe_cv)", shader_cpp)

        chain_hdr = (ROOT / "mods/core-optimizations/src/chain_types.h").read_text(encoding="utf-8")
        self.assertIn("uint32_t epoch;", chain_hdr)

        mp_cap = (ROOT / "mods/multiplayer-optimizations/src/mp_cap_16p.cpp").read_text(encoding="utf-8")
        self.assertIn("0xB89F23u", mp_cap)
        self.assertIn("dt_cap_sid2_not_host = api->resolve_rva(0xBBD0FFu);", mp_cap)
        self.assertIn("emit_dt_cap_sid3_peer_status dt_cap_sid3_peer_status_27601761_asm, 0x13D70, %rsi", mp_cap)
        self.assertIn("dt_cap_bed_reconcile_27601761_asm", mp_cap)


if __name__ == "__main__":
    unittest.main(verbosity=2)
