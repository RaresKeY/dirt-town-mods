"""Build profiles, stock playback callbacks and the installed-version diagnostic."""

from __future__ import annotations

import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MOD = ROOT / "mods" / "engine-sounds"
sys.path.insert(0, str(ROOT / "loader"))
from verify import KNOWN_STOCK_BUILDS  # noqa: E402


class EngineSoundsBuildTests(unittest.TestCase):
    def test_build_ids_match_pinned_stock_hashes(self) -> None:
        manifest = json.loads((MOD / "mod.json").read_text(encoding="utf-8"))
        pairs = list(zip(manifest["supported_steam_builds"], manifest["supported_exe_sha256"], strict=True))
        self.assertCountEqual(
            [build for build, _ in pairs],
            ["27700264", "27634278", "27601761", "27489676", "27427751", "27397682", "27366926", "27314317", "27290801", "27267753", "27184849", "27140130"],
        )
        # Unsupported Public build 27535554 must remain excluded/gated until verified.
        self.assertNotIn("27535554", manifest["supported_steam_builds"])
        self.assertNotIn("9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c", manifest["supported_exe_sha256"])
        for build, digest in pairs:
            self.assertEqual(KNOWN_STOCK_BUILDS[digest][0], build)

    @unittest.skipUnless(sys.platform == "linux" and shutil.which("clang++"), "Requires Linux Clang")
    def test_stock_bridge_after_engine_start(self) -> None:
        manifest = json.loads((MOD / "mod.json").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory(prefix="dt-engine-bridge-") as td:
            exe = Path(td) / "test_stock_bridge"
            subprocess.run([
                "clang++", "-std=c++20", "-fdeclspec", "-Wno-ignored-attributes", "-O1",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                f"-I{ROOT / 'sdk'}", str(MOD / "tests/test_stock_bridge.cpp"), "-o", str(exe),
            ], check=True)
            for build, digest in zip(manifest["supported_steam_builds"], manifest["supported_exe_sha256"], strict=True):
                vehicles = ("hauler", "dozer", "truck", "hooklift") if build in ("27601761", "27634278", "27700264") else ("hauler", "dozer")
                for vehicle in vehicles:
                    with self.subTest(build=build, vehicle=vehicle):
                        subprocess.run([str(exe), build, digest, vehicle], cwd=MOD, check=True)

    @unittest.skipUnless(
        all(shutil.which(tool) for tool in ("clang++", "llvm-dlltool", "lld-link")),
        "freestanding Win64 build tools unavailable",
    )
    def test_built_startup_log_reports_manifest_version(self) -> None:
        version = json.loads((MOD / "mod.json").read_text(encoding="utf-8"))["version"]
        with tempfile.TemporaryDirectory(prefix="dt-engine-version-") as td:
            output = Path(td) / "engine_sounds.dll"
            subprocess.run(
                [sys.executable, str(MOD / "build.py"), "--out", str(output)],
                cwd=ROOT,
                check=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
            )
            self.assertLess(output.stat().st_size, 288 * 1024)
            messages = re.findall(
                rb"Dirt Town Engine Sounds Mod v([^\x00 ]+) initialized", output.read_bytes()
            )
            self.assertEqual(messages, [version.encode("ascii")])


if __name__ == "__main__":
    unittest.main()
