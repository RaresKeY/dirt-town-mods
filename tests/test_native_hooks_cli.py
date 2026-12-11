"""Headless CLI checks for native hook overlap reporting."""

from contextlib import redirect_stderr, redirect_stdout
from dataclasses import dataclass
from io import StringIO
import json
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import main as cli


@dataclass(frozen=True)
class Report:
    game_dir: Path
    overlapping_ids: tuple[str, ...]


class TestNativeHooksCLI(unittest.TestCase):
    def setUp(self):
        self.game = Path("Dirt Town")
        self.kit = Path("Loader kit").resolve()
        self.data = Path("Loader data").resolve()
        self.first = SimpleNamespace(id="first", conflicts=("second",))
        self.second = SimpleNamespace(id="second", conflicts=("first",))
        self.integrated = SimpleNamespace(id="core-optimizations", conflicts=("tow-optimization",), revision_sha256=None)
        self.legacy = SimpleNamespace(id="tow-optimization", conflicts=(), revision_sha256=None)
        self.mods = [self.first, self.second, self.integrated, self.legacy]
        self.report = Report(self.game, ("first", "second"))
        self.inspect = Mock(return_value=self.report)
        self.format = Mock(return_value="Verified hook report")
        module = SimpleNamespace(inspect_native_hooks=self.inspect, format_native_hooks=self.format)
        self.enterContext(patch.dict(sys.modules, {"native_hooks": module}))
        self.discover = self.enterContext(patch.object(cli, "discover_mods", return_value=self.mods))
        self.defaults = self.enterContext(patch.object(cli, "_default_enabled_mods", return_value=[self.first]))
        self.profiles = self.enterContext(patch.object(cli, "load_profiles", return_value={}))
        self.enterContext(patch.object(cli, "save_profile", side_effect=AssertionError("Unexpected profile write")))
        self.enterContext(patch.object(cli, "deploy_to_steam", side_effect=AssertionError("Unexpected deployment")))
        self.enterContext(patch.object(cli, "run_gui", side_effect=AssertionError("Unexpected GUI entry point")))

    def _invoke(self, *arguments):
        output, error = StringIO(), StringIO()
        argv = ["--kit", str(self.kit), "--data", str(self.data), "native-hooks", "--game", str(self.game), *arguments]
        with redirect_stdout(output), redirect_stderr(error):
            code = cli.main(argv)
        return code, output.getvalue(), error.getvalue()

    def test_default_selection_uses_apply_defaults(self):
        self.assertEqual(self._invoke(), (0, "Verified hook report\n", ""))
        self.discover.assert_called_once_with(self.kit, self.data)
        self.defaults.assert_called_once_with(self.mods, self.kit)
        self.profiles.assert_not_called()
        self.inspect.assert_called_once_with(
            self.game, [self.first], self.kit, cli.LOADER_DIR, explicit_chainloads=False,
        )
        self.format.assert_called_once_with(self.report)

    def test_explicit_mods_are_inspected_even_if_they_conflict(self):
        code, output, error = self._invoke("--mod", "second", "--mod", "first", "--mod", "second", "--json")
        self.assertEqual((code, error), (0, ""))
        self.assertEqual(json.loads(output), {"game_dir": str(self.game), "overlapping_ids": ["first", "second"]})
        self.inspect.assert_called_once_with(
            self.game, [self.second, self.first], self.kit, cli.LOADER_DIR, explicit_chainloads=False,
        )
        self.defaults.assert_not_called()
        self.format.assert_not_called()

    def test_profile_preserves_recorded_chainload_and_uses_tow_migration(self):
        enabled = ["second", "tow-optimization", "core-optimizations"]
        self.profiles.return_value = {"Configured": {"enabled_ids": enabled[:], "chainload_dlls": ["mod.dll"]}}
        code, output, error = self._invoke("--profile", "Configured")
        self.assertEqual((code, output), (0, "Verified hook report\n"))
        self.assertIn("tow-chain solver in Core Optimizations", error)
        self.profiles.assert_called_once_with(self.data)
        self.inspect.assert_called_once_with(
            self.game, [self.second, self.integrated], self.kit, cli.LOADER_DIR, explicit_chainloads=True,
        )
        self.assertEqual(self.profiles.return_value["Configured"]["enabled_ids"], enabled)
        self.defaults.assert_not_called()

    def test_empty_profile_forwards_no_mods_or_chainloads(self):
        self.profiles.return_value = {"Empty": {"enabled_ids": [], "chainload_dlls": []}}
        self.assertEqual(self._invoke("--profile", "Empty"), (0, "Verified hook report\n", ""))
        self.inspect.assert_called_once_with(self.game, [], self.kit, cli.LOADER_DIR, explicit_chainloads=False)
        self.defaults.assert_not_called()

    def test_unknown_profile_and_unknown_mod_report_errors_before_inspection(self):
        for flag, message in (("--profile", "Profile not found: missing"), ("--mod", "Unknown mod 'missing'")):
            with self.subTest(flag=flag):
                code, output, error = self._invoke(flag, "missing")
                self.assertEqual((code, output), (1, ""))
                self.assertIn(message, error)
        self.inspect.assert_not_called()

    def test_profile_and_explicit_mod_selection_are_mutually_exclusive(self):
        with self.assertRaises(SystemExit) as exited:
            self._invoke("--profile", "Configured", "--mod", "first")
        self.assertEqual(exited.exception.code, 2)
        self.discover.assert_not_called()
        self.inspect.assert_not_called()


if __name__ == "__main__":
    unittest.main()
