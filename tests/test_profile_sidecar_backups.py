"""Filesystem tests for account-local vehicle sidecar backups."""

import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

import saves  # noqa: E402


def _write(root: Path, name: str, content: bytes) -> Path:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    return path


class ProfileSidecarBackupTests(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.settings = Path(temp.name).resolve() / "Dirt Town"
        self.profile = self.settings / "101"
        self.profile.mkdir(parents=True)

    def test_backup_captures_all_recognized_account_local_sidecars(self) -> None:
        originals = {
            "dt_vf_aabb1122.vfsave": b"VF primary",
            "DT_VF_ABCD1234.VFSAVE": b"VF primary with uppercase spelling",
            "dt_vf_aabb1122.vfsave.bak": b"VF recovery",
            "dt_qh400_9988abcd.qhsave": b"QH primary",
            "DT_QH400_9988ABCD.QHSAVE.BAK": b"QH recovery",
        }
        for name, content in originals.items():
            _write(self.profile, name, content)
        shared = _write(self.settings, "dt_qh400_9988abcd.qhsave", b"same name in shared settings")
        sibling = _write(self.settings / "202", "dt_qh400_a1a2a3a4.qhsave.bak", b"other account")
        _write(self.profile, "dt_vf_aabb1122.vfsave.tmp", b"in-flight save")
        _write(self.profile, "dt_qh400_aabb1122.qhsave.tmp", b"in-flight save")
        _write(self.profile, "dt_qh400_123.qhsave.bak", b"malformed filename")
        _write(self.profile, "saves/dt_qh400_1122aabb.qhsave", b"nested file")

        backup = saves.create_save_backup(self.profile)

        self.assertIsNotNone(backup)
        assert backup is not None
        self.assertEqual(backup.vf_sidecar_count, 1)
        self.assertEqual(backup.vehicle_sidecar_count, len(originals))
        stored = {entry.name: entry.read_bytes() for entry in (backup.path / "sidecars").iterdir()}
        self.assertEqual(stored, originals)
        self.assertEqual(backup.total_bytes, sum(len(content) for content in originals.values()))
        metadata = json.loads((backup.path / saves.BACKUP_META_NAME).read_text(encoding="utf-8"))
        self.assertEqual(metadata["vf_sidecar_count"], 1)
        self.assertEqual(metadata["vehicle_sidecar_count"], len(originals))
        self.assertEqual(metadata["vehicle_sidecar_sha256"], {
            name: hashlib.sha256(content).hexdigest() for name, content in originals.items()
        })
        self.assertEqual(saves.list_loader_backups(self.profile)[0], backup)
        self.assertEqual(shared.read_bytes(), b"same name in shared settings")
        self.assertEqual(sibling.read_bytes(), b"other account")

    def test_recovery_only_profile_can_back_up_without_pinning_vanilla(self) -> None:
        name = "dt_qh400_aabb1122.qhsave.bak"
        recovery = _write(self.profile, name, b"old")
        self.assertIsNone(saves.ensure_vanilla_baseline_backup(self.profile))
        self.assertEqual(saves.get_vanilla_baseline_info(self.profile), (None, {}))

        first = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
        self.assertIsNotNone(first)
        assert first is not None
        self.assertEqual(saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall"), first)
        recovery.write_bytes(b"new")
        second = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
        self.assertIsNotNone(second)
        assert second is not None
        self.assertNotEqual(first.content_fingerprint, second.content_fingerprint)
        self.assertEqual((first.path / "sidecars" / name).read_bytes(), b"old")
        self.assertEqual((second.path / "sidecars" / name).read_bytes(), b"new")
        self.assertEqual(saves.get_vanilla_baseline_info(self.profile), (None, {}))

        _write(self.profile, "player/owned.toml", b"machines = []\n")
        baseline = saves.ensure_vanilla_baseline_backup(self.profile)
        self.assertIsNotNone(baseline)
        assert baseline is not None
        self.assertTrue(baseline.pinned)
        self.assertEqual(baseline.vehicle_sidecar_count, 1)
        self.assertEqual(saves.get_vanilla_baseline_info(self.profile)[0], baseline.backup_id)

    def test_legacy_snapshot_restore_and_pre_restore_backup(self) -> None:
        name = "dt_vf_aabb1122.vfsave"
        snapshot = self.profile / saves.SAVE_BACKUP_DIR_NAME / "legacy"
        _write(snapshot, "sidecars/" + name, b"saved VF primary")
        _write(snapshot, saves.BACKUP_META_NAME, b'{"schema": 1, "vf_sidecar_count": 1}')
        primary = _write(self.profile, name, b"current VF primary")
        recovery = _write(self.profile, name + ".bak", b"current VF recovery")
        qh = _write(self.profile, "dt_qh400_aabb1122.qhsave", b"current QH primary")
        self.assertEqual(saves.list_loader_backups(self.profile)[0].vehicle_sidecar_count, 1)

        result = saves.restore_loader_backup(
            self.profile, "legacy", restore_vf_sidecars=True, check_running=False,
        )
        self.assertEqual(result["restored_vf_sidecars"], [name])
        self.assertEqual(primary.read_bytes(), b"saved VF primary")
        self.assertEqual(recovery.read_bytes(), b"current VF recovery")
        self.assertEqual(qh.read_bytes(), b"current QH primary")
        safety = snapshot.parent / result["pre_restore_backup_id"] / "sidecars"
        self.assertEqual((safety / name).read_bytes(), b"current VF primary")
        self.assertEqual((safety / recovery.name).read_bytes(), b"current VF recovery")
        self.assertEqual((safety / qh.name).read_bytes(), b"current QH primary")

        recovery.write_bytes(b"newer VF recovery")
        saves.restore_loader_backup(
            self.profile, result["pre_restore_backup_id"], restore_vf_sidecars=True, check_running=False,
        )
        self.assertEqual(primary.read_bytes(), b"current VF primary")
        self.assertEqual(recovery.read_bytes(), b"newer VF recovery")

    def test_snapshot_round_trip_keeps_mixed_case_save_filenames(self) -> None:
        save = _write(self.profile, "saves/Valley.SAVE", b"old valley")
        mixed = _write(self.profile, "saves/Quarry.SaVe", b"old quarry")
        marker = _write(self.profile, "saves/steam_autocloud.vdf", b"cloud marker")
        sidecar = _write(self.profile, "dt_vf_aabb1122.vfsave", b"old vehicles")
        backup = saves.create_save_backup(self.profile)
        assert backup is not None
        expected_names = {save.name, mixed.name}
        self.assertEqual(backup.save_count, len(expected_names))
        self.assertEqual({file.name for file in (backup.path / "saves").iterdir()}, expected_names)

        for all_sidecars in (False, True):
            with self.subTest(all_sidecars=all_sidecars):
                save.write_bytes(b"new valley")
                mixed.write_bytes(b"new quarry")
                sidecar.write_bytes(b"new vehicles")
                result = saves.restore_loader_backup(
                    self.profile, backup.backup_id, restore_vehicle_sidecars=all_sidecars, check_running=False,
                )
                self.assertEqual(set(result["restored_saves"]), expected_names)
                self.assertEqual({file.name for file in save.parent.iterdir()}, expected_names | {marker.name})
                self.assertEqual(save.read_bytes(), b"old valley")
                self.assertEqual(mixed.read_bytes(), b"old quarry")
                self.assertEqual(marker.read_bytes(), b"cloud marker")
                self.assertEqual(sidecar.read_bytes(), b"old vehicles" if all_sidecars else b"new vehicles")
                safety = self.profile / saves.SAVE_BACKUP_DIR_NAME / result["pre_restore_backup_id"] / "saves"
                self.assertEqual((safety / save.name).read_bytes(), b"new valley")
                self.assertEqual((safety / mixed.name).read_bytes(), b"new quarry")

    def test_restore_rejects_archive_save_names_that_only_differ_in_case(self) -> None:
        save = _write(self.profile, "saves/valley.save", b"archived valley")
        backup = saves.create_save_backup(self.profile)
        assert backup is not None
        archive_saves = backup.path / "saves"
        _write(archive_saves, "Valley.SAVE", b"conflicting archive member")
        if len(list(archive_saves.iterdir())) < 2:
            self.skipTest("This filesystem cannot store two names that only differ in case")
        save.write_bytes(b"current valley")

        with self.assertRaisesRegex(ValueError, "Backup filenames collide by case"):
            saves.restore_loader_backup(
                self.profile, backup.backup_id, restore_vehicle_sidecars=True, check_running=False,
            )
        self.assertEqual(save.read_bytes(), b"current valley")
        self.assertEqual(saves.list_loader_backups(self.profile), [backup])

    def test_damaged_save_does_not_replace_progress_or_get_reused(self) -> None:
        live = _write(self.profile, "saves/quarry.save", b"first")
        first = saves.create_save_backup(self.profile, kind="auto-pre-apply")
        self.assertEqual(first, saves.create_save_backup(self.profile, kind="auto-pre-apply"))
        archived = first.path / "saves/quarry.save"
        archived.write_bytes(b"wrong")
        second = saves.create_save_backup(self.profile, kind="auto-pre-apply")
        self.assertNotEqual(first.backup_id, second.backup_id)
        self.assertEqual((second.path / "saves/quarry.save").read_bytes(), b"first")
        live.write_bytes(b"after")
        with self.assertRaisesRegex(ValueError, "hash"):
            saves.restore_loader_backup(self.profile, first.backup_id, check_running=False)
        self.assertEqual(live.read_bytes(), b"after")
        self.assertEqual(archived.read_bytes(), b"wrong")

    def test_damaged_binding_is_checked_only_when_selected(self) -> None:
        live = _write(self.profile, "saves/test.save", b"original")
        binding = _write(self.profile, "player/bindings.toml", b"saved")
        backup = saves.create_save_backup(self.profile)
        (backup.path / "player/bindings.toml").write_bytes(b"damaged")
        live.write_bytes(b"newer")
        binding.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "hash"):
            saves.restore_loader_backup(self.profile, backup.backup_id, check_running=False)
        self.assertEqual(live.read_bytes(), b"newer")
        saves.restore_loader_backup(self.profile, backup.backup_id, check_running=False, restore_bindings=False)
        self.assertEqual(live.read_bytes(), b"original")
        self.assertEqual(binding.read_bytes(), b"changed")

    def test_changed_ordinary_file_cannot_publish_a_mixed_snapshot(self) -> None:
        live = _write(self.profile, "saves/quarry.save", b"first")
        original_copy = saves._atomic_copy_file

        def change_source(src, dst, **options):
            live.write_bytes(b"later")
            return original_copy(src, dst, **options)

        with patch.object(saves, "_atomic_copy_file", side_effect=change_source), self.assertRaisesRegex(ValueError, "changed"):
            saves.create_save_backup(self.profile)
        self.assertEqual(saves.list_loader_backups(self.profile), [])
        self.assertEqual(live.read_bytes(), b"later")

    def test_backup_rotation_counts_only_published_directories(self) -> None:
        root = self.profile / saves.SAVE_BACKUP_DIR_NAME

        def write_metadata(name, created_at, **metadata):
            folder = root / name
            data = {"kind": "auto-pre-apply", "created_at": created_at, **metadata}
            _write(folder, saves.BACKUP_META_NAME, json.dumps(data).encode("utf-8"))
            return folder

        legacy = write_metadata("legacy", "2026-12-10T00:00:00Z")
        newest = write_metadata("newest", "2026-12-10T00:00:01Z", backup_id="newest")
        stage = write_metadata(".later.abandoned.dt-tmp", "2026-12-10T00:00:02Z", backup_id="later")
        mismatched = write_metadata("mismatched", "2026-12-10T00:00:03Z", backup_id="other")
        self.assertEqual([entry.backup_id for entry in saves.list_loader_backups(self.profile)], ["newest", "legacy"])
        self.assertEqual(saves.prune_auto_backups(self.profile, max_auto=2), [])

        later = write_metadata("later", "2026-12-10T00:00:02Z", backup_id="later")
        self.assertEqual(saves.prune_auto_backups(self.profile, max_auto=2), ["legacy"])
        self.assertFalse(legacy.exists())
        self.assertEqual(set(root.iterdir()), {newest, later, stage, mismatched})

    def test_backup_scan_and_rotation_skip_reparse_point_directories(self) -> None:
        root = self.profile / saves.SAVE_BACKUP_DIR_NAME
        junction = root / "redirected"
        _write(junction, saves.BACKUP_META_NAME, b'{"backup_id": "redirected", "kind": "auto-pre-apply"}')
        marker = _write(junction, "saves/keep.save", b"outside contents")
        stale_record, = saves.list_loader_backups(self.profile)
        lstat = Path.lstat

        def lstat_with_reparse(path: Path):
            if path == junction:
                return SimpleNamespace(st_mode=stat.S_IFDIR, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
            return lstat(path)

        with patch.object(Path, "lstat", autospec=True, side_effect=lstat_with_reparse):
            self.assertEqual(saves.list_loader_backups(self.profile), [])
            with patch.object(saves, "list_loader_backups", return_value=[stale_record]):
                self.assertEqual(saves.prune_auto_backups(self.profile, max_auto=0), [])
        self.assertEqual(marker.read_bytes(), b"outside contents")

    def test_existing_linked_sidecar_and_profile_are_ignored(self) -> None:
        outside = _write(self.settings / "202", "dt_qh400_aabb1122.qhsave", b"other account")
        alias = self.settings / "303"
        try:
            alias.symlink_to(outside.parent, target_is_directory=True)
            (self.profile / outside.name).symlink_to(outside)
        except (OSError, NotImplementedError):
            self.skipTest("Creating symlinks requires permission")
        self.assertIsNone(saves.create_save_backup(self.profile))
        self.assertIsNone(saves.create_save_backup(alias))
        self.assertFalse((outside.parent / saves.SAVE_BACKUP_DIR_NAME).exists())
        self.assertEqual(outside.read_bytes(), b"other account")

    def test_existing_hard_link_to_other_account_is_ignored(self) -> None:
        outside = _write(self.settings / "202", "dt_qh400_aabb1122.qhsave", b"other account")
        try:
            os.link(outside, self.profile / outside.name)
        except (OSError, NotImplementedError):
            self.skipTest("Creating hard links requires support")
        self.assertIsNone(saves.create_save_backup(self.profile))
        self.assertEqual(outside.read_bytes(), b"other account")

    def test_account_backup_refuses_a_linked_destination(self) -> None:
        _write(self.profile, "dt_qh400_aabb1122.qhsave", b"selected account")
        outside = self.settings / "202" / saves.SAVE_BACKUP_DIR_NAME
        outside.mkdir(parents=True)
        try:
            (self.profile / saves.SAVE_BACKUP_DIR_NAME).symlink_to(outside, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("Creating directory symlinks requires permission")
        with self.assertRaisesRegex(ValueError, "linked save backup directory"):
            saves.create_save_backup(self.profile)
        with self.assertRaisesRegex(ValueError, "linked save backup directory"):
            saves.ensure_vanilla_baseline_backup(self.profile)
        self.assertEqual(list(outside.iterdir()), [])

    def test_windows_reparse_point_is_never_opened(self) -> None:
        sidecar = _write(self.profile, "dt_qh400_aabb1122.qhsave.bak", b"pretend reparse")
        lstat = Path.lstat

        def lstat_with_reparse(path: Path):
            if path == sidecar:
                return SimpleNamespace(st_mode=stat.S_IFREG, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
            return lstat(path)

        with (
            patch.object(Path, "lstat", autospec=True, side_effect=lstat_with_reparse),
            patch.object(saves, "_open_vehicle_sidecar", side_effect=AssertionError("reparse source was opened")),
        ):
            self.assertIsNone(saves.create_save_backup(self.profile))

    def test_changed_sidecar_does_not_publish_a_partial_snapshot(self) -> None:
        sidecar = _write(self.profile, "dt_qh400_aabb1122.qhsave.bak", b"before")
        open_sidecar = saves._open_vehicle_sidecar
        opens = 0

        def changed_on_copy(path: Path):
            nonlocal opens
            opens += 1
            if opens == 2:
                sidecar.write_bytes(b"after!")
            return open_sidecar(path)

        with patch.object(saves, "_open_vehicle_sidecar", side_effect=changed_on_copy):
            with self.assertRaisesRegex(ValueError, "Vehicle sidecar changed while copying"):
                saves.create_save_backup(self.profile)

        self.assertEqual(sidecar.read_bytes(), b"after!")
        self.assertEqual(list((self.profile / saves.SAVE_BACKUP_DIR_NAME).iterdir()), [])
        self.assertEqual(saves.list_loader_backups(self.profile), [])

    def test_frozen_second_rotation_and_dedupe_keep_newest_twelve(self) -> None:
        frozen_now = dt.datetime(2026, 12, 19, 12, 0, 0, tzinfo=dt.timezone.utc)
        stamp = frozen_now.strftime("%Y%m%d-%H%M%S")
        sidecar = _write(self.profile, "dt_qh400_aabb1122.qhsave.bak", b"state-1")

        class _FrozenDatetime(dt.datetime):
            @classmethod
            def now(cls, tz=None):
                return frozen_now if tz is None else frozen_now.astimezone(tz)

        with patch.object(saves.dt, "datetime", _FrozenDatetime):
            created = []
            for idx in range(1, 15):
                sidecar.write_bytes(f"state-{idx}".encode("utf-8"))
                rec = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
                self.assertIsNotNone(rec)
                assert rec is not None
                created.append(rec)

            expected_ids = [f"{stamp}-rolling-{idx}" for idx in range(14, 2, -1)]
            listed = saves.list_loader_backups(self.profile)
            self.assertEqual([r.backup_id for r in listed], expected_ids)
            self.assertEqual([r.created_seq for r in listed], list(range(14, 2, -1)))
            self.assertEqual(listed[0].backup_id, f"{stamp}-rolling-14")
            self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME / f"{stamp}-rolling").exists())
            self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME / f"{stamp}-rolling-2").exists())

            manifest = json.loads(
                (self.profile / saves.SAVE_BACKUP_DIR_NAME / saves.BACKUP_MANIFEST_NAME).read_text(encoding="utf-8")
            )
            self.assertEqual(manifest["next_backup_seq"], 15)

            retry = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
            self.assertEqual(retry, listed[0])
            self.assertEqual([r.backup_id for r in saves.list_loader_backups(self.profile)], expected_ids)

    def test_legacy_same_second_backups_sort_by_natural_suffix_and_prune_oldest(self) -> None:
        root = self.profile / saves.SAVE_BACKUP_DIR_NAME
        stamp = "20261219-120000"
        created_at = "2026-12-19T12:00:00Z"
        for idx in range(1, 15):
            backup_id = f"{stamp}-rolling" if idx == 1 else f"{stamp}-rolling-{idx}"
            meta = {
                "schema": saves.BACKUP_SCHEMA_VERSION,
                "backup_id": backup_id,
                "reason": "rolling",
                "kind": "auto-pre-uninstall",
                "created_at": created_at,
                "pinned": False,
            }
            _write(root / backup_id, saves.BACKUP_META_NAME, json.dumps(meta).encode("utf-8"))

        listed = saves.list_loader_backups(self.profile)
        expected_all = [f"{stamp}-rolling-{idx}" for idx in range(14, 1, -1)] + [f"{stamp}-rolling"]
        self.assertEqual([r.backup_id for r in listed], expected_all)
        self.assertEqual(listed[0].backup_id, f"{stamp}-rolling-14")

        removed = saves.prune_auto_backups(self.profile)
        self.assertEqual(removed, [f"{stamp}-rolling", f"{stamp}-rolling-2"])
        expected_kept = [f"{stamp}-rolling-{idx}" for idx in range(14, 2, -1)]
        self.assertEqual([r.backup_id for r in saves.list_loader_backups(self.profile)], expected_kept)

    def test_same_second_suffix_allocation_never_reuses_pruned_lower_suffix(self) -> None:
        frozen_now = dt.datetime(2026, 12, 19, 12, 0, 0, tzinfo=dt.timezone.utc)
        stamp = frozen_now.strftime("%Y%m%d-%H%M%S")
        sidecar = _write(self.profile, "dt_qh400_aabb1122.qhsave.bak", b"state-1")

        class _FrozenDatetime(dt.datetime):
            @classmethod
            def now(cls, tz=None):
                return frozen_now if tz is None else frozen_now.astimezone(tz)

        with patch.object(saves.dt, "datetime", _FrozenDatetime):
            for idx in range(1, 15):
                sidecar.write_bytes(f"state-{idx}".encode("utf-8"))
                saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")

            self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME / f"{stamp}-rolling").exists())
            self.assertFalse((self.profile / saves.SAVE_BACKUP_DIR_NAME / f"{stamp}-rolling-2").exists())

            sidecar.write_bytes(b"state-15")
            fifteenth = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
            assert fifteenth is not None
            self.assertEqual(fifteenth.backup_id, f"{stamp}-rolling-15")
            self.assertEqual(fifteenth.created_seq, 15)

            sidecar.write_bytes(b"state-16")
            sixteenth = saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall")
            assert sixteenth is not None
            self.assertEqual(sixteenth.backup_id, f"{stamp}-rolling-16")
            self.assertEqual(sixteenth.created_seq, 16)

            listed = saves.list_loader_backups(self.profile)
            self.assertEqual([r.backup_id for r in listed], [f"{stamp}-rolling-{idx}" for idx in range(16, 4, -1)])
            self.assertEqual(saves.create_save_backup(self.profile, reason="rolling", kind="auto-pre-uninstall"), sixteenth)
