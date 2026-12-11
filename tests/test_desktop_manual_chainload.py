"""Exercise manual and deployed chainload choices through both desktop loaders."""

from contextlib import contextmanager
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import core, make_synthetic_win64_dll, sha256_file

import saves


class DesktopManualChainloadTests(unittest.TestCase):
    @contextmanager
    def _fixture(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            steam_root = root / "Steam"
            steamapps = steam_root / "steamapps"
            self.game = steamapps / "common" / "Dirt Town"
            self.game.mkdir(parents=True)
            registry = steamapps / "compatdata" / "5275590" / "pfx" / "user.reg"
            registry.parent.mkdir(parents=True)
            registry.write_text("WINE REGISTRY Version 2\n", encoding="utf-8")
            exe = self.game / "dirttown.exe"
            exe.write_bytes(b"synthetic stock executable")
            packed = self.game / "data.pack"
            packed.write_bytes(b"synthetic stock data")
            self.proxy = make_synthetic_win64_dll(b"Foreign version DLL")
            (self.game / "version.dll").write_bytes(self.proxy)
            self.manual = ["manual.dll", "other.dll"]
            for name in self.manual:
                (self.game / name).write_bytes(make_synthetic_win64_dll(name.encode()))
            self.manual_text = "; ".join(self.manual)
            self.manual_isolation = "MANUAL.DLL=dt_loader_mods/manual"
            self.state = self.game / core.STATE_FILENAME
            self.config = self.game / core.CONFIG_FILENAME

            self.kit = root / "kit"
            runtime = self.kit / "runtime"
            runtime.mkdir(parents=True)
            (runtime / "version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
            (self.kit / "fixture-stock.sha256").write_text(
                "".join(f"{sha256_file(path)}  {path.name}\n" for path in (exe, packed)), encoding="utf-8"
            )
            self.profile = root / "profile"
            self.profile.mkdir()
            self.data = root / "data"
            preferences = {key: str(root / name) for key, name in (
                ("HOME", "home"), ("XDG_DATA_HOME", "xdg-data"), ("XDG_CONFIG_HOME", "xdg-config"),
                ("XDG_CACHE_HOME", "xdg-cache"),
            )}
            for value in preferences.values():
                Path(value).mkdir()
            core.save_trust_prefs(self.data, {"suppress_unknown_dll_warning": True})

            with (
                patch.dict(core.KNOWN_STOCK_BUILDS, {sha256_file(exe): ("27184849", "fixture-stock.sha256")}),
                patch.dict(os.environ, preferences),
                patch("steam.steam_roots", return_value=[steam_root]),
                patch("steam.discover", return_value=[self.game]),
                patch("steam.discover_profile_dirs", return_value=[self.profile]),
                patch.object(saves, "is_dirt_town_running", return_value=False),
            ):
                yield

    @contextmanager
    def _desktop(self, backend):
        if backend == "qt":
            os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
            try:
                from PySide6.QtCore import QEvent
                from PySide6.QtWidgets import QApplication
            except ImportError:
                self.skipTest("PySide6 unavailable")
            import ui

            app = QApplication.instance() or QApplication([])
            self.assertEqual(app.platformName(), "offscreen")
            window = ui.Window(self.kit, self.data, self.kit)
            with patch.object(ui.QMessageBox, "question", return_value=ui.QMessageBox.StandardButton.Yes):
                try:
                    yield window
                finally:
                    window.prefs.sync()
                    window.close()
                    window.deleteLater()
                    app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        else:
            try:
                import tkinter as tk

                root = tk.Tk()
            except ImportError:
                self.skipTest("Tk unavailable")
            except tk.TclError as error:
                self.skipTest(f"Tk display unavailable: {error}")
            import ui_tk

            root.withdraw()
            window = ui_tk.TkLoaderApp(root, self.kit, self.data, self.kit)
            with (
                patch.object(ui_tk.messagebox, "askokcancel", return_value=True),
                patch.object(ui_tk.messagebox, "showerror"),
            ):
                try:
                    yield window
                finally:
                    root.destroy()

    def _set_manual(self, backend, window, text, isolation=""):
        if backend == "qt":
            window.chainload_edit.setText(text)
            window.chainload_iso_edit.setText(isolation)
        else:
            window.chainload_var.set(text)
            window.chainload_iso_var.set(isolation)

    def _manual_fields(self, backend, window):
        if backend == "qt":
            return window.chainload_edit.text(), window.chainload_iso_edit.text()
        return window.chainload_var.get(), window.chainload_iso_var.get()

    def _status(self, backend, window):
        return window.status.text() if backend == "qt" else window.status_var.get()

    def _disable(self, backend, window, mod_id):
        if backend == "qt":
            from PySide6.QtCore import Qt

            row = next(index for index, mod in enumerate(window.mods) if mod.id == mod_id)
            window.mod_list.item(row).setCheckState(Qt.CheckState.Unchecked)
        else:
            window._row_widgets[mod_id][1].invoke()

    def _import_and_apply(self, backend, window):
        self._set_manual(backend, window, self.manual_text, self.manual_isolation)
        mod = window.import_foreign_dll()
        self.assertIsNotNone(mod, self._status(backend, window))
        self.assertEqual(mod.kind, "proxy_version")
        self.assertIn(mod.id, [pkg.id for pkg in window.enabled_mods()])
        window.on_apply()
        self.assertIn("Applied", self._status(backend, window))
        record = json.loads(self.state.read_bytes())
        alias, = record["managed_proxy_version_dlls"]
        self.assertEqual(record["chainload_dlls"], [alias, *self.manual])
        self.assertEqual(record["chainload_mods_dirs"], {"manual.dll": "dt_loader_mods/manual"})
        self.assertEqual((self.game / alias).read_bytes(), self.proxy)
        self.assertEqual(self._manual_fields(backend, window), (self.manual_text, self.manual_isolation))
        return mod.id, alias

    def _assert_only_manual_deployment(self, backend, window, alias):
        window.on_apply()
        self.assertIn("Applied", self._status(backend, window))
        self.assertFalse((self.game / alias).exists())
        record = json.loads(self.state.read_bytes())
        self.assertEqual(record["chainload_dlls"], self.manual)
        self.assertEqual(core.parse_chainload_toml_ex(self.config.read_text(encoding="utf-8"))[0], tuple(self.manual))
        self.assertEqual(self._manual_fields(backend, window), (self.manual_text, self.manual_isolation))

    def _managed_round_trip(self, backend):
        for removal in ("uncheck", "archive"):
            with self.subTest(removal=removal), self._fixture():
                with self._desktop(backend) as window:
                    mod_id, alias = self._import_and_apply(backend, window)
                    self.assertTrue(window.save_current_profile("Manual selections"))
                    saved = core.load_profiles(self.data)
                    self.assertEqual(saved["Manual selections"]["chainload_dlls"], self.manual)
                    if removal == "archive":
                        window.on_remove_from_library()
                        self.assertNotIn(mod_id, [mod.id for mod in window.mods])
                    else:
                        self._disable(backend, window, mod_id)
                    self.assertNotIn(mod_id, [mod.id for mod in window.enabled_mods()])
                    self._assert_only_manual_deployment(backend, window, alias)

                with self._desktop(backend) as window:
                    self.assertNotIn(mod_id, [mod.id for mod in window.enabled_mods()])
                    self._assert_only_manual_deployment(backend, window, alias)
                    self.assertEqual(core.load_profiles(self.data), saved)

    def _legacy_entries(self, backend):
        with self._fixture(), self._desktop(backend) as window:
            mod_id, alias = self._import_and_apply(backend, window)
            text = f"{alias}; {self.manual_text}"
            self._set_manual(backend, window, text)
            window.on_apply()
            self.assertIn("Applied", self._status(backend, window))

            self._disable(backend, window, mod_id)
            before = self.state.read_bytes(), self.config.read_bytes()
            path = self.game / alias
            for present in (True, False):
                if not present:
                    path.unlink()
                window.on_apply()
                self.assertIn("Remove it from Advanced → Manual chainload", self._status(backend, window))
                self.assertEqual(self._manual_fields(backend, window), (text, ""))
                self.assertEqual((self.state.read_bytes(), self.config.read_bytes()), before)
                self.assertEqual(path.exists(), present)

            other_missing = "dt_chainload_unrecorded.dll"
            self._set_manual(backend, window, other_missing)
            window.on_apply()
            self.assertIn("Plugin DLL not found", self._status(backend, window))
            self.assertEqual(self._manual_fields(backend, window), (other_missing, ""))
            self.assertEqual((self.state.read_bytes(), self.config.read_bytes()), before)

            replacement = make_synthetic_win64_dll(b"Player-managed replacement")
            path.write_bytes(replacement)
            self._set_manual(backend, window, text)
            window.on_apply()
            self.assertIn("Applied", self._status(backend, window))
            self.assertEqual(path.read_bytes(), replacement)
            self.assertEqual(self._manual_fields(backend, window), (text, ""))
            self.assertEqual(json.loads(self.state.read_bytes())["chainload_dlls"], [alias, *self.manual])

    def test_qt_managed_chainload_round_trip(self):
        self._managed_round_trip("qt")

    def test_tk_managed_chainload_round_trip(self):
        self._managed_round_trip("tk")

    def test_qt_ambiguous_legacy_choice_stays_editable(self):
        self._legacy_entries("qt")

    def test_tk_ambiguous_legacy_choice_stays_editable(self):
        self._legacy_entries("tk")


if __name__ == "__main__":
    unittest.main()
