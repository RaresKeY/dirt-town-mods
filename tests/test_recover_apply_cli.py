"""Headless CLI coverage for pending Apply recovery."""

from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core
import main as cli


class TestRecoverApplyCLI(unittest.TestCase):
    def _invoke(self, backend, *profile_args):
        output, error = StringIO(), StringIO()
        argv = ["--data", "Library data", "recover-apply", "--game", "Dirt Town", *profile_args]
        with (
            patch.object(core, "recover_failed_apply", backend, create=True),
            patch.object(cli, "run_gui", side_effect=AssertionError("Recovery must be a CLI command")),
            redirect_stdout(output),
            redirect_stderr(error),
        ):
            code = cli.main(argv)
        return code, output.getvalue(), error.getvalue()

    def test_recovers_only_selected_game_and_explicit_profiles(self):
        backend = Mock(return_value=3)
        code, output, error = self._invoke(backend, "--profile-dir", "Profile one", "--profile-dir", "Profile two")
        backend.assert_called_once_with(
            Path("Dirt Town"), Path("Library data").resolve(),
            profile_dirs=[Path("Profile one"), Path("Profile two")],
        )
        self.assertEqual((code, output, error), (0, "Recovered 3 paths from the failed Apply journal.\n", ""))

    def test_does_not_discover_profiles_for_game_only_recovery(self):
        backend = Mock(return_value=1)
        with patch.object(cli.steam, "discover_profile_dirs", side_effect=AssertionError("Profiles must be explicit")):
            code, output, error = self._invoke(backend)
        backend.assert_called_once_with(Path("Dirt Town"), Path("Library data").resolve(), profile_dirs=[])
        self.assertEqual((code, output, error), (0, "Recovered 1 path from the failed Apply journal.\n", ""))

    def test_reports_recovery_refusal_or_io_failure(self):
        for failure in (ValueError("Supply the profile directory recorded by Apply"), OSError("Journal is inaccessible")):
            with self.subTest(failure=failure):
                code, output, error = self._invoke(Mock(side_effect=failure))
                self.assertEqual(code, 1)
                self.assertEqual(output, "")
                self.assertIn(str(failure), error)

    def test_help_requires_game_and_explains_profile_and_data_scope(self):
        output = StringIO()
        with redirect_stdout(output), self.assertRaises(SystemExit) as exited:
            cli.main(["recover-apply", "--help"])
        self.assertEqual(exited.exception.code, 0)
        help_text = " ".join(output.getvalue().split())
        self.assertIn("--game PATH", help_text)
        self.assertIn("loader data directory (--data)", help_text)
        self.assertIn("journaled writes outside the game folder (repeatable)", help_text)
        with redirect_stderr(StringIO()), self.assertRaises(SystemExit) as missing_game:
            cli.main(["recover-apply"])
        self.assertEqual(missing_game.exception.code, 2)

    def test_status_and_health_inspect_the_selected_loader_data(self):
        state = core.GameStatus(
            game_dir=Path("Dirt Town"),
            exe_sha256="0" * 64,
            exe_is_stock=True,
            host_installed=False,
            host_up_to_date=False,
            active_mods=(),
            has_log=False,
            missing_stock_files=(),
        )
        for command in ("status", "health"):
            with (
                self.subTest(command=command),
                patch.object(cli, "inspect_game", return_value=state) as inspect,
                redirect_stdout(StringIO()),
            ):
                code = cli.main([
                    "--kit", "Loader kit", "--data", "Library data", command,
                    "--game", "Dirt Town", "--profile-dir", "Profile one", "--full-verify",
                ])
                self.assertEqual(code, 0)
                inspect.assert_called_once_with(
                    Path("Dirt Town"), Path("Loader kit").resolve(), cli.LOADER_DIR,
                    check_all_files=True, profile_dir=Path("Profile one"), data_dir=Path("Library data").resolve(),
                )


if __name__ == "__main__":
    unittest.main()
