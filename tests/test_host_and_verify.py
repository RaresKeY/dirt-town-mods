"""Tests for PE/SHA-256 verification and clean-room runtime host (version.dll) builds."""

from __future__ import annotations

import importlib.util
import os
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
from core import LOADER_VERSION  # noqa: E402


EXPECTED_VERSION_EXPORTS = {
    "GetFileVersionInfoA",
    "GetFileVersionInfoByHandle",
    "GetFileVersionInfoExA",
    "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA",
    "GetFileVersionInfoSizeExA",
    "GetFileVersionInfoSizeExW",
    "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW",
    "VerFindFileA",
    "VerFindFileW",
    "VerInstallFileA",
    "VerInstallFileW",
    "VerLanguageNameA",
    "VerLanguageNameW",
    "VerQueryValueA",
    "VerQueryValueW",
    "ModLoaderApi",
    "ModLoaderNoticeBottom",
    "ModLoaderVersion",
    "ModLoaderMachineDisplay",
}

EXPECTED_CHAINLOAD_ORDINALS = {
    "ModLoaderApi": 18,
    "ModLoaderNoticeBottom": 19,
    "ModLoaderVersion": 20,
    "ModLoaderMachineDisplay": 21,
}


def make_minimal_win64_pe(is_dll: bool = True, machine: int = 0x8664, opt_magic: int = 0x20B) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    chars = 0x2022 if is_dll else 0x0022
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, machine, 0, 0, 0, 0, 0xF0, chars)
    struct.pack_into("<H", buf, pe_off + 24, opt_magic)
    return bytes(buf)


def parse_pe_imports_and_exports(dll_path: Path) -> tuple[set[str], dict[str, int]]:
    out = subprocess.run(
        ["llvm-objdump", "-p", str(dll_path)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    imports = {m.lower() for m in re.findall(r"DLL Name:\s*(\S+)", out)}
    exports: dict[str, int] = {}
    in_exports = False
    for line in out.splitlines():
        if "Export Table:" in line:
            in_exports = True
            continue
        if in_exports:
            if line.strip() == "" and exports:
                break
            m = re.match(r"^\s*(\d+)\s+0x[0-9a-fA-F]+\s+(\S+)\s*$", line)
            if m:
                exports[m.group(2)] = int(m.group(1))
    return imports, exports


class TestHostAndVerify(unittest.TestCase):
    def test_verify_win64_dll_accepts_and_rejects(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            good = root / "good.dll"
            good.write_bytes(make_minimal_win64_pe(is_dll=True))
            verify.verify_win64_dll(good)

            not_dll = root / "app.exe"
            not_dll.write_bytes(make_minimal_win64_pe(is_dll=False))
            with self.assertRaises(ValueError):
                verify.verify_win64_dll(not_dll)

            x86 = root / "x86.dll"
            x86.write_bytes(make_minimal_win64_pe(is_dll=True, machine=0x14C, opt_magic=0x10B))
            with self.assertRaises(ValueError):
                verify.verify_win64_dll(x86)

            junk = root / "junk.dll"
            junk.write_bytes(b"not a PE file")
            with self.assertRaises(ValueError):
                verify.verify_win64_dll(junk)

    def test_read_verified_provider(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "vendor.dll"
            payload = b"VENDOR_BINARY_CONTENT"
            p.write_bytes(payload)
            digest = verify.sha256_bytes(payload)
            name, data = verify.read_verified_provider(p, "nvngx_dlss.dll", digest, "NVIDIA DLSS")
            self.assertEqual(name, "nvngx_dlss.dll")
            self.assertEqual(data, payload)
            with self.assertRaises(ValueError):
                verify.read_verified_provider(p, "nvngx_dlss.dll", "0" * 64, "NVIDIA DLSS")

    def test_host_version_dll_builds_cleanly(self):
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-objdump")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD cross-toolchain required to build version.dll")

        spec = importlib.util.spec_from_file_location("dt_host_build", ROOT / "host/build.py")
        assert spec and spec.loader
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        with tempfile.TemporaryDirectory(prefix="dt-host-test-") as td:
            out_dll = Path(td) / "version.dll"
            mod.build_host_dll(out_dll)
            verify.verify_win64_dll(out_dll)
            dll_bytes = out_dll.read_bytes()
            self.assertIn(b"Dirt Town Native Mod Loader runtime host", dll_bytes)
            self.assertIn(f"Dirt Town Native Mod Loader runtime host v{LOADER_VERSION} (ABI v1) starting".encode(), dll_bytes)
            self.assertIn(b"Built-in MODS menu active", dll_bytes)
            imports, exports = parse_pe_imports_and_exports(out_dll)
            self.assertEqual(imports, {"kernel32.dll"}, f"Unexpected host imports: {imports}")
            self.assertEqual(len(exports), 21, f"Expected 21 exports, got {len(exports)}: {exports}")
            self.assertEqual(set(exports.keys()), EXPECTED_VERSION_EXPORTS, f"Host exports mismatch: {exports}")
            for name, ordinal in EXPECTED_CHAINLOAD_ORDINALS.items():
                self.assertEqual(exports.get(name), ordinal, f"Export {name} ordinal mismatch: {exports}")

    def test_host_core_native_asan_ubsan(self):
        cxx_override = os.environ.get("CXX")
        cxx = (shutil.which(cxx_override) if cxx_override else
               shutil.which("clang++") or shutil.which("g++") or shutil.which("c++"))
        if cxx is None:
            if cxx_override:
                self.fail(f"Requested CXX compiler is unavailable: {cxx_override}")
            self.skipTest("Host C++20 compiler required for host_core unit suite")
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
            platform_flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"])
        with tempfile.TemporaryDirectory(prefix="dt-host-core-test-") as td:
            exe = Path(td) / ("test_host_core.exe" if is_win else "test_host_core")
            comp = subprocess.run(
                [
                    cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                    *platform_flags,
                    f"-I{ROOT / 'sdk'}",
                    f"-I{ROOT / 'host'}",
                    str(ROOT / "host/tests/test_host_core.cpp"),
                    *link_flags,
                    "-o", str(exe),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(
                comp.returncode,
                0,
                f"host_core compile failed ({comp.returncode}):\n{comp.stdout}\n{comp.stderr}",
            )
            proc = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                proc.returncode,
                0,
                f"host_core test failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}",
            )
            for expected in (
                "test_mod_status_provider_checks_and_large_manifest",
                "test_validate_mod_choices_ex_and_patch_overlap",
                "test_mod_settings_pagination",
                "test_exe_hash_cache_and_pe_invalidation",
                "test_own_host_signature_and_instance_event_name",
                "test_chainload_autodiscover_dual_abi_and_external_call_gate",
                "test_ui_config_hotkeys_and_ingame_control_supersession",
                "test_multiplayer_scope_coop_summary_and_filtering",
                "test_resolve_missing_dependencies_atomic",
                "test_ingame_toml_roundtrip_chainload_and_stale_hash",
                "test_diagnostics_report_completeness_and_privacy",
                "test_scaled_capacity_16_chainloads_and_256_mods",
                "test_aob_pattern_string_xref_and_commit_id",
                "test_iat_mods_virtualization_and_pe64_patching",
                "ALL HOST CORE TESTS PASSED!",
            ):
                self.assertIn(expected, proc.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
