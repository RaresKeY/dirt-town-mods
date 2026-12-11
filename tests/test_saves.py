"""Unit and GUI tests for Dirt Town save-safety, DIGSAVEG header inspection, backups, and recovery."""

from __future__ import annotations

import hashlib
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
import zipfile

REPO_ROOT = Path(__file__).resolve().parent.parent
LOADER_DIR = REPO_ROOT / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import diagnostics  # noqa: E402
import main as cli_main  # noqa: E402
import saves  # noqa: E402
from verify import BUILD_ID, STOCK_EXE_SHA256  # noqa: E402

try:
    from PySide6.QtWidgets import QApplication
    import ui as qt_ui  # noqa: E402

    HAS_QT = True
except ImportError:  # pragma: no cover
    HAS_QT = False

try:
    import tkinter as tk
    import ui_tk  # noqa: E402

    HAS_TK = True
except ImportError:  # pragma: no cover
    HAS_TK = False


def make_digsaveg(site_path: str, stamp: int, fmt: int = 38, payload: bytes = b"TERRAIN_DATA") -> bytes:
    encoded = site_path.encode("utf-8")
    return saves.DIGSAVEG_MAGIC + struct.pack("<IQI", fmt, stamp, len(encoded)) + encoded + payload


def make_minimal_pe64_dll(extra: bytes = b"") -> bytes:
    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)
    pe = bytearray(264)
    pe[0:4] = b"PE\x00\x00"
    struct.pack_into("<HHIIIHH", pe, 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", pe, 24, 0x020B)
    return bytes(dos) + bytes(pe) + extra


def make_fake_stock_game(root: Path, *, exe_bytes: bytes = b"FAKE_DIRTTOWN_EXE") -> tuple[Path, Path, str]:
    """Create a synthetic stock game folder and matching single-entry stock manifest loader_dir."""
    game = root / "game"
    game.mkdir(parents=True, exist_ok=True)
    (game / "dirttown.exe").write_bytes(exe_bytes)
    exe_sha = hashlib.sha256(exe_bytes).hexdigest()

    fake_loader = root / "loader_meta"
    fake_loader.mkdir(parents=True, exist_ok=True)
    (fake_loader / "stock-files.sha256").write_text(f"{exe_sha}  dirttown.exe\n", encoding="utf-8")
    (fake_loader / "stock-files-27140130.sha256").write_text(f"{exe_sha}  dirttown.exe\n", encoding="utf-8")

    # Kit dir with valid Win64 host DLL.
    kit = root / "kit"
    (kit / "runtime").mkdir(parents=True, exist_ok=True)
    (kit / "runtime" / "version.dll").write_bytes(make_minimal_pe64_dll(core.OWN_HOST_SIGNATURE))
    return game, fake_loader, exe_sha


def make_fake_profile(root: Path, account_id: str = "76561190000000001") -> Path:
    prof = root / "AppData" / "Dirt Town" / account_id
    (prof / "saves").mkdir(parents=True, exist_ok=True)
    (prof / "player").mkdir(parents=True, exist_ok=True)
    (prof / "backup").mkdir(parents=True, exist_ok=True)
    (prof / "log").mkdir(parents=True, exist_ok=True)
    (prof / "saves" / "steam_autocloud.vdf").write_text('"steam_autocloud"\n{}\n', encoding="utf-8")
    (prof / "player" / "steam_autocloud.vdf").write_text('"steam_autocloud"\n{}\n', encoding="utf-8")
    (prof / "saves" / "flower_hill.save").write_bytes(
        make_digsaveg("sites/flower_hill/flower_hill.toml", 0xF0E0F392D45F2D94, payload=b"VANILLA_SAVE_V1")
    )
    (prof / "player" / "owned.toml").write_text("machines = ['dozer']\n", encoding="utf-8")
    (prof / "player" / "paint.toml").write_text("color = 'yellow'\n", encoding="utf-8")
    (prof / "dt_vf_1dd16324.vfsave").write_bytes(b"VFSV_SIDECAR_V1")
    return prof


class SaveHeaderAndClassificationTests(unittest.TestCase):
    def test_parse_digsaveg_header_valid_and_invalid(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            good = root / "flower_hill.2.save"
            good.write_bytes(make_digsaveg("sites/flower_hill/flower_hill.toml", 0x550CFE12E06BF614, fmt=38))
            info = saves.parse_save_header(good)
            self.assertTrue(info.is_valid_digsaveg)
            self.assertEqual(info.format_version, 38)
            self.assertEqual(info.site_stamp_hex, "550cfe12e06bf614")
            self.assertEqual(info.site_path, "sites/flower_hill/flower_hill.toml")
            self.assertEqual(info.site_id, "flower_hill")

            bad = root / "corrupt.save"
            bad.write_bytes(b"NOT_A_SAVE")
            bad_info = saves.parse_save_header(bad)
            self.assertFalse(bad_info.is_valid_digsaveg)
            self.assertIsNone(bad_info.site_stamp_hex)

            link = root / "sym.save"
            link.symlink_to(good)
            with self.assertRaises(ValueError):
                saves.parse_save_header(link)

    def test_cmdline_running_guard_ignores_unrelated_shells(self) -> None:
        self.assertTrue(saves._cmdline_is_dirt_town([r"C:\Program Files (x86)\Steam\steamapps\common\Dirt Town\dirttown.exe"]))
        self.assertTrue(saves._cmdline_is_dirt_town(["wine64", r"Z:\games\Dirt Town\dirttown.exe"]))
        self.assertFalse(saves._cmdline_is_dirt_town(["python3", "-m", "unittest", "dirttown.exe"]))
        self.assertFalse(saves._cmdline_is_dirt_town(["bash", "-c", "rg dirttown.exe"]))

    def test_classify_mod_save_impact(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            native = core.ModPackage(
                id="dlss", name="DLSS", version="1.0", summary="Upscaler",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=STOCK_EXE_SHA256,
                plugin_dll=root / "dlss.dll", plugin_dll_name="dlss.dll",
                abi_version=1, default_priority=10, conflicts=(), providers=(), root_dir=root,
                kind="plugin",
            )
            self.assertEqual(native.save_impact.level, "vanilla_safe")
            self.assertIn("Vanilla-Save Safe", core.format_mod_summary(native))

            vf_pack = core.ModPackage(
                id="tx240-trencher", name="TX240", version="1.0", summary="Trencher",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=STOCK_EXE_SHA256,
                plugin_dll=root / "tx240.dll", plugin_dll_name="tx240.dll",
                abi_version=1, default_priority=30, conflicts=(), providers=(), root_dir=root,
                requires=("vehicle-framework",), kind="plugin",
            )
            self.assertEqual(vf_pack.save_impact.level, "vanilla_safe")
            self.assertIn(".vfsave", vf_pack.save_impact.note)

            site_ov = core.ModPackage(
                id="site-tweaks", name="Site Tweaks", version="1.0", summary="Edits Valley",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=STOCK_EXE_SHA256,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=root, kind="overlay",
                deploy_meta={"site_edits": [{"file": "sites/valley/valley.toml", "find": "a", "replace": "b"}]},
            )
            self.assertEqual(site_ov.save_impact.level, "site_or_runtime_change")

            ui_ov = core.ModPackage(
                id="ui-icons", name="UI Icons", version="1.0", summary="PNG icons",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=STOCK_EXE_SHA256,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=root, kind="overlay",
                deploy_meta={"overlay_files": ["ui/icons/dozer.png"]},
            )
            self.assertEqual(ui_ov.save_impact.level, "vanilla_safe")

            map_mod = core.ModPackage(
                id="cedar-creek", name="Cedar Creek", version="1.0", summary="Map",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=STOCK_EXE_SHA256,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=root, kind="map",
                deploy_meta={"site_names": ["cedar_creek"]},
            )
            self.assertEqual(map_mod.save_impact.level, "custom_site")


class SaveBackupRestoreAndUninstallTests(unittest.TestCase):
    def test_baseline_dedupe_pruning_and_autocloud_exclusion(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            prof = make_fake_profile(root)

            base = saves.ensure_vanilla_baseline_backup(prof)
            self.assertIsNotNone(base)
            assert base is not None
            self.assertTrue(base.pinned)
            self.assertEqual(base.kind, "auto-vanilla-baseline")
            self.assertEqual(base.save_count, 1)
            self.assertEqual(base.player_file_count, 2)
            self.assertEqual(base.vf_sidecar_count, 1)
            # steam_autocloud.vdf must NEVER be copied into backup trees.
            self.assertFalse((base.path / "saves" / "steam_autocloud.vdf").exists())
            self.assertFalse((base.path / "player" / "steam_autocloud.vdf").exists())

            # Calling ensure_vanilla_baseline_backup again reuses the exact same pinned baseline.
            base2 = saves.ensure_vanilla_baseline_backup(prof)
            assert base2 is not None
            self.assertEqual(base2.backup_id, base.backup_id)

            # Deduplication skips writing a duplicate automatic backup when content is unchanged.
            dup = saves.create_save_backup(prof, reason="before-apply", kind="auto-pre-apply", dedupe=True)
            assert dup is not None
            self.assertEqual(dup.backup_id, base.backup_id)

            # Create a manual backup and > MAX_AUTO_BACKUPS distinct auto backups; pinned ones survive pruning.
            manual = saves.create_save_backup(prof, reason="keeper", kind="manual", pinned=True, dedupe=False)
            assert manual is not None
            for i in range(saves.MAX_AUTO_BACKUPS + 4):
                (prof / "saves" / "flower_hill.save").write_bytes(
                    make_digsaveg("sites/flower_hill/flower_hill.toml", 0xF0E0F392D45F2D94, payload=f"V{i}".encode())
                )
                saves.create_save_backup(prof, reason=f"auto-{i}", kind="auto-pre-apply", pinned=False, dedupe=False)

            all_recs = saves.list_loader_backups(prof)
            ids = {r.backup_id for r in all_recs}
            self.assertIn(base.backup_id, ids)
            self.assertIn(manual.backup_id, ids)
            unpinned = [r for r in all_recs if not r.pinned]
            self.assertLessEqual(len(unpinned), saves.MAX_AUTO_BACKUPS)

    def test_apply_preserves_base_and_matching_ingame_ui_preferences(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, loader, exe_sha = make_fake_stock_game(root)
            base = b'[ui]\nhotkey="F7"\nmods_menu=false\n'
            (game / core.CONFIG_FILENAME).write_bytes(base)
            overlay = core.INGAME_HEADER + core.sha256_bytes(base) + "\n[ui]\nsuppress_trust_warning=true\n"
            (game / core.INGAME_CONFIG_FILENAME).write_text(overlay)
            with patch.dict(core.KNOWN_STOCK_BUILDS, {exe_sha: (BUILD_ID, core.STOCK_MANIFEST)}):
                core.deploy_to_steam(game, [], root / "kit", root / "data", loader, profile_dir=make_fake_profile(root))
            ui = core._parse_toml_tolerant((game / core.CONFIG_FILENAME).read_text())["ui"]
            self.assertEqual(ui, {"hotkey": "f7", "mods_menu": False, "suppress_trust_warning": True})

    def test_restore_protects_selected_snapshot_and_rejects_missing_payload(self):
        with tempfile.TemporaryDirectory() as td:
            profile = make_fake_profile(Path(td))
            live = profile / "player/owned.toml"
            bindings = profile / "player/bindings.toml"
            original_bindings = b'move = "B"\n'
            bindings.write_bytes(original_bindings)
            for i in range(saves.MAX_AUTO_BACKUPS):
                live.write_text(str(i))
                saves.create_save_backup(profile, reason=f"save-{i:02}", kind="auto-pre-apply", dedupe=False)
            oldest = saves.list_loader_backups(profile)[-1]
            expected = (oldest.path / "player/owned.toml").read_bytes()
            live.write_text("latest")
            bindings.write_bytes(b'move = "M"\n')
            saves.restore_loader_backup(profile, oldest.backup_id, check_running=False)
            self.assertEqual(live.read_bytes(), expected)
            self.assertEqual(bindings.read_bytes(), original_bindings)
            self.assertTrue(oldest.path.is_dir())
            live.write_text("keep")
            (oldest.path / "player/owned.toml").unlink()
            with self.assertRaisesRegex(ValueError, "Incomplete backup"):
                saves.restore_loader_backup(profile, oldest.backup_id, check_running=False)
            self.assertEqual(live.read_text(), "keep")

    def test_map_ownership_reapply_profile_switch_and_backup_failure(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, loader, exe_sha = make_fake_stock_game(root)
            first, second = (make_fake_profile(root, n) for n in ("10001", "10002"))
            data = root / "data"
            with zipfile.ZipFile(root / "map.zip", "w") as zf:
                zf.writestr("sites/quarry/quarry.toml", "version=1")
                zf.writestr("sites/quarry/index.txt", "first")
            mod = core.import_mod_zip(root / "map.zip", data)
            def apply(mods, profile):
                return core.deploy_to_steam(game, mods, root / "kit", data, loader, profile_dir=profile)
            with patch.dict(core.KNOWN_STOCK_BUILDS, {exe_sha: (BUILD_ID, core.STOCK_MANIFEST)}):
                apply([mod], first)
                active = first / "sites/quarry"
                (active / "quarry.toml").write_text("edited")
                (active / "notes.txt").write_text("mine")
                (mod.root_dir / "sites/quarry/index.txt").write_text("updated")
                apply([mod], first)
                self.assertEqual((active / "quarry.toml").read_text(), "edited")
                self.assertEqual((active / "index.txt").read_text(), "updated")
                self.assertEqual((active / "notes.txt").read_text(), "mine")
                other = second / "sites/quarry"
                other.mkdir(parents=True)
                (other / "notes.txt").write_text("independent")
                with patch.object(saves, "preserve_modified_site_files", side_effect=OSError("disk full")):
                    with self.assertRaisesRegex(OSError, "disk full"):
                        apply([], second)
                    with self.assertRaisesRegex(OSError, "disk full"):
                        core.uninstall_from_steam(game, data, profile_dir=second)
                self.assertTrue((game / core.STATE_FILENAME).is_file())
                self.assertEqual((active / "notes.txt").read_text(), "mine")
                apply([], second)
                self.assertFalse(active.exists())
                self.assertEqual((other / "notes.txt").read_text(), "independent")
                self.assertEqual(next((first / saves.SAVE_BACKUP_DIR_NAME).rglob("notes.txt")).read_text(), "mine")
                (game / "version.dll").write_bytes(b"independent runtime")
                core.uninstall_from_steam(game, data, profile_dir=second)
                core.uninstall_from_steam(game, data, profile_dir=second)
                self.assertEqual((game / "version.dll").read_bytes(), b"independent runtime")

    def test_refused_save_detection_and_steam_cloud_safe_restore(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            prof = make_fake_profile(root)
            refused_bytes = make_digsaveg("sites/flower_hill/flower_hill.toml", 0x550CFE12E06BF614, payload=b"OLD_PROGRESS")
            backup_file = prof / "backup" / "flower_hill.2-20261206-112645.save"
            backup_file.write_bytes(refused_bytes)
            # Set an old mtime on the backup so we verify restore bumps mtime to now for Steam Cloud.
            old_ts = time.time() - 86400 * 10
            os.utime(backup_file, (old_ts, old_ts))

            fake_win_home = "C:" + "\\Users\\" + "TestUser"
            (prof / "log" / "run.20261206-112645.100.log").write_text(
                "init: starting\n"
                f"save: refused, set {fake_win_home}\\AppData\\Roaming\\Dirt Town\\76561190000000001/saves/flower_hill.2.save "
                f"aside as {fake_win_home}\\AppData\\Roaming\\Dirt Town\\76561190000000001/backup/flower_hill.2-20261206-112645.save\n",
                encoding="utf-8",
            )

            notices = saves.discover_refused_saves(prof)
            self.assertEqual(len(notices), 1)
            self.assertEqual(notices[0].save_name, "flower_hill.2.save")
            self.assertEqual(notices[0].backup_name, "flower_hill.2-20261206-112645.save")
            # Raw path/username must be stripped from sanitized notice text.
            self.assertNotIn("TestUser", notices[0].raw_line)
            self.assertNotIn("76561190000000001", notices[0].raw_line)

            # Fail closed while Dirt Town is running.
            with patch.object(saves, "is_dirt_town_running", return_value=True):
                with self.assertRaisesRegex(ValueError, "Close Dirt Town"):
                    saves.restore_game_backup(prof, backup_file.name)

            # Restore when stopped: backs up active saves, restores file, bumps mtime, preserves steam_autocloud.vdf.
            with patch.object(saves, "is_dirt_town_running", return_value=False):
                before_now = time.time() - 2.0
                res = saves.restore_game_backup(prof, backup_file.name)
            self.assertEqual(res["restored_save"], "flower_hill.2.save")
            self.assertIsNotNone(res["pre_restore_backup_id"])
            restored = prof / "saves" / "flower_hill.2.save"
            self.assertEqual(restored.read_bytes(), refused_bytes)
            self.assertGreaterEqual(restored.stat().st_mtime, before_now)
            self.assertTrue((prof / "saves" / "steam_autocloud.vdf").is_file())

            # Once exact backup is restored, refused notice clears automatically!
            self.assertEqual(saves.discover_refused_saves(prof), [])

    def test_deploy_and_uninstall_vanilla_swap_and_map_edit_preservation(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, fake_loader, exe_sha = make_fake_stock_game(root)
            data_dir = root / "data"
            data_dir.mkdir()
            prof = make_fake_profile(root)
            active_save = prof / "saves/flower_hill.save"
            owned = prof / "player/owned.toml"
            bindings = prof / "player/bindings.toml"
            vanilla_save = active_save.read_bytes()
            vanilla_owned = owned.read_bytes()
            baseline_bindings = b'move = "B"\n'
            bindings.write_bytes(baseline_bindings)

            # Build a site-editing overlay mod + custom map mod.
            ov_dir = root / "mods_src" / "site-ov"
            (ov_dir / "override" / "sites" / "flower_hill").mkdir(parents=True)
            (ov_dir / "override" / "sites" / "flower_hill" / "flower_hill.toml").write_text("[site]\n", encoding="utf-8")
            site_ov = core.ModPackage(
                id="site-ov", name="Site Overlay", version="1.0", summary="Edits flower hill",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=exe_sha,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=ov_dir, kind="overlay",
                deploy_meta={
                    "overlay_source_subdir": "override",
                    "overlay_files": ["sites/flower_hill/flower_hill.toml"],
                    "site_edits": [],
                },
            )

            map_dir = root / "mods_src" / "my-map"
            (map_dir / "sites" / "my_quarry").mkdir(parents=True)
            (map_dir / "sites" / "my_quarry" / "my_quarry.toml").write_text("[site]\nname='Quarry'\n", encoding="utf-8")
            map_mod = core.ModPackage(
                id="my-map", name="My Quarry", version="1.0", summary="Custom map",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=exe_sha,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=map_dir, kind="map",
                deploy_meta={"layout": "sites_dir", "site_names": ["my_quarry"]},
            )

            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                state = core.deploy_to_steam(
                    game,
                    [site_ov, map_mod],
                    root / "kit",
                    data_dir,
                    fake_loader,
                    verify_depot=False,
                    profile_dir=prof,
                )

            self.assertTrue(state["site_altering_mods_active"])
            self.assertIsNotNone(state["vanilla_baseline_backup_id"])
            self.assertTrue((prof / "sites" / "my_quarry" / "my_quarry.toml").is_file())
            baseline_dir = prof / saves.SAVE_BACKUP_DIR_NAME / state["vanilla_baseline_backup_id"]
            self.assertEqual((baseline_dir / "player/bindings.toml").read_bytes(), baseline_bindings)
            self.assertEqual(bindings.read_bytes(), baseline_bindings)

            # Simulate player playing with site overlay (changing flower_hill.save stamp!) AND editing my_quarry in editor.
            modded_save = make_digsaveg("sites/flower_hill/flower_hill.toml", 0xDEADBEEF12345678, payload=b"MODDED_WORLD")
            modded_owned = b"machines = ['dozer', 'excavator']\n"
            current_bindings = b'move = "M"\n'
            active_save.write_bytes(modded_save)
            owned.write_bytes(modded_owned)
            bindings.write_bytes(current_bindings)
            (prof / "sites" / "my_quarry" / "my_quarry.toml").write_text("[site]\nname='Quarry Edited By Player'\n", encoding="utf-8")
            (prof / "sites" / "my_quarry" / "player_notes.toml").write_text("edited = true\n", encoding="utf-8")

            # Pre-uninstall plan MUST detect the non-stock stamp mismatch and offer the vanilla baseline!
            plan = core.inspect_uninstall_plan(game, profile_dir=prof)
            self.assertFalse(plan.all_vanilla_compatible)
            self.assertEqual([s.filename for s in plan.mismatched_saves], ["flower_hill.save"])
            self.assertEqual(plan.vanilla_baseline_id, state["vanilla_baseline_backup_id"])
            self.assertEqual(plan.vf_sidecar_count, 1)

            # Uninstall with restore_vanilla_saves=True stashes modded saves, restores vanilla saves, and backs up map edits!
            with (
                patch.object(saves, "is_dirt_town_running", return_value=False),
                patch("backup_restore.restore", side_effect=AssertionError("Uninstall started a manual restore")),
            ):
                un_res = core.uninstall_from_steam(
                    game,
                    data_dir,
                    profile_dir=prof,
                    restore_vanilla_saves=True,
                )

            self.assertTrue(un_res["restored_vanilla_saves"])
            self.assertEqual(un_res["restored_vanilla_backup_id"], state["vanilla_baseline_backup_id"])
            self.assertIsNotNone(un_res["save_backup_id"])
            self.assertEqual(active_save.read_bytes(), vanilla_save)
            self.assertEqual(owned.read_bytes(), vanilla_owned)
            self.assertEqual(bindings.read_bytes(), current_bindings)
            # VF sidecar untouched!
            self.assertTrue((prof / "dt_vf_1dd16324.vfsave").is_file())
            # Stashed modded snapshot exists and holds the modded save!
            stashed_dir = prof / saves.SAVE_BACKUP_DIR_NAME / un_res["save_backup_id"]
            self.assertEqual((stashed_dir / "saves" / "flower_hill.save").read_bytes(), modded_save)
            self.assertEqual((stashed_dir / "player/owned.toml").read_bytes(), modded_owned)
            self.assertEqual((stashed_dir / "player/bindings.toml").read_bytes(), current_bindings)
            # Player-modified map files were backed up before removing sites/my_quarry!
            self.assertIn("my_quarry/my_quarry.toml", un_res["preserved_site_edits"])
            self.assertIn("my_quarry/player_notes.toml", un_res["preserved_site_edits"])
            self.assertFalse((prof / "sites" / "my_quarry").exists())

            # Re-applying site-altering mods surfaces the stashed modded backup ID!
            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                state2 = core.deploy_to_steam(
                    game,
                    [site_ov],
                    root / "kit",
                    data_dir,
                    fake_loader,
                    verify_depot=False,
                    profile_dir=prof,
                )
            self.assertEqual(state2.get("stashed_modded_backup_id"), un_res["save_backup_id"])

    def test_save_set_switch_resumes_latest_progress_and_edited_map(self) -> None:
        import save_sets

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, loader, exe_sha = make_fake_stock_game(root)
            prof = make_fake_profile(root)
            kit, data = root / "kit", root / "data"
            original = prof / "saves/flower_hill.save"
            vanilla_v1 = original.read_bytes()
            cloud = prof / "saves/steam_autocloud.vdf"
            original_cloud = cloud.read_bytes() if cloud.exists() else b"Steam Cloud fixture"
            cloud.write_bytes(original_cloud)
            sidecar = prof / "dt_vf_1dd16324.vfsave"
            sidecar.unlink()
            src = root / "custom-map"
            (src / "sites/quarry").mkdir(parents=True)
            (src / "sites/quarry/quarry.toml").write_text("[site]\nname='Quarry'\n")
            (src / "sites/quarry/base.txt").write_bytes(b"map base")
            custom_map = core.ModPackage(
                id="map-demo", name="Map Demo", version="1.0", summary="Save set test",
                steam_app_id="5275590", steam_build_id=BUILD_ID, stock_exe_sha256=exe_sha,
                plugin_dll=None, plugin_dll_name="", abi_version=0, default_priority=10,
                conflicts=(), providers=(), root_dir=src, kind="map",
                deploy_meta={"layout": "sites_dir", "site_names": ["quarry"]},
            )
            map_save = prof / "saves/quarry.save"
            vanilla_extra = prof / "saves/new-vanilla.save"
            managed_site = prof / "sites/quarry"
            other_site = prof / "sites/personal"
            other_site.mkdir(parents=True)
            other_file = other_site / "personal.toml"
            other_file.write_bytes(b"personal")
            vanilla_v2 = make_digsaveg("sites/flower_hill/flower_hill.toml", 0xF0E0F392D45F2D94, payload=b"LATER")
            modded = make_digsaveg("sites/quarry/quarry.toml", 0x12345678, payload=b"QUARRY_PROGRESS")

            def apply():
                return core.deploy_to_steam(
                    game, [custom_map], kit, data, loader, profile_dir=prof, switch_saves=True,
                )

            def uninstall():
                return core.uninstall_from_steam(game, data, profile_dir=prof, switch_saves=True)

            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}), \
                 patch.object(saves, "is_dirt_town_running", return_value=False):
                first = apply()
                self.assertEqual(original.read_bytes(), vanilla_v1)
                self.assertTrue(first["save_switch"]["switched"])
                map_save.write_bytes(modded)
                sidecar.write_bytes(b"mode-only sidecar")
                (managed_site / "base.txt").unlink()
                (managed_site / "quarry.toml").write_bytes(b"edited")
                (managed_site / "notes.toml").write_bytes(b"added")

                self.assertTrue(uninstall()["save_switch"]["restored_snapshot"])
                self.assertFalse(map_save.exists())
                self.assertFalse(sidecar.exists())
                self.assertFalse(managed_site.exists())
                original.write_bytes(vanilla_v2)
                vanilla_extra.write_bytes(vanilla_v2)

                with patch.object(save_sets, "finish_save_switch", side_effect=OSError("interrupted after deploy")):
                    with self.assertRaisesRegex(OSError, "interrupted after deploy"):
                        apply()
                self.assertEqual(original.read_bytes(), vanilla_v2)
                self.assertEqual(vanilla_extra.read_bytes(), vanilla_v2)
                with self.assertRaisesRegex(ValueError, "pending save-set switch"):
                    core.uninstall_from_steam(game, data, profile_dir=prof)
                self.assertTrue(apply()["save_switch"]["restored_snapshot"])

                self.assertEqual(original.read_bytes(), vanilla_v1)
                self.assertFalse(vanilla_extra.exists())
                self.assertEqual(map_save.read_bytes(), modded)
                self.assertEqual(sidecar.read_bytes(), b"mode-only sidecar")
                self.assertEqual((managed_site / "quarry.toml").read_bytes(), b"edited")
                self.assertEqual((managed_site / "notes.toml").read_bytes(), b"added")
                self.assertFalse((managed_site / "base.txt").exists())

                config = game / core.CONFIG_FILENAME
                original_config = config.read_bytes()
                config.write_bytes(original_config + b"\n# edited")
                with self.assertRaisesRegex(ValueError, "no matching save-set identity"):
                    uninstall()
                self.assertEqual(map_save.read_bytes(), modded)
                config.write_bytes(original_config)
                with patch.object(save_sets, "finish_save_switch", side_effect=OSError("interrupted after uninstall")):
                    with self.assertRaisesRegex(OSError, "interrupted after uninstall"):
                        uninstall()
                self.assertEqual(map_save.read_bytes(), modded)
                self.assertFalse(managed_site.exists())
                self.assertTrue(uninstall()["save_switch"]["restored_snapshot"])
                self.assertEqual(original.read_bytes(), vanilla_v2)
                self.assertEqual(vanilla_extra.read_bytes(), vanilla_v2)
                self.assertFalse(map_save.exists())

                # Same declared version with different map bytes must get a different save set.
                (src / "sites/quarry/base.txt").write_bytes(b"changed package")
                self.assertIsNone(apply()["save_switch"]["restored_snapshot"])
                self.assertFalse(map_save.exists())
                self.assertEqual((managed_site / "base.txt").read_bytes(), b"changed package")
            self.assertEqual(other_file.read_bytes(), b"personal")
            self.assertEqual(cloud.read_bytes(), original_cloud)

    def test_inspect_game_reports_refused_saves_and_diagnostics_scrubs_pii(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, fake_loader, exe_sha = make_fake_stock_game(root)
            data_dir = root / "data"
            data_dir.mkdir()
            prof = make_fake_profile(root, account_id="182971999")
            (prof / "backup" / "flower_hill-20261209-091500.save").write_bytes(
                make_digsaveg("sites/flower_hill/flower_hill.toml", 0x550CFE12E06BF614, payload=b"ASIDE")
            )
            fake_secret_home = "C:" + "\\Users\\" + "SecretName"
            (prof / "log" / "run.20261209-091500.123.log").write_text(
                f"save: refused, set {fake_secret_home}\\AppData\\Roaming\\Dirt Town\\182971999/saves/flower_hill.save "
                f"aside as {fake_secret_home}\\AppData\\Roaming\\Dirt Town\\182971999/backup/flower_hill-20261209-091500.save\n",
                encoding="utf-8",
            )

            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                st = core.inspect_game(game, root / "kit", fake_loader, profile_dir=prof)
            codes = {i.code for i in st.health_issues}
            self.assertIn("refused_saves", codes)

            # Diagnostics export includes numeric save_summary ONLY and passes zero-PII self-audit!
            out_zip = root / "diag.zip"
            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                dres = diagnostics.export_diagnostics_bundle(
                    game, root / "kit", data_dir, fake_loader, out_zip, profile_dir=prof
                )
            with zipfile.ZipFile(dres.zip_path, "r") as zf:
                names = set(zf.namelist())
                self.assertFalse(any(n.endswith(".save") or n.endswith(".vfsave") for n in names))
                gm = json.loads(zf.read("game_and_mods.json").decode("utf-8"))
                self.assertEqual(gm["save_summary"]["active_saves_count"], 1)
                self.assertEqual(gm["save_summary"]["refused_saves_count"], 1)
                self.assertEqual(gm["save_summary"]["vf_sidecars_count"], 1)
                for member in names:
                    body = zf.read(member).decode("utf-8", errors="ignore")
                    self.assertNotIn("182971999", body)
                    self.assertNotIn("SecretName", body)

    def test_cli_saves_status_backup_and_restore(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, _fake_loader, _exe_sha = make_fake_stock_game(root)
            data_dir = root / "data"
            data_dir.mkdir()
            prof = make_fake_profile(root)

            def run_cli(*argv: str) -> subprocess.CompletedProcess[str]:
                return subprocess.run(
                    [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(root / "kit"), "--data", str(data_dir), *argv],
                    capture_output=True,
                    text=True,
                    check=False,
                )

            p_status = run_cli("saves", "status", "--game", str(game), "--profile-dir", str(prof))
            self.assertEqual(p_status.returncode, 0, p_status.stderr)
            self.assertIn("flower_hill.save", p_status.stdout)
            self.assertIn("f0e0f392d45f2d94", p_status.stdout)

            p_bak = run_cli("saves", "backup", "--game", str(game), "--profile-dir", str(prof), "--reason", "cli-test")
            self.assertEqual(p_bak.returncode, 0, p_bak.stderr)
            self.assertIn("Created manual save backup", p_bak.stdout)

            recs = saves.list_loader_backups(prof)
            self.assertEqual(len(recs), 1)
            (prof / "saves" / "flower_hill.save").write_bytes(b"OVERWRITTEN")

            # Verify CLI restore fails closed when Dirt Town is running, and succeeds cleanly when closed.
            restore_argv = [
                "main.py", "--kit", str(root / "kit"), "--data", str(data_dir),
                "saves", "restore", "--game", str(game), "--profile-dir", str(prof), "--backup", recs[0].backup_id,
            ]
            err_buf = io.StringIO()
            with patch.object(sys, "argv", restore_argv), patch.object(saves, "is_dirt_town_running", return_value=True), patch.object(sys, "stderr", err_buf):
                rc_busy = cli_main.main()
            self.assertEqual(rc_busy, 1)
            self.assertIn("Close Dirt Town", err_buf.getvalue())

            out_buf = io.StringIO()
            with patch.object(sys, "argv", restore_argv), patch.object(saves, "is_dirt_town_running", return_value=False), patch.object(sys, "stdout", out_buf):
                rc_ok = cli_main.main()
            self.assertEqual(rc_ok, 0)
            self.assertIn("mtime updated for Steam Cloud", out_buf.getvalue())
            self.assertEqual(saves.parse_save_header(prof / "saves" / "flower_hill.save").site_stamp_hex, "f0e0f392d45f2d94")


@unittest.skipUnless(HAS_QT, "PySide6 unavailable")
class QtSavesUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        cls._app = QApplication.instance() or QApplication([])

    def test_qt_saves_dialog_and_refused_banner_button(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, fake_loader, exe_sha = make_fake_stock_game(root)
            data_dir = root / "data"
            data_dir.mkdir()
            prof = make_fake_profile(root)
            (prof / "backup" / "flower_hill-20261209-120000.save").write_bytes(
                make_digsaveg("sites/flower_hill/flower_hill.toml", 0x550CFE12E06BF614, payload=b"GAME_BKP")
            )
            (prof / "backup" / "flower_hill-20261209-110000.save").write_bytes(b"truncated")
            (prof / "log" / "run.20261209-120000.1.log").write_text(
                "save: refused, set saves/flower_hill.save aside as backup/flower_hill-20261209-120000.save\n",
                encoding="utf-8",
            )

            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                win = qt_ui.Window(root / "kit", data_dir, fake_loader)
                win.game_edit.setText(str(game))
                win.profile_edit.setText(str(prof))
                win.refresh_state()

                self.assertIn("refused_saves", win.health_action_buttons)
                dlg = win.create_saves_dialog(focus_game_backups=True)
                self.assertIsNotNone(dlg)
                assert dlg is not None
                self.assertFalse(dlg.refused_lbl.isHidden())
                self.assertEqual(dlg._mode, "game")
                self.assertIn("Unreadable save header", dlg.list_widget.item(1).text())
                dlg.list_widget.setCurrentRow(1)
                self.assertFalse(dlg.restore_btn.isEnabled())
                dlg.list_widget.setCurrentRow(0)
                self.assertTrue(dlg.restore_btn.isEnabled())

                dlg.on_backup_now()
                self.assertEqual(dlg._mode, "loader")
                self.assertEqual(len(dlg._loader_records), 1)

                # Restore set-aside save from Dirt Town backup/ tab.
                dlg.set_mode("game")
                with patch.object(saves, "is_dirt_town_running", return_value=False):
                    dlg.on_restore_selected()
                self.assertEqual(saves.parse_save_header(prof / "saves" / "flower_hill.save").site_stamp_hex, "550cfe12e06bf614")
                dlg.close()

                # Verify non-interactive / vanilla-compatible uninstall succeeds without popping modal dialogs.
                with patch.object(qt_ui, "uninstall_from_steam", return_value={
                    "restored_foreign_host": False,
                    "restored_foreign_winmm": False,
                    "removed_self_chainload_host": False,
                    "save_backup_id": "20261210-000000-before-uninstall",
                    "restored_vanilla_saves": False,
                    "vf_sidecar_count": 1,
                }) as mock_un:
                    win.on_uninstall()
                self.assertEqual(mock_un.call_count, 1)
                self.assertNotIn("restore_vanilla_saves", mock_un.call_args.kwargs)
                self.assertIn("saves backed up", win.status.text().lower())
                win.close()


@unittest.skipUnless(HAS_TK, "tkinter unavailable")
class TkSavesUiTests(unittest.TestCase):
    def test_tk_saves_dialog_and_refused_banner_button(self) -> None:
        try:
            probe = tk.Tk()
            probe.withdraw()
            probe.destroy()
        except tk.TclError:
            self.skipTest("No display available for tkinter")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, fake_loader, exe_sha = make_fake_stock_game(root)
            data_dir = root / "data"
            data_dir.mkdir()
            prof = make_fake_profile(root)
            (prof / "backup" / "flower_hill-20261209-120000.save").write_bytes(
                make_digsaveg("sites/flower_hill/flower_hill.toml", 0x550CFE12E06BF614, payload=b"GAME_BKP")
            )
            (prof / "backup" / "flower_hill-20261209-110000.save").write_bytes(b"truncated")
            (prof / "log" / "run.20261209-120000.1.log").write_text(
                "save: refused, set saves/flower_hill.save aside as backup/flower_hill-20261209-120000.save\n",
                encoding="utf-8",
            )

            with patch.object(core, "KNOWN_STOCK_BUILDS", {exe_sha: (BUILD_ID, "stock-files.sha256")}):
                tk_root = tk.Tk()
                tk_root.withdraw()
                app = ui_tk.TkLoaderApp(tk_root, root / "kit", data_dir, fake_loader)
                try:
                    app.game_var.set(str(game))
                    app.profile_dir_var.set(str(prof))
                    app.refresh_state()

                    self.assertIn("refused_saves", app.health_action_buttons)
                    dlg = app.create_saves_dialog(focus_game_backups=True)
                    self.assertIsNotNone(dlg)
                    assert dlg is not None
                    self.assertEqual(dlg._mode, "game")
                    self.assertIn("Unreadable save header", dlg.listbox.get(1))
                    dlg.listbox.selection_clear(0, "end")
                    dlg.listbox.selection_set(1)
                    dlg._sync_restore_enabled()
                    self.assertEqual(str(dlg.restore_btn.cget("state")), "disabled")
                    dlg.listbox.selection_clear(0, "end")
                    dlg.listbox.selection_set(0)
                    dlg._sync_restore_enabled()
                    self.assertEqual(str(dlg.restore_btn.cget("state")), "normal")

                    dlg.on_backup_now()
                    self.assertEqual(dlg._mode, "loader")
                    self.assertEqual(len(dlg._loader_records), 1)

                    dlg.set_mode("game")
                    with patch.object(saves, "is_dirt_town_running", return_value=False):
                        dlg.on_restore_selected()
                    self.assertEqual(saves.parse_save_header(prof / "saves" / "flower_hill.save").site_stamp_hex, "550cfe12e06bf614")
                    dlg.win.destroy()

                    # Verify Tk on_uninstall swap-to-vanilla prompt passes restore_vanilla_saves=True when user chooses Yes.
                    fake_plan = saves.UninstallSavePlan(
                        profile_dir=prof,
                        active_saves=tuple(saves.list_active_saves(prof)),
                        mismatched_saves=tuple(saves.list_active_saves(prof)),
                        custom_map_saves=(),
                        vf_sidecar_count=1,
                        vanilla_baseline_id="20261210-000000-before-first-mods",
                        site_altering_mods_active=True,
                        all_vanilla_compatible=False,
                        summary="1 save(s) carry a modified site stamp.",
                    )
                    with patch.object(ui_tk, "inspect_uninstall_plan", return_value=fake_plan), \
                         patch.object(ui_tk.messagebox, "askyesnocancel", return_value=True), \
                         patch.object(ui_tk, "uninstall_from_steam", return_value={
                             "restored_foreign_host": False,
                             "restored_foreign_winmm": False,
                             "removed_self_chainload_host": False,
                             "save_backup_id": "20261210-000001-before-uninstall-modded",
                             "restored_vanilla_saves": True,
                             "vf_sidecar_count": 1,
                         }) as mock_un:
                        app.on_uninstall()
                    self.assertEqual(mock_un.call_count, 1)
                    self.assertTrue(mock_un.call_args.kwargs.get("restore_vanilla_saves"))
                finally:
                    tk_root.destroy()


if __name__ == "__main__":
    unittest.main()
