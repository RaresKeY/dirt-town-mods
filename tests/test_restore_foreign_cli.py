"""Exercise the standalone foreign DLL recovery command without platform I/O."""

from contextlib import redirect_stderr, redirect_stdout
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import core

import main as cli


class RestoreForeignCLITests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        root = Path(scratch.name)
        self.game = root / "Steam Game"
        self.data = root / "Loader Data"
        self.args = ["--kit", str(root / "kit"), "--data", str(self.data), "restore-foreign", "--game", str(self.game)]

    def test_command_routes_game_and_data_and_reports_partial_result(self) -> None:
        report = {
            "restored": ["version.dll"],
            "pending": ["winmm.dll"],
            "messages": ["The winmm.dll destination is occupied."],
        }
        with (
            patch.object(core, "restore_foreign_dlls", create=True, return_value=report) as restore,
            redirect_stdout(io.StringIO()) as output,
            redirect_stderr(io.StringIO()) as error,
        ):
            self.assertEqual(cli.main(self.args), 1)

        restore.assert_called_once_with(self.game, self.data.resolve())
        self.assertIn("Restored third-party DLLs: version.dll.", output.getvalue())
        self.assertIn("destination is occupied", output.getvalue())
        self.assertIn("still pending: winmm.dll.", error.getvalue())

    def test_command_reports_success_when_no_backups_are_pending(self) -> None:
        report = {"restored": [], "pending": [], "messages": []}
        with (
            patch.object(core, "restore_foreign_dlls", create=True, return_value=report),
            redirect_stdout(io.StringIO()) as output,
            redirect_stderr(io.StringIO()) as error,
        ):
            self.assertEqual(cli.main(self.args), 0)

        self.assertIn("No foreign DLL restore is pending.", output.getvalue())
        self.assertEqual(error.getvalue(), "")

    def test_blocked_retry_uses_normal_cli_error(self) -> None:
        for exception in (RuntimeError, ValueError):
            with (
                self.subTest(exception=exception),
                patch.object(core, "restore_foreign_dlls", create=True, side_effect=exception("An Apply is active.")),
                redirect_stdout(io.StringIO()) as output,
                redirect_stderr(io.StringIO()) as error,
            ):
                self.assertEqual(cli.main(self.args), 1)
                self.assertEqual(output.getvalue(), "")
                self.assertIn("Dirt Town Native Mod Loader", error.getvalue())
                self.assertIn("An Apply is active.", error.getvalue())


if __name__ == "__main__":
    unittest.main()
