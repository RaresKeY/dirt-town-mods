"""Check that destination conflicts stop Apply before changing an installation."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import save_sets
from deployment_journal import pending_deployment
from verify import sha256_file


def _write(root: Path, path: str, data: bytes) -> Path:
    target = root / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    return target


def _image(root: Path) -> dict[str, tuple[bytes, int]]:
    return {
        path.relative_to(root).as_posix(): (path.read_bytes(), path.stat().st_mtime_ns)
        for path in root.rglob("*") if not path.is_symlink() and path.is_file()
    }


class TestDeployPreflight(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.profile = self.root / "profile"
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        self.profile.mkdir()
        exe = _write(self.game, "dirttown.exe", b"stock executable fixture")
        self.stock_sha = sha256_file(exe)
        _write(self.kit, "runtime/version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        stock_builds = {self.stock_sha: ("27290801", "stock-files-27290801.sha256")}
        self.stock = patch.object(core, "KNOWN_STOCK_BUILDS", stock_builds)
        self.stock.start()
        self.addCleanup(self.stock.stop)

    def _native(self, mod_id: str) -> core.ModPackage:
        archive = self.root / f"{mod_id}.zip"
        make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", self.stock_sha)
        return core.import_mod_zip(archive, self.data)

    def _package(self, name: str, entries: dict[str, str]) -> core.ModPackage:
        archive = self.root / f"{name}.zip"
        with ZipFile(archive, "w") as zipped:
            for path, text in entries.items():
                zipped.writestr(path, text)
        return core.import_mod_zip(archive, self.data)

    def _hybrid(self, name: str) -> core.ModPackage:
        package = self._package(name, {
            "mod.toml": f'name = "{name}"\n[[catalog]]\n',
            "official/shared/mod.toml": 'format = 2\nname = "Shared"\n',
            "official/shared/asset.txt": "selected",
        })
        self.assertEqual(package.kind, "community")
        self.assertEqual(package.deploy_meta["official_subdirs"], ["shared"])
        return package

    def _official(self, name: str) -> core.ModPackage:
        return self._package(name, {
            "mod.toml": f'format = 2\nid = "{name}"\nname = "{name}"\n',
            "asset.txt": name,
        })

    def _apply(self, *mods: core.ModPackage, **options):
        return core.deploy_to_steam(
            self.game, list(mods), self.kit, self.data, LOADER_DIR,
            profile_dir=self.profile, verify_depot=False, backup_saves=False, **options,
        )

    def _expect_no_writes(self, message: str, *mods: core.ModPackage, **options) -> None:
        game_before = _image(self.game)
        profile_before = _image(self.profile)
        with self.assertRaisesRegex(ValueError, message):
            self._apply(*mods, **options)
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)

    def test_unmanaged_native_destination_remains_intact(self) -> None:
        existing = self._native("existing")
        incoming = self._native("incoming")
        self._apply(existing)
        conflict = _write(self.game, "mods/incoming/keep.txt", b"manual mod")
        self._expect_no_writes("unmanaged mod directory", incoming)
        self.assertEqual(conflict.read_bytes(), b"manual mod")
        self.assertTrue((self.game / "mods/existing/existing.dll").is_file())

    def test_previous_ownership_in_mods_does_not_cover_dt_mods(self) -> None:
        package = self._native("test-mod")
        self._apply(package)
        _write(self.game, "external.dll", make_synthetic_win64_dll(b"foreign"))
        _write(self.game, "dt_mods/test-mod/other.txt", b"separate manual install")
        self._expect_no_writes("unmanaged mod directory", package, chainload_dlls=["external.dll"])

    def test_moving_out_of_isolated_namespace_preserves_same_id_manual_mod(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        _write(self.game, "external.dll", make_synthetic_win64_dll(b"foreign"))
        self._apply(previous, chainload_dlls=["external.dll"])
        side_copy = _write(self.game, "mods/previous/keep.txt", b"manual mod")
        self._apply(incoming)
        self.assertEqual(side_copy.read_bytes(), b"manual mod")
        self.assertFalse((self.game / "dt_mods/previous").exists())
        self.assertTrue((self.game / "mods/incoming/incoming.dll").is_file())

    def test_unmanaged_overlay_and_one_time_order_file_stay_intact(self) -> None:
        asset_overlay = self._native("asset-overlay")
        overlay = self._package("tweaks", {"override/data/shop.toml": "[shop]\nvalue = 10\n"})
        self.assertEqual(overlay.kind, "overlay")
        existing = _write(self.game, f"dt_overlays/{overlay.id}/other.txt", b"user's overlay")
        self._expect_no_writes("unmanaged mod directory", asset_overlay, overlay)
        existing.unlink()
        existing.parent.rmdir()
        order = _write(self.game, "dt_overlays/order.toml", b"# user's existing order")
        self._apply(asset_overlay)
        self.assertEqual(order.read_bytes(), b"# user's existing order")
        self._expect_no_writes("unmanaged overlay control file", asset_overlay, overlay)

    def test_hybrid_preflight_preserves_profile_and_prior_game_loadout(self) -> None:
        existing = self._native("existing")
        incoming = self._hybrid("hybrid")
        self._apply(existing)
        conflict = _write(self.profile, "mods/shared/original.txt", b"manual profile content")
        self._expect_no_writes("unmanaged profile directory", incoming)
        conflict.unlink()
        conflict.parent.rmdir()
        result = self._apply(incoming)
        self.assertEqual(result["managed_official_mods"], ["shared"])
        self.assertEqual((self.profile / "mods/shared/asset.txt").read_text(), "selected")
        self._apply(incoming)

    def test_duplicate_hybrid_profile_destinations_fail_before_deployment(self) -> None:
        left = self._hybrid("left")
        right = self._hybrid("right")
        self.assertNotEqual(left.id, right.id)
        self._expect_no_writes("Multiple selected mods target the same profile directory", left, right)

    def test_linked_destination_root_remains_untouched(self) -> None:
        package = self._native("incoming")
        other = _write(self.root, "outside/marker.txt", b"keep")
        try:
            (self.game / "mods").symlink_to(other.parent, target_is_directory=True)
        except OSError:
            self.skipTest("Directory links require permission")
        external_before = _image(other.parent)
        self._expect_no_writes("Expected a regular installation directory", package)
        self.assertEqual(_image(other.parent), external_before)

    def test_late_apply_failure_restores_game_profile_and_receipt(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        previous_official = self._official("old-site-mod")
        incoming_official = self._official("new-site-mod")
        self._apply(previous, previous_official)
        _write(self.game, "mods/previous/user.txt", b"user file in the old mod")
        _write(self.game, "mods/manual/keep.txt", b"unrelated mod")
        _write(self.profile, "mods/old-site-mod/notes.txt", b"user file in the old profile mod")
        _write(self.profile, "saves/current.save", b"player save")
        game_before, profile_before = _image(self.game), _image(self.profile)
        write = core.atomic_write

        def fail_after_receipt(path, data):
            write(path, data)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated receipt write failure")

        with patch.object(core, "atomic_write", side_effect=fail_after_receipt):
            with self.assertRaisesRegex(OSError, "simulated receipt write failure"):
                self._apply(incoming, incoming_official)
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)
        self.assertFalse((self.game / "mods/incoming").exists())
        self.assertFalse((self.profile / "mods/new-site-mod").exists())
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_save_switch_can_resume_after_deployment_commit(self) -> None:
        package = self._official("profile-mod")
        _write(self.kit, "stock-files-27290801.sha256", f"{self.stock_sha}  dirttown.exe\n".encode())
        state_path = self.game / core.STATE_FILENAME
        installed = self.profile / "mods/profile-mod/asset.txt"

        def deploy():
            return core.deploy_to_steam(
                self.game, [package], self.kit, self.data, self.kit,
                profile_dir=self.profile, backup_saves=False, switch_saves=True,
            )

        with patch.object(core.saves, "is_dirt_town_running", return_value=False):
            with patch.object(save_sets, "finish_save_switch", side_effect=OSError("save switch interrupted")):
                with self.assertRaisesRegex(OSError, "save switch interrupted"):
                    deploy()
            self.assertTrue(save_sets.has_pending_save_switch(self.profile))
            self.assertFalse(pending_deployment(self.data, self.game))
            self.assertEqual(installed.read_text(), "profile-mod")
            receipt = json.loads(state_path.read_text())
            self.assertEqual(receipt["managed_official_mods"], ["profile-mod"])
            result = deploy()

        self.assertTrue(result["save_switch"]["switched"])
        self.assertEqual(result["save_set_context"], receipt["save_set_context"])
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

    def test_interrupted_apply_can_be_recovered_from_the_cli(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        incoming_official = self._official("profile-addition")
        self._apply(previous)
        _write(self.game, "mods/previous/notes.txt", b"old files and edits")
        _write(self.profile, "saves/current.save", b"player save")
        game_before, profile_before = _image(self.game), _image(self.profile)

        child_script = """
