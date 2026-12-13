"""Build-level regression for Engine Sounds' installed-version diagnostic."""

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


class EngineSoundsBuildTests(unittest.TestCase):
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
            messages = re.findall(
                rb"Dirt Town Engine Sounds Mod v([^\x00 ]+) initialized", output.read_bytes()
            )
            self.assertEqual(messages, [version.encode("ascii")])


if __name__ == "__main__":
    unittest.main()
