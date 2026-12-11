"""Ensure desktop profile selection keeps discovery and explicit input distinct."""

from __future__ import annotations

from dataclasses import replace
from importlib import import_module
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from test_ui import LOADER_DIR, _make_steam_fixture, core


class TestDesktopProfileScope(unittest.TestCase):
    def _check_profile_scope(self, backend: str) -> None:
        with tempfile.TemporaryDirectory() as directory:
            kit, game, _ = _make_steam_fixture(Path(directory), b"desktop profile fixture")
            data = Path(directory) / "data"
            offline = game / "out" / "home" / "local"
            offline.mkdir(parents=True)
            missing = offline.parent / "missing" / ".." / "absent"
            with patch("steam.discover", return_value=[game]):
                if backend == "qt":
                    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                    try:
                        from PySide6.QtWidgets import QApplication
                    except ImportError:
                        self.skipTest("PySide6 unavailable")
                    import ui as ui_module

                    qt_app = QApplication.instance() or QApplication([])
                    self.assertEqual(qt_app.platformName(), "offscreen")
                    window = ui_module.Window(kit, data, LOADER_DIR)
                    close = window.close
                    set_profile = window.profile_edit.setText
                    read_profile = window.profile_edit.text
                else:
                    try:
                        import tkinter as tk
                    except ImportError:
                        self.skipTest("Tkinter unavailable")
                    try:
                        root_tk = tk.Tk()
                    except tk.TclError as err:
                        self.skipTest(f"Tk display unavailable: {err}")
                    import ui_tk as ui_module

                    root_tk.withdraw()
                    window = ui_module.TkLoaderApp(root_tk, kit, data, LOADER_DIR)
                    close = root_tk.destroy
                    set_profile = window.profile_dir_var.set
                    read_profile = window.profile_dir_var.get

                try:
                    self.assertIsNotNone(window._last_status)
                    detected_offline = replace(window._last_status, profile_dir=offline)
                    preview = core.LoadoutRecoveryPreview(
                        available=True, build_changed=True, recent_ids=("recent",), profile_dir=offline,
                    )
                    with patch.object(ui_module, "inspect_game", return_value=detected_offline), \
                         patch.object(window, "confirm_untrusted_dlls", return_value=True), \
                         patch.object(window, "_confirm_loadout_recovery", return_value=True), \
                         patch.object(ui_module, "inspect_uninstall_plan",
                                      return_value=SimpleNamespace(mismatched_saves=False)) as plan, \
                         patch.object(ui_module, "deploy_to_steam", return_value={"enabled_mods": []}) as apply, \
                         patch.object(ui_module, "uninstall_from_steam", return_value={}) as uninstall, \
                         patch.object(core, "inspect_loadout_recovery", return_value=preview) as recover:
                        for text, expected in (("", None), (str(offline), offline), (str(missing), missing)):
                            with self.subTest(profile=text):
                                set_profile(text)
                                window.refresh_state()
                                self.assertEqual(window._active_profile_dir(), offline)
                                self.assertEqual(read_profile(), text)
                                recover.reset_mock()

                                window.on_apply()
                                window.on_uninstall()
                                window.on_review_loadout()
                                self.assertEqual(apply.call_args.kwargs["profile_dir"], expected)
                                self.assertEqual(plan.call_args.kwargs["profile_dir"], expected)
                                self.assertEqual(uninstall.call_args.kwargs["profile_dir"], expected)
                                self.assertEqual([call.kwargs["profile_dir"] for call in recover.call_args_list],
                                                 [expected, expected])
                                self.assertEqual(read_profile(), text)
                finally:
                    close()

    def test_qt_passes_only_the_typed_profile_to_deployment_and_recovery(self) -> None:
        self._check_profile_scope("qt")

    def test_tk_passes_only_the_typed_profile_to_deployment_and_recovery(self) -> None:
        self._check_profile_scope("tk")


