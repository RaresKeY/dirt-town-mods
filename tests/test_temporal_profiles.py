"""Cross-check the native temporal profiles and exercise their camera assembly."""

import json
from pathlib import Path
import platform
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

from scripts import verify_plugin_offsets as offsets

ROOT = Path(__file__).resolve().parents[1]
PROVIDERS = ("dlss", "fsr")


class TemporalProfiles(unittest.TestCase):
    def test_build_identity_and_callbacks(self):
        tables = {}
        for mod in PROVIDERS:
            folder = ROOT / "mods" / mod
            meta = json.loads((folder / "mod.json").read_text())
            builds = dict(zip(meta["supported_steam_builds"], meta["supported_exe_sha256"], strict=True))
            self.assertEqual(builds, runpy.run_path(str(folder / "install.py"))["KNOWN_STOCK_BUILDS"])
            self.assertTrue({"27366926", "27397682", "27427751", "27489676", "27535554"} <= builds.keys())
            src = (folder / "src/plugin_main.cpp").read_text()
            hashes = dict(re.findall(r'constexpr char kBuild(\d+)Sha\[\] = "([0-9a-f]{64})";', src))
            self.assertEqual(hashes, builds)
            selected = re.findall(
                r"str_eq\(api->exe_sha256, kBuild(\d+)Sha\)\)\s*\{\s*tbl = &kBuild(\d+);", src,
            )
            self.assertCountEqual(selected, [(build, build) for build in builds])
            profiles = offsets._parse_file_consts(offsets._strip_comments(src))[3]
            tables[mod] = profiles
            tow = {}
            rigid_text = (folder / "src/rigid-hooks.S").read_text()
            for line in rigid_text.splitlines():
                if line.startswith("DT_TOW_RANGE_VARIANTS "):
                    suffix, _, _, _, tick, begin, end, *_ = line.split(maxsplit=1)[1].split(", ")
                    tow[suffix.removeprefix("_") or "27140130"] = tuple(int(v, 0) for v in (tick, begin, end))
                elif line.startswith("DT_COUNTED_TOW "):
                    build, _, idx, pushed, _, tick, count = line.split(maxsplit=1)[1].split(", ")
                    self.assertEqual(int(pushed, 0), int(idx, 0) + 24)
                    size_off = int(count, 0)
                    tow[build] = (int(tick, 0), size_off - 8, size_off)
            for vec_build in ("27634278", "27700264"):
                m_vec = re.search(
                    rf"dt_begin_tow_range_{vec_build}:.*?movl (0x[0-9a-fA-F]+)\(%(?:rbp|r14)\), %ecx.*?"
                    r"movq (0x[0-9a-fA-F]+)\(%(?:rbp|r14)\), %rcx",
                    rigid_text,
                    re.S,
                )
                if m_vec:
                    size_off = int(m_vec.group(2), 16)
                    tow[vec_build] = (int(m_vec.group(1), 16), size_off - 8, size_off)
            for build, digest in builds.items():
                with self.subTest(mod=mod, build=build):
                    self.assertEqual(digest, offsets.BUILD_SHAS[build])
                    profile = profiles["kBuild" + build]
                    self.assertEqual(profile["build_id"], int(build))
                    self.assertEqual(profile["graphics_continue"], offsets.HOST_GRAPHICS_HOOKS[build][0])
                    draws = profile["off_world_draws"]
                    self.assertEqual(tow[build], (profile["off_world_sim_tick"], draws, draws + 8))
                    if build == "27535554":
                        self.assertEqual(profile["jitter_exp"], bytes.fromhex("48 8b 83 50 90 00 00"))
                        self.assertEqual(profile["draw_site_0"], 0xCBCC84)
                        self.assertEqual(profile["rigid_jitter_rva"] + 0x32, profile["draw_site_1"])
                        self.assertEqual(profile["tow_begin_exp"][4], 0xB8)
                        self.assertEqual(profile["tow_end_exp"][4], 0xB8)
                    read = profile["read_settings_exp"]
                    self.assertEqual(read[0], 0xE8)
                    self.assertEqual(profile["read_settings_site"] + 5 +
                                     int.from_bytes(read[1:], "little", signed=True), profile["toml_find"])
                    if build in {"27366926", "27397682", "27427751", "27489676", "27535554"}:
                        sizes = set(profile["render_size_sites"]) - {0}
                        shots = set(profile["screenshot_sites"]) - {0}
                        self.assertEqual(len(sizes), 6)
                        self.assertEqual(len(shots), 4 if build in {"27397682", "27427751", "27489676", "27535554"} else 3)
        self.assertEqual(tables["dlss"], tables["fsr"])

    @unittest.skipUnless(sys.platform == "linux" and platform.machine() == "x86_64" and shutil.which("clang++"),
                         "Requires Linux x86-64 and Clang")
    def test_jitter_registers_and_reset(self):
        with tempfile.TemporaryDirectory() as work:
            for mod in PROVIDERS:
                with self.subTest(mod=mod):
                    src = ROOT / "mods" / mod / "src"
                    exe = Path(work) / mod
                    obj = exe.with_suffix(".o")
                    subprocess.run([
                        "clang++", "-c", "-Wa,--defsym,DT_PRESENT_TEMPORAL=1",
                        str(src / "jitter-view.S"), "-o", str(obj),
                    ], check=True)
                    subprocess.run([
                        "clang++", "-std=c++20", "-O2", "-I", str(src),
                        str(obj), str(ROOT / "tests/test_temporal_jitter.cpp"),
                        "-Wl,-z,noexecstack", "-o", str(exe),
                    ], check=True)
                    subprocess.run([str(exe)], check=True, cwd=work)


if __name__ == "__main__":
    unittest.main()
