"""Ensure desktop profile selection keeps discovery and explicit input distinct."""

from __future__ import annotations

from dataclasses import replace
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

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


if __name__ == "__main__":
    unittest.main()