class TestSaveManagementProfile(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.game = self.root / "game"
        self.game.mkdir()
        (self.game / "dirttown.exe").touch()
        self.profile = self.root / "selected-profile"
        self.profile.mkdir()
        self.other = self.root / "cached-profile"
        self.other.mkdir()

    def _check_dialog(self, *, typed=None, discovered=(), no_game=False, expected=None, warning=None) -> None:
        for module_name, class_name, constructor_name, game_field, profile_field, getter in (
            ("ui", "Window", "SavesBackupsDialog", "game_edit", "profile_edit", "text"),
            ("ui_tk", "TkLoaderApp", "TkSavesBackupsDialog", "game_var", "profile_dir_var", "get"),
        ):
            with self.subTest(desktop=module_name, profile=typed, discovered=discovered):
                try:
                    module = import_module(module_name)
                except ImportError as error:
                    if error.name in ("PySide6", "tkinter", "_tkinter"):
                        self.skipTest(f"{module_name} toolkit unavailable")
                    raise
                window = getattr(module, class_name)
                desktop = SimpleNamespace(
                    _last_status=SimpleNamespace(profile_dir=self.other), root=Mock(),
                    _set_status_msg=Mock(), refresh_state=Mock(),
                )
                game = None if no_game else self.game
                setattr(desktop, game_field, SimpleNamespace(**{getter: lambda: str(game) if game else ""}))
                setattr(desktop, profile_field, SimpleNamespace(**{getter: lambda: str(typed) if typed else ""}))
                for method in (
                    "_active_game_dir", "_typed_profile_dir", "_explicit_profile_dir",
                    "_active_profile_dir", "create_saves_dialog",
                ):
                    setattr(desktop, method, getattr(window, method).__get__(desktop))
                dialog = Mock(actions_taken=[])
                with (
                    patch.object(module, constructor_name, return_value=dialog) as constructor,
                    patch.object(core.steam, "discover_profile_dirs", return_value=discovered) as discovery,
                ):
                    window.on_manage_saves(desktop, focus_game_backups=True)
                if typed is not None or no_game:
                    discovery.assert_not_called()
                else:
                    discovery.assert_called_once_with(self.game)
                if warning:
                    constructor.assert_not_called()
                    message, style = desktop._set_status_msg.call_args.args
                    self.assertIn(warning, message)
                    self.assertEqual(style, "warning")
                else:
                    constructor.assert_called_once()
                    self.assertTrue(constructor.call_args.kwargs["focus_game_backups"])
                    self.assertEqual(constructor.call_args.args[-2:], (game, expected))
                    desktop._set_status_msg.assert_not_called()
                    if module_name == "ui":
                        dialog.exec.assert_called_once()
                    else:
                        desktop.root.wait_window.assert_called_once_with(dialog.win)

    def test_missing_explicit_profile_never_falls_back_to_a_discovered_or_cached_profile(self) -> None:
        self._check_dialog(
            typed=self.root / "missing", discovered=(self.other,), warning="existing, regular Dirt Town profile",
        )

    def test_automatic_profile_requires_a_game_and_unambiguous_discovery(self) -> None:
        self._check_dialog(discovered=(self.profile, self.other), warning="Multiple Dirt Town profiles")
        self._check_dialog(warning="No Dirt Town profile was found")
        self._check_dialog(no_game=True, discovered=(self.other,), warning="Select the Dirt Town game folder")
        self._check_dialog(discovered=(self.profile,), expected=self.profile)

    def test_explicit_profile_preserves_valid_external_and_stock_offline_selections(self) -> None:
        offline = self.game / "out" / "home" / "local"
        offline.mkdir(parents=True)
        self._check_dialog(typed=self.profile, no_game=True, expected=self.profile)
        self._check_dialog(typed=offline, discovered=(self.profile, self.other), expected=offline)
        self._check_dialog(typed=offline.parent, warning="exact offline profile folder")


if __name__ == "__main__":
    unittest.main()
