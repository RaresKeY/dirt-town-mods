"""Filesystem integration tests for explicit vehicle-sidecar recovery."""

from collections.abc import Iterable
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

from main import main  # noqa: E402
import backup_restore  # noqa: E402
import core  # noqa: E402
import saves  # noqa: E402


_SAVE = "saves/flower_hill.save"
_PROGRESS = "player/owned.toml"
_CLOUD = "saves/steam_autocloud.vdf"
_VF = "dt_vf_aabb1122.vfsave"
_QH = "dt_qh400_aabb1122.qhsave"
_PAIR_NAMES = (_VF, _VF + ".bak", _QH, _QH + ".bak")
_VF_PRIMARY_ONLY = "dt_vf_aabb3344.vfsave"
_QH_RECOVERY_ONLY = "dt_qh400_aabb5566.qhsave.bak"
_ABSENT_PARTNERS = (_VF_PRIMARY_ONLY + ".bak", _QH_RECOVERY_ONLY.removesuffix(".bak"))


def _write(root: Path, name: str, content: bytes) -> Path:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    return path


def _payload(state: bytes, sidecars: tuple[str, ...] = _PAIR_NAMES) -> dict[str, bytes]:
    site = b"sites/flower_hill/flower_hill.toml"
    return {
        _SAVE: saves.DIGSAVEG_MAGIC + struct.pack("<IQI", 38, 123, len(site)) + site + state,
        _PROGRESS: b'machines = ["' + state + b'"]\n',
        **{name: state + b" " + name.encode("ascii") for name in sidecars},
    }


class VehicleSidecarRestoreTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.settings = self.root / "Dirt Town"
        self.profile = self.settings / "101"
        self.profile.mkdir(parents=True)

    def _seed(self, payload: dict[str, bytes]) -> None:
        for name, content in payload.items():
            _write(self.profile, name, content)

    def _backup(self, payload: dict[str, bytes], reason: str = "restore fixture") -> saves.LoaderBackupRecord:
        self._seed(payload)
        record = saves.create_save_backup(self.profile, reason=reason)
        self.assertIsNotNone(record)
        assert record is not None
        return record

    def _assert_bytes(self, expected: dict[str, bytes]) -> None:
        for name, content in expected.items():
            self.assertEqual((self.profile / name).read_bytes(), content, name)

    def _live_image(self, paths: Iterable[str]) -> dict[str, tuple[bytes, int]]:
        image = {}
        for name in paths:
            path = self.profile / name
            if path.is_file():
                image[name] = (path.read_bytes(), path.stat().st_mtime_ns)
        return image

    def test_full_restore_reconciles_only_covered_vehicle_families(self) -> None:
        represented = (*_PAIR_NAMES, _VF_PRIMARY_ONLY, _QH_RECOVERY_ONLY)
        unrelated = (
            "dt_vf_aabb5566.vfsave", "dt_vf_aabb5566.vfsave.bak",
            "dt_qh400_aabb7788.qhsave", "dt_qh400_aabb7788.qhsave.bak",
        )
        expected = _payload(b"snapshot", represented)
        record = self._backup(expected)
        live = _payload(b"current", (*represented, *_ABSENT_PARTNERS, *unrelated))
        live[_CLOUD] = b"Steam Cloud marker"
        self._seed(live)
        cloud_before = self._live_image((_CLOUD,))
        shared = _write(self.settings, _VF, b"game settings file")
        sibling = _write(self.settings / "202", _QH + ".bak", b"other account recovery")

        result = saves.restore_loader_backup(
            self.profile, record.backup_id, restore_vehicle_sidecars=True,
            pre_restore_pinned=True, check_running=False,
        )

        self._assert_bytes(expected | {name: live[name] for name in unrelated})
        self.assertEqual(set(result["restored_vehicle_sidecars"]), set(represented))
        self.assertEqual(set(result["removed_vehicle_sidecars"]), set(_ABSENT_PARTNERS))
        for name in _ABSENT_PARTNERS:
            self.assertFalse((self.profile / name).exists(), name)
        self.assertEqual(self._live_image((_CLOUD,)), cloud_before)
        self.assertEqual(shared.read_bytes(), b"game settings file")
        self.assertEqual(sibling.read_bytes(), b"other account recovery")
        before = next(
            item for item in saves.list_loader_backups(self.profile)
            if item.backup_id == result["pre_restore_backup_id"]
        )
        self.assertTrue(before.pinned)
        self.assertEqual((before.path / _SAVE).read_bytes(), live[_SAVE])
        for name in (*represented, *_ABSENT_PARTNERS, *unrelated):
            self.assertEqual((before.path / "sidecars" / name).read_bytes(), live[name])

    def test_cli_default_legacy_and_full_restore_select_distinct_sidecars(self) -> None:
        expected = _payload(b"snapshot")
        snapshot = self._backup(expected)
        game = self.root / "game"
        _write(game, "dirttown.exe", b"synthetic game path")
        command = [
            "--data", str(self.root / "loader-data"), "--kit", str(self.root / "test-kit"),
            "saves", "restore", "--game", str(game), "--profile-dir", str(self.profile),
            "--backup", snapshot.backup_id,
        ]
        for options, restored in (
            ([], ()),
            (["--with-vf-sidecars"], (_VF,)),
            (["--with-vehicle-sidecars"], _PAIR_NAMES),
        ):
            with self.subTest(options=options):
                current = _payload(b"current")
                self._seed(current)
                error = StringIO()
                with (
                    patch.object(saves, "is_dirt_town_running", return_value=False),
                    redirect_stdout(StringIO()),
                    redirect_stderr(error),
                ):
                    code = main([*command, *options])
                self.assertEqual(code, 0, error.getvalue())
                self._assert_bytes(current | {name: expected[name] for name in (_SAVE, _PROGRESS, *restored)})

    def test_cli_default_and_vf_only_restore_roll_back_and_resume_the_matching_options(self) -> None:
        expected = _payload(b"snapshot")
        snapshot = self._backup(expected)
        live = _payload(b"current") | {_CLOUD: b"Steam Cloud marker"}
        game, data = self.root / "game", self.root / "loader-data"
        _write(game, "dirttown.exe", b"synthetic game path")
        command = [
            "--data", str(data), "--kit", str(self.root / "test-kit"),
            "saves", "restore", "--game", str(game), "--profile-dir", str(self.profile),
            "--backup", snapshot.backup_id,
        ]
        target = self.profile / _PROGRESS
        replace = os.replace
        vf = ("--with-vf-sidecars",)

        for options, wrong_options, restored in (((), vf, ()), (vf, (), (_VF,))):
            with self.subTest(options=options):
                self._seed(live)
                before = self._live_image(live)
                interrupted = False

                def replace_then_fail(source, destination):
                    nonlocal interrupted
                    replace(source, destination)
                    if Path(destination) == target and not interrupted:
                        interrupted = True
                        raise OSError("injected progression replacement failure")

                with patch.object(saves, "is_dirt_town_running", return_value=False), redirect_stdout(StringIO()):
                    with patch.object(saves.os, "replace", side_effect=replace_then_fail), redirect_stderr(StringIO()) as error:
                        self.assertEqual(main([*command, *options]), 1)
                    self.assertTrue(interrupted)
                    self.assertIn("rolled back", error.getvalue())
                    self.assertEqual(self._live_image(live), before)
                    with self.assertRaisesRegex(ValueError, "Retry the pending restore with the same loader backup"):
                        core.require_steam_launch_ready(game, data, self.profile)

                    with redirect_stderr(StringIO()) as wrong:
                        self.assertEqual(main([*command, *wrong_options]), 1)
                    self.assertIn("different manual restore", wrong.getvalue())
                    self.assertEqual(self._live_image(live), before)

                    with patch.object(saves, "_backup_members", side_effect=AssertionError("read the snapshot again")):
                        self.assertEqual(main([*command, *options]), 0)
                self._assert_bytes(live | {name: expected[name] for name in (_SAVE, _PROGRESS, *restored)})
                self.assertEqual(self._live_image((_CLOUD,))[_CLOUD], before[_CLOUD])
                self.assertFalse(backup_restore.has_pending(self.profile))
                core.require_steam_launch_ready(game, data, self.profile)

    def test_legacy_snapshot_full_restore_keeps_uncaptured_counterparts(self) -> None:
        old = self.profile / saves.SAVE_BACKUP_DIR_NAME / "original"
        _write(old, "sidecars/" + _VF, b"legacy VF primary")
        _write(old, saves.BACKUP_META_NAME, b'{"schema": 1, "vf_sidecar_count": 1}')
        current = _payload(b"current")
        self._seed(current)

        saves.restore_loader_backup(
            self.profile, "original", restore_vehicle_sidecars=True, check_running=False,
        )

        self._assert_bytes(current | {_VF: b"legacy VF primary"})

    def test_older_hashed_snapshot_restores_listed_sidecars_without_parking_partners(self) -> None:
        represented = (_VF_PRIMARY_ONLY, _QH_RECOVERY_ONLY)
        expected = _payload(b"older snapshot", represented)
        record = self._backup(expected)
        meta_path = record.path / saves.BACKUP_META_NAME
        metadata = json.loads(meta_path.read_text(encoding="utf-8"))
        metadata.pop("vehicle_sidecar_coverage_complete", None)
        meta_path.write_text(json.dumps(metadata), encoding="utf-8")
        current = _payload(b"current", (*represented, *_ABSENT_PARTNERS))
        self._seed(current)

        result = saves.restore_loader_backup(
            self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
        )

        self._assert_bytes(current | expected)
        self.assertEqual(set(result["restored_vehicle_sidecars"]), set(represented))
        self.assertFalse(result["removed_vehicle_sidecars"])

    def test_corrupt_vehicle_metadata_or_payload_is_rejected_before_live_writes(self) -> None:
        cases = ("damaged payload", "missing payload", "wrong count", "missing hashes", "undeclared sidecar")
        current = _payload(b"current") | {_CLOUD: b"Steam Cloud marker"}
        live_paths = {self.profile / name for name in current}
        replace = os.replace
        for damage in cases:
            with self.subTest(damage=damage):
                record = self._backup(_payload(b"snapshot"), reason=damage)
                sidecar = record.path / "sidecars" / _VF
                meta_path = record.path / saves.BACKUP_META_NAME
                metadata = json.loads(meta_path.read_text(encoding="utf-8"))
                if damage == "damaged payload":
                    original = sidecar.read_bytes()
                    sidecar.write_bytes(bytes([original[0] ^ 1]) + original[1:])
                elif damage == "missing payload":
                    sidecar.unlink()
                elif damage == "wrong count":
                    metadata["vehicle_sidecar_count"] += 1
                elif damage == "missing hashes":
                    del metadata["vehicle_sidecar_sha256"]
                elif damage == "undeclared sidecar":
                    _write(record.path / "sidecars", _VF_PRIMARY_ONLY, b"unverified")
                meta_path.write_text(json.dumps(metadata), encoding="utf-8")
                self._seed(current)
                before = self._live_image(current)
                live_writes: list[Path] = []

                def record_replace(source, destination):
                    for candidate in (Path(source), Path(destination)):
                        if candidate in live_paths:
                            live_writes.append(candidate)
                    return replace(source, destination)

                with patch.object(saves.os, "replace", side_effect=record_replace):
                    with self.assertRaises((OSError, ValueError)):
                        saves.restore_loader_backup(
                            self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
                        )
                self.assertEqual(live_writes, [])
                self.assertEqual(self._live_image(current), before)
                self.assertFalse((self.profile / _VF_PRIMARY_ONLY).exists())

    def test_failed_replace_rolls_back_all_live_files_and_retry_succeeds(self) -> None:
        represented = (*_PAIR_NAMES, _VF_PRIMARY_ONLY, _QH_RECOVERY_ONLY)
        expected = _payload(b"snapshot", represented)
        record = self._backup(expected)
        current = _payload(b"current", (*represented, *_ABSENT_PARTNERS)) | {_CLOUD: b"Steam Cloud marker"}
        self._seed(current)
        before = self._live_image(current)
        target = self.profile / (_QH + ".bak")
        actual_replace = os.replace
        interrupted = False

        def replace_then_fail(source, destination):
            nonlocal interrupted
            actual_replace(source, destination)
            if not interrupted and Path(destination) == target:
                interrupted = True
                self.assertEqual(target.read_bytes(), expected[target.name])
                raise OSError("injected sidecar replacement failure")

        with patch.object(saves.os, "replace", side_effect=replace_then_fail):
            with self.assertRaises((OSError, ValueError)):
                saves.restore_loader_backup(
                    self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
                )
        self.assertTrue(interrupted)
        self.assertEqual(self._live_image(current), before)
        plan = self.profile / saves.SAVE_BACKUP_DIR_NAME / backup_restore._PENDING / "plan.json"
        self.assertEqual(json.loads(plan.read_text(encoding="utf-8"))["request"], {
            "backup_id": record.backup_id,
            "restore_player_files": True,
            "restore_bindings": True,
            "restore_vehicle_sidecars": True,
        })
        recovery = [
            item for item in saves.list_loader_backups(self.profile)
            if item.kind == "auto-pre-restore"
        ]
        self.assertTrue(recovery)
        self.assertEqual((recovery[0].path / "sidecars" / _ABSENT_PARTNERS[0]).read_bytes(), current[_ABSENT_PARTNERS[0]])

        saves.restore_loader_backup(
            self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
        )
        self._assert_bytes(expected | {_CLOUD: current[_CLOUD]})
        for name in _ABSENT_PARTNERS:
            self.assertFalse((self.profile / name).exists(), name)

    def test_linked_stale_partner_blocks_restore_before_overwriting_progress(self) -> None:
        record = self._backup(_payload(b"snapshot", (_VF,)))
        current = _payload(b"current", (_VF,))
        self._seed(current)
        before = self._live_image(current)
        outside = _write(self.settings / "202", _VF + ".bak", b"other account")
        alias = self.profile / outside.name
        try:
            alias.symlink_to(outside)
        except (OSError, NotImplementedError):
            self.skipTest("Creating symlinks requires permission")

        with self.assertRaises((OSError, ValueError)):
            saves.restore_loader_backup(
                self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
            )

        self.assertEqual(self._live_image(current), before)
        self.assertTrue(alias.is_symlink())
        self.assertEqual(outside.read_bytes(), b"other account")

    def test_snapshot_with_linked_partner_does_not_claim_the_partner_is_missing(self) -> None:
        inactive = _VF + ".bak"
        outside = _write(self.settings / "202", inactive, b"other account")
        alias = self.profile / inactive
        try:
            alias.symlink_to(outside)
        except (OSError, NotImplementedError):
            self.skipTest("Creating symlinks requires permission")
        expected = _payload(b"snapshot", (_VF,))
        record = self._backup(expected)
        metadata = json.loads((record.path / saves.BACKUP_META_NAME).read_text(encoding="utf-8"))
        self.assertIsNot(metadata.get("vehicle_sidecar_coverage_complete"), True)
        alias.unlink()
        live = _payload(b"current", (_VF, inactive))
        self._seed(live)

        result = saves.restore_loader_backup(
            self.profile, record.backup_id, restore_vehicle_sidecars=True, check_running=False,
        )

        self._assert_bytes(live | expected)
        self.assertFalse(result["removed_vehicle_sidecars"])
        self.assertEqual(outside.read_bytes(), b"other account")
