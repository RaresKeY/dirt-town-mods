"""Exercise edited-map recovery copies without running Dirt Town."""

from contextlib import redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import stat
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import core, make_synthetic_win64_dll

import main as cli
import saves
from verify import BUILD_ID, sha256_file


def _write(path: Path, data: bytes) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


class MapEditBackupTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        root = Path(scratch.name).resolve()
        self.game = root / "Game"
        self.kit = root / "Kit"
        self.data = root / "Loader Data"
        profiles = root / "Dirt Town"
        self.profile = profiles / "101"
        self.site = self.profile / "sites" / "quarry"
        self.profile.mkdir(parents=True)
        self.other = profiles / "102"
        self.backups = self.profile / saves.SAVE_BACKUP_DIR_NAME
        self.archive = root / "Map.zip"

        exe = _write(self.game / "dirttown.exe", b"synthetic executable")
        data = _write(self.game / "data.pack", b"synthetic stock data")
        manifest = "".join(f"{sha256_file(path)}  {path.name}\n" for path in (exe, data))
        _write(self.kit / core.STOCK_MANIFEST, manifest.encode())
        _write(self.kit / "runtime" / "version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        for setting in (
            patch.dict(core.KNOWN_STOCK_BUILDS, {sha256_file(exe): (BUILD_ID, core.STOCK_MANIFEST)}),
            patch.object(saves, "is_dirt_town_running", return_value=False),
        ):
            setting.start()
            self.addCleanup(setting.stop)

    def _apply_map(self) -> None:
        with ZipFile(self.archive, "w") as zipped:
            zipped.writestr("sites/quarry/quarry.toml", "original configuration")
            zipped.writestr("sites/quarry/default.txt", "unchanged mod content")
        mod = core.import_mod_zip(self.archive, self.data)
        core.deploy_to_steam(self.game, [mod], self.kit, self.data, self.kit, profile_dir=self.profile, backup_saves=False)

    def _preserve(self) -> list[str]:
        return saves.preserve_modified_site_files(self.profile, "quarry", self.site)

    def _list(self) -> list[saves.MapEditBackupRecord]:
        return saves.list_map_edit_backups(self.profile)

    def test_uninstall_preserves_only_player_changes_with_hashes(self) -> None:
        self._apply_map()
        changes = {"quarry.toml": b"edited configuration", "player/notes.txt": b"player addition"}
        for name, data in changes.items():
            _write(self.site / name, data)
        marker = _write(self.profile / "saves" / "steam_autocloud.vdf", b"Cloud marker")
        other_site = _write(self.other / "sites" / "quarry" / "notes.txt", b"other account")

        result = core.uninstall_from_steam(self.game, self.data, profile_dir=self.profile, backup_saves=False)
        self.assertCountEqual(result["preserved_site_edits"], [f"quarry/{name}" for name in changes])
        self.assertFalse(self.site.exists())
        self.assertEqual(marker.read_bytes(), b"Cloud marker")
        self.assertEqual(other_site.read_bytes(), b"other account")
        self.assertEqual(saves.list_map_edit_backups(self.other), [])
        self.assertEqual(saves.list_loader_backups(self.profile), [])

        record, = self._list()
        self.assertEqual((record.site_name, record.status, record.file_count), ("quarry", "verified", 2))
        metadata = json.loads((record.path / "map-edits.json").read_text(encoding="utf-8"))
        self.assertEqual(metadata["files"], {name: hashlib.sha256(data).hexdigest() for name, data in changes.items()})
        for name, data in changes.items():
            self.assertEqual((record.path / "quarry" / name).read_bytes(), data)
        self.assertFalse((record.path / "quarry" / "default.txt").exists())

    def test_failed_partial_copy_or_promotion_keeps_live_map_and_receipt(self) -> None:
        self._apply_map()
        one = _write(self.site / "a.txt", b"first addition")
        two = _write(self.site / "b.txt", b"second addition")
        receipt = self.game / core.STATE_FILENAME
        before = receipt.read_bytes()
        copy = saves._copy_file
        replace = os.replace

        def fail_copy(source: Path, target: Path) -> str:
            if source == two:
                self.assertEqual(self._list(), [])
                raise OSError("copy failed")
            return copy(source, target)

        def fail_promotion(source: Path, target: Path) -> None:
            if Path(source).name.startswith(".") and Path(target).parent == self.backups:
                self.assertEqual(self._list(), [])
                raise OSError("promotion failed")
            replace(source, target)

        for fail in (patch.object(saves, "_copy_file", side_effect=fail_copy), patch.object(os, "replace", side_effect=fail_promotion)):
            with fail, self.assertRaisesRegex(OSError, "failed"):
                core.uninstall_from_steam(self.game, self.data, profile_dir=self.profile, backup_saves=False)
            self.assertEqual(receipt.read_bytes(), before)
            self.assertEqual((one.read_bytes(), two.read_bytes()), (b"first addition", b"second addition"))
            self.assertEqual(list(self.backups.iterdir()), [])

        core.uninstall_from_steam(self.game, self.data, profile_dir=self.profile, backup_saves=False)
        self.assertEqual([record.status for record in self._list()], ["verified"])

    def test_status_distinguishes_legacy_verified_and_corrupt_copies(self) -> None:
        legacy = self.backups / "20261110-090001-site-edits-quarry-2"
        _write(legacy / "quarry" / "older.txt", b"old layout")
        hidden = _write(self.backups / ".20261111-090001-site-edits-quarry-3" / "quarry" / "copy.txt", b"partial")
        _write(self.site / "first.txt", b"new edit")
        self._preserve()
        broken = next(record for record in self._list() if record.status == "verified")
        _write(broken.path / "quarry" / "first.txt", b"changed archive bytes")
        self._preserve()
        current = next(record for record in self._list() if record.status == "verified")

        self.assertEqual(saves.inspect_save_overview(self.profile).map_edit_backups, ())
        stdout = io.StringIO()
        with redirect_stdout(stdout):
            self.assertEqual(cli.main([
                "--kit", str(self.kit), "--data", str(self.data), "saves", "status",
                "--game", str(self.game), "--profile-dir", str(self.profile),
            ]), 0)
        output = stdout.getvalue()
        self.assertIn("Edited map backups: 3", output)
        self.assertIn(f"{legacy}\tquarry\tlegacy, unverified", output)
        self.assertIn(f"{current.path}\tquarry\tverified", output)
        self.assertIn(f"{broken.path}\tverification failed", output)
        self.assertNotIn(hidden.parent.parent.name, output)
        self.assertTrue(hidden.is_file())

    def test_live_change_during_capture_does_not_publish(self) -> None:
        target = _write(self.site / "current.txt", b"first edit")
        copy = saves._copy_file

        def copy_with_edit(source: Path, destination: Path) -> str:
            digest = copy(source, destination)
            target.write_bytes(b"more recent edit")
            return digest

        with patch.object(saves, "_copy_file", side_effect=copy_with_edit):
            with self.assertRaisesRegex(ValueError, "changed while its edits"):
                self._preserve()
        self.assertEqual(target.read_bytes(), b"more recent edit")
        self.assertEqual(list(self.backups.iterdir()), [])

    def test_folder_lookup_requires_a_named_local_backup_and_does_not_read_it(self) -> None:
        old = self.backups / "20261110-090001-site-edits-quarry"
        _write(old / "quarry" / "player.txt", b"old layout")
        other = self.other / saves.SAVE_BACKUP_DIR_NAME / "20261111-090001-site-edits-quarry"
        _write(other / "quarry" / "unrelated.txt", b"other account")
        with patch.object(saves, "_read_file") as read:
            self.assertEqual(saves.map_edit_backup_folder(self.profile, old.name), old)
            read.assert_not_called()
        for name in (other.name, str(other), "../" + other.name, "." + old.name):
            with self.subTest(name=name), self.assertRaises(ValueError):
                saves.map_edit_backup_folder(self.profile, name)

    def test_cannot_copy_a_site_from_another_profile_or_through_a_link(self) -> None:
        target = _write(self.other / "sites" / "quarry" / "private.txt", b"other account")
        with self.assertRaisesRegex(ValueError, "within the selected profile"):
            saves.preserve_modified_site_files(self.profile, "quarry", target.parent)
        self.assertFalse(self.backups.exists())

        child = self.site / "redirection"
        self.site.mkdir(parents=True)
        try:
            child.symlink_to(target.parent, target_is_directory=True)
        except OSError as error:
            self.skipTest(f"This environment cannot create a directory link: {error}")
        with self.assertRaisesRegex(ValueError, "linked"):
            self._preserve()
        self.assertFalse(self.backups.exists())
        self.assertEqual(target.read_bytes(), b"other account")

    def test_reparse_metadata_fails_before_copy(self) -> None:
        target = _write(self.site / "world" / "region.txt", b"region edit")
        original_lstat = Path.lstat

        class ReparseInfo:
            st_file_attributes = stat.FILE_ATTRIBUTE_REPARSE_POINT

            def __init__(self, info: os.stat_result):
                self.info = info

            def __getattr__(self, name: str):
                return getattr(self.info, name)

        def report_reparse(path: Path):
            info = original_lstat(path)
            return ReparseInfo(info) if path == target.parent else info

        with patch.object(Path, "lstat", report_reparse), patch.object(saves, "_copy_file") as copy:
            with self.assertRaisesRegex(ValueError, "linked"):
                self._preserve()
            copy.assert_not_called()
        self.assertFalse(self.backups.exists())


if __name__ == "__main__":
    unittest.main()
