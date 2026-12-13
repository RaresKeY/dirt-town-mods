"""Verify opt-in vehicle sidecar restore through both desktop save dialogs."""

from __future__ import annotations

import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_saves import make_digsaveg, saves


class TestDesktopRestoreSidecars(unittest.TestCase):
    def _check_restore(self, backend: str) -> None:
        with tempfile.TemporaryDirectory() as directory:
            profile = Path(directory)
            save = profile / "saves" / "flower_hill.save"
            save.parent.mkdir()
            original = make_digsaveg("sites/flower_hill/flower_hill.toml", 1)
            save.write_bytes(original)
            owned = profile / "player" / "owned.toml"
            owned.parent.mkdir()
            owned.write_bytes(b'machines = ["archived"]\n')
            legacy = saves.create_save_backup(profile, reason="legacy")
            self.assertIsNotNone(legacy)
            meta_path = legacy.path / saves.BACKUP_META_NAME
            meta = json.loads(meta_path.read_text(encoding="utf-8"))
            meta.pop("vehicle_sidecar_count", None)
            meta.pop("vehicle_sidecar_sha256", None)
            meta.pop("vehicle_sidecar_coverage_complete", None)
            meta_path.write_text(json.dumps(meta), encoding="utf-8")
            save.unlink()
            owned.unlink()

            sidecars = {
                "dt_vf_01234567.vfsave": b"framework primary",
                "dt_vf_01234567.vfsave.bak": b"framework recovery",
                "dt_qh400_01234567.qhsave": b"helicopter primary",
                "dt_qh400_01234567.qhsave.bak": b"helicopter recovery",
            }
            for filename, content in sidecars.items():
                (profile / filename).write_bytes(content)
            snapshot = saves.create_save_backup(profile, reason="vehicles")
            self.assertIsNotNone(snapshot)
            for filename in sidecars:
                (profile / filename).write_bytes(b"current progress")

            game_backup = profile / "backup" / "flower_hill-20261211-120000.save"
            game_backup.parent.mkdir()
            set_aside = make_digsaveg("sites/flower_hill/flower_hill.toml", 2)
            game_backup.write_bytes(set_aside)

            if backend == "qt":
                os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                try:
                    from PySide6.QtWidgets import QApplication
                except ImportError:
                    self.skipTest("PySide6 unavailable")
                import ui as ui_module

                qt_app = QApplication.instance() or QApplication([])
                self.assertEqual(qt_app.platformName(), "offscreen")
                dialog = ui_module.SavesBackupsDialog(None, profile)
                close = dialog.close
                checked = dialog.include_vehicle_sidecars_chk.isChecked
                set_checked = dialog.include_vehicle_sidecars_chk.setChecked
                hidden = dialog.include_vehicle_sidecars_chk.isHidden
                status = dialog.status_lbl.text
                select_row = dialog.list_widget.setCurrentRow
                row_text = lambda row: dialog.list_widget.item(row).text()
            else:
                try:
                    import tkinter as tk
                except ImportError:
                    self.skipTest("Tkinter unavailable")
                try:
                    root_tk = tk.Tk()
                except tk.TclError as exc:
                    self.skipTest(f"Tk display unavailable: {exc}")
                import ui_tk as ui_module

                root_tk.withdraw()
                dialog = ui_module.TkSavesBackupsDialog(root_tk, None, profile)
                close = root_tk.destroy
                checked = dialog.include_vehicle_sidecars_var.get
                set_checked = dialog.include_vehicle_sidecars_var.set
                hidden = lambda: not dialog.include_vehicle_sidecars_chk.winfo_manager()
                status = dialog.status_var.get
                row_text = dialog.listbox.get

                def select_row(row: int) -> None:
                    dialog.listbox.selection_clear(0, "end")
                    dialog.listbox.selection_set(row)

            def select_backup(backup_id: str) -> str:
                index = next(i for i, record in enumerate(dialog._loader_records) if record.backup_id == backup_id)
                select_row(index)
                return row_text(index)

            try:
                self.assertFalse(checked())
                display = select_backup(snapshot.backup_id)
                self.assertIn("Manual backup", display)
                self.assertIn("+ 4 sidecars", display)
                self.assertNotIn(snapshot.backup_id, display)
                with patch.object(saves, "is_dirt_town_running", return_value=False), \
                     patch.object(ui_module, "restore_loader_backup", wraps=saves.restore_loader_backup) as restore:
                    dialog.on_restore_selected()
                    restore.assert_called_with(profile.resolve(), snapshot.backup_id, restore_player_files=True,
                                               restore_vehicle_sidecars=False)
                    self.assertIn("No files restored", status())
                    self.assertTrue(all((profile / name).read_bytes() == b"current progress" for name in sidecars))

                    set_checked(True)
                    select_backup(snapshot.backup_id)
                    dialog.on_restore_selected()
                    restore.assert_called_with(profile.resolve(), snapshot.backup_id, restore_player_files=True,
                                               restore_vehicle_sidecars=True)
                    self.assertIn("Restored 4 vehicle sidecars", status())
                    self.assertNotIn("Steam Cloud", status())
                    self.assertEqual({name: (profile / name).read_bytes() for name in sidecars}, sidecars)

                    set_checked(False)
                    save.write_bytes(set_aside)
                    owned.write_bytes(b'machines = ["live"]\n')
                    replace = os.replace
                    interrupted = False
                    save_target = save.resolve()

                    def replace_then_fail(source, destination):
                        nonlocal interrupted
                        replace(source, destination)
                        if Path(destination) == save_target and not interrupted:
                            interrupted = True
                            raise OSError("injected desktop replacement failure")

                    select_backup(legacy.backup_id)
                    with patch.object(saves.os, "replace", side_effect=replace_then_fail):
                        dialog.on_restore_selected()
                    self.assertTrue(interrupted)
                    self.assertIn("rolled back", status())
                    self.assertEqual(save.read_bytes(), set_aside)
                    self.assertEqual(owned.read_bytes(), b'machines = ["live"]\n')
                    dialog.on_restore_selected()
                    self.assertIn("Restored 1 save", status())
                    self.assertEqual(save.read_bytes(), original)
                    self.assertEqual(owned.read_bytes(), b'machines = ["archived"]\n')

                    dialog.set_mode("game")
                    self.assertTrue(hidden())
                    restore.reset_mock()
                    dialog.on_restore_selected()
                    restore.assert_not_called()
                    self.assertEqual(save.read_bytes(), set_aside)
                    self.assertEqual({name: (profile / name).read_bytes() for name in sidecars}, sidecars)
            finally:
                close()

    def test_qt_restores_all_vehicle_sidecars_only_with_opt_in(self) -> None:
        self._check_restore("qt")

    def test_tk_restores_all_vehicle_sidecars_only_with_opt_in(self) -> None:
        self._check_restore("tk")


if __name__ == "__main__":
    unittest.main()
