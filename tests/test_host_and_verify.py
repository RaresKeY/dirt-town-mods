"""Tests for PE/SHA-256 verification and clean-room runtime host (version.dll) builds."""

from __future__ import annotations

import importlib.util
import io
import json
import os
from contextlib import redirect_stdout
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))

import verify  # noqa: E402
import core  # noqa: E402
from core import LOADER_VERSION  # noqa: E402

MIN_REALISTIC_PE_TIMESTAMP = 1767225600  # 2026-01-01T00:00:00Z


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


def compute_pe_checksum(data: bytes) -> int:
    """Compute standard Windows PE optional-header CheckSum (ImageHlp CheckSumMappedFile)."""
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


def parse_pe_conventions(dll_path: Path) -> dict[str, object]:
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
        tools = ("clang", "clang++", "lld-link", "llvm-dlltool", "llvm-rc", "llvm-objdump")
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
            self.assertIn("Small Loop Works".encode("utf-16le"), dll_bytes)
            self.assertIn("Dirt Town Universal Mod Loader".encode("utf-16le"), dll_bytes)

            imports, exports = parse_pe_imports_and_exports(out_dll)
            self.assertEqual(imports, {"kernel32.dll"}, f"Unexpected host imports: {imports}")
            self.assertEqual(len(exports), 21, f"Expected 21 exports, got {len(exports)}: {exports}")
            self.assertEqual(set(exports.keys()), EXPECTED_VERSION_EXPORTS, f"Host exports mismatch: {exports}")
            for name, ordinal in EXPECTED_CHAINLOAD_ORDINALS.items():
                self.assertEqual(exports.get(name), ordinal, f"Export {name} ordinal mismatch: {exports}")

            # Verify PE false-positive hardening conventions.
            pe = parse_pe_conventions(out_dll)
            self.assertGreater(pe["checksum"], 0, "version.dll PE CheckSum must be non-zero (/release)")
            self.assertEqual(pe["checksum"], pe["computed_checksum"], "version.dll PE CheckSum mismatch")
            self.assertGreaterEqual(
                pe["timestamp"], MIN_REALISTIC_PE_TIMESTAMP,
                f"version.dll TimeDateStamp must be realistic (>= 2026), got {pe['timestamp']}",
            )
            self.assertNotEqual(
                (pe["major_image_version"], pe["minor_image_version"]), (0, 0),
                "version.dll ImageVersion must be non-zero",
            )
            sections = pe["sections"]
            self.assertIn(".rsrc", sections, "version.dll missing .rsrc VS_VERSION_INFO section")
            self.assertGreater(sections[".rsrc"][0], 0, "version.dll .rsrc VirtualSize must be > 0")
            self.assertIn(".data", sections)
            self.assertLess(
                sections[".data"][0], 64 * 1024,
                f"version.dll .data VirtualSize too large ({sections['.data'][0]} B >= 64 KiB)",
            )
            ratio = pe["size_of_image"] / pe["file_size"]
            self.assertLess(
                ratio, 2.0,
                f"version.dll SizeOfImage/FileSize ratio too high ({ratio:.2f}x >= 2.0x)",
            )
            dump_p = subprocess.run(
                ["llvm-objdump", "-p", str(out_dll)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout
            self.assertNotIn("OutputDebugStringA", dump_p, "version.dll must not import OutputDebugStringA")

    def test_pe_metadata_helper_conventions(self):
        spec = importlib.util.spec_from_file_location("dt_pe_meta_test", ROOT / "scripts/pe_metadata.py")
        assert spec and spec.loader
        pe_meta = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(pe_meta)
        old_env = os.environ.get("SOURCE_DATE_EPOCH")
        try:
            os.environ.pop("SOURCE_DATE_EPOCH", None)
            self.assertGreaterEqual(pe_meta.resolve_pe_timestamp(), MIN_REALISTIC_PE_TIMESTAMP)
            os.environ["SOURCE_DATE_EPOCH"] = "1797600000"
            self.assertEqual(pe_meta.resolve_pe_timestamp(), 1797600000)
        finally:
            if old_env is None:
                os.environ.pop("SOURCE_DATE_EPOCH", None)
            else:
                os.environ["SOURCE_DATE_EPOCH"] = old_env
        self.assertEqual(pe_meta.parse_version_tuple("0.7.5"), (0, 7, 5, 0))
        self.assertEqual(pe_meta.parse_version_tuple("0.7.5.1"), (0, 7, 5, 1))
        self.assertLessEqual(
            pe_meta.parse_version_tuple("0.7.5"),
            pe_meta.parse_version_tuple("0.7.5.1"),
        )
        if shutil.which("llvm-rc"):
            with tempfile.TemporaryDirectory(prefix="dt-pe-meta-") as td:
                args = pe_meta.pe_link_args_for_mod(ROOT / "mods/outlines", Path(td))
                self.assertIn("/release", args)
                self.assertTrue(any(a.startswith("/timestamp:") for a in args))
                self.assertTrue(any(a.startswith("/version:") for a in args))
                self.assertFalse(any("cetcompat" in a.lower() for a in args))
                self.assertTrue(Path(args[-1]).is_file())

    def test_staging5_27700264_manifest_registered(self):
        self.assertEqual(verify.STAGING_BUILD_27700264, "27700264")
        self.assertEqual(
            verify.KNOWN_STOCK_BUILDS[verify.STOCK_EXE_27700264_SHA256],
            ("27700264", "stock-files-27700264.sha256"),
        )
        self.assertEqual(verify.format_build_label("27700264"), "Staging5 27700264")
        manifest = core.load_stock_manifest(ROOT / "loader", "stock-files-27700264.sha256")
        self.assertEqual(len(manifest), 139)
        self.assertEqual(manifest["dirttown.exe"], verify.STOCK_EXE_27700264_SHA256)
        self.assertIn(verify.STOCK_EXE_27700264_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core._GAME_COMMITS.get(verify.STOCK_EXE_27700264_SHA256), "d92831bb5c11")

    def test_staging4_27634278_manifest_registered(self):
        self.assertEqual(verify.STAGING_BUILD_27634278, "27634278")
        self.assertEqual(
            verify.KNOWN_STOCK_BUILDS[verify.STOCK_EXE_27634278_SHA256],
            ("27634278", "stock-files-27634278.sha256"),
        )
        self.assertEqual(verify.format_build_label("27634278"), "Staging4 27634278")
        manifest = core.load_stock_manifest(ROOT / "loader", "stock-files-27634278.sha256")
        self.assertEqual(len(manifest), 139)
        self.assertEqual(manifest["dirttown.exe"], verify.STOCK_EXE_27634278_SHA256)
        self.assertIn(verify.STOCK_EXE_27634278_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core._GAME_COMMITS.get(verify.STOCK_EXE_27634278_SHA256), "778e4f870e24")

    def test_staging4_27601761_manifest_registered(self):
        self.assertEqual(verify.STAGING_BUILD_27601761, "27601761")
        self.assertEqual(
            verify.KNOWN_STOCK_BUILDS[verify.STOCK_EXE_27601761_SHA256],
            ("27601761", "stock-files-27601761.sha256"),
        )
        self.assertEqual(verify.format_build_label("27601761"), "Staging4 27601761")
        manifest = core.load_stock_manifest(ROOT / "loader", "stock-files-27601761.sha256")
        self.assertEqual(len(manifest), 139)
        self.assertEqual(manifest["dirttown.exe"], verify.STOCK_EXE_27601761_SHA256)
        self.assertIn(verify.STOCK_EXE_27601761_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core._GAME_COMMITS.get(verify.STOCK_EXE_27601761_SHA256), "c0b48cb517ec")

    def test_staging3_27535554_manifest_registered(self):
        self.assertEqual(verify.PUBLIC_BUILD_27535554, "27535554")
        self.assertEqual(
            verify.KNOWN_STOCK_BUILDS[verify.STOCK_EXE_27535554_SHA256],
            ("27535554", "stock-files-27535554.sha256"),
        )
        self.assertEqual(verify.format_build_label("27535554"), "Public / Staging3 27535554")
        manifest = core.load_stock_manifest(ROOT / "loader", "stock-files-27535554.sha256")
        self.assertEqual(len(manifest), 139)
        self.assertEqual(manifest["dirttown.exe"], verify.STOCK_EXE_27535554_SHA256)
        self.assertIn(verify.STOCK_EXE_27535554_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core._GAME_COMMITS.get(verify.STOCK_EXE_27535554_SHA256), "8bc760ee0dcf")

    def test_staging3_27489676_manifest_registered(self):
        self.assertEqual(verify.STAGING_BUILD_27489676, "27489676")
        self.assertEqual(
            verify.KNOWN_STOCK_BUILDS[verify.STOCK_EXE_27489676_SHA256],
            ("27489676", "stock-files-27489676.sha256"),
        )
        self.assertEqual(verify.format_build_label("27489676"), "Staging3 27489676")
        manifest = core.load_stock_manifest(ROOT / "loader", "stock-files-27489676.sha256")
        self.assertEqual(len(manifest), 139)
        self.assertEqual(manifest["dirttown.exe"], verify.STOCK_EXE_27489676_SHA256)
        self.assertIn(verify.STOCK_EXE_27489676_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core._GAME_COMMITS.get(verify.STOCK_EXE_27489676_SHA256), "6b14b4017d86")

    def test_non_runtime_stock_docs_missing_or_modified_allowed_while_runtime_strict(self):
        from unittest import mock

        stock_exe = b"FAKE_STOCK_EXE_27489676"
        stock_exe_sha = verify.sha256_bytes(stock_exe)
        stock_pack = b"DIGP_STOCK_PACK_27489676"
        stock_pack_sha = verify.sha256_bytes(stock_pack)
        stock_steam = b"STEAM_API_64_DLL_STOCK"
        stock_steam_sha = verify.sha256_bytes(stock_steam)
        stock_shader = b"DXBC_STOCK_WORLD_SHADER"
        stock_shader_sha = verify.sha256_bytes(stock_shader)
        stock_doc = b"Third-party licenses text\n"
        stock_doc_sha = verify.sha256_bytes(stock_doc)
        host_bytes = make_minimal_win64_pe(is_dll=True) + core.OWN_HOST_SIGNATURE
        plugin_bytes = make_minimal_win64_pe(is_dll=True)

        with tempfile.TemporaryDirectory(prefix="dt-stock-doc-test-") as td:
            root = Path(td)
            kit_dir = root / "kit"
            loader_dir = root / "loader"
            data_dir = root / "data"
            game_dir = root / "game"
            mod_src = root / "mod_src"
            for d in (kit_dir / "runtime", loader_dir, data_dir, game_dir / "shaders", mod_src):
                d.mkdir(parents=True)

            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            manifest_name = "stock-files-27489676.sha256"
            (loader_dir / manifest_name).write_text(
                f"{stock_doc_sha}  THIRD-PARTY-LICENSES.md\n"
                f"{stock_pack_sha}  data.pack\n"
                f"{stock_exe_sha}  dirttown.exe\n"
                f"{stock_shader_sha}  shaders/world.dxil\n"
                f"{stock_steam_sha}  steam_api64.dll\n",
                encoding="utf-8",
            )
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "data.pack").write_bytes(stock_pack)
            (game_dir / "steam_api64.dll").write_bytes(stock_steam)
            (game_dir / "shaders/world.dxil").write_bytes(stock_shader)
            # Intentionally omit THIRD-PARTY-LICENSES.md to reproduce Staging 3 apply failure.

            (mod_src / "dummy.dll").write_bytes(plugin_bytes)
            (mod_src / "mod.json").write_text(
                '{\n'
                '  "schema": 2,\n'
                '  "id": "dummy-mod",\n'
                '  "name": "Dummy Mod",\n'
                '  "version": "1.0.0",\n'
                '  "steam_build_id": "27489676",\n'
                f'  "stock_exe_sha256": "{stock_exe_sha}",\n'
                '  "supported_steam_builds": ["27489676"],\n'
                f'  "supported_exe_sha256": ["{stock_exe_sha}"],\n'
                '  "plugin": {"abi_version": 1, "dll": "dummy.dll", "priority": 100}\n'
                '}\n',
                encoding="utf-8",
            )
            pkg = core.load_mod_manifest(mod_src)
            stock_map = core.load_stock_manifest(loader_dir, manifest_name)

            with mock.patch.object(core, "KNOWN_STOCK_BUILDS", {stock_exe_sha: ("27489676", manifest_name)}):
                # 1. Missing THIRD-PARTY-LICENSES.md succeeds with non-fatal doc warning (no false data.pack warning).
                state = core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True)
                self.assertTrue(
                    any("THIRD-PARTY-LICENSES.md" in w and "Verify integrity" in w for w in state["warnings"]),
                    f"Expected non-fatal THIRD-PARTY-LICENSES.md warning, got: {state['warnings']}",
                )
                self.assertFalse(
                    any("data.pack" in w for w in state["warnings"]),
                    f"Did not expect false data.pack warning, got: {state['warnings']}",
                )
                # Save-set stock check also tolerates missing non-runtime documentation.
                core._verify_save_set_stock(game_dir, stock_map)

                # 2. Modified THIRD-PARTY-LICENSES.md also succeeds with non-fatal warning.
                (game_dir / "THIRD-PARTY-LICENSES.md").write_bytes(b"Edited notice\n")
                state2 = core.deploy_to_steam(
                    game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True, full_verify=True,
                )
                self.assertTrue(any("THIRD-PARTY-LICENSES.md" in w for w in state2["warnings"]))

                # 3. Runtime files remain strictly enforced (missing data.pack, modified steam_api64.dll, missing shader).
                (game_dir / "data.pack").unlink()
                with self.assertRaisesRegex(ValueError, r"verification failed.*data\.pack.*Verify integrity"):
                    core.deploy_to_steam(
                        game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True, full_verify=True,
                    )
                (game_dir / "data.pack").write_bytes(stock_pack)

                (game_dir / "steam_api64.dll").write_bytes(b"TAMPERED_STEAM_API")
                with self.assertRaisesRegex(ValueError, r"verification failed.*steam_api64\.dll.*Verify integrity"):
                    core.deploy_to_steam(
                        game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True, full_verify=True,
                    )
                (game_dir / "steam_api64.dll").write_bytes(stock_steam)

                (game_dir / "shaders/world.dxil").unlink()
                with self.assertRaisesRegex(ValueError, r"verification failed.*shaders/world\.dxil.*Verify integrity"):
                    core.deploy_to_steam(
                        game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True, full_verify=True,
                    )
                with self.assertRaisesRegex(ValueError, r"Stock verification failed.*shaders/world\.dxil"):
                    core._verify_save_set_stock(game_dir, stock_map)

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

    def test_pre_tag_catalog_requires_an_exact_clean_native_revision(self):
        from scripts import verify_plugin_offsets as offsets

        head = "c" * 40
        def run(*results):
            return mock.patch.object(offsets.subprocess, "run", side_effect=[
                subprocess.CompletedProcess([], 0, result.encode()) for result in results
            ])

        with run(head), self.assertRaisesRegex(ValueError, "full current"):
            offsets._verify_catalog_sources("v1.0.0", head[:12], candidate=True)
        with run(head, "v1.0.0"), self.assertRaisesRegex(ValueError, "tag exists"):
            offsets._verify_catalog_sources("v1.0.0", head, candidate=True)
        with run(head, "", "sdk/api.h", ""), self.assertRaisesRegex(ValueError, "differs"):
            offsets._verify_catalog_sources("v1.0.0", head, candidate=True)
        with run(head, "", "", ""):
            self.assertEqual(offsets._verify_catalog_sources("v1.0.0", head, candidate=True), head)

    def test_write_hook_catalog_carry_forward(self):
        spec = importlib.util.spec_from_file_location(
            "dt_verify_plugin_offsets_test", ROOT / "scripts/verify_plugin_offsets.py",
        )
        assert spec and spec.loader
        vpo = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = vpo
        try:
            spec.loader.exec_module(vpo)
        finally:
            sys.modules.pop(spec.name, None)

        sha_a = "a" * 64
        sha_b = "b" * 64
        sha_to_build = {sha_a: "buildA", sha_b: "buildB"}
        fresh_dlls = {"<host>": "1" * 64, "alpha": "2" * 64}
        old_dlls = {"<host>": "8" * 64, "alpha": "9" * 64}

        op_host_a = vpo.HookOp("<host>", "host.cpp", "hook_call", 0x100, 5, expected_target=0x200, detail="title_site")
        op_alpha_a = vpo.HookOp("alpha", "a.cpp", "hook_call", 0x300, 5, expected_target=0x400, detail="->0x400")
        op_host_b = vpo.HookOp("<host>", "host.cpp", "hook_call", 0x110, 5, expected_target=0x210, detail="title_site")
        op_alpha_b = vpo.HookOp("alpha", "a.cpp", "hook_call", 0x310, 5, expected_target=0x410, detail="->0x410")

        def fake_collect(build_id):
            return ([op_alpha_a] if build_id == "buildA" else [op_alpha_b]), {}, []

        def fake_host_hooks(build_id):
            return [op_host_a] if build_id == "buildA" else [op_host_b]

        def make_prior_catalog():
            def entry(build_id, host_op, alpha_op):
                return {
                    "build_id": build_id,
                    "host_call_roles": {host_op.detail: [host_op.rva, vpo._hook_signature(host_op)]},
                    "mods": {
                        "<host>": {
                            "dll_sha256": old_dlls["<host>"],
                            "sites": [[host_op.rva, host_op.length, host_op.kind, vpo._hook_signature(host_op)]],
                        },
                        "alpha": {
                            "dll_sha256": old_dlls["alpha"],
                            "sites": [[alpha_op.rva, alpha_op.length, alpha_op.kind, vpo._hook_signature(alpha_op)]],
                        },
                    },
                }

            return {
                "schema": 1,
                "release": "v0.7.3",
                "builds": {
                    sha_a: entry("buildA", op_host_a, op_alpha_a),
                    sha_b: entry("buildB", op_host_b, op_alpha_b),
                },
            }

        with tempfile.TemporaryDirectory(prefix="dt-carry-fwd-test-") as td:
            root = Path(td)
            exe_a = root / "dirttown_a.exe"
            exe_a.write_bytes(b"exe-a")
            dist = root / "dist"
            dist.mkdir()
            prior = root / "prior.json"
            out = root / "out.json"

            with (
                mock.patch.object(vpo, "SHA_TO_BUILD", sha_to_build),
                mock.patch.object(vpo, "HELD_RELEASE_MOD_IDS", frozenset()),
                mock.patch.object(vpo, "_verify_catalog_sources", return_value="deadbeef1234"),
                mock.patch.object(vpo, "_release_file_sha256", return_value=sha_a),
                mock.patch.object(vpo, "_release_dlls", return_value=fresh_dlls),
                mock.patch.object(vpo, "collect_plugin_ops", side_effect=fake_collect),
                mock.patch.object(vpo, "host_hook_ops", side_effect=fake_host_hooks),
                mock.patch.object(vpo, "verify_exe", return_value=0) as mock_verify,
            ):
                # Without --carry-forward-catalog, partial --exe list still fails closed.
                with self.assertRaisesRegex(ValueError, "each supported build"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a])
                mock_verify.assert_not_called()

                # Valid carry-forward: accepts identical sites and writes fresh DLL hashes.
                prior.write_text(json.dumps(make_prior_catalog()), encoding="utf-8")
                buf = io.StringIO()
                with redirect_stdout(buf):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)
                mock_verify.assert_called_once_with(exe_a, forced_build="buildA")
                self.assertIn("1 freshly exe-verified, 1 exact-site carried forward", buf.getvalue())
                written = json.loads(out.read_text(encoding="utf-8"))
                self.assertEqual(written["release"], "v0.7.4")
                self.assertEqual(set(written["builds"]), {sha_a, sha_b})
                self.assertEqual(written["builds"][sha_b]["mods"]["<host>"]["dll_sha256"], fresh_dlls["<host>"])
                self.assertEqual(written["builds"][sha_b]["mods"]["alpha"]["dll_sha256"], fresh_dlls["alpha"])

                # Reject changed RVA/site.
                bad = make_prior_catalog()
                bad["builds"][sha_b]["mods"]["alpha"]["sites"][0][0] += 4
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "sites mismatch"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject changed host_call_roles.
                bad = make_prior_catalog()
                bad["builds"][sha_b]["host_call_roles"]["title_site"][0] += 1
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "host_call_roles mismatch"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject missing mod.
                bad = make_prior_catalog()
                del bad["builds"][sha_b]["mods"]["alpha"]
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "mod set mismatch"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject extra mod.
                bad = make_prior_catalog()
                bad["builds"][sha_b]["mods"]["extra"] = {"dll_sha256": "0" * 64, "sites": []}
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "mod set mismatch"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject missing build.
                bad = make_prior_catalog()
                del bad["builds"][sha_b]
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "Missing prior catalog entry"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject unknown build digest.
                bad = make_prior_catalog()
                bad["builds"]["f" * 64] = {"build_id": "unknown", "host_call_roles": {}, "mods": {}}
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "unknown build digest"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

                # Reject mismatched build_id.
                bad = make_prior_catalog()
                bad["builds"][sha_b]["build_id"] = "buildWrong"
                prior.write_text(json.dumps(bad), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "build_id mismatch"):
                    vpo.write_hook_catalog(out, "v0.7.4", dist, [exe_a], carry_forward_catalog=prior)

            # CLI rejects --carry-forward-catalog without --write-hook-catalog.
            with self.assertRaises(SystemExit) as exited:
                vpo.main(["--carry-forward-catalog", str(prior)])
            self.assertEqual(exited.exception.code, 2)

    def test_partial_build_catalog_omits_unported_mods_and_reports_unverified(self):
        import native_hooks
        from tests.test_loader import make_synthetic_plugin_zip, make_synthetic_win64_dll

        spec = importlib.util.spec_from_file_location(
            "dt_verify_plugin_offsets_partial_test", ROOT / "scripts/verify_plugin_offsets.py",
        )
        assert spec and spec.loader
        vpo = importlib.util.module_from_spec(spec)
        sys.modules[spec.name] = vpo
        try:
            spec.loader.exec_module(vpo)
        finally:
            sys.modules.pop(spec.name, None)

        with tempfile.TemporaryDirectory(prefix="dt-partial-catalog-") as td:
            root = Path(td)
            game = root / "game"
            kit = root / "kit"
            data = root / "data"
            loader_dir = root / "loader"
            dist = root / "dist"
            for d in (game, kit / "runtime", data, loader_dir, dist):
                d.mkdir(parents=True)

            exe = game / "dirttown.exe"
            exe.write_bytes(b"partial-build-exe")
            exe_sha = core.sha256_file(exe)
            host_dll = kit / "runtime/version.dll"
            host_dll.write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
            host_sha = core.sha256_file(host_dll)

            ported_zip = root / "alpha.zip"
            make_synthetic_plugin_zip(ported_zip, "alpha", "Alpha", "alpha.dll", exe_sha)
            ported_pkg = core.import_mod_zip(ported_zip, data)
            unported_zip = root / "beta.zip"
            make_synthetic_plugin_zip(unported_zip, "beta", "Beta", "beta.dll", exe_sha)
            unported_pkg = core.import_mod_zip(unported_zip, data)

            fresh_dlls = {
                "<host>": host_sha,
                "alpha": core.sha256_file(ported_pkg.plugin_dll),
                "beta": core.sha256_file(unported_pkg.plugin_dll),
            }
            op_host = vpo.HookOp("<host>", "host.cpp", "hook_call", 0x100, 5, expected_target=0x200, detail="title_site")
            op_alpha = vpo.HookOp("alpha", "a.cpp", "hook_call", 0x300, 5, expected_target=0x400, detail="->0x400")
            catalog_path = loader_dir / native_hooks.CATALOG_FILENAME

            with (
                mock.patch.object(vpo, "SHA_TO_BUILD", {exe_sha: "27999999"}),
                mock.patch.object(vpo, "PARTIAL_PROFILES", {"27999999": frozenset({"alpha"})}),
                mock.patch.object(vpo, "HELD_RELEASE_MOD_IDS", frozenset()),
                mock.patch.object(vpo, "_verify_catalog_sources", return_value="deadbeef1234"),
                mock.patch.object(vpo, "_release_file_sha256", return_value=exe_sha),
                mock.patch.object(vpo, "_release_dlls", return_value=fresh_dlls),
                mock.patch.object(vpo, "collect_plugin_ops", return_value=([op_alpha], {}, [])),
                mock.patch.object(vpo, "host_hook_ops", return_value=[op_host]),
                mock.patch.object(vpo, "verify_exe", return_value=0),
            ):
                vpo.write_hook_catalog(catalog_path, "v0.7.5", dist, [exe])

            written = json.loads(catalog_path.read_text(encoding="utf-8"))
            build_mods = written["builds"][exe_sha]["mods"]
            self.assertEqual(set(build_mods), {"<host>", "alpha"})
            self.assertNotIn("beta", build_mods)

            report = native_hooks.inspect_native_hooks(game, [ported_pkg, unported_pkg], kit, loader_dir)
            cov = {item.mod_id: item for item in report.coverage}
            self.assertEqual(cov["<host>"].status, "audited")
            self.assertEqual(cov["alpha"].status, "audited")
            self.assertEqual(cov["alpha"].sites, 1)
            self.assertEqual(cov["beta"].status, "unverified")
            self.assertIn("No matching entry", cov["beta"].detail)

            shipped = json.loads((ROOT / "loader" / native_hooks.CATALOG_FILENAME).read_text(encoding="utf-8"))
            self.assertEqual(len(shipped["builds"]), 13)
            expected_full = {"<host>", *(set(vpo.AUDITED_MODS) - vpo.HELD_RELEASE_MOD_IDS)}
            entry_27700264 = shipped["builds"][verify.STOCK_EXE_27700264_SHA256]
            self.assertEqual(set(entry_27700264["mods"]), expected_full)
            entry_27634278 = shipped["builds"][verify.STOCK_EXE_27634278_SHA256]
            self.assertEqual(set(entry_27634278["mods"]), expected_full)
            entry_27601761 = shipped["builds"][verify.STOCK_EXE_27601761_SHA256]
            self.assertEqual(set(entry_27601761["mods"]), expected_full)
            entry_27535554 = shipped["builds"][verify.STOCK_EXE_27535554_SHA256]
            self.assertEqual(set(entry_27535554["mods"]), expected_full)


if __name__ == "__main__":
    unittest.main(verbosity=2)
