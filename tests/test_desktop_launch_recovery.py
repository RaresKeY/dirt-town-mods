"""Exercise both desktop Steam launch handlers without opening a window."""

from contextlib import ExitStack
from importlib import import_module
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, call, patch

from tests.test_loader import core

import backup_restore
from deployment_journal import DeploymentJournal
import save_sets
import saves


class InterruptedRestore(BaseException):
    pass


class DesktopLaunchRecoveryTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.game = self.root / "game"
        self.game.mkdir()
        (self.game / "dirttown.exe").touch()
        (self.game / core.HOST_DLL_NAME).touch()
        self.data = self.root / "data"
        self.profile = self.root / "profile"
        self.profile.mkdir()

    def check_launch(self, *, profile=None, discovered=(), blocked=None, no_game=False):
        for module_name, class_name, game_field, profile_field, getter in (
            ("ui", "Window", "game_edit", "profile_edit", "text"),
            ("ui_tk", "TkLoaderApp", "game_var", "profile_dir_var", "get"),
        ):
            with self.subTest(desktop=module_name), ExitStack() as stack:
                try:
                    module = import_module(module_name)
                except ImportError as error:
                    if error.name in ("PySide6", "tkinter", "_tkinter"):
                        self.skipTest(f"{module_name} toolkit unavailable")
                    raise
                window = getattr(module, class_name)
                desktop = SimpleNamespace(data_dir=self.data, append_log=Mock(), _set_status_msg=Mock())
                setattr(desktop, game_field, SimpleNamespace(**{getter: lambda: "" if no_game else str(self.game)}))
                setattr(desktop, profile_field, SimpleNamespace(**{getter: lambda: str(profile) if profile else ""}))
                desktop._active_game_dir = lambda: window._active_game_dir(desktop)
                desktop._typed_profile_dir = lambda: window._typed_profile_dir(desktop)
                side_effects = Mock()
                side_effects.steam.return_value = None
                side_effects.proton.return_value = self.game / "user.reg"
                stack.enter_context(patch.object(module, "ensure_proton_dll_override", side_effects.proton))
                stack.enter_context(patch.object(module.steam, "launch_via_steam", side_effects.steam))
                discovery = stack.enter_context(patch.object(core.steam, "discover_profile_dirs", return_value=discovered))
                showerror = (
                    stack.enter_context(patch.object(module.messagebox, "showerror")) if module_name == "ui_tk" else None
                )
                window.on_launch(desktop)
                if profile is not None or no_game:
                    discovery.assert_not_called()
                if blocked:
                    self.assertEqual(side_effects.mock_calls, [])
                    message, status = desktop._set_status_msg.call_args.args
                    self.assertEqual(status, "error")
                    self.assertIn(blocked, message)
                    if showerror is not None:
                        self.assertIn(blocked, showerror.call_args.args[1])
                else:
                    expected = [call.proton(self.game)] if sys.platform.startswith("linux") and not no_game else []
                    self.assertEqual(side_effects.mock_calls, [*expected, call.steam()])
                    desktop._set_status_msg.assert_called_once_with("Steam launch requested.", "info")
                    if showerror is not None:
                        showerror.assert_not_called()

    def test_blocks_unfinished_apply_and_allows_completed_deployment(self):
        with DeploymentJournal(self.data, self.game) as journal:
            self.check_launch(blocked="Run recover-apply")
            journal.commit()
        (journal.journal.parent / ".starting-abandoned").mkdir()
        self.check_launch()

    def test_other_games_or_loader_data_do_not_block(self):
        other_game = self.root / "other-game"
        other_game.mkdir()
        with DeploymentJournal(self.data, other_game), DeploymentJournal(self.root / "other-data", self.game):
            self.check_launch()

    def test_launch_does_not_require_a_valid_apply_storage_location(self):
        self.data = self.game / "loader-data"
        self.check_launch()
        self.assertFalse(self.data.exists())

    def test_blocks_interrupted_manual_restore_until_same_backup_is_retried(self):
        # The explicit stock offline profile is not found by Steam account discovery.
        profile = self.game / "out" / "home" / "local"
        profile.mkdir(parents=True)
        selected = self.root / "selected.save"
        selected.write_bytes(b"synthetic restored save")
        request = {"backup_id": "chosen"}
        result = {"backup_id": "chosen", "pre_restore_backup_id": "previous"}
        backup_root = profile / saves.SAVE_BACKUP_DIR_NAME
        with (
            core.operation_lock(backup_root),
            patch.object(backup_restore, "_change", side_effect=InterruptedRestore),
            self.assertRaises(InterruptedRestore),
        ):
            backup_restore.restore(profile, request, {"saves/test.save": (selected, None)}, result)
        self.check_launch(profile=profile, blocked="Retry the pending restore with the same loader backup")
        with core.operation_lock(backup_root):
            self.assertEqual(backup_restore.resume(profile, request), result)
        (backup_root / ".manual-restore-abandoned").mkdir()
        self.check_launch(profile=profile)

    def test_pending_save_set_switch_only_blocks_the_known_profile_until_finished(self):
        backup_root = self.profile / saves.SAVE_BACKUP_DIR_NAME
        with core.operation_lock(backup_root):
            transition = save_sets.prepare_save_switch(self.profile, self.game, "stock", "modded")
        other = self.root / "other-profile"
        other.mkdir()
        self.check_launch(discovered=(self.profile,), blocked="Retry the pending save-set switch")
        self.check_launch(discovered=(self.profile, other))
        self.check_launch(profile=other, discovered=(self.profile,))
        self.check_launch(profile=self.root / "missing-profile", discovered=(self.profile,))
        self.check_launch(no_game=True, discovered=(self.profile,))
        with core.operation_lock(backup_root):
            save_sets.finish_save_switch(transition)
        self.check_launch(discovered=(self.profile,))


if __name__ == "__main__":
    unittest.main()
