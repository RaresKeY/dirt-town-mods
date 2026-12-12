"""Filesystem integration tests for explicitly selected offline game profiles."""

import io
import json
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path, PurePosixPath
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_win64_dll

import core
import save_sets
from deployment_journal import pending_deployment
from verify import sha256_file


_OFFLINE_PROFILE = Path("out", "home", "local")
_BUILD = "27290801"
_MANIFEST = f"stock-files-{_BUILD}.sha256"
_SAVE = "saves/flower_hill.save"
_SIDECAR = "dt_vf_aabb1122.vfsave"
_PAYLOAD = "mods/shared/assets/payload.txt"


def _write(root: Path, name: str, data: bytes) -> Path:
    target = root / name
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    return target


def _files(root: Path) -> dict[str, bytes]:
    return {
        file.relative_to(root).as_posix(): file.read_bytes()
        for file in root.rglob("*") if not file.is_symlink() and file.is_file()
    }


def _save_bytes(stamp: int, payload: bytes) -> bytes:
    site = b"sites/flower_hill/flower_hill.toml"
    return b"DIGSAVEG" + struct.pack("<IQI", 38, stamp, len(site)) + site + payload


class _ReparseInfo:
    st_file_attributes = stat.FILE_ATTRIBUTE_REPARSE_POINT

    def __init__(self, info):
        self._info = info

    def __getattr__(self, name):
        return getattr(self._info, name)


class OfflineProfileDeploymentTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.profile = self.game / _OFFLINE_PROFILE
        self.data = self.root / "loader-data"
        self.kit = self.root / "kit"
        self._write_stock(self.game)
        self.exe_sha = sha256_file(self.game / "dirttown.exe")
        manifest = "".join(
            f"{sha256_file(self.game / name)}  {name}\n" for name in ("dirttown.exe", "data.pack")
        )
        _write(self.kit, _MANIFEST, manifest.encode())
        _write(self.kit, "runtime/version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        for setting in (
            patch.object(core, "KNOWN_STOCK_BUILDS", {self.exe_sha: (_BUILD, _MANIFEST)}),
            patch.object(core.saves, "is_dirt_town_running", return_value=False),
            patch.object(core.steam, "discover_profile_dirs", return_value=[]),
        ):
            setting.start()
            self.addCleanup(setting.stop)

    def _write_stock(self, game: Path) -> None:
        _write(game, "dirttown.exe", b"stock executable fixture")
        _write(game, "data.pack", b"stock data fixture")

    def _import(self, name: str, entries: dict[str, bytes]) -> core.ModPackage:
        archive = self.root / f"{name}.zip"
        with ZipFile(archive, "w") as zipped:
            for path, content in entries.items():
                zipped.writestr(path, content)
        return core.import_mod_zip(archive, self.data)

    def _native(self) -> core.ModPackage:
        manifest = {
            "schema": 2,
            "id": "shared",
            "name": "Native test payload",
            "version": "1.0.0",
            "summary": "Synthetic native package for the offline profile test.",
            "steam_app_id": "5275590",
            "steam_build_id": _BUILD,
            "stock_exe_sha256": self.exe_sha,
            "plugin": {"dll": "shared.dll", "abi_version": 1, "priority": 50},
            "assets": ["assets/payload.txt"],
        }
        return self._import("native", {
            "mod.json": json.dumps(manifest).encode(),
            "shared.dll": make_synthetic_win64_dll(b"native fixture"),
            "assets/payload.txt": b"game payload",
        })

    def _official(self, name: str = "offline-pack", destination: str = "shared") -> core.ModPackage:
        return self._import(name, {
            f"official/{destination}/mod.toml": f'format = 2\nid = "{name}"\nname = "{name}"\n'.encode(),
            f"official/{destination}/assets/payload.txt": b"profile payload",
        })

    def _apply(
        self, *mods: core.ModPackage, profile: Path, game: Path | None = None, switch_saves: bool = False,
    ) -> dict:
        return core.deploy_to_steam(
            self.game if game is None else game, list(mods), self.kit, self.data, self.kit,
            profile_dir=profile, backup_saves=False, switch_saves=switch_saves,
        )

    def _assert_rejected_before_switch(self, game: Path, profile: Path, mod: core.ModPackage) -> None:
        before = _files(game)
        with self.assertRaisesRegex(ValueError, r"(?i)profile|nested|disjoint|link|reparse|traversal"):
            self._apply(mod, profile=profile, game=game, switch_saves=True)
        self.assertFalse((profile / core.saves.SAVE_BACKUP_DIR_NAME / save_sets.SAVE_SET_DIR_NAME / "state.json").exists())
        self.assertFalse(pending_deployment(self.data, game))
        self.assertEqual(_files(game), before)

    def test_explicit_offline_profile_switches_and_uninstall_restores_vanilla(self) -> None:
        native, official = self._native(), self._official()
        self.assertNotEqual(native.id, official.id)
        vanilla_save = _save_bytes(0x1122334455667788, b"vanilla progress")
        modded_save = _save_bytes(0xAABBCCDDEEFF1122, b"modded progress")
        _write(self.profile, _SAVE, vanilla_save)
        _write(self.profile, _SIDECAR, b"vanilla vehicle sidecar")
        marker = _write(self.profile, "saves/steam_autocloud.vdf", b"cloud metadata")
        sibling = _write(self.profile.parent, _SIDECAR, b"sibling sidecar")

        installed = self._apply(native, official, profile=self.profile, switch_saves=True)
        self.assertTrue(installed["save_switch"]["switched"])
        self.assertFalse((self.profile / _SAVE).exists())
        self.assertFalse((self.profile / _SIDECAR).exists())
        self.assertEqual((self.game / _PAYLOAD).read_bytes(), b"game payload")
        self.assertEqual((self.profile / _PAYLOAD).read_bytes(), b"profile payload")
        self.assertFalse(pending_deployment(self.data, self.game))

        _write(self.profile, _SAVE, modded_save)
        _write(self.profile, _SIDECAR, b"modded vehicle sidecar")
        uninstalled = core.uninstall_from_steam(
            self.game, self.data, profile_dir=self.profile, backup_saves=False, switch_saves=True,
        )
        self.assertTrue(uninstalled["save_switch"]["switched"])
        self.assertEqual((self.profile / _SAVE).read_bytes(), vanilla_save)
        self.assertEqual((self.profile / _SIDECAR).read_bytes(), b"vanilla vehicle sidecar")
        self.assertFalse((self.game / _PAYLOAD).exists())
        self.assertFalse((self.profile / _PAYLOAD).exists())
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

        resumed = self._apply(native, official, profile=self.profile, switch_saves=True)
        self.assertEqual(resumed["save_switch"]["save_set_status"], "resumed")
        self.assertEqual((self.profile / _SAVE).read_bytes(), modded_save)
        self.assertEqual((self.profile / _SIDECAR).read_bytes(), b"modded vehicle sidecar")
        self.assertEqual(marker.read_bytes(), b"cloud metadata")
        self.assertEqual(sibling.read_bytes(), b"sibling sidecar")

    def test_other_profile_cannot_discard_pending_deployment_receipt(self) -> None:
        owner, other = self.root / "owner", self.root / "other"
        package = self._official()
        _write(owner, _SAVE, b"vanilla")
        _write(other, _SAVE, b"other profile")

        def apply():
            return self._apply(package, profile=owner, switch_saves=True)

        def uninstall():
            return core.uninstall_from_steam(self.game, self.data, profile_dir=owner, switch_saves=True)

        for switch, current in ((apply, b"vanilla"), (uninstall, b"modded")):
            with patch.object(save_sets, "finish_save_switch", side_effect=OSError("interrupted")):
                with self.assertRaisesRegex(OSError, "interrupted"):
                    switch()
            self.assertTrue(save_sets.has_pending_save_switch(owner))
            before = _files(self.game), _files(owner), _files(other)
            with self.assertRaisesRegex(ValueError, "pending save-set switch"):
                self._apply(package, profile=other)
            with self.assertRaisesRegex(ValueError, "pending save-set switch"):
                core.uninstall_from_steam(self.game, self.data, profile_dir=other, backup_saves=False)
            self.assertEqual((_files(self.game), _files(owner), _files(other)), before)
            self.assertEqual((owner / _SAVE).read_bytes(), current)
            self.assertTrue(switch()["save_switch"]["switched"])
            self.assertFalse(save_sets.has_pending_save_switch(owner))
            if switch is apply:
                _write(owner, _SAVE, b"modded")
        self.assertEqual((owner / _SAVE).read_bytes(), b"vanilla")
        self.assertEqual((other / _SAVE).read_bytes(), b"other profile")
        self.assertEqual(apply()["save_switch"]["save_set_status"], "resumed")
        self.assertEqual((owner / _SAVE).read_bytes(), b"modded")

    def test_unsupported_nested_profiles_fail_before_saving_pending_state(self) -> None:
        package = self._official()
        for relative in (_OFFLINE_PROFILE.parent / "other", _OFFLINE_PROFILE / "child", Path("out", "alternate")):
            with self.subTest(relative=relative):
                selected = self.game / relative
                _write(selected, _SAVE, _save_bytes(7, b"profile fixture"))
                self._assert_rejected_before_switch(self.game, selected, package)
        _write(self.profile, _SAVE, _save_bytes(7, b"offline fixture"))
        alias = self.profile.parent / "other" / ".." / self.profile.name
        self._assert_rejected_before_switch(self.game, alias, package)

    def test_explicit_offline_map_switch_restores_player_edits(self) -> None:
        directory = "sites/quarry"
        descriptor = f"{directory}/quarry.toml"
        generated = f"{directory}/generator.txt"
        notes = f"{directory}/notes/player.txt"
        stock_map = b'[site]\nname = "Quarry"\n'
        edited_map = b'[site]\nname = "Player quarry"\n'
        package = self._import("quarry", {descriptor: stock_map, generated: b"generated content"})
        self.assertEqual(package.kind, "map")
        vanilla = _save_bytes(11, b"vanilla progress before the custom map")
        _write(self.profile, _SAVE, vanilla)

        installed = self._apply(package, profile=self.profile, switch_saves=True)
        self.assertEqual(installed["save_switch"]["save_set_status"], "kept")
        self.assertEqual((self.profile / _SAVE).read_bytes(), vanilla)
        self.assertEqual((self.profile / descriptor).read_bytes(), stock_map)
        self.assertTrue((self.profile / generated).is_file())
        _write(self.profile, descriptor, edited_map)
        _write(self.profile, notes, b"player map edits")
        (self.profile / generated).unlink()
        map_progress = _save_bytes(12, b"progress on the custom map")
        _write(self.profile, _SAVE, map_progress)

        uninstalled = core.uninstall_from_steam(
            self.game, self.data, profile_dir=self.profile, backup_saves=False, switch_saves=True,
        )
        self.assertTrue(uninstalled["save_switch"]["switched"])
        self.assertFalse((self.profile / directory).exists())
        self.assertEqual((self.profile / _SAVE).read_bytes(), vanilla)

        resumed = self._apply(package, profile=self.profile, switch_saves=True)
        self.assertEqual(resumed["save_switch"]["save_set_status"], "resumed")
        self.assertEqual((self.profile / _SAVE).read_bytes(), map_progress)
        self.assertEqual((self.profile / descriptor).read_bytes(), edited_map)
        self.assertEqual((self.profile / notes).read_bytes(), b"player map edits")
        self.assertFalse((self.profile / generated).exists())
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

    def test_external_profile_map_removal_preserves_nested_cloud_marker(self) -> None:
        profile = self.root / "external"
        _write(profile, _SAVE, b"vanilla")
        package = self._import("quarry", {"sites/quarry/quarry.toml": b'[site]\nname = "Quarry"\n'})
        self._apply(package, profile=profile, switch_saves=True)
        _write(profile, "sites/quarry/notes/steam_autocloud.vdf", b"cloud metadata")
        before = _files(self.game), _files(profile)
        with self.assertRaisesRegex(ValueError, "Steam Cloud marker"):
            core.uninstall_from_steam(self.game, self.data, profile_dir=profile, switch_saves=True)
        self.assertEqual((_files(self.game), _files(profile)), before)

    def test_switching_map_revisions_does_not_mix_edits_between_save_sets(self) -> None:
        descriptor = "sites/quarry/quarry.toml"
        notes = "sites/quarry/notes.txt"
        packaged = b'[site]\nname = "Quarry"\n'
        edited = b'[site]\nname = "Quarry edits"\n'
        revised = b'[site]\nname = "New quarry"\n'
        _write(self.profile, _SAVE, b"stock progress")

        def switch(contents):
            package = self._import("quarry", {descriptor: contents})
            return self._apply(package, profile=self.profile, switch_saves=True)["save_switch"]

        self.assertEqual(switch(packaged)["save_set_status"], "kept")
        _write(self.profile, descriptor, edited)
        _write(self.profile, notes, b"notes for first revision")
        _write(self.profile, _SAVE, b"first revision progress")
        receipt = self.game / core.STATE_FILENAME
        before = receipt.read_bytes()
        with patch.object(core.saves, "preserve_modified_site_files", side_effect=OSError("backup failed")):
            with self.assertRaisesRegex(OSError, "backup failed"):
                switch(revised)
        self.assertTrue(save_sets.has_pending_save_switch(self.profile))
        self.assertEqual(receipt.read_bytes(), before)
        self.assertEqual((self.profile / descriptor).read_bytes(), edited)
        self.assertEqual((self.profile / notes).read_bytes(), b"notes for first revision")
        self.assertEqual((self.profile / _SAVE).read_bytes(), b"first revision progress")

        self.assertEqual(switch(revised)["save_set_status"], "parked")
        self.assertEqual((self.profile / descriptor).read_bytes(), revised)
        self.assertFalse((self.profile / notes).exists())
        self.assertFalse((self.profile / _SAVE).exists())
        _write(self.profile, _SAVE, b"second revision progress")

        self.assertEqual(switch(packaged)["save_set_status"], "resumed")
        self.assertEqual((self.profile / descriptor).read_bytes(), edited)
        self.assertEqual((self.profile / notes).read_bytes(), b"notes for first revision")
        self.assertEqual((self.profile / _SAVE).read_bytes(), b"first revision progress")
        self.assertEqual(switch(revised)["save_set_status"], "resumed")
        self.assertEqual((self.profile / descriptor).read_bytes(), revised)
        self.assertFalse((self.profile / notes).exists())
        self.assertEqual((self.profile / _SAVE).read_bytes(), b"second revision progress")

    def test_offline_profile_rejects_each_symlinked_component(self) -> None:
        package = self._official()
        for count in range(1, len(_OFFLINE_PROFILE.parts) + 1):
            game = self.root / f"link-game-{count}"
            self._write_stock(game)
            linked_path = game.joinpath(*_OFFLINE_PROFILE.parts[:count])
            linked_path.parent.mkdir(parents=True, exist_ok=True)
            target = self.root / f"link-target-{count}"
            target_profile = target.joinpath(*_OFFLINE_PROFILE.parts[count:])
            _write(target_profile, _SAVE, _save_bytes(8, b"external save"))
            try:
                linked_path.symlink_to(target, target_is_directory=True)
            except (OSError, NotImplementedError):
                self.skipTest("Creating directory symlinks requires permission")
            with self.subTest(component=linked_path.name):
                before = _files(target)
                self._assert_rejected_before_switch(game, game / _OFFLINE_PROFILE, package)
                self.assertEqual(_files(target), before)

    def test_offline_profile_rejects_each_windows_reparse_component(self) -> None:
        package = self._official()
        lstat = Path.lstat
        for count in range(1, len(_OFFLINE_PROFILE.parts) + 1):
            game = self.root / f"reparse-game-{count}"
            self._write_stock(game)
            profile = game / _OFFLINE_PROFILE
            _write(profile, _SAVE, _save_bytes(9, b"offline fixture"))
            marked = game.joinpath(*_OFFLINE_PROFILE.parts[:count])

            def marked_lstat(path):
                info = lstat(path)
                return _ReparseInfo(info) if path == marked else info

            with self.subTest(component=marked.name), patch.object(Path, "lstat", autospec=True, side_effect=marked_lstat):
                self._assert_rejected_before_switch(game, profile, package)

    def test_recorded_offline_profile_does_not_authorize_implicit_uninstall(self) -> None:
        self.profile.mkdir(parents=True)
        self._apply(self._official(), profile=self.profile)
        before = _files(self.game)
        with self.assertRaisesRegex(ValueError, r"(?i)profile|nested|disjoint"):
            core.uninstall_from_steam(self.game, self.data, backup_saves=False)
        self.assertEqual(_files(self.game), before)

        core.uninstall_from_steam(self.game, self.data, profile_dir=self.profile, backup_saves=False)
        self.assertFalse((self.profile / _PAYLOAD).exists())

    def test_forged_nested_profile_in_receipt_cannot_authorize_cleanup(self) -> None:
        authorized = self.root / "external-profile"
        authorized.mkdir()
        self._apply(self._official(), profile=authorized)
        forged = self.profile.parent / "other"
        _write(forged, _PAYLOAD, b"unowned profile data")
        receipt_path = self.game / core.STATE_FILENAME
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
        receipt["profile_dir"] = str(forged)
        receipt_path.write_text(json.dumps(receipt), encoding="utf-8")
        before = _files(self.game)
        before_external = _files(authorized)

        with self.assertRaisesRegex(ValueError, r"(?i)profile|nested|disjoint"):
            self._apply(self._native(), profile=authorized)
        self.assertEqual(_files(self.game), before)
        with self.assertRaisesRegex(ValueError, r"(?i)profile|nested|disjoint"):
            core.uninstall_from_steam(self.game, self.data, profile_dir=authorized, backup_saves=False)
        self.assertEqual(_files(self.game), before)
        self.assertEqual(_files(authorized), before_external)

    def test_runtime_parsers_reject_targets_in_the_offline_profile_root(self) -> None:
        for parser in (core._winmm_companion_path, core.normalize_chainload_mods_dir):
            for root in ("out", "OUT"):
                protected = PurePosixPath(root, "home", "local", "payload").as_posix()
                with self.subTest(parser=parser.__name__, root=root), self.assertRaises(ValueError):
                    parser(protected)
        self.assertEqual(core._winmm_companion_path("mod_tools/payload.ini"), PurePosixPath("mod_tools/payload.ini"))
        self.assertEqual(core.normalize_chainload_mods_dir("dt_loader_mods/adapter"), "dt_loader_mods/adapter")

    def test_cli_recovery_requires_both_offline_and_external_profiles(self) -> None:
        from main import main

        external = self.root / "external-profile"
        external.mkdir()
        self._apply(self._official("previous", "old-mod"), profile=external)
        self._native()
        self._official()
        _write(self.profile, _SAVE, _save_bytes(10, b"offline fixture"))
        game_before, external_before = _files(self.game), _files(external)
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
def interrupt(path, payload):
    if path == game / core.CONFIG_FILENAME:
        os._exit(87)
    write(path, payload)