import os
from pathlib import Path
import sys
from unittest.mock import patch
sys.path.insert(0, sys.argv[1])
import core

game, profile, data, kit = map(Path, sys.argv[2:6])
packages = {mod.id: mod for mod in core.discover_mods(kit, data)}
write = core.atomic_write
def cut_power(path, payload):
    if path == game / core.CONFIG_FILENAME:
        os._exit(87)
    write(path, payload)

builds = {sys.argv[6]: ("27290801", "stock-files-27290801.sha256")}
with patch.object(core, "KNOWN_STOCK_BUILDS", builds), patch.object(core, "atomic_write", cut_power):
    core.deploy_to_steam(game, [packages[sys.argv[7]], packages[sys.argv[8]]], kit, data,
                         Path(sys.argv[1]), profile_dir=profile, verify_depot=False, backup_saves=False)
"""
        child = subprocess.run(
            [sys.executable, "-c", child_script, str(LOADER_DIR), str(self.game), str(self.profile),
             str(self.data), str(self.kit), self.stock_sha, incoming.id, incoming_official.id],
            capture_output=True, text=True, timeout=20,
        )
        self.assertEqual(child.returncode, 87, child.stderr)
        self.assertTrue(pending_deployment(self.data, self.game))
        self.assertTrue((self.game / "mods/incoming/incoming.dll").is_file())
        self.assertTrue((self.profile / "mods/profile-addition/asset.txt").is_file())
        self.assertIn("pending_apply_recovery", {
            issue.code for issue in core.inspect_game(
                self.game, self.kit, LOADER_DIR, profile_dir=self.profile, data_dir=self.data,
            ).health_issues
        })
        with self.assertRaisesRegex(ValueError, "unfinished Apply"):
            self._apply(previous)
        with self.assertRaisesRegex(ValueError, "unfinished Apply"):
            core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)

        from main import main

        command = ["--data", str(self.data), "recover-apply", "--game", str(self.game)]
        with patch.object(core.saves, "is_dirt_town_running", return_value=False):
            self.assertEqual(main(command), 1)
            self.assertTrue(pending_deployment(self.data, self.game))
            self.assertEqual(main([*command, "--profile-dir", str(self.profile)]), 0)
        self.assertFalse(pending_deployment(self.data, self.game))
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)
