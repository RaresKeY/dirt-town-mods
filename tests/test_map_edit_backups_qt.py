"""Read-only Map Edit Backups access through the offscreen Qt loader."""

import os
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import saves  # noqa: E402


class MapEditBackupsQtTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            raise unittest.SkipTest("PySide6 not installed")
        cls.app = QApplication.instance() or QApplication([])
        if cls.app.platformName() != "offscreen":
            raise unittest.SkipTest("This suite requires the Qt offscreen platform")

    def setUp(self) -> None:
        import ui

        self.ui = ui
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.profile = Path(scratch.name) / "profile"
        self.profile.mkdir()
        self.backups = self.profile / saves.SAVE_BACKUP_DIR_NAME

    def _write(self, path: Path, data: bytes) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def _wait_until(self, done) -> None:
        deadline = time.monotonic() + 3.0
        while not done() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.005)
        self.assertTrue(done(), "Qt backup chooser did not finish the fixture scan")

    def _dispose(self, dialog) -> None:
        from PySide6.QtCore import QEvent

        dialog.reject()
        dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_explicit_action_lists_backup_statuses_without_altering_restore_mode(self) -> None:
        live = self.profile / "sites" / "quarry"
        self._write(live / "notes.txt", b"player edits")
        self.assertEqual(saves.preserve_modified_site_files(self.profile, "quarry", live), ["quarry/notes.txt"])
        legacy_id = "20261110-090001-site-edits-legacy"
        self._write(self.backups / legacy_id / "old_quarry" / "notes.txt", b"legacy")
        invalid_id = "20261110-090001-site-edits-invalid"
        self._write(self.backups / invalid_id / "map-edits.json", b"{")
        files = {path.relative_to(self.profile): path.read_bytes()
                 for path in self.profile.rglob("*") if path.is_file()}
        observed_rows = []
        opened = []

        def inspect(dialog) -> int:
            opened.append(dialog)
            self._wait_until(lambda: not dialog._poll.isActive())
            observed_rows.extend(dialog.list_widget.item(i).text() for i in range(dialog.list_widget.count()))
            dialog.reject()
            return 0

        with (
            patch.object(saves, "list_map_edit_backups", wraps=saves.list_map_edit_backups) as scan,
            patch.object(self.ui.MapEditBackupsDialog, "exec", new=inspect),
        ):
            owner = self.ui.SavesBackupsDialog(None, self.profile)
            self.addCleanup(self._dispose, owner)
            owner.refresh()
            owner.set_mode("game")
            scan.assert_not_called()

            owner.map_edit_backups_btn.clicked.emit()
            self.assertEqual(len(opened), 1)
            scan.assert_called_once_with(self.profile)
            self.assertEqual(owner._mode, "game")
            self.assertFalse(owner.restore_btn.isEnabled())
            self.assertEqual(owner.actions_taken, [])

        self.assertCountEqual(observed_rows, [
            "Verified · 1 file · quarry",
            "Legacy · 1 file · old_quarry",
            f"Invalid · 0 files · {invalid_id}",
        ])
        after = {path.relative_to(self.profile): path.read_bytes()
                 for path in self.profile.rglob("*") if path.is_file()}
        self.assertEqual(after, files)

    def test_open_folder_revalidates_current_archive_without_creating_it(self) -> None:
        backup_id = "20261110-090001-site-edits-quarry"
        archive = self.backups / backup_id
        self._write(archive / "quarry" / "notes.txt", b"legacy")
        dialog = self.ui.MapEditBackupsDialog(self.profile)
        self.addCleanup(self._dispose, dialog)
        self._wait_until(lambda: not dialog._poll.isActive())

        with patch.object(self.ui.QDesktopServices, "openUrl", return_value=True) as open_url:
            self.assertTrue(dialog.open_folder_btn.isEnabled())
            dialog.open_folder_btn.clicked.emit()
            self.assertEqual(Path(open_url.call_args.args[0].toLocalFile()), archive)
            archive.rename(archive.with_name("moved"))
            dialog.open_folder_btn.clicked.emit()
            open_url.assert_called_once()

        self.assertIn("Could not open this backup folder", dialog.status_lbl.text())
        self.assertFalse(archive.exists())

    def test_empty_profile_does_not_create_backup_root(self) -> None:
        dialog = self.ui.MapEditBackupsDialog(self.profile)
        self.addCleanup(self._dispose, dialog)
        self._wait_until(lambda: not dialog._poll.isActive())
        self.assertEqual(dialog.status_lbl.text(), "No map edit backups for this profile.")
        self.assertFalse(dialog.open_folder_btn.isEnabled())
        self.assertFalse(self.backups.exists())

    def test_closed_dialog_stops_polling_before_slow_worker_returns(self) -> None:
        started = threading.Event()
        release = threading.Event()
        self.addCleanup(release.set)

        def read(profile):
            self.assertEqual(profile, self.profile)
            started.set()
            release.wait(3.0)
            return []

        with (
            patch.object(saves, "list_map_edit_backups", side_effect=read),
            patch.object(self.ui.MapEditBackupsDialog, "_read_scan_result", autospec=True) as render,
        ):
            dialog = self.ui.MapEditBackupsDialog(self.profile)
            replies = dialog._replies
            self.assertTrue(started.wait(3.0))
            self.assertTrue(dialog._poll.isActive())

            dialog.reject()
            self.assertFalse(dialog._poll.isActive())
            self._dispose(dialog)
            release.set()
            self._wait_until(lambda: not replies.empty())
            self.app.processEvents()
            render.assert_not_called()


if __name__ == "__main__":
    unittest.main()
