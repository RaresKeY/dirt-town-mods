"""Read-only storage inventory and offscreen desktop wiring."""

from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import LOADER_DIR, _make_steam_fixture

import install_inventory
import steam


class TestStorageLocations(unittest.TestCase):
    def test_lists_same_name_sidecars_and_settings_in_their_own_locations(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            kit, game, _ = _make_steam_fixture(root, b"game")
            roaming = root / "Roaming" / "Dirt Town"
            profile = roaming / "123456"
            local = game / "out" / "home" / "local"
            save_dir = profile / "saves"
            save_dir.mkdir(parents=True)
            local.mkdir(parents=True)
            (save_dir / "player-private.save").write_bytes(b"never display or open")
            sidecar = "dt_vf_01234567.vfsave"
            settings = "settings.vehicle_framework.toml"
            for folder in (roaming, profile, local):
                (folder / sidecar).write_bytes(b"fixture sidecar")
                (folder / settings).write_bytes(b"fixture settings")
            (local / "dt_qh400_01234567.qhsave.bak").write_bytes(b"fixture recovery")
            data = root / "uncreated library"

            with patch.object(install_inventory, "_scan_folder", side_effect=AssertionError("recursive scan")), \
                 patch.object(steam, "discover_workshop_installations", side_effect=AssertionError("Workshop scan")), \
                 patch.object(Path, "open", side_effect=AssertionError("opened a file")):
                report = install_inventory.inspect_storage_locations(game, profile, kit, data)

            rows = {Path(row.path): (row.location, row.role, row.status) for row in report.storage}
            for folder, location in ((roaming, "settings"), (profile, "profile"), (local, "game_local")):
                self.assertEqual(rows[folder / sidecar], (location, "vehicle_sidecar", "file"))
                self.assertEqual(rows[folder / settings], (location, "runtime_settings", "file"))
            self.assertEqual(rows[local / "dt_qh400_01234567.qhsave.bak"],
                             ("game_local", "vehicle_sidecar_backup", "file"))
            self.assertEqual(rows[save_dir], ("profile", "active_saves", "directory"))
            self.assertEqual(rows[data], ("loader", "loader_data", "missing"))
            self.assertEqual(report.files, [])
            self.assertEqual(report.workshop_items, [])
            self.assertFalse(data.exists())
            text = install_inventory.format_storage_locations(report)
            for label in ("Local game data", "Selected profile", "Settings parent (possible legacy files)"):
                self.assertIn(label, text)
            self.assertEqual(text.count(str(local / sidecar)), 1)
            self.assertNotIn("player-private.save", text)

    def test_missing_game_and_profile_keep_loader_paths_visible(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game = root / "missing game"
            profile = root / "missing profile"
            kit = root / "kit"
            data = root / "data"
            kit.mkdir()

            report = install_inventory.inspect_storage_locations(game, profile, kit, data)
            rows = {Path(row.path): row.status for row in report.storage}
            self.assertEqual(rows[game], "missing")
            self.assertEqual(rows[profile], "missing")
            self.assertEqual(rows[data], "missing")
            self.assertIn("The selected profile folder is unavailable.", report.warnings)
            self.assertTrue(any("dirttown.exe" in warning for warning in report.warnings))

            no_selection = install_inventory.inspect_storage_locations(None, None, kit, data)
            self.assertTrue(any("Select a Dirt Town game folder" in warning for warning in no_selection.warnings))
            self.assertEqual({row.location for row in no_selection.storage}, {"kit", "loader"})

    def test_linked_local_game_data_is_listed_without_looking_inside(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, profile = _make_steam_fixture(root, b"game")
            outside = root / "other directory"
            outside.mkdir()
            (outside / "dt_vf_01234567.vfsave").write_bytes(b"fixture sidecar")
            local = game / "out" / "home" / "local"
            local.parent.mkdir(parents=True)
            try:
                local.symlink_to(outside, target_is_directory=True)
            except OSError as exc:
                self.skipTest(f"Directory links unavailable: {exc}")

            report = install_inventory.inspect_storage_locations(game, profile, kit, root / "data")
            self.assertEqual(next(row.status for row in report.storage if Path(row.path) == local), "linked")
            self.assertNotIn("game_local", {row.location for row in report.storage})


class TestStorageLocationsDesktop(unittest.TestCase):
    def _check_dialog(self, backend: str) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, profile = _make_steam_fixture(root, b"game")
            data = root / "loader library"
            data.mkdir()
            (profile / "settings.qh400.toml").write_bytes(b"fixture settings")
            with patch("steam.discover", return_value=[game]), \
                 patch.object(install_inventory, "inspect_storage_locations",
                              wraps=install_inventory.inspect_storage_locations) as inspect:
                if backend == "qt":
                    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                    try:
                        from PySide6.QtWidgets import QApplication, QPlainTextEdit
                    except ImportError:
                        self.skipTest("PySide6 unavailable")
                    import ui

                    qt_app = QApplication.instance() or QApplication([])
                    self.assertEqual(qt_app.platformName(), "offscreen")
                    window = ui.Window(kit, data, LOADER_DIR)
                    self.addCleanup(window.close)
                    window.profile_edit.setText(str(profile))
                    self.assertEqual(window.storage_locations_btn.text(), "Storage Locations…")
                    inspect.assert_not_called()

                    dialog = window.create_storage_locations_dialog()
                    self.addCleanup(dialog.close)
                    storage = dialog.findChild(QPlainTextEdit)
                    self.assertTrue(storage.isReadOnly())
                    storage.selectAll()
                    self.assertIn(str(profile / "settings.qh400.toml"), storage.textCursor().selectedText())
                else:
                    try:
                        import tkinter as tk
                    except ImportError:
                        self.skipTest("Tkinter unavailable")
                    try:
                        root_tk = tk.Tk()
                    except tk.TclError as exc:
                        self.skipTest(f"Tk display unavailable: {exc}")
                    import ui_tk

                    root_tk.withdraw()
                    self.addCleanup(root_tk.destroy)
                    window = ui_tk.TkLoaderApp(root_tk, kit, data, LOADER_DIR)
                    window.profile_dir_var.set(str(profile))
                    self.assertEqual(window.storage_locations_btn.cget("text"), "Storage Locations…")
                    inspect.assert_not_called()

                    dialog = window.create_storage_locations_dialog()
                    storage = next(child for child in dialog.winfo_children() if isinstance(child, tk.Frame))
                    text = storage.nametowidget("storage_locations")
                    self.assertEqual(text.cget("state"), "disabled")
                    text.tag_add("sel", "1.0", "end")
                    self.assertIn(str(profile / "settings.qh400.toml"), text.get("sel.first", "sel.last"))
                inspect.assert_called_once_with(game, profile, kit, data)

    def test_qt_displays_storage_on_request(self) -> None:
        self._check_dialog("qt")

    def test_tk_displays_storage_on_request(self) -> None:
        self._check_dialog("tk")


if __name__ == "__main__":
    unittest.main()
