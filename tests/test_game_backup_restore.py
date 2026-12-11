"""Exercise game-created backup restoration without starting the game or desktop loader."""

from contextlib import redirect_stderr, redirect_stdout
import io
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

import main as cli  # noqa: E402
import saves  # noqa: E402


def _save(payload: bytes) -> bytes:
    site = b"sites/flower_hill/flower_hill.toml"
    return struct.pack("<8sIQI", saves.DIGSAVEG_MAGIC, 38, 1234, len(site)) + site + payload


class GameBackupRestoreTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.profile = self.root / "profile"
        for directory in ("backup", "saves"):
            (self.profile / directory).mkdir(parents=True)
        self.active = self.profile / "saves" / "flower_hill.save"
        self.active.write_bytes(_save(b"active progress"))
        os.utime(self.active, ns=(1_200_000_000_000_000_000,) * 2)
        self.marker = self.profile / "saves" / "steam_autocloud.vdf"
        self.marker.write_bytes(b"Steam Cloud marker")
        self.backup = self.profile / "backup" / "flower_hill-20261209-102801.save"

    def assert_active_unchanged(self, mtime: int) -> None:
        self.assertEqual(self.active.read_bytes(), _save(b"active progress"))
        self.assertEqual(self.active.stat().st_mtime_ns, mtime)
        self.assertEqual(self.marker.read_bytes(), b"Steam Cloud marker")

    def test_restore_rejects_malformed_or_truncated_headers_without_snapshot(self) -> None:
        header_with_missing_path = struct.pack("<8sIQI", saves.DIGSAVEG_MAGIC, 38, 1234, 50)
        for candidate in (b"unrelated file bytes", saves.DIGSAVEG_MAGIC, header_with_missing_path):
            with self.subTest(candidate=candidate):
                self.backup.write_bytes(candidate)
                source_mtime = self.backup.stat().st_mtime_ns
                active_mtime = self.active.stat().st_mtime_ns
                record, = saves.discover_game_backups(self.profile)
                self.assertEqual(record.filename, self.backup.name)
                self.assertFalse(record.header.is_valid_digsaveg)
                with patch.object(saves, "is_dirt_town_running", return_value=False):
                    with self.assertRaisesRegex(ValueError, "unreadable Dirt Town save header"):
                        saves.restore_game_backup(self.profile, self.backup.name)
                self.assert_active_unchanged(active_mtime)
                self.assertEqual(self.backup.read_bytes(), candidate)
                self.assertEqual(self.backup.stat().st_mtime_ns, source_mtime)
                self.assertEqual(saves.list_loader_backups(self.profile), [])

    def test_restore_rechecks_game_after_lock(self) -> None:
        self.backup.write_bytes(_save(b"backup progress"))
        active_mtime = self.active.stat().st_mtime_ns
        with patch.object(saves, "is_dirt_town_running", side_effect=[False, True]) as running:
            with self.assertRaisesRegex(ValueError, "Close Dirt Town"):
                saves.restore_game_backup(self.profile, self.backup.name)
        self.assertEqual(running.call_count, 2)
        self.assert_active_unchanged(active_mtime)
        self.assertEqual(saves.list_loader_backups(self.profile), [])

    def test_restore_validates_staged_bytes_after_source_changes(self) -> None:
        self.backup.write_bytes(_save(b"backup progress"))
        active_mtime = self.active.stat().st_mtime_ns
        create_backup = saves.create_save_backup

        def replace_backup_during_snapshot(*args, **kwargs):
            snapshot = create_backup(*args, **kwargs)
            self.backup.write_bytes(b"truncated")
            return snapshot

        with (
            patch.object(saves, "is_dirt_town_running", return_value=False),
            patch.object(saves, "create_save_backup", side_effect=replace_backup_during_snapshot),
        ):
            with self.assertRaisesRegex(ValueError, "unreadable Dirt Town save header"):
                saves.restore_game_backup(self.profile, self.backup.name)
        self.assert_active_unchanged(active_mtime)
        self.assertEqual(self.backup.read_bytes(), b"truncated")
        self.assertEqual(list(self.active.parent.glob("*.dt-tmp")), [])

    def test_valid_backup_restores_and_preserves_previous_progress(self) -> None:
        candidate = _save(b"backup progress")
        self.backup.write_bytes(candidate)
        old_mtime = self.active.stat().st_mtime_ns
        with patch.object(saves, "is_dirt_town_running", return_value=False):
            result = saves.restore_game_backup(self.profile, self.backup.name)
        snapshot = self.profile / saves.SAVE_BACKUP_DIR_NAME / result["pre_restore_backup_id"]
        self.assertEqual((snapshot / "saves" / self.active.name).read_bytes(), _save(b"active progress"))
        self.assertEqual(self.active.read_bytes(), candidate)
        self.assertGreater(self.active.stat().st_mtime_ns, old_mtime)
        self.assertEqual(self.backup.read_bytes(), candidate)
        self.assertEqual(self.marker.read_bytes(), b"Steam Cloud marker")

    def test_cli_marks_unreadable_backup_and_rejects_restore(self) -> None:
        game = self.root / "game"
        game.mkdir()
        (game / "dirttown.exe").write_bytes(b"synthetic executable")
        self.backup.write_bytes(b"unreadable backup")
        prefix = ["--kit", str(self.root / "kit"), "--data", str(self.root / "data"), "saves"]
        selection = ["--game", str(game), "--profile-dir", str(self.profile)]
        active_mtime = self.active.stat().st_mtime_ns
        with redirect_stdout(io.StringIO()) as status:
            self.assertEqual(cli.main([*prefix, "status", *selection]), 0)
        self.assertIn(self.backup.name, status.getvalue())
        self.assertIn("Unreadable save header", status.getvalue())

        with (
            patch.object(saves, "is_dirt_town_running", return_value=False),
            redirect_stdout(io.StringIO()) as output,
            redirect_stderr(io.StringIO()) as error,
        ):
            self.assertEqual(cli.main([*prefix, "restore", *selection, "--game-backup", self.backup.name]), 1)
        self.assertNotIn("Restored", output.getvalue())
        self.assertIn("unreadable Dirt Town save header", error.getvalue())
        self.assert_active_unchanged(active_mtime)

    def test_cli_requires_exact_profile_for_backup_or_restore_when_discovery_is_ambiguous(self) -> None:
        game = self.root / "game"
        game.mkdir()
        (game / "dirttown.exe").write_bytes(b"synthetic executable")
        other = self.root / "other-profile"
        (other / "saves").mkdir(parents=True)
        other_save = other / "saves" / self.active.name
        other_save.write_bytes(_save(b"other account progress"))
        self.backup.write_bytes(_save(b"backup progress"))
        active_mtime = self.active.stat().st_mtime_ns
        prefix = ["--kit", str(self.root / "kit"), "--data", str(self.root / "data"), "saves"]
        selection = ["--game", str(game)]

        with (
            patch.object(cli.steam, "discover_profile_dirs", return_value=[self.profile, other]),
            patch.object(saves, "is_dirt_town_running", return_value=False),
            redirect_stdout(io.StringIO()) as status,
        ):
            self.assertEqual(cli.main([*prefix, "status", *selection]), 0)
            self.assertIn(self.backup.name, status.getvalue())
            for action in (("backup",), ("restore", "--game-backup", self.backup.name)):
                with self.subTest(action=action), redirect_stderr(io.StringIO()) as error:
                    self.assertEqual(cli.main([*prefix, *action, *selection]), 1)
                    self.assertIn("--profile-dir PATH", error.getvalue())
        self.assert_active_unchanged(active_mtime)
        self.assertEqual(other_save.read_bytes(), _save(b"other account progress"))
        self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME).exists())
        self.assertFalse((other / saves.SAVE_BACKUP_DIR_NAME).exists())

    def test_cli_allows_sole_discovery_and_explicit_offline_profile(self) -> None:
        game = self.root / "game"
        offline = game / "out" / "home" / "local"
        (offline / "saves").mkdir(parents=True)
        (game / "dirttown.exe").write_bytes(b"synthetic executable")
        self.backup.write_bytes(_save(b"backup progress"))
        (offline / "backup").mkdir()
        (offline / "backup" / self.backup.name).write_bytes(_save(b"offline backup progress"))
        prefix = ["--kit", str(self.root / "kit"), "--data", str(self.root / "data"), "saves"]
        selection = ["--game", str(game)]

        with (
            patch.object(cli.steam, "discover_profile_dirs", return_value=[self.profile]) as discovery,
            patch.object(saves, "is_dirt_town_running", return_value=False),
            redirect_stdout(io.StringIO()),
        ):
            self.assertEqual(cli.main([*prefix, "backup", *selection]), 0)
            discovery.assert_called_once_with(game.resolve())
            discovery.reset_mock()
            self.assertEqual(cli.main([
                *prefix, "restore", *selection, "--profile-dir", str(offline), "--game-backup", self.backup.name,
            ]), 0)
            discovery.assert_not_called()
        record, = saves.list_loader_backups(self.profile)
        self.assertEqual((record.path / "saves" / self.active.name).read_bytes(), _save(b"active progress"))
        self.assertEqual(self.active.read_bytes(), _save(b"active progress"))
        self.assertEqual((offline / "saves" / self.active.name).read_bytes(), _save(b"offline backup progress"))

    def test_interrupted_backup_promotion_does_not_replace_a_usable_cli_snapshot(self) -> None:
        class InterruptedPromotion(BaseException):
            pass

        game = self.root / "game"
        game.mkdir()
        (game / "dirttown.exe").write_bytes(b"synthetic executable")
        root = self.profile.resolve() / saves.SAVE_BACKUP_DIR_NAME
        replace = os.replace
        aborted = []

        def stop_before_promoting(source, destination):
            if Path(destination).parent == root and Path(source).name.endswith(".dt-tmp"):
                aborted.append((Path(source), Path(destination)))
                raise InterruptedPromotion
            return replace(source, destination)

        with patch.object(saves.os, "replace", side_effect=stop_before_promoting):
            with self.assertRaises(InterruptedPromotion):
                saves.create_save_backup(self.profile, reason="before-apply", kind="auto-pre-apply")
        (stage, unpublished), = aborted
        self.assertTrue((stage / saves.BACKUP_META_NAME).is_file())
        self.assertFalse(unpublished.exists())
        prefix = ["--kit", str(self.root / "kit"), "--data", str(self.root / "data"), "saves"]
        selection = ["--game", str(game), "--profile-dir", str(self.profile)]

        with redirect_stdout(io.StringIO()) as status:
            self.assertEqual(cli.main([*prefix, "status", *selection]), 0)
        self.assertNotIn(unpublished.name, status.getvalue())
        self.assertEqual(saves.list_loader_backups(self.profile), [])

        retry = saves.create_save_backup(self.profile, reason="before-apply", kind="auto-pre-apply")
        self.assertEqual(retry.path, root / retry.backup_id)
        self.assertTrue((retry.path / "saves" / self.active.name).is_file())
        self.assertTrue(stage.is_dir())
        self.active.write_bytes(_save(b"later progress"))
        with patch.object(saves, "is_dirt_town_running", return_value=False), redirect_stdout(io.StringIO()) as restore:
            self.assertEqual(cli.main([*prefix, "restore", *selection, "--backup", retry.backup_id]), 0)
        self.assertIn("Restored 1 save(s)", restore.getvalue())
        self.assertEqual(self.active.read_bytes(), _save(b"active progress"))
        self.assertEqual(self.marker.read_bytes(), b"Steam Cloud marker")
        self.assertTrue(stage.is_dir())


if __name__ == "__main__":
    unittest.main()