with (
    patch.object(core, "KNOWN_STOCK_BUILDS", {sys.argv[6]: (sys.argv[7], sys.argv[8])}),
    patch.object(core, "atomic_write", interrupt),
):
    core.deploy_to_steam(game, [packages["shared"], packages["offline-pack"]],
                         kit, data, kit, profile_dir=profile, backup_saves=False)
"""
        child = subprocess.run(
            [sys.executable, "-B", "-c", child_script, str(LOADER_DIR), str(self.game), str(self.profile),
             str(self.data), str(self.kit), self.exe_sha, _BUILD, _MANIFEST],
            capture_output=True, text=True, timeout=20,
        )
        self.assertEqual(child.returncode, 87, child.stderr)
        self.assertTrue(pending_deployment(self.data, self.game))
        self.assertEqual((self.game / _PAYLOAD).read_bytes(), b"game payload")
        self.assertEqual((self.profile / _PAYLOAD).read_bytes(), b"profile payload")

        command = ["--data", str(self.data), "recover-apply", "--game", str(self.game)]
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            self.assertEqual(main([*command, "--profile-dir", str(external)]), 1)
            self.assertTrue(pending_deployment(self.data, self.game))
            self.assertEqual(main([*command, "--profile-dir", str(external), "--profile-dir", str(self.profile)]), 0)
        self.assertFalse(pending_deployment(self.data, self.game))
        self.assertEqual(_files(self.game), game_before)
        self.assertEqual(_files(external), external_before)
