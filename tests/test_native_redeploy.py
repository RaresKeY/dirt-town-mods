"""File ownership during replacement of a deployed native package."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_win64_dll

import core
import dxilpatch
from verify import sha256_bytes


class TestNativeRedeploy(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        self.profile = self.root / "profile"
        self.deployed = self.game / "mods/example"
        self.game.mkdir()
        self.profile.mkdir()
        (self.game / "dirttown.exe").write_bytes(b"synthetic stock executable")
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.stock_sha = sha256_bytes(b"synthetic stock executable")
        stock = patch.object(core, "KNOWN_STOCK_BUILDS", {
            self.stock_sha: ("27290801", "stock-files-27290801.sha256"),
        })
        running = patch.object(core.saves, "is_dirt_town_running", return_value=False)
        self.addCleanup(stock.stop)
        self.addCleanup(running.stop)
        stock.start()
        running.start()

    def _import(
        self, version: str, dll: str, assets: dict[str, bytes] | None = None,
        *, shader_pack: dict[str, str] | None = None, shader_entries: dict[str, bytes] | None = None,
    ) -> core.ModPackage:
        assets = assets or {}
        manifest = {
            "schema": 2,
            "id": "example",
            "name": "Example",
            "version": version,
            "steam_app_id": "5275590",
            "steam_build_id": "27290801",
            "stock_exe_sha256": self.stock_sha,
            "assets": list(assets),
            "plugin": {"dll": dll, "abi_version": 1, "priority": 50},
        }
        if shader_pack:
            manifest["shader_pack"] = shader_pack
        archive = self.root / f"example-{version}.zip"
        with ZipFile(archive, "w") as package:
            package.writestr("mod.json", json.dumps(manifest))
            package.writestr(dll, make_synthetic_win64_dll(version.encode("ascii")))
            for name, content in (assets | (shader_entries or {})).items():
                package.writestr(name, content)
        return core.import_mod_zip(archive, self.data)

    def _apply(self, package: core.ModPackage) -> dict:
        return core.deploy_to_steam(
            self.game, [package], self.kit, self.data, LOADER_DIR,
            profile_dir=self.profile, verify_depot=False, backup_saves=False,
        )

    def test_prunes_retired_dll_and_assets_from_same_mod_id(self) -> None:
        self._apply(self._import("1.0.0", "old.dll", {
            "obsolete.bin": b"old root asset",
            "assets/retired/old.bin": b"old nested asset",
            "assets/kept.bin": b"current asset",
        }))

        new = self._import("2.0.0", "new.dll", {"assets/kept.bin": b"current asset"})
        self._apply(new)
        self.assertEqual((self.deployed / "mod.json").read_bytes(), (new.root_dir / "mod.json").read_bytes())
        self.assertEqual((self.deployed / "new.dll").read_bytes(), new.plugin_dll.read_bytes())
        self.assertEqual((self.deployed / "assets/kept.bin").read_bytes(), b"current asset")
        for path in ("old.dll", "obsolete.bin", "assets/retired"):
            self.assertFalse((self.deployed / path).exists(), path)

    def test_preserves_modified_and_untracked_files_when_package_retires_assets(self) -> None:
        self._apply(self._import("1.0.0", "example.dll", {
            "assets/modified.bin": b"package content",
            "assets/unverified.bin": b"legacy asset without ownership evidence",
            "assets/obsolete.bin": b"unchanged retired asset",
        }))
        (self.deployed / "assets/modified.bin").write_bytes(b"player edits")
        (self.deployed / "assets/added.bin").write_bytes(b"player file")
        receipt = self.game / core.STATE_FILENAME
        state = json.loads(receipt.read_text(encoding="utf-8"))
        del state["deployed_fingerprints"]["mods/example/assets/unverified.bin"]
        receipt.write_text(json.dumps(state), encoding="utf-8")

        result = self._apply(self._import("2.0.0", "example.dll"))
        self.assertEqual((self.deployed / "assets/modified.bin").read_bytes(), b"player edits")
        self.assertEqual((self.deployed / "assets/added.bin").read_bytes(), b"player file")
        self.assertTrue((self.deployed / "assets/unverified.bin").is_file())
        self.assertFalse((self.deployed / "assets/obsolete.bin").exists())
        self.assertTrue(any("assets/modified.bin" in warning for warning in result["warnings"]))

    def test_prunes_owned_shader_outputs_in_dropped_lanes_and_keeps_player_files(self) -> None:
        stock = b"DXBC" + bytes(64) + b"stock shader"
        replacement = b"DXBC" + bytes(64) + b"modded shader"
        delta = dxilpatch.build_dxil_patch(stock, replacement)
        (self.game / "shaders").mkdir()
        (self.game / "shaders/sample_fs.dxil").write_bytes(stock)
        old = self._import("1.0.0", "example.dll", shader_pack={
            "patches_dir": "patches", "clean_patches_dir": "patches_clean",
            "presets_dir": "presets", "mod_toml": "mod.toml",
        }, shader_entries={
            "patches/sample_fs.dxilpatch": delta,
            "patches_clean/sample_fs.dxilpatch": delta,
            "presets/old.toml": b"# obsolete preset\n",
            "mod.toml": b'id = "example"\n',
        })
        self._apply(old)
        self.assertEqual((self.deployed / "shaders/sample_fs.dxil").read_bytes(), replacement)
        self.assertEqual((self.deployed / "shaders_clean/sample_fs.dxil").read_bytes(), replacement)
        (self.deployed / "shaders_clean/player.dxil").write_bytes(b"player shader")
        (self.deployed / "presets/player.toml").write_bytes(b"# player preset\n")

        self._apply(self._import("2.0.0", "example.dll"))
        for path in ("mod.toml", "presets/old.toml", "shaders", "shaders_clean/sample_fs.dxil"):
            self.assertFalse((self.deployed / path).exists(), path)
        self.assertEqual((self.deployed / "shaders_clean/player.dxil").read_bytes(), b"player shader")
        self.assertEqual((self.deployed / "presets/player.toml").read_bytes(), b"# player preset\n")

    def test_failed_receipt_write_restores_removed_native_files(self) -> None:
        self._apply(self._import("1.0.0", "old.dll", {"assets/old/asset.bin": b"old asset"}))
        receipt = self.game / core.STATE_FILENAME
        prior = receipt.read_bytes()
        new = self._import("2.0.0", "new.dll")
        write = core.atomic_write

        def fail_receipt(path, data):
            if path == receipt:
                self.assertFalse((self.deployed / "assets/old/asset.bin").exists())
                raise OSError("interrupted deployment receipt write")
            write(path, data)

        with patch.object(core, "atomic_write", side_effect=fail_receipt):
            with self.assertRaisesRegex(OSError, "interrupted deployment receipt write"):
                self._apply(new)
        self.assertEqual(receipt.read_bytes(), prior)
        self.assertTrue((self.deployed / "old.dll").is_file())
        self.assertEqual((self.deployed / "assets/old/asset.bin").read_bytes(), b"old asset")
        self.assertFalse((self.deployed / "new.dll").exists())
