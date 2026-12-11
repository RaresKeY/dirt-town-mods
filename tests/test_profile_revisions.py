from contextlib import redirect_stderr, redirect_stdout
from dataclasses import replace
from io import StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import library
import main
import packs
import revisions


class TestProfileRevisions(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.game.mkdir()
        self.exe = self.game / "dirttown.exe"
        self.exe.write_bytes(b"public game")
        self.public = core.sha256_file(self.exe)
        self.staging = core.sha256_bytes(b"staging game")
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.enterContext(patch.object(core, "KNOWN_STOCK_BUILDS", {
            self.public: ("27184849", "public-stock.sha256"),
            self.staging: ("27290801", "staging-stock.sha256"),
        }))

    def _import(self, filename, sha, *, name="vehicle", both=False):
        archive = self.root / f"{name}.zip"
        make_synthetic_plugin_zip(archive, name, name, filename, sha)
        package = core.import_mod_zip(archive, self.data)
        if both:
            manifest = package.root_dir / "mod.json"
            parsed = json.loads(manifest.read_text(encoding="utf-8"))
            parsed["supported_exe_sha256"] = [self.staging]
            manifest.write_text(json.dumps(parsed), encoding="utf-8")
            package = core.load_mod_manifest(package.root_dir)
        return package

    def _cli(self, *args, status=0):
        result = StringIO()
        with redirect_stdout(result), redirect_stderr(result):
            code = main.main(["--kit", str(self.kit), "--data", str(self.data), *args])
        self.assertEqual(code, status, result.getvalue())
        return result.getvalue().strip()

    def _resolve(self, name):
        profile = core.load_profiles(self.data)[name]
        mods = core.discover_mods(self.kit, self.data)
        return core.resolve_profile_revisions(mods, profile, self.data, self.game, LOADER_DIR)

    def test_cli_pins_and_deploys_exact_revisions_by_build(self):
        older = self._import("public-vehicle.dll", self.public)
        older_bytes = older.plugin_dll.read_bytes()
        newer = self._import("staging-vehicle.dll", self.staging)
        newer_bytes = newer.plugin_dll.read_bytes()
        archived, = library.list_archived(self.kit, self.data)
        self.assertIn(str(archived.mod.root_dir), self._cli("profile", "revisions", "vehicle"))
        old_pin = self._cli("profile", "retain", "vehicle", "--archive", str(archived.mod.root_dir))
        new_pin = self._cli("profile", "retain", "vehicle")
        self.assertNotEqual(old_pin, new_pin)
        self._cli("profile", "save", "Fleet", "--mod", "vehicle")
        self._cli("profile", "pin", "Fleet", "vehicle", old_pin)
        self._cli("profile", "pin", "Fleet", "vehicle", new_pin, "--build", "27290801")
        self._cli("profile", "save", "Fleet", "--mod", "vehicle")

        self._cli("profile", "load", "Fleet", "--game", str(self.game), "--skip-depot-verify")
        directory = self.game / "mods/vehicle"
        self.assertEqual((directory / "public-vehicle.dll").read_bytes(), older_bytes)
        receipt = self.game / core.STATE_FILENAME
        self.assertEqual(json.loads(receipt.read_text())["mod_revisions"], {"vehicle": old_pin})
        output = self.root / "fleet.dtpreset.json"
        self._cli("pack", "export", "--profile", "Fleet", "--game", str(self.game), "--mode", "preset",
                  "--out", str(output))
        encoded = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(encoded["mods"][0]["content_sha256"], packs.compute_mod_content_sha256(archived.mod.root_dir))

        self.exe.write_bytes(b"staging game")
        self._cli("profile", "load", "Fleet", "--game", str(self.game), "--skip-depot-verify")
        self.assertEqual((directory / "staging-vehicle.dll").read_bytes(), newer_bytes)
        self.assertFalse((directory / "public-vehicle.dll").exists())
        self.assertEqual(json.loads(receipt.read_text())["mod_revisions"], {"vehicle": new_pin})
        self._cli("profile", "unpin", "Fleet", "vehicle", "--build", "27290801")
        self.assertIn("does not support", self._cli("profile", "load", "Fleet", "--game", str(self.game),
                                                     "--skip-depot-verify", status=1))

    def test_changed_game_and_tampered_package_fail_before_writes(self):
        package = self._import("vehicle.dll", self.public)
        digest = revisions.retain_revision(self.data, package)
        core.save_profile(self.data, "Fleet", [package.id], revision_pins={package.id: {
            "builds": {"27184849": digest},
        }})
        self.exe.write_bytes(b"staging game")
        resolved, expected = self._resolve("Fleet")
        self.assertIsNone(resolved[0].revision_sha256)
        self.assertEqual(expected, self.staging)
        self.exe.write_bytes(b"public game")
        with self.assertRaisesRegex(ValueError, "changed since the profile was resolved"):
            self._apply(resolved, expected)
        self.assertFalse((self.game / core.STATE_FILENAME).exists())

        resolved, expected = self._resolve("Fleet")
        (resolved[0].root_dir / "vehicle.dll").write_bytes(b"modified retained bytes")
        with self.assertRaisesRegex(ValueError, "Cannot use pinned revision"):
            self._apply(resolved, expected)
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        with self.assertRaisesRegex(ValueError, "Cannot use pinned revision"):
            self._resolve("Fleet")

    def test_recovery_keeps_the_recorded_package_even_if_the_active_copy_is_different(self):
        package = self._import("retained.dll", self.public, both=True)
        digest = revisions.retain_revision(self.data, package)
        retained = replace(revisions.load_revision(self.data, package.id, digest), revision_sha256=digest)
        self._apply([retained], self.public)
        recent = self._import("recent.dll", self.public, name="recent")
        self._apply([retained, recent], self.public)
        active = self._import("active.dll", self.public)
        self.exe.write_bytes(b"staging game")
        plan = core.inspect_loadout_recovery(self.game, [active, recent], LOADER_DIR, data_dir=self.data)
        self.assertEqual(plan.safe_ids, (package.id,))
        self.assertEqual(plan.revision_pins, ((package.id, digest),))

        retained_dll = retained.root_dir / "retained.dll"
        original = retained_dll.read_bytes()
        retained_dll.write_bytes(b"modified retained bytes")
        blocked = core.inspect_loadout_recovery(self.game, [active, recent], LOADER_DIR, data_dir=self.data)
        self.assertEqual(blocked.safe_ids, ())
        self.assertIn("Pinned revision unavailable", core.format_loadout_recovery(blocked))

        retained_dll.write_bytes(original)
        self._cli("apply", "--without-recent", "--game", str(self.game), "--skip-depot-verify", "--no-save-backup")
        receipt = json.loads((self.game / core.STATE_FILENAME).read_text(encoding="utf-8"))
        self.assertEqual(receipt["mod_revisions"], {package.id: digest})
        self.assertEqual((self.game / "mods/vehicle/retained.dll").read_bytes(), original)
        self.assertFalse((self.game / "mods/recent").exists())

    def _apply(self, mods, expected):
        return core.deploy_to_steam(self.game, mods, self.kit, self.data, LOADER_DIR, verify_depot=False,
                                    backup_saves=False, expected_profile_exe_sha256=expected)
