"""Check the Tk read-only backup chooser without opening native folders."""

from __future__ import annotations

from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

from test_saves import saves


class TestTkMapEditBackups(unittest.TestCase):
    def _root(self):
        try:
            import tkinter as tk
        except ImportError:
            self.skipTest("Tkinter unavailable")
        try:
            root = tk.Tk()
        except tk.TclError as error:
            self.skipTest(f"Tk display unavailable: {error}")
        root.withdraw()
        self.addCleanup(root.destroy)
        return root

    def test_open_lists_and_revalidates_without_touching_restore_selection(self) -> None:
        root = self._root()
        import ui_tk

        with tempfile.TemporaryDirectory() as directory:
            profile = Path(directory).resolve()
            site = profile / "sites" / "quarry"
            site.mkdir(parents=True)
            live = site / "quarry.toml"
            live.write_bytes(b"player's current map")
            saves.preserve_modified_site_files(profile, "quarry", site)
            verified, = saves.list_map_edit_backups(profile)
            backups = profile / saves.SAVE_BACKUP_DIR_NAME
            legacy = backups / "20261210-120000-site-edits-quarry"
            legacy_site = legacy / "quarry"
            legacy_site.mkdir(parents=True)
            legacy_note = legacy_site / "quarry.toml"
            legacy_note.write_bytes(b"older edited map")
            invalid = backups / "20261209-120000-site-edits-quarry"
            invalid.mkdir()
            (invalid / "map-edits.json").write_text("{}", encoding="utf-8")

            with patch.object(saves, "list_map_edit_backups", wraps=saves.list_map_edit_backups) as scan, \
                 patch.object(ui_tk.TkMapEditBackupsDialog, "show_modal", autospec=True) as show, \
                 patch.object(ui_tk, "_open_folder_native") as open_folder:
                parent = ui_tk.TkSavesBackupsDialog(root, None, profile, focus_game_backups=True)
                scan.assert_not_called()
                self.assertEqual(parent._mode, "game")

                parent.map_edit_backups_btn.invoke()
                show.assert_called_once()
                viewer = show.call_args.args[0]
                self.assertEqual(str(viewer.open_btn.cget("state")), "disabled")
                deadline = time.monotonic() + 4
                while viewer._poll_id is not None and time.monotonic() < deadline:
                    root.update()
                    time.sleep(0.01)
                self.assertIsNone(viewer._poll_id)
                scan.assert_called_once_with(profile)

                names = list(viewer.entries.get(0, "end"))
                self.assertEqual(len(names), 3)
                self.assertTrue(any("quarry" in row and "Verified · 1 file" in row for row in names))
                self.assertTrue(any("Legacy · 1 file" in row for row in names))
                self.assertTrue(any(invalid.name in row and "Invalid · 0 files" in row for row in names))
                viewer.open_selected_folder()
                open_folder.assert_not_called()

                index = next(index for index, name in enumerate(names) if verified.backup_id in name)
                viewer.entries.selection_set(index)
                viewer.open_selected_folder()
                open_folder.assert_called_once_with(verified.path)

                legacy_note.unlink()
                legacy_site.rmdir()
                legacy.rmdir()
                viewer.entries.selection_clear(0, "end")
                viewer.entries.selection_set(next(index for index, name in enumerate(names) if legacy.name in name))
                viewer.open_selected_folder()
                open_folder.assert_called_once()
                self.assertIn("Could not open this map edit backup", viewer.status.get())
                self.assertFalse(legacy.exists())
                self.assertEqual(parent._mode, "game")
                self.assertEqual(parent.actions_taken, [])
                self.assertEqual(live.read_bytes(), b"player's current map")
                viewer.win.destroy()
                parent.win.destroy()

    def test_close_cancels_the_ui_poll_during_a_background_scan(self) -> None:
        root = self._root()
        import ui_tk

        entered = threading.Event()
        release = threading.Event()
        finished = threading.Event()

        def wait_for_close(profile: Path):
            entered.set()
            release.wait(4)
            finished.set()
            return []

        with tempfile.TemporaryDirectory() as directory, \
             patch.object(saves, "list_map_edit_backups", side_effect=wait_for_close), \
             patch.object(root, "report_callback_exception") as report:
            viewer = ui_tk.TkMapEditBackupsDialog(root, Path(directory))
            try:
                self.assertTrue(entered.wait(4))
                poll_id = viewer._poll_id
                self.assertIsNotNone(poll_id)
                viewer.win.destroy()
                self.assertIsNone(viewer._poll_id)
                self.assertNotIn(poll_id, root.tk.splitlist(root.tk.call("after", "info")))
            finally:
                release.set()
                self.assertTrue(finished.wait(4))
            root.update()
            report.assert_not_called()


if __name__ == "__main__":
    unittest.main()
