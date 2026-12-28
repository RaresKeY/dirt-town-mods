"""End-to-end release safety regressions for saves, profiles, controls, and rollback."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
import dataclasses
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_win64_dll

sys.path.insert(0, str(LOADER_DIR))
import backup_restore
import core
import diagnostics
import main as cli_main
import save_sets
import saves
from deployment_journal import pending_deployment
from verify import sha256_file


_OFFLINE_REL = Path("out", "home", "local")
_BUILD = "27290801"
_MANIFEST = f"stock-files-{_BUILD}.sha256"
_VANILLA_STAMP = 0x1122334455667788
_MODDED_STAMP = 0x8877665544332211


def _write(root: Path, rel: str, data: bytes) -> Path:
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def _save_bytes(stamp: int, payload: bytes, site: bytes = b"sites/flower_hill/flower_hill.toml") -> bytes:
    return b"DIGSAVEG" + struct.pack("<IQI", 38, stamp, len(site)) + site + payload


def _snapshot_tree(root: Path) -> dict[str, bytes]:
    if not root.exists():
        return {}
    return {
        p.relative_to(root).as_posix(): p.read_bytes()
        for p in sorted(root.rglob("*"))
        if p.is_file() and not p.is_symlink()
    }


def _seed_profile(
    profile: Path,
    *,
    tag: str,
    save_name: str = "flower_hill.save",
    stamp: int = _VANILLA_STAMP,
) -> dict[str, bytes]:
    expected: dict[str, bytes] = {
        f"saves/{save_name}": _save_bytes(stamp, f"save-{tag}".encode()),
        "saves/steam_autocloud.vdf": f"cloud-marker-{tag}\n".encode(),
        "player/owned.toml": f'money = 5000\nprofile = "{tag}"\n'.encode(),
        "player/logbook.toml": f'entries = ["{tag}"]\n'.encode(),
        "player/bindings.toml": f'[keys]\naccelerate = "KeyW"\nhorn = "KeyH"\ntag = "{tag}"\n'.encode(),
        "settings.vehicle_framework.toml": f'[controls]\npto_toggle = "KeyP"\ntag = "{tag}"\n'.encode(),
        "settings.qh400.toml": f'[controls]\ncollective_up = "KeyR"\ntag = "{tag}"\n'.encode(),
        "dt_vf_aabb1122.vfsave": f"vf-primary-{tag}".encode(),
        "dt_vf_aabb1122.vfsave.bak": f"vf-bak-{tag}".encode(),
        "dt_qh400_aabb1122.qhsave": f"qh-primary-{tag}".encode(),
        "dt_qh400_aabb1122.qhsave.bak": f"qh-bak-{tag}".encode(),
    }
    for rel, content in expected.items():
        _write(profile, rel, content)
    return expected


class SaveMigrationReleaseTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "steam" / "steamapps" / "common" / "Dirt Town"
        self.data = self.root / "loader-data"
        self.kit = self.root / "kit"
        self.profiles_root = self.root / "steam" / "profiles"
        self.steam_p1 = self.profiles_root / "10001"
        self.steam_p2 = self.profiles_root / "20002"
        self.offline = self.game / _OFFLINE_REL
        for d in (self.game, self.data, self.kit, self.steam_p1, self.steam_p2, self.offline):
            d.mkdir(parents=True, exist_ok=True)

        self.stock_bytes = {
            "dirttown.exe": b"synthetic-stock-dirttown-exe-v1",
            "data.pack": b"synthetic-stock-data-pack-v1",
            "steam_api64.dll": b"synthetic-stock-steam-api64-v1",
        }
        for rel, content in self.stock_bytes.items():
            _write(self.game, rel, content)
        self.exe_sha = sha256_file(self.game / "dirttown.exe")
        manifest_text = "".join(
            f"{sha256_file(self.game / rel)}  {rel}\n" for rel in sorted(self.stock_bytes)
        )
        _write(self.kit, _MANIFEST, manifest_text.encode())
        _write(self.kit, "runtime/version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))

        for patcher in (
            patch.object(core, "KNOWN_STOCK_BUILDS", {self.exe_sha: (_BUILD, _MANIFEST)}),
            patch.object(core.saves, "is_dirt_town_running", return_value=False),
            patch.object(core.steam, "discover_profile_dirs", return_value=[self.steam_p1, self.steam_p2]),
            patch.object(core, "ensure_proton_dll_override", return_value=None),
            patch.object(core, "remove_proton_dll_override", return_value=None),
        ):
            patcher.start()
            self.addCleanup(patcher.stop)

    def _import_zip(self, filename: str, entries: dict[str, bytes]) -> core.ModPackage:
        archive = self.root / f"{filename}.zip"
        with ZipFile(archive, "w") as zf:
            for rel, content in entries.items():
                zf.writestr(rel, content)
        return core.import_mod_zip(archive, self.data)

    def _make_native_mod(
        self,
        mod_id: str,
        *,
        version: str = "1.0.0",
        dll_payload: bytes = b"native-v1",
        assets: dict[str, bytes] | None = None,
    ) -> core.ModPackage:
        asset_map = assets if assets is not None else {"assets/tuning.txt": b"tuning-v1"}
        manifest = {
            "schema": 2,
            "id": mod_id,
            "name": f"Mod {mod_id}",
            "version": version,
            "summary": "Synthetic native mod for release safety verification.",
            "steam_app_id": "5275590",
            "steam_build_id": _BUILD,
            "stock_exe_sha256": self.exe_sha,
            "plugin": {"dll": f"{mod_id}.dll", "abi_version": 1, "priority": 50},
            "assets": sorted(asset_map),
        }
        entries = {
            "mod.json": json.dumps(manifest).encode(),
            f"{mod_id}.dll": make_synthetic_win64_dll(dll_payload),
            **asset_map,
        }
        return self._import_zip(f"{mod_id}-{version}", entries)

    def _make_site_overlay_pair(self, ov_id: str = "site-rebalance") -> tuple[core.ModPackage, core.ModPackage]:
        ao = self._make_native_mod("asset-overlay", version="1.0.0", dll_payload=b"asset-overlay-v1", assets={})
        ov = self._import_zip(
            ov_id,
            {
                "override/sites/flower_hill/flower_hill.toml": b'name = "flower_hill"\ngravity = 1.0\n',
            },
        )
        return ao, ov

    def _make_map_mod(self, site_name: str, *, payload: bytes = b"site-v1") -> core.ModPackage:
        return self._import_zip(
            f"map-{site_name}",
            {
                f"sites/{site_name}/{site_name}.toml": b'name = "' + site_name.encode() + b'"\n' + payload,
                f"sites/{site_name}/terrain.bin": b"terrain-" + payload,
            },
        )

    def _assert_stock_unchanged(self) -> None:
        for rel, content in self.stock_bytes.items():
            self.assertEqual((self.game / rel).read_bytes(), content, f"stock file altered: {rel}")

    def test_first_launch_migration_steam_vs_offline_separation_and_multi_profile_retention(self) -> None:
        _seed_profile(self.steam_p1, tag="steam1")
        p2_seed = _seed_profile(self.steam_p2, tag="steam2")
        _seed_profile(self.offline, tag="offline")
        sibling_note = _write(self.offline.parent, "sibling.txt", b"keep-sibling")
        p1_before = _snapshot_tree(self.steam_p1)
        offline_before = _snapshot_tree(self.offline)

        native = self._make_native_mod("core-opt", version="1.0.0")
        map_a = self._make_map_mod("quarry")

        # First launch targeting Steam profile 2 creates pinned vanilla baseline in profile 2 only.
        res1 = core.deploy_to_steam(
            self.game, [native, map_a], self.kit, self.data, self.kit, profile_dir=self.steam_p2,
        )
        self.assertEqual(res1["profile_dir"], str(self.steam_p2))
        self.assertIsNotNone(res1["vanilla_baseline_backup_id"])
        self.assertEqual(_snapshot_tree(self.steam_p1), p1_before)
        self.assertEqual(_snapshot_tree(self.offline), offline_before)
        self.assertEqual(sibling_note.read_bytes(), b"keep-sibling")

        baseline_id, _ = saves.get_vanilla_baseline_info(self.steam_p2)
        self.assertEqual(baseline_id, res1["vanilla_baseline_backup_id"])
        backups = saves.list_loader_backups(self.steam_p2)
        self.assertEqual(backups[0].mod_settings_count, 2)
        self.assertEqual(backups[0].vehicle_sidecar_count, 4)

        # Repeat Apply and inspect_game with profile_dir=None stay on receipt-owned profile 2
        # instead of drifting to discovered_profiles[0] (steam_p1).
        status = core.inspect_game(self.game, self.kit, self.kit, profile_dir=None, data_dir=self.data)
        self.assertEqual(status.profile_dir, self.steam_p2)
        res2 = core.deploy_to_steam(
            self.game, [native, map_a], self.kit, self.data, self.kit, profile_dir=None,
        )
        self.assertEqual(res2["profile_dir"], str(self.steam_p2))
        self.assertEqual(_snapshot_tree(self.steam_p1), p1_before)
        self.assertEqual(_snapshot_tree(self.offline), offline_before)

        # Uninstall profile 2 cleanly, then deploy explicitly to the offline profile.
        core.uninstall_from_steam(self.game, self.data, profile_dir=self.steam_p2)
        for rel, content in p2_seed.items():
            self.assertEqual((self.steam_p2 / rel).read_bytes(), content)
        p2_after_uninstall = _snapshot_tree(self.steam_p2)

        res_off = core.deploy_to_steam(
            self.game, [native, map_a], self.kit, self.data, self.kit, profile_dir=self.offline,
        )
        self.assertEqual(res_off["profile_dir"], str(self.offline))
        self.assertTrue((self.offline / "sites" / "quarry" / "quarry.toml").is_file())
        self.assertEqual(_snapshot_tree(self.steam_p1), p1_before)
        self.assertEqual(_snapshot_tree(self.steam_p2), p2_after_uninstall)
        self.assertEqual(sibling_note.read_bytes(), b"keep-sibling")

        # Implicit repeat Apply over an offline-owned receipt must still require explicit --profile-dir.
        with self.assertRaisesRegex(ValueError, "exact offline profile folder"):
            core.deploy_to_steam(self.game, [native, map_a], self.kit, self.data, self.kit, profile_dir=None)

        # Linked profile_dir must be rejected before .resolve() across inspect_game, uninstall plan, and diagnostics.
        linked = self.root / "linked-profile"
        linked.symlink_to(self.steam_p2, target_is_directory=True)
        linked_status = core.inspect_game(self.game, self.kit, self.kit, profile_dir=linked, data_dir=self.data)
        self.assertIsNone(linked_status.profile_dir)
        linked_plan = core.inspect_uninstall_plan(self.game, profile_dir=linked)
        self.assertIsNone(linked_plan.profile_dir)
        diag_zip = self.root / "diag.zip"
        diagnostics.export_diagnostics_bundle(
            self.game, self.kit, self.data, self.kit, diag_zip, profile_dir=linked,
        )
        with ZipFile(diag_zip) as zf:
            summary = json.loads(zf.read("game_and_mods.json").decode("utf-8"))
            names = set(zf.namelist())
        self.assertNotIn("save_summary", summary)
        self.assertFalse(any("settings.vehicle_framework.toml" in n for n in names))
        self._assert_stock_unchanged()

    def test_apply_and_uninstall_reject_linked_profiles_before_resolving(self) -> None:
        native = self._make_native_mod("core-opt")
        _seed_profile(self.steam_p1, tag="unselected")
        linked = self.root / "linked-profile"
        linked.symlink_to(self.steam_p1, target_is_directory=True)
        before = _snapshot_tree(self.profiles_root)
        game = _snapshot_tree(self.game)
        with self.assertRaisesRegex(ValueError, "profile"):
            core.deploy_to_steam(self.game, [native], self.kit, self.data, self.kit, profile_dir=linked)
        self.assertEqual(_snapshot_tree(self.game), game)
        with self.assertRaisesRegex(ValueError, "profile"):
            core.uninstall_from_steam(self.game, self.data, profile_dir=linked)
        self.assertEqual(_snapshot_tree(self.profiles_root), before)

    def test_missing_explicit_uninstall_profile_cannot_restore_the_recorded_account(self) -> None:
        native = self._make_native_mod("core-opt")
        _seed_profile(self.steam_p2, tag="baseline")
        core.deploy_to_steam(self.game, [native], self.kit, self.data, self.kit, profile_dir=self.steam_p2)
        _seed_profile(self.steam_p2, tag="current", stamp=_MODDED_STAMP)
        game = _snapshot_tree(self.game)
        before = _snapshot_tree(self.profiles_root)
        with self.assertRaisesRegex(ValueError, "profile"):
            core.uninstall_from_steam(
                self.game, self.data, profile_dir=self.root / "missing", restore_vanilla_saves=True,
            )
        self.assertEqual(_snapshot_tree(self.profiles_root), before)
        self.assertEqual(_snapshot_tree(self.game), game)

    def test_stale_deployment_profile_does_not_redirect_to_discovered_account(self) -> None:
        native = self._make_native_mod("core-opt")
        _seed_profile(self.steam_p1, tag="other")
        _seed_profile(self.steam_p2, tag="deployed")
        core.deploy_to_steam(self.game, [native], self.kit, self.data, self.kit, profile_dir=self.steam_p2)
        self.steam_p2.rename(self.root / "moved")
        game = _snapshot_tree(self.game)
        before = _snapshot_tree(self.steam_p1)
        with patch.object(core.steam, "discover_profile_dirs", return_value=[self.steam_p1]):
            with self.assertRaisesRegex(ValueError, "profile"):
                core.deploy_to_steam(self.game, [native], self.kit, self.data, self.kit)
            with self.assertRaisesRegex(ValueError, "profile"):
                core.uninstall_from_steam(self.game, self.data)
        self.assertEqual(_snapshot_tree(self.game), game)
        self.assertEqual(_snapshot_tree(self.steam_p1), before)

    def test_vanilla_restore_requires_an_unambiguous_account(self) -> None:
        _seed_profile(self.steam_p1, tag="baseline")
        saves.ensure_vanilla_baseline_backup(self.steam_p1)
        _seed_profile(self.steam_p1, tag="current", stamp=_MODDED_STAMP)
        before = _snapshot_tree(self.profiles_root)
        for discovered in ([], [self.steam_p1, self.steam_p2]):
            with self.subTest(count=len(discovered)), patch.object(
                core.steam, "discover_profile_dirs", return_value=discovered,
            ):
                with self.assertRaisesRegex(ValueError, "profile"):
                    core.uninstall_from_steam(self.game, self.data, restore_vanilla_saves=True)
                self.assertEqual(_snapshot_tree(self.profiles_root), before)

    def test_refused_save_does_not_follow_linked_backup_directory(self) -> None:
        name = "flower-20261228-010203.save"
        foreign = self.root / "unrelated"
        _write(foreign, name, _save_bytes(_VANILLA_STAMP, b"other account"))
        (self.steam_p1 / "backup").symlink_to(foreign, target_is_directory=True)
        _write(self.steam_p1, "log/run.1.log", f"save: refused set flower.save aside as {name}".encode())
        notice, = saves.discover_refused_saves(self.steam_p1)
        self.assertIsNone(notice.backup_path)

    def test_controls_and_mod_settings_survive_apply_upgrade_rollback_and_full_restore(self) -> None:
        seed = _seed_profile(self.steam_p1, tag="controls")
        mod_v1 = self._make_native_mod(
            "vehicle-pack", version="1.0.0", dll_payload=b"vp-v1",
            assets={"assets/legacy.txt": b"old", "assets/shared.txt": b"v1"},
        )
        extra_mod = self._make_native_mod("extra-hud", version="1.0.0", dll_payload=b"hud-v1")

        # First Apply + save named baseline profile.
        core.deploy_to_steam(self.game, [mod_v1], self.kit, self.data, self.kit, profile_dir=self.steam_p1)
        core.save_profile(self.data, "baseline-v1", [mod_v1.id])

        # Idempotent repeat Apply.
        core.deploy_to_steam(self.game, [mod_v1], self.kit, self.data, self.kit, profile_dir=self.steam_p1)

        # Upgrade mod_v1 -> mod_v2 (replaces DLL + drops assets/legacy.txt) and add extra_mod.
        mod_v2 = self._make_native_mod(
            "vehicle-pack", version="2.0.0", dll_payload=b"vp-v2",
            assets={"assets/shared.txt": b"v2", "assets/new.txt": b"new"},
        )
        core.deploy_to_steam(
            self.game, [mod_v2, extra_mod], self.kit, self.data, self.kit, profile_dir=self.steam_p1,
        )
        self.assertFalse((self.game / "mods" / "vehicle-pack" / "assets" / "legacy.txt").exists())
        self.assertEqual((self.game / "mods" / "vehicle-pack" / "assets" / "new.txt").read_bytes(), b"new")

        # Rollback recent addition via inspect_loadout_recovery / --without-recent semantics.
        preview = core.inspect_loadout_recovery(
            self.game, core.discover_mods(self.kit, self.data), self.kit,
            data_dir=self.data, profile_dir=self.steam_p1,
        )
        self.assertEqual(preview.recent_ids, (extra_mod.id,))
        self.assertEqual(preview.safe_ids, (mod_v2.id,))
        core.deploy_to_steam(self.game, [mod_v2], self.kit, self.data, self.kit, profile_dir=self.steam_p1)
        self.assertFalse((self.game / "mods" / extra_mod.id).exists())

        # All stock bindings, custom mod control files, sidecars, and Steam Cloud marker stayed intact.
        for rel, content in seed.items():
            self.assertEqual((self.steam_p1 / rel).read_bytes(), content)

        # Capture a full snapshot, then corrupt/reset all 3 control files and vehicle sidecars.
        snap = saves.create_save_backup(self.steam_p1, reason="custom-controls", kind="manual", pinned=True, dedupe=False)
        assert snap is not None
        self.assertEqual(snap.mod_settings_count, 2)
        _write(self.steam_p1, "player/bindings.toml", b"[keys]\nreset = true\n")
        _write(self.steam_p1, "settings.vehicle_framework.toml", b"[controls]\nreset = true\n")
        _write(self.steam_p1, "settings.qh400.toml", b"[controls]\nreset = true\n")
        _write(self.steam_p1, "dt_qh400_aabb1122.qhsave", b"overwritten-qh")

        # Interrupt mid-restore while writing settings.qh400.toml -> rollback + launch block + clean retry.
        real_replace = os.replace
        injected = False

        def fail_on_qh_settings(src, dst):
            nonlocal injected
            if not injected and Path(dst) == self.steam_p1 / "settings.qh400.toml":
                injected = True
                raise OSError("simulated interruption on mod settings")
            return real_replace(src, dst)

        with patch.object(backup_restore.os, "replace", side_effect=fail_on_qh_settings):
            with self.assertRaisesRegex(ValueError, "Manual restore remains pending"):
                saves.restore_loader_backup(
                    self.steam_p1, snap.backup_id, restore_player_files=True,
                    restore_bindings=True, restore_vehicle_sidecars=True,
                )
        self.assertTrue(backup_restore.has_pending(self.steam_p1))
        with self.assertRaisesRegex(ValueError, "Retry the pending restore"):
            core.require_steam_launch_ready(self.game, self.data, self.steam_p1)

        # Retry with the exact same options completes cleanly and restores all 3 control files + sidecars.
        restored = saves.restore_loader_backup(
            self.steam_p1, snap.backup_id, restore_player_files=True,
            restore_bindings=True, restore_vehicle_sidecars=True,
        )
        self.assertFalse(backup_restore.has_pending(self.steam_p1))
        self.assertEqual(
            sorted(restored["restored_mod_settings"]),
            ["settings.qh400.toml", "settings.vehicle_framework.toml"],
        )
        for rel, content in seed.items():
            self.assertEqual((self.steam_p1 / rel).read_bytes(), content)
        # Pre-restore snapshot captured the overwritten controls so nothing was lost.
        pre_id = restored["pre_restore_backup_id"]
        self.assertIsNotNone(pre_id)
        pre_dir = self.steam_p1 / saves.SAVE_BACKUP_DIR_NAME / pre_id
        self.assertEqual((pre_dir / "settings" / "settings.qh400.toml").read_bytes(), b"[controls]\nreset = true\n")

        # Corrupted archived settings file blocks full restore, yet does NOT block restore_bindings=False.
        snap_dir = self.steam_p1 / saves.SAVE_BACKUP_DIR_NAME / snap.backup_id
        (snap_dir / "settings" / "settings.qh400.toml").write_bytes(b"corrupted-settings")
        with self.assertRaisesRegex(ValueError, "Backup file hash mismatch: settings/settings.qh400.toml"):
            saves.restore_loader_backup(self.steam_p1, snap.backup_id, restore_bindings=True)
        no_bind = saves.restore_loader_backup(self.steam_p1, snap.backup_id, restore_bindings=False)
        self.assertEqual(no_bind["restored_mod_settings"], [])
        self.assertEqual((self.steam_p1 / "settings.qh400.toml").read_bytes(), seed["settings.qh400.toml"])

        # Legacy snapshot without mod_settings_count / settings/ directory remains 100% restorable.
        legacy = saves.create_save_backup(self.steam_p1, reason="legacy-format", kind="manual", pinned=True, dedupe=False)
        assert legacy is not None
        legacy_dir = self.steam_p1 / saves.SAVE_BACKUP_DIR_NAME / legacy.backup_id
        meta = json.loads((legacy_dir / saves.BACKUP_META_NAME).read_text(encoding="utf-8"))
        meta.pop("mod_settings_count", None)
        for k in list(meta.get("member_sha256", {})):
            if k.startswith("settings/"):
                del meta["member_sha256"][k]
        (legacy_dir / saves.BACKUP_META_NAME).write_text(json.dumps(meta), encoding="utf-8")
        for f in (legacy_dir / "settings").iterdir():
            f.unlink()
        (legacy_dir / "settings").rmdir()
        legacy_res = saves.restore_loader_backup(self.steam_p1, legacy.backup_id, restore_bindings=True)
        self.assertEqual(legacy_res["restored_mod_settings"], [])
        self._assert_stock_unchanged()

    def test_refused_save_recovery_quoted_paths_uppercase_ext_and_case_collision_guard(self) -> None:
        good_backup_bytes = _save_bytes(_VANILLA_STAMP, b"original-good-progress")
        newer_live_bytes = _save_bytes(_MODDED_STAMP, b"newer-modded-progress")
        cloud_bytes = b"autocloud-keep-me\n"
        _write(self.steam_p1, "saves/Flower Hill.SAVE", newer_live_bytes)
        _write(self.steam_p1, "saves/.hidden.save", _save_bytes(_VANILLA_STAMP, b"ignored-hidden"))
        _write(self.steam_p1, "saves/steam_autocloud.vdf", cloud_bytes)
        _write(self.steam_p1, "backup/Flower Hill-20260401-120000.SAVE", good_backup_bytes)
        _write(
            self.steam_p1,
            "log/run.001.log",
            (
                '[info] boot\n'
                '[warn] save: refused (stamp mismatch): set '
                '"C:\\Player Data\\Dirt Town\\10001\\saves\\Flower Hill.SAVE" aside as '
                '"C:\\Player Data\\Dirt Town\\10001\\backup\\Flower Hill-20260401-120000.SAVE"\n'
            ).encode(),
        )

        # Detect quoted Windows-style path with spaces + uppercase .SAVE extension.
        refused = saves.discover_refused_saves(self.steam_p1)
        self.assertEqual(len(refused), 1)
        self.assertEqual(refused[0].save_name, "Flower Hill.SAVE")
        self.assertEqual(refused[0].backup_name, "Flower Hill-20260401-120000.SAVE")
        self.assertEqual(refused[0].backup_path, (self.steam_p1 / "backup" / "Flower Hill-20260401-120000.SAVE").resolve())

        gbackups = saves.discover_game_backups(self.steam_p1)
        self.assertEqual(len(gbackups), 1)
        self.assertEqual(gbackups[0].target_save_name, "Flower Hill.SAVE")

        # Restore sets mtime to now (nanosecond), preserves distinct newer progress in before-restore,
        # clears refusal notice, ignores .hidden.save, and never touches steam_autocloud.vdf.
        old_ns = 1_700_000_000_000_000_000
        os.utime(self.steam_p1 / "backup" / "Flower Hill-20260401-120000.SAVE", ns=(old_ns, old_ns))
        before_ns = time.time_ns() - 2_000_000_000
        res = saves.restore_game_backup(self.steam_p1, "Flower Hill-20260401-120000.SAVE")
        self.assertEqual(res["restored_save"], "Flower Hill.SAVE")
        restored_path = self.steam_p1 / "saves" / "Flower Hill.SAVE"
        self.assertEqual(restored_path.read_bytes(), good_backup_bytes)
        self.assertGreaterEqual(restored_path.stat().st_mtime_ns, before_ns)
        self.assertEqual((self.steam_p1 / "saves" / "steam_autocloud.vdf").read_bytes(), cloud_bytes)
        self.assertEqual(saves.discover_refused_saves(self.steam_p1), [])

        pre_dir = self.steam_p1 / saves.SAVE_BACKUP_DIR_NAME / res["pre_restore_backup_id"]
        self.assertEqual((pre_dir / "saves" / "Flower Hill.SAVE").read_bytes(), newer_live_bytes)
        self.assertFalse((pre_dir / "saves" / ".hidden.save").exists())

        # Case-colliding live save filenames are rejected fail-closed on backup and restore.
        duplicate_bytes = _save_bytes(_VANILLA_STAMP, b"duplicate-case")
        _write(self.steam_p1, "saves/flower hill.save", duplicate_bytes)
        collision_entries = [
            entry for entry in (self.steam_p1 / "saves").iterdir()
            if entry.name.casefold() == "flower hill.save"
        ]
        if len(collision_entries) >= 2:
            with self.assertRaisesRegex(ValueError, "collide by case"):
                saves.create_save_backup(self.steam_p1, reason="collision", kind="manual", dedupe=False)
            (self.steam_p1 / "saves" / "Flower Hill.SAVE").unlink()
        else:
            # Case-insensitive filesystem (e.g. Windows NTFS) overwrote the existing entry in place.
            real_saves = saves.list_active_saves(self.steam_p1)
            real_entry = next(info for info in real_saves if info.filename.casefold() == "flower hill.save")
            alt_name = "flower hill.save" if real_entry.filename != "flower hill.save" else "Flower Hill.SAVE"
            with patch.object(
                saves,
                "list_active_saves",
                return_value=[*real_saves, dataclasses.replace(real_entry, filename=alt_name)],
            ):
                with self.assertRaisesRegex(ValueError, "collide by case"):
                    saves.create_save_backup(self.steam_p1, reason="collision", kind="manual", dedupe=False)
            for entry in collision_entries:
                entry.unlink()
            _write(self.steam_p1, "saves/flower hill.save", duplicate_bytes)
        with self.assertRaisesRegex(ValueError, "collides by case"):
            saves.restore_game_backup(self.steam_p1, "Flower Hill-20260401-120000.SAVE")

        # CLI rejects --with-vf-sidecars alongside --game-backup.
        stderr = io.StringIO()
        with redirect_stderr(stderr):
            rc = cli_main.main([
                "--data", str(self.data),
                "saves", "restore", "--game", str(self.game), "--profile-dir", str(self.steam_p1),
                "--game-backup", "Flower Hill-20260401-120000.SAVE", "--with-vf-sidecars",
            ])
        self.assertEqual(rc, 1)
        self.assertIn("--with-vf-sidecars", stderr.getvalue())

    def test_interrupted_apply_and_journal_rollback_steam_and_offline_profiles(self) -> None:
        mod_v1 = self._make_native_mod("core-opt", version="1.0.0", dll_payload=b"core-v1")
        mod_v2 = self._make_native_mod("core-opt", version="2.0.0", dll_payload=b"core-v2")
        map_v1 = self._make_map_mod("quarry", payload=b"v1")
        map_v2 = self._make_map_mod("valley_ext", payload=b"v2")

        for label, profile in (("steam", self.steam_p1), ("offline", self.offline)):
            with self.subTest(profile_kind=label):
                _seed_profile(profile, tag=f"interrupt-{label}")
                core.deploy_to_steam(
                    self.game, [mod_v1, map_v1], self.kit, self.data, self.kit,
                    profile_dir=profile, backup_saves=False,
                )
                game_before = _snapshot_tree(self.game)
                profile_before = _snapshot_tree(profile)

                # Run an interrupted upgrade in a child process that exits mid-Apply after writing
                # partial game + profile files.
                crash_script = """
