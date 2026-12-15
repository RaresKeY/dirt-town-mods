"""Engine Sounds must respect the same strict size budget across Clang versions."""

import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "mods/engine-sounds/build.py"
SPEC = importlib.util.spec_from_file_location("engine_builder", SCRIPT)
builder = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(builder)


class EngineBuildBudgetTests(unittest.TestCase):
    def test_only_oversized_links_retry_and_never_publish_an_oversized_dll(self):
        for sizes, expected in (
            ([247808], [False]),
            ([293376, 205312], [False, True]),
            ([262144, 262143], [False, True]),
            ([293376, 262144], [False, True]),
        ):
            with self.subTest(sizes=sizes), tempfile.TemporaryDirectory() as folder:
                target = Path(folder) / "engine_sounds.dll"
                target.write_bytes(b"old")
                attempts = []

                def run(cmd, *, check):
                    self.assertTrue(check)
                    if cmd[0] == "clang++":
                        self.assertIn("-O2", cmd)
                        attempts.append("-DDT_ENGINE_COMPACT_LOGS=1" in cmd)
                    if cmd[0] == "lld-link":
                        dll = Path(next(flag[5:] for flag in cmd if flag.startswith("/out:")))
                        self.assertEqual(dll.name, target.name)
                        dll.write_bytes(bytes(sizes[len(attempts) - 1]))

                with patch.object(builder.subprocess, "run", side_effect=run):
                    if sizes[-1] >= 262144:
                        with self.assertRaisesRegex(RuntimeError, "262144"):
                            builder.build_plugin_dll(target)
                        self.assertEqual(target.read_bytes(), b"old")
                    else:
                        self.assertEqual(builder.build_plugin_dll(target), target.resolve())
                        self.assertEqual(target.stat().st_size, sizes[-1])
                self.assertEqual(attempts, expected)
                self.assertEqual(list(target.parent.iterdir()), [target])

    def test_toolchain_error_propagates_without_size_retry(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / "engine_sounds.dll"
            error = subprocess.CalledProcessError(1, ["clang++"])
            with patch.object(builder.subprocess, "run", side_effect=[None, error]) as run:
                with self.assertRaises(subprocess.CalledProcessError):
                    builder.build_plugin_dll(target)
            self.assertEqual(run.call_count, 2)
            self.assertFalse(target.exists())
