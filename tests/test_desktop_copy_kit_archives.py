"""Verify both Library menus can preserve archives during a kit upgrade."""

from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import LOADER_DIR, _make_native_zip, _make_steam_fixture, core, sha256_bytes

import library


class TestDesktopCopyKitArchives(unittest.TestCase):
    def _check_copy(self, backend: str) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            stock = b"copy kit archives"
            kit, game, profile = _make_steam_fixture(root, stock)
            data = root / "loader data"
            previous_kit = root / "older kit"
            previous_data = root / "older loader data"
            mod_id = "archived-mod"
            digest = sha256_bytes(stock)
            old = core.import_mod_zip(
                _make_native_zip(root / "older.zip", mod_id, "Archive Test", digest), previous_kit,
            )
            config = "preserved.toml"
            (old.root_dir / config).write_bytes(b"gain = 2\n")
            library.archive_mod(previous_kit, previous_data, mod_id)
            archive = library.list_archived(previous_kit, previous_data)[0].mod.root_dir
            original = {path.name: path.read_bytes() for path in archive.iterdir() if path.is_file()}

            active = core.import_mod_zip(
                _make_native_zip(root / "active.zip", mod_id, "Archive Test", digest, version="2.0"), data,
            )
            core.save_profile(data, "Current", [mod_id])
            profile_before = core.load_profiles(data)
            save = profile / "fixture.save"
            save.write_bytes(b"active progress")
            game_marker = game / "runtime-state.txt"
            game_marker.write_bytes(b"active game files")
            invalid_kit = root / "invalid kit"
            invalid_kit.mkdir()
            (invalid_kit / library.ARCHIVED_MODS_DIR_NAME).write_bytes(b"not a directory")

            with patch("steam.discover", return_value=[game]), \
                 patch.object(library, "copy_archives_from_kit", wraps=library.copy_archives_from_kit) as copy:
                if backend == "qt":
                    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                    try:
                        from PySide6.QtCore import Qt
                        from PySide6.QtWidgets import QApplication
                    except ImportError:
                        self.skipTest("PySide6 unavailable")
                    import ui as ui_module

                    qt_app = QApplication.instance() or QApplication([])
                    self.assertEqual(qt_app.platformName(), "offscreen")
                    window = ui_module.Window(kit, data, LOADER_DIR)
                    close = window.close
                    action = next(
                        item for item in window.library_btn.menu().actions()
                        if item.text() == "Copy Archives from Kit…"
                    )
                    perform_copy = action.trigger
                    status_text = window.status.text
                    chooser = (ui_module.QFileDialog, "getExistingDirectory")
                    window.mod_list.item(0).setCheckState(Qt.CheckState.Checked)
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

                    def perform_copy() -> None:
                        window._library_menu.invoke("Copy Archives from Kit…")

                    status_text = window.status_var.get
                    chooser = (ui_module.filedialog, "askdirectory")
                    window.mod_check_vars[mod_id].set(True)

                try:
                    copy.assert_not_called()
                    self.assertEqual([mod.version for mod in window.enabled_mods()], ["2.0"])
                    with patch.object(*chooser, return_value=""):
                        perform_copy()
                        copy.assert_not_called()

                    with patch.object(*chooser, return_value=str(previous_kit)), \
                         patch.object(window, "reload_mods") as reload:
                        perform_copy()
                        copy.assert_called_once_with(previous_kit, data)
                        self.assertIn("Copied 1 archived mod.", status_text())
                        self.assertIn("Library → Archived Mods", status_text())
                        migrated = library.list_archived(kit, data)
                        self.assertEqual(len(migrated), 1)
                        self.assertEqual(migrated[0].mod.version, "1.0.0")
                        self.assertEqual((migrated[0].mod.root_dir / config).read_bytes(), b"gain = 2\n")

                        perform_copy()
                        self.assertIn("1 already present", status_text())
                        self.assertEqual(library.list_archived(kit, data), migrated)
                        reload.assert_not_called()

                    with patch.object(*chooser, return_value=str(invalid_kit)):
                        perform_copy()
                        self.assertIn("Could not copy kit archives", status_text())
                        self.assertIn(library.ARCHIVED_MODS_DIR_NAME, status_text())

                    self.assertEqual([mod.root_dir for mod in window.enabled_mods()], [active.root_dir])
                    self.assertEqual(core.load_profiles(data), profile_before)
                    self.assertEqual(save.read_bytes(), b"active progress")
                    self.assertEqual(game_marker.read_bytes(), b"active game files")
                    self.assertEqual({path.name: path.read_bytes() for path in archive.iterdir() if path.is_file()},
                                     original)
                finally:
                    close()

    def test_qt_copies_archives_without_changing_the_active_selection(self) -> None:
        self._check_copy("qt")

    def test_tk_copies_archives_without_changing_the_active_selection(self) -> None:
        self._check_copy("tk")


if __name__ == "__main__":
    unittest.main()
