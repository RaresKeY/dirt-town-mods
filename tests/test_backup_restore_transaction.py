"""Synthetic filesystem tests for manual save restore recovery."""

import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

import backup_restore
import saves


class InterruptedRestore(BaseException):
    pass


class BackupRestoreTransactionTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.profile = self.root / "profile"
        self.archive = self.root / "snapshot"
        self.profile.mkdir()
        self.archive.mkdir()
        self.request = {"backup_id": "chosen", "all_sidecars": True}
        self.result = {"backup_id": "chosen", "pre_restore_backup_id": "before"}

    def write(self, root, name, data):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def selected(self, name, data):
        source = self.write(self.archive, name, data)
        return source, hashlib.sha256(data).hexdigest()

    def start(self, changes):
        return backup_restore.restore(self.profile, self.request, changes, self.result)

    def resume(self):
        return backup_restore.resume(self.profile, self.request)

    def interrupt_after(self, name, error):
        change = backup_restore._change

        def fail(profile, entry, images, *, rollback):
            change(profile, entry, images, rollback=rollback)
            if not rollback and entry.path.as_posix() == name:
                raise error

        return patch.object(backup_restore, "_change", side_effect=fail)

    def test_commits_all_selected_files_and_only_removes_named_partner(self):
        save = "saves/site.save"
        controls = "player/bindings.toml"
        vf = "dt_vf_01234567.vfsave"
        qh = "dt_qh400_89abcdef.qhsave"
        stale = f"{qh}.bak"
        untouched = "dt_qh400_76543210.qhsave.bak"
        cloud = "steam_autocloud.vdf"
        old_save = self.write(self.profile, save, b"selected save")
        os.utime(old_save, ns=(1_000_000_000, 1_000_000_000))
        self.write(self.profile, stale, b"stale QH recovery")
        self.write(self.profile, untouched, b"another site")
        self.write(self.profile, cloud, b"cloud marker")
        self.assertFalse(backup_restore.has_pending(self.profile))
        self.assertIsNone(self.resume())
        self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME).exists())

        chosen = {
            save: b"selected save", controls: b"bindings", vf: b"VF", f"{vf}.bak": b"VF recovery",
            qh: b"QH",
        }
        self.assertEqual(self.start({**{name: self.selected(name, data) for name, data in chosen.items()},
                                    stale: (None, None)}), self.result)
        self.assertEqual({name: (self.profile / name).read_bytes() for name in chosen}, chosen)
        self.assertGreater(old_save.stat().st_mtime_ns, 1_000_000_000)
        self.assertFalse((self.profile / stale).exists())
        self.assertEqual((self.profile / untouched).read_bytes(), b"another site")
        self.assertEqual((self.profile / cloud).read_bytes(), b"cloud marker")
        self.assertFalse(backup_restore.has_pending(self.profile))

    def test_hard_interruption_between_pair_members_reuses_staged_images(self):
        primary = "dt_qh400_01234567.qhsave"
        recovery = f"{primary}.bak"
        self.write(self.profile, primary, b"previous")
        self.write(self.profile, recovery, b"previous recovery")
        changes = {primary: self.selected(primary, b"desired"), recovery: self.selected(recovery, b"desired recovery")}
        with self.interrupt_after(primary, InterruptedRestore()):
            with self.assertRaises(InterruptedRestore):
                self.start(changes)
        partial = self.profile / primary
        timestamp = partial.stat().st_mtime_ns
        self.assertEqual(partial.read_bytes(), b"desired")
        self.assertEqual((self.profile / recovery).read_bytes(), b"previous recovery")
        self.assertTrue(backup_restore.has_pending(self.profile))
        with self.assertRaisesRegex(ValueError, "different manual restore.*same backup"):
            backup_restore.resume(self.profile, {**self.request, "all_sidecars": 1})
        self.assertEqual(partial.read_bytes(), b"desired")

        for source, _ in changes.values():
            source.unlink()
        self.assertEqual(self.resume(), self.result)
        self.assertEqual((self.profile / recovery).read_bytes(), b"desired recovery")
        self.assertEqual(partial.stat().st_mtime_ns, timestamp)
        self.assertFalse(backup_restore.has_pending(self.profile))

    def test_ordinary_failure_restores_original_bytes_timestamp_and_absence(self):
        primary = "dt_qh400_01234567.qhsave"
        recovery = f"{primary}.bak"
        save = "saves/new.save"
        existing = self.write(self.profile, primary, b"old primary")
        os.utime(existing, ns=(1_000_000_000, 1_000_000_000))
        original_time = existing.stat().st_mtime_ns
        previous_recovery = self.write(self.profile, recovery, b"old recovery")
        changes = {
            primary: self.selected(primary, b"new primary"),
            recovery: (None, None),
            save: self.selected(save, b"new save"),
        }
        with self.interrupt_after(save, OSError("synthetic failure")):
            with self.assertRaisesRegex(ValueError, "rolled back.*same backup"):
                self.start(changes)
        self.assertEqual(existing.read_bytes(), b"old primary")
        self.assertEqual(existing.stat().st_mtime_ns, original_time)
        self.assertEqual(previous_recovery.read_bytes(), b"old recovery")
        self.assertFalse((self.profile / save).exists())
        self.assertTrue(backup_restore.has_pending(self.profile))
        self.assertEqual(self.resume(), self.result)
        self.assertFalse(previous_recovery.exists())
        self.assertEqual((self.profile / save).read_bytes(), b"new save")

    def test_retry_preserves_conflicting_edit_and_rolls_back_applied_partner(self):
        primary = "dt_vf_01234567.vfsave"
        recovery = f"{primary}.bak"
        current_primary = self.write(self.profile, primary, b"old primary")
        current_recovery = self.write(self.profile, recovery, b"old recovery")
        original_time = current_primary.stat().st_mtime_ns
        changes = {primary: self.selected(primary, b"new primary"), recovery: self.selected(recovery, b"new recovery")}
        with self.interrupt_after(primary, InterruptedRestore()):
            with self.assertRaises(InterruptedRestore):
                self.start(changes)

        current_recovery.write_bytes(b"later independent edit")
        with self.assertRaisesRegex(ValueError, "Rollback is blocked.*same backup"):
            self.resume()
        self.assertEqual(current_primary.read_bytes(), b"old primary")
        self.assertEqual(current_primary.stat().st_mtime_ns, original_time)
        self.assertEqual(current_recovery.read_bytes(), b"later independent edit")
        self.assertTrue(backup_restore.has_pending(self.profile))

    def test_invalid_source_and_unsafe_destinations_fail_before_writes(self):
        primary = "dt_vf_01234567.vfsave"
        current = self.write(self.profile, primary, b"original")
        source, digest = self.selected(primary, b"selected")
        with self.assertRaisesRegex(ValueError, "source failed verification"):
            self.start({primary: (source, "0" * 64)})
        for name in ("saves/../steam_autocloud.vdf", "player/unknown.toml", f"sites/quarry/{primary}"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "outside manual restore scope"):
                self.start({name: (source, digest)})
        with self.assertRaisesRegex(ValueError, "cannot remove this file"):
            self.start({"saves/site.save": (None, None)})
        with self.assertRaisesRegex(ValueError, "collide by case"):
            self.start({primary: (source, digest), primary.upper(): (source, digest)})
        self.assertEqual(current.read_bytes(), b"original")
        self.assertFalse(backup_restore.has_pending(self.profile))

    def test_corrupt_staged_image_is_rejected_before_replay(self):
        primary = "dt_vf_01234567.vfsave"
        current = self.write(self.profile, primary, b"original")
        with patch.object(backup_restore, "_finish", side_effect=InterruptedRestore()):
            with self.assertRaises(InterruptedRestore):
                self.start({primary: self.selected(primary, b"desired")})
        directory = next((self.profile / saves.SAVE_BACKUP_DIR_NAME).glob("pending-*"))
        (directory / "desired" / primary).write_bytes(b"corrupt")
        with self.assertRaisesRegex(ValueError, "image failed verification.*same backup"):
            self.resume()
        self.assertEqual(current.read_bytes(), b"original")
        self.assertTrue(backup_restore.has_pending(self.profile))


if __name__ == "__main__":
    unittest.main()