import json, os, sys
from pathlib import Path
from unittest.mock import patch
sys.path.insert(0, sys.argv[1])
import core
game, kit, data, profile = map(Path, sys.argv[2:6])
exe_sha, build, manifest = sys.argv[6:9]
mods = [m for m in core.discover_mods(kit, data) if m.id in ("core-opt", "map-valley_ext")]
mods = [m for m in mods if m.id != "core-opt" or m.version == "2.0.0"]
orig_atomic = core.atomic_write
def crash_on_receipt(path, text):
    if Path(path).name == core.STATE_FILENAME:
        os._exit(9)
    return orig_atomic(path, text)
with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (build, manifest)}), \
     patch.object(core.saves, "is_dirt_town_running", return_value=False), \
     patch.object(core, "ensure_proton_dll_override", return_value=None), \
     patch.object(core, "atomic_write", side_effect=crash_on_receipt):
    core.deploy_to_steam(game, mods, kit, data, kit, profile_dir=profile, backup_saves=False)
"""
                proc = subprocess.run(
                    [
                        sys.executable, "-B", "-c", crash_script,
                        str(LOADER_DIR), str(self.game), str(self.kit), str(self.data), str(profile),
                        self.exe_sha, _BUILD, _MANIFEST,
                    ],
                    capture_output=True,
                    check=False,
                )
                self.assertEqual(proc.returncode, 9, proc.stderr.decode(errors="replace"))
                self.assertTrue(pending_deployment(self.data, self.game))

                # Launch, Apply, and Uninstall all fail closed while recovery is pending.
                with self.assertRaisesRegex(ValueError, "recover-apply"):
                    core.require_steam_launch_ready(self.game, self.data, profile)
                with self.assertRaisesRegex(ValueError, "recover-apply"):
                    core.deploy_to_steam(
                        self.game, [mod_v2], self.kit, self.data, self.kit, profile_dir=profile,
                    )
                with self.assertRaisesRegex(ValueError, "recover-apply"):
                    core.uninstall_from_steam(self.game, self.data, profile_dir=profile)

                # CLI recover-apply restores prior deployment, profile maps, and stock files byte-for-byte.
                stdout = io.StringIO()
                with redirect_stdout(stdout):
                    rc = cli_main.main([
                        "--data", str(self.data),
                        "recover-apply", "--game", str(self.game), "--profile-dir", str(profile),
                    ])
                self.assertEqual(rc, 0)
                self.assertFalse(pending_deployment(self.data, self.game))
                self.assertEqual(_snapshot_tree(self.game), game_before)
                self.assertEqual(_snapshot_tree(profile), profile_before)
                self._assert_stock_unchanged()

                # Clean uninstall resets state for the next subtest.
                core.uninstall_from_steam(
                    self.game, self.data, profile_dir=profile, backup_saves=False,
                )
                self._assert_stock_unchanged()

    def test_uninstall_vanilla_swap_preserves_controls_sidecars_edits_and_fails_closed_before_mutation(self) -> None:
        seed = _seed_profile(self.steam_p1, tag="vanilla-start", stamp=_VANILLA_STAMP)
        ao, ov = self._make_site_overlay_pair()
        map_a = self._make_map_mod("quarry", payload=b"initial-map")

        core.deploy_to_steam(
            self.game, [ao, ov, map_a], self.kit, self.data, self.kit, profile_dir=self.steam_p1,
        )

        # Simulate modded gameplay: stamp changes, player edits map, and player updates all 3 control files.
        modded_save = _save_bytes(_MODDED_STAMP, b"modded-session-progress")
        updated_stock_bindings = b'[keys]\naccelerate = "KeyI"\nbrake = "KeyK"\n'
        updated_vf_settings = b'[controls]\npto_toggle = "KeyO"\n'
        updated_qh_settings = b'[controls]\ncollective_up = "KeyU"\n'
        _write(self.steam_p1, "saves/flower_hill.save", modded_save)
        _write(self.steam_p1, "player/owned.toml", b"money = 99999\n")
        _write(self.steam_p1, "player/bindings.toml", updated_stock_bindings)
        _write(self.steam_p1, "settings.vehicle_framework.toml", updated_vf_settings)
        _write(self.steam_p1, "settings.qh400.toml", updated_qh_settings)
        _write(self.steam_p1, "sites/quarry/quarry.toml", b"player-edited-quarry\n")
        _write(self.steam_p1, "sites/quarry/player_notes.txt", b"custom-notes\n")

        plan = core.inspect_uninstall_plan(self.game, profile_dir=self.steam_p1)
        self.assertFalse(plan.all_vanilla_compatible)
        self.assertEqual([s.filename for s in plan.mismatched_saves], ["flower_hill.save"])

        # Injected failure during edited-map preservation must abort BEFORE overwriting live saves or removing mods.
        with patch.object(saves, "preserve_modified_site_files", side_effect=OSError("disk full on map backup")):
            with self.assertRaisesRegex(OSError, "disk full"):
                core.uninstall_from_steam(
                    self.game, self.data,
                    profile_dir=self.steam_p1, restore_vanilla_saves=True,
                )
        self.assertEqual((self.steam_p1 / "saves" / "flower_hill.save").read_bytes(), modded_save)
        self.assertTrue((self.steam_p1 / "sites" / "quarry" / "quarry.toml").is_file())
        self.assertTrue((self.game / core.STATE_FILENAME).is_file())
        self.assertFalse((self.game / core.FOREIGN_RESTORE_FILENAME).exists())

        # Real Swap to Vanilla Saves succeeds: restores vanilla saves/progression, keeps updated stock +
        # custom mod bindings, preserves all 4 VF/QH-400 sidecars, backs up edited map, keeps Steam Cloud marker.
        ures = core.uninstall_from_steam(
            self.game, self.data,
            profile_dir=self.steam_p1, restore_vanilla_saves=True,
        )
        self.assertTrue(ures["restored_vanilla_saves"])
        self.assertEqual((self.steam_p1 / "saves" / "flower_hill.save").read_bytes(), seed["saves/flower_hill.save"])
        self.assertEqual((self.steam_p1 / "player" / "owned.toml").read_bytes(), seed["player/owned.toml"])
        self.assertEqual((self.steam_p1 / "player" / "bindings.toml").read_bytes(), updated_stock_bindings)
        self.assertEqual((self.steam_p1 / "settings.vehicle_framework.toml").read_bytes(), updated_vf_settings)
        self.assertEqual((self.steam_p1 / "settings.qh400.toml").read_bytes(), updated_qh_settings)
        self.assertEqual((self.steam_p1 / "saves" / "steam_autocloud.vdf").read_bytes(), seed["saves/steam_autocloud.vdf"])
        for sidecar in (
            "dt_vf_aabb1122.vfsave",
            "dt_vf_aabb1122.vfsave.bak",
            "dt_qh400_aabb1122.qhsave",
            "dt_qh400_aabb1122.qhsave.bak",
        ):
            self.assertEqual((self.steam_p1 / sidecar).read_bytes(), seed[sidecar])

        # Pinned modded-before-vanilla-swap snapshot captured the modded save AND updated stock + mod bindings.
        pinned_dir = self.steam_p1 / saves.SAVE_BACKUP_DIR_NAME / ures["save_backup_id"]
        self.assertEqual((pinned_dir / "saves" / "flower_hill.save").read_bytes(), modded_save)
        self.assertEqual((pinned_dir / "player" / "bindings.toml").read_bytes(), updated_stock_bindings)
        self.assertEqual((pinned_dir / "settings" / "settings.vehicle_framework.toml").read_bytes(), updated_vf_settings)
        self.assertEqual((pinned_dir / "settings" / "settings.qh400.toml").read_bytes(), updated_qh_settings)

        # Edited map files were preserved in a verified map-edit backup.
        map_backups = saves.list_map_edit_backups(self.steam_p1)
        self.assertEqual(len(map_backups), 1)
        self.assertEqual(map_backups[0].status, "verified")
        self.assertEqual(map_backups[0].site_name, "quarry")
        self.assertEqual(map_backups[0].file_count, 2)
        self.assertFalse((self.steam_p1 / "sites" / "quarry").exists())
        self._assert_stock_unchanged()

    def test_repeated_save_set_switches_across_loadouts_and_offline_profile(self) -> None:
        ao, ov = self._make_site_overlay_pair()
        map_a = self._make_map_mod("quarry", payload=b"map-a")
        map_b = self._make_map_mod("canyon", payload=b"map-b")
        pres = self._make_native_mod("visual-hud", version="1.0.0", dll_payload=b"hud-only")
        core.save_profile(self.data, "loadout-a", [ao.id, ov.id, map_a.id])
        core.save_profile(self.data, "loadout-b", [ao.id, ov.id, map_b.id])

        for label, profile in (("steam", self.steam_p1), ("offline", self.offline)):
            with self.subTest(profile_kind=label):
                seed = _seed_profile(profile, tag=f"sets-{label}")
                controls = {
                    "player/bindings.toml": seed["player/bindings.toml"],
                    "settings.vehicle_framework.toml": seed["settings.vehicle_framework.toml"],
                    "settings.qh400.toml": seed["settings.qh400.toml"],
                    "saves/steam_autocloud.vdf": seed["saves/steam_autocloud.vdf"],
                }

                # 1) Vanilla -> Loadout A (parks vanilla saves & sidecars, deploys quarry).
                r1 = core.deploy_to_steam(
                    self.game, [ao, ov, map_a], self.kit, self.data, self.kit,
                    profile_dir=profile, switch_saves=True, backup_saves=False,
                )
                self.assertEqual(r1["save_switch"]["save_set_status"], "parked")
                self.assertFalse((profile / "saves" / "flower_hill.save").exists())
                # Create Loadout A progress + sidecars + map edits + updated custom bindings.
                save_a = _save_bytes(_MODDED_STAMP, f"save-a-{label}".encode())
                _write(profile, "saves/quarry.save", save_a)
                _write(profile, "dt_vf_11112222.vfsave", b"vf-a")
                _write(profile, "dt_vf_11112222.vfsave.bak", b"vf-a-bak")
                _write(profile, "dt_qh400_11112222.qhsave", b"qh-a")
                _write(profile, "dt_qh400_11112222.qhsave.bak", b"qh-a-bak")
                _write(profile, "sites/quarry/quarry.toml", b"edited-quarry")
                _write(profile, "sites/quarry/added.txt", b"added-in-a")
                controls["player/bindings.toml"] = b'[keys]\nsteer_left = "KeyJ"\n'
                controls["settings.vehicle_framework.toml"] = b'[controls]\nwinch = "KeyV"\n'
                controls["settings.qh400.toml"] = b'[controls]\nhover = "KeyC"\n'
                for rel, content in controls.items():
                    _write(profile, rel, content)

                # 2) Loadout A -> Loadout B via CLI `profile load --game --switch-saves`.
                with patch.object(cli_main, "LOADER_DIR", self.kit):
                    out = io.StringIO()
                    with redirect_stdout(out):
                        rc = cli_main.main([
                            "--kit", str(self.kit),
                            "--data", str(self.data),
                            "profile", "load", "loadout-b",
                            "--game", str(self.game),
                            "--profile-dir", str(profile),
                            "--switch-saves",
                        ])
                    self.assertEqual(rc, 0, out.getvalue())
                self.assertFalse((profile / "saves" / "quarry.save").exists())
                self.assertFalse((profile / "dt_vf_11112222.vfsave").exists())
                save_b = _save_bytes(_MODDED_STAMP, f"save-b-{label}".encode())
                _write(profile, "saves/canyon.save", save_b)
                _write(profile, "sites/canyon/canyon.toml", b"edited-canyon")

                # 3) Loadout B -> Presentation-only native mod (resumes vanilla save set!).
                r3 = core.deploy_to_steam(
                    self.game, [pres], self.kit, self.data, self.kit,
                    profile_dir=profile, switch_saves=True, backup_saves=False,
                )
                self.assertEqual(r3["save_switch"]["save_set_status"], "resumed")
                self.assertEqual((profile / "saves" / "flower_hill.save").read_bytes(), seed["saves/flower_hill.save"])
                self.assertEqual((profile / "dt_vf_aabb1122.vfsave").read_bytes(), seed["dt_vf_aabb1122.vfsave"])
                self.assertEqual((profile / "dt_qh400_aabb1122.qhsave.bak").read_bytes(), seed["dt_qh400_aabb1122.qhsave.bak"])

                # 4) Presentation-only -> Loadout A (resumes Loadout A saves, sidecars, and edited map!).
                r4 = core.deploy_to_steam(
                    self.game, [ao, ov, map_a], self.kit, self.data, self.kit,
                    profile_dir=profile, switch_saves=True, backup_saves=False,
                )
                self.assertEqual(r4["save_switch"]["save_set_status"], "resumed")
                self.assertEqual((profile / "saves" / "quarry.save").read_bytes(), save_a)
                self.assertEqual((profile / "dt_vf_11112222.vfsave").read_bytes(), b"vf-a")
                self.assertEqual((profile / "dt_vf_11112222.vfsave.bak").read_bytes(), b"vf-a-bak")
                self.assertEqual((profile / "dt_qh400_11112222.qhsave").read_bytes(), b"qh-a")
                self.assertEqual((profile / "dt_qh400_11112222.qhsave.bak").read_bytes(), b"qh-a-bak")
                self.assertEqual((profile / "sites" / "quarry" / "quarry.toml").read_bytes(), b"edited-quarry")
                self.assertEqual((profile / "sites" / "quarry" / "added.txt").read_bytes(), b"added-in-a")

                # 5) Loadout A -> Uninstall (Vanilla) with --switch-saves (resumes vanilla + keeps updated controls).
                r5 = core.uninstall_from_steam(
                    self.game, self.data,
                    profile_dir=profile, switch_saves=True, backup_saves=False,
                )
                self.assertTrue(r5["save_switch"]["switched"])
                self.assertEqual((profile / "saves" / "flower_hill.save").read_bytes(), seed["saves/flower_hill.save"])
                self.assertFalse((profile / "saves" / "quarry.save").exists())
                self.assertFalse((profile / "dt_vf_11112222.vfsave").exists())
                self.assertEqual((profile / "dt_vf_aabb1122.vfsave").read_bytes(), seed["dt_vf_aabb1122.vfsave"])
                self.assertEqual((profile / "dt_qh400_aabb1122.qhsave").read_bytes(), seed["dt_qh400_aabb1122.qhsave"])
                for rel, content in controls.items():
                    self.assertEqual((profile / rel).read_bytes(), content)
                self.assertFalse(save_sets.has_pending_save_switch(profile))
                self.assertFalse(pending_deployment(self.data, self.game))
                self._assert_stock_unchanged()


if __name__ == "__main__":
    unittest.main()
