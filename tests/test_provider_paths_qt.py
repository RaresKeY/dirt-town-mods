"""Offscreen checks of shared provider-path preferences in the Qt loader."""

from __future__ import annotations

import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

from core import ProviderSpec  # noqa: E402
from provider_paths import PROVIDER_PATHS_FILENAME, load_provider_choices, save_provider_choices  # noqa: E402
from verify import read_verified_provider  # noqa: E402


class TestProviderPathsQt(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            raise unittest.SkipTest("PySide6 not installed")
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self) -> None:
        import ui
        from PySide6.QtCore import QSettings

        self.ui = ui
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.data = self.root / "data"
        self.data.mkdir()
        self.prefs = QSettings(str(self.data / "loader.ini"), QSettings.Format.IniFormat)
        self.provider = ProviderSpec(
            "ngx", "nvngx_dlss.dll", "DLSS", "a" * 64, True, "https://example.invalid/provider"
        )
        self.selection = [SimpleNamespace(id="dlss", providers=[self.provider])]

    def _dll(self, folder: str) -> Path:
        path = self.root / folder / self.provider.filename
        path.parent.mkdir()
        path.write_bytes(b"synthetic provider bytes")
        return path

    def _set_legacy(self, provider_id: str, value: object) -> None:
        self.prefs.setValue(f"provider/{provider_id}", value)
        self.prefs.sync()

    def _new_window(self):
        with patch.object(self.ui.steam, "discover", return_value=[]):
            window = self.ui.Window(self.root / "kit", self.data, LOADER_DIR)
        self.addCleanup(self._dispose, window)
        selection = patch.object(window, "enabled_mods", side_effect=lambda: self.selection)
        selection.start()
        self.addCleanup(selection.stop)
        refresh = patch.object(window, "refresh_state")
        refresh.start()
        self.addCleanup(refresh.stop)
        window.rebuild_providers()
        return window

    def _dispose(self, window) -> None:
        from PySide6.QtCore import QEvent

        window.close()
        window.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def _apply(self, window, *, deployment_check=None):
        with (
            patch.object(self.ui, "inspect_mod_build_compatibility", return_value=("fixture", [])),
            patch.object(self.ui, "collect_untrusted_dll_entries", return_value=[]),
            patch.object(window, "confirm_untrusted_dlls", return_value=True),
            patch.object(
                self.ui, "deploy_to_steam", return_value={"enabled_mods": ["dlss"]}, side_effect=deployment_check
            ) as deploy,
        ):
            window.on_apply()
        return deploy

    @staticmethod
    def _type(field, text: str, *, finish: bool = True) -> None:
        field.setText(text)
        field.textEdited.emit(text)
        if finish:
            field.editingFinished.emit()

    def test_legacy_is_read_without_writes_and_apply_promotes_only_selected_provider(self) -> None:
        legacy = self._dll("legacy")
        self._set_legacy("ngx", str(legacy))
        self._set_legacy("fsr", str(legacy))
        with patch.object(self.ui, "save_provider_choices", wraps=save_provider_choices) as save:
            window = self._new_window()
            self.assertEqual(window.provider_inputs["ngx"].text(), str(legacy))
            window.rebuild_providers()
            window.provider_inputs["ngx"].editingFinished.emit()
            self.assertEqual(window._provider_map(), {"ngx": legacy})
            save.assert_not_called()

            deploy = self._apply(window)
            self.assertEqual(deploy.call_args.kwargs["provider_paths"], {"ngx": legacy})
            save.assert_called_once_with(self.data, {}, legacy={"ngx": str(legacy)})
            window.close()
            self.assertEqual(save.call_count, 1)

        choices = load_provider_choices(self.data, ["ngx", "fsr"], qt_legacy={})
        self.assertEqual(choices["ngx"].value, str(legacy))
        self.assertFalse(choices["ngx"].legacy)
        self.assertFalse(choices["fsr"].value)
        self.assertEqual(self.prefs.value("provider/ngx"), str(legacy))

    def test_browse_and_explicit_clear_save_shared_value_without_rewriting_legacy(self) -> None:
        from PySide6.QtWidgets import QPushButton

        legacy = self._dll("legacy")
        selected = self._dll("chosen")
        self._set_legacy("ngx", str(legacy))
        window = self._new_window()
        browse = next(
            button for button in window.provider_box.findChildren(QPushButton)
            if button.property("providerId") == "ngx"
        )
        with patch.object(self.ui.QFileDialog, "getOpenFileName", return_value=(str(selected), "")):
            browse.clicked.emit()
        choice = load_provider_choices(self.data, ["ngx"])["ngx"]
        self.assertEqual(choice.value, str(selected))
        self.assertFalse(choice.legacy)

        self._type(window.provider_inputs["ngx"], "")
        window.rebuild_providers()
        self.assertEqual(window.provider_inputs["ngx"].text(), "")
        choice = load_provider_choices(self.data, ["ngx"], qt_legacy={"ngx": str(legacy)})["ngx"]
        self.assertEqual(choice.value, "")
        self.assertFalse(choice.legacy)
        self.assertEqual(self.prefs.value("provider/ngx"), str(legacy))

    def test_failed_preference_write_keeps_draft_across_rebuild_and_apply_uses_it(self) -> None:
        selected = self._dll("chosen")
        path = self.data / PROVIDER_PATHS_FILENAME
        path.write_text("{", encoding="utf-8")
        window = self._new_window()
        field = window.provider_inputs["ngx"]
        self.assertIn("Could not read", field.toolTip())

        self._type(field, str(selected), finish=False)
        self.selection.clear()
        window.rebuild_providers()
        self.selection.append(SimpleNamespace(id="dlss", providers=[self.provider]))
        window.rebuild_providers()
        field = window.provider_inputs["ngx"]
        self.assertEqual(field.text(), str(selected))
        field.editingFinished.emit()
        self.assertIn("Could not save", field.toolTip())

        def verify(*args, provider_paths, **kwargs):
            return read_verified_provider(
                provider_paths["ngx"], self.provider.filename, self.provider.sha256, self.provider.label
            )

        deploy = self._apply(window, deployment_check=verify)
        self.assertEqual(deploy.call_args.kwargs["provider_paths"], {"ngx": selected})
        self.assertIn(f"Expected DLSS ({self.provider.filename}, SHA-256", window.log.toPlainText())
        self.assertEqual(path.read_text(encoding="utf-8"), "{")
        window.rebuild_providers()
        self.assertEqual(window.provider_inputs["ngx"].text(), str(selected))

    def test_browsing_back_to_saved_path_discards_failed_draft(self) -> None:
        from PySide6.QtWidgets import QPushButton

        saved = self._dll("saved")
        save_provider_choices(self.data, {"ngx": str(saved)})
        window = self._new_window()
        missing = self.root / "missing.dll"
        self._type(window.provider_inputs["ngx"], str(missing))
        self.assertIn("Could not save", window.provider_inputs["ngx"].toolTip())

        browse = next(
            button for button in window.provider_box.findChildren(QPushButton)
            if button.property("providerId") == "ngx"
        )
        with (
            patch.object(self.ui.QFileDialog, "getOpenFileName", return_value=(str(saved), "")),
            patch.object(self.ui, "save_provider_choices", wraps=save_provider_choices) as save,
        ):
            browse.clicked.emit()
            window.rebuild_providers()
            save.assert_not_called()
        field = window.provider_inputs["ngx"]
        self.assertEqual(field.text(), str(saved))
        self.assertNotIn("Could not save", field.toolTip())

    def test_typed_qsettings_legacy_value_is_not_coerced_to_path(self) -> None:
        self._set_legacy("ngx", ["one.dll", "two.dll"])
        window = self._new_window()
        field = window.provider_inputs["ngx"]
        self.assertEqual(field.text(), "")
        self.assertIn("could not be read", field.toolTip())
        self.assertIn(self.provider.sha256, field.toolTip())
        self.assertFalse((self.data / PROVIDER_PATHS_FILENAME).exists())

    def test_apply_from_stale_qt_window_does_not_revive_shared_clear(self) -> None:
        legacy = self._dll("legacy")
        self._set_legacy("ngx", str(legacy))
        window = self._new_window()
        self.assertEqual(window.provider_inputs["ngx"].text(), str(legacy))

        save_provider_choices(self.data, {"ngx": ""})
        deploy = self._apply(window)
        self.assertEqual(deploy.call_args.kwargs["provider_paths"], {"ngx": None})
        self.assertEqual(load_provider_choices(self.data, ["ngx"])["ngx"].value, "")
        self.assertEqual(window.provider_inputs["ngx"].text(), "")


if __name__ == "__main__":
    unittest.main()
