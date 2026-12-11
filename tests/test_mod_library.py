"""Regression tests for removing and restoring desktop library packages."""

from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import library


class TestModLibrary(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.kit = self.root / "kit"
        self.data = self.root / "loader-data"
        self.game = self.root / "Dirt Town"
        self.profile = self.root / "profile"
        self.stock = b"synthetic stock executable"
        self.stock_sha = core.sha256_bytes(self.stock)

    def _package(
        self, location, mod_id, version="1.0.0", *, dirname=None, requires=(), recommended=(),
    ):
        path = location / "mods" / (dirname or mod_id)
        path.mkdir(parents=True)
        manifest = {
            "schema": 2,
            "id": mod_id,
            "name": mod_id.replace("-", " ").title(),
            "version": version,
            "steam_app_id": core.steam.APP_ID,
            "steam_build_id": core.BUILD_ID,
            "stock_exe_sha256": self.stock_sha,
            "plugin": {"dll": "plugin.dll", "abi_version": core.HOST_ABI_VERSION},
            "requires": list(requires),
            "recommended": list(recommended),
        }
        (path / "mod.json").write_text(json.dumps(manifest), encoding="utf-8")
        (path / "plugin.dll").write_bytes(make_synthetic_win64_dll(version.encode("ascii")))
        (path / "notes.txt").write_text(version, encoding="utf-8")
        return path

    def _archived(self):
        return library.list_archived(self.kit, self.data)

    def _archive(self, mod_id):
        library.archive_mod(self.kit, self.data, mod_id)

    def _restore(self, archived, *, replace=False):
        return library.restore_archived(self.kit, self.data, archived, replace=replace)

    def test_bundled_and_imported_only_restore_to_original_location(self):
        for location, mod_id in ((self.kit, "bundled"), (self.data, "imported")):
            with self.subTest(mod_id=mod_id):
                original = self._package(location, mod_id, dirname=f"{mod_id}-folder")
                self._archive(mod_id)
                self.assertFalse(original.exists())
                self.assertNotIn(mod_id, {mod.id for mod in core.discover_mods(self.kit, self.data)})
                archived, = self._archived()
                self.assertEqual(archived.mod.id, mod_id)
                self.assertTrue(archived.mod.root_dir.is_relative_to(location / "archived-mods"))
                self.assertEqual((archived.mod.root_dir / "notes.txt").read_text(encoding="utf-8"), "1.0.0")

                restored = self._restore(archived)
                self.assertEqual(restored.root_dir, original)
                self.assertEqual(restored.version, "1.0.0")
                visible = {mod.id: mod for mod in core.discover_mods(self.kit, self.data)}
                self.assertEqual(visible[mod_id], restored)
                self.assertFalse(self._archived())

    def test_archive_moves_all_matching_copies_and_retains_alternates(self):
        bundled = self._package(self.kit, "sample", "1.0.0")
        imported = self._package(self.data, "sample", "2.0.0")
        alternate = self._package(self.data, "sample", "3.0.0", dirname="older-copy")
        unaffected = self._package(self.data, "unrelated")

        self._archive("sample")

        for original in (bundled, imported, alternate):
            self.assertFalse(original.exists())
        self.assertTrue(unaffected.is_dir())
        self.assertEqual([mod.id for mod in core.discover_mods(self.kit, self.data)], ["unrelated"])
        archived = {entry.mod.version: entry for entry in self._archived()}
        self.assertEqual(set(archived), {"1.0.0", "2.0.0", "3.0.0"})
        self.assertEqual(len({entry.label for entry in archived.values()}), 3)

        restored = self._restore(archived["1.0.0"])
        self.assertEqual(restored.root_dir, bundled)
        self.assertEqual({entry.mod.version for entry in self._archived()}, {"2.0.0", "3.0.0"})

        restored = self._restore(archived["3.0.0"], replace=True)
        self.assertEqual(restored.root_dir, alternate)
        self.assertFalse(bundled.exists())
        self.assertEqual({entry.mod.version for entry in self._archived()}, {"1.0.0", "2.0.0"})

    def test_reimport_requires_choice_and_keeps_both_versions_recoverable(self):
        original = self._package(self.data, "sample")
        self._archive("sample")
        archived, = self._archived()
        reimport_zip = self.root / "sample.zip"
        reimport_bytes = make_synthetic_plugin_zip(
            reimport_zip, "sample", "Sample", "plugin.dll", self.stock_sha,
        )
        reimported = core.import_mod_zip(reimport_zip, self.data)
        self.assertEqual(reimported.root_dir, original)
        self.assertNotEqual(reimported.version, archived.mod.version)

        with self.assertRaises(ValueError):
            self._restore(archived)
        self.assertEqual((original / "plugin.dll").read_bytes(), reimport_bytes)
        self.assertEqual(self._archived(), [archived])

        restored = self._restore(archived, replace=True)
        self.assertEqual(restored.version, "1.0.0")
        displaced, = self._archived()
        self.assertEqual(displaced.mod.version, reimported.version)
        self.assertEqual((displaced.mod.root_dir / "plugin.dll").read_bytes(), reimport_bytes)
        self.assertEqual(core.discover_mods(self.kit, self.data), [restored])

    def test_removal_reports_required_dependencies_and_preserves_profiles(self):
        self._package(self.kit, "base")
        self._package(self.data, "intermediate", requires=("base",))
        self._package(self.data, "dependent", requires=("intermediate",))
        self._package(self.data, "optional", recommended=("base",))
        enabled = {"base", "intermediate", "dependent", "optional"}
        core.save_profile(self.data, "Full", sorted(enabled))
        core.save_profile(self.data, "Optional", ["optional"])
        before = (self.data / core.PROFILES_FILENAME).read_bytes()

        impact = library.inspect_removal(self.kit, self.data, "base", enabled, None)

        self.assertEqual(set(impact.affected_profiles), {"Full"})
        self.assertEqual({mod.id for mod in impact.enabled_dependents}, {"intermediate", "dependent"})
        self.assertFalse(impact.is_deployed)
        message = library.removal_message("Base", impact)
        for name in ("Full", "Intermediate", "Dependent"):
            self.assertIn(name, message)

        self._archive("base")
        self.assertEqual((self.data / core.PROFILES_FILENAME).read_bytes(), before)
        valid, _notes = core.reconcile_mod_selection(core.discover_mods(self.kit, self.data), enabled)
        self.assertEqual(valid, {"optional"})

    def test_archive_and_apply_remove_only_loader_managed_game_copy(self):
        self.game.mkdir()
        (self.game / "dirttown.exe").write_bytes(self.stock)
        self.profile.mkdir()
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime" / "version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
        manual_file = self.game / "mods" / "manual" / "keep.txt"
        manual_file.parent.mkdir(parents=True)
        manual_file.write_text("manual installation", encoding="utf-8")
        original = self._package(self.data, "sample")
        selected = core.discover_mods(self.kit, self.data)

        with patch.object(core, "STOCK_EXE_SHA256", self.stock_sha):
            core.deploy_to_steam(
                self.game, selected, self.kit, self.data, LOADER_DIR,
                verify_depot=False, profile_dir=self.profile, backup_saves=False,
            )
            installed = self.game / "mods" / "sample" / "plugin.dll"
            self.assertEqual(installed.read_bytes(), (original / "plugin.dll").read_bytes())
            receipt = self.game / core.STATE_FILENAME
            before = receipt.read_bytes()
            impact = library.inspect_removal(self.kit, self.data, "sample", {"sample"}, self.game)
            self.assertTrue(impact.is_deployed)
            self.assertIn("Apply to Steam", library.removal_message("Sample", impact))

            self._archive("sample")
            self.assertTrue(installed.is_file())
            self.assertEqual(receipt.read_bytes(), before)
            self.assertEqual(manual_file.read_text(encoding="utf-8"), "manual installation")
            core.deploy_to_steam(
                self.game, core.discover_mods(self.kit, self.data), self.kit, self.data, LOADER_DIR,
                verify_depot=False, profile_dir=self.profile, backup_saves=False,
            )

        self.assertFalse(installed.exists())
        self.assertEqual(manual_file.read_text(encoding="utf-8"), "manual installation")
        self.assertEqual((self.game / "dirttown.exe").read_bytes(), self.stock)
        self.assertEqual(len(self._archived()), 1)

    def test_disabled_but_managed_game_copy_still_reports_deployed(self):
        self._package(self.kit, "sample")
        self.game.mkdir()
        receipt = self.game / core.STATE_FILENAME
        receipt.write_text(json.dumps({"managed_mods": ["sample"], "enabled_mods": []}), encoding="utf-8")

        impact = library.inspect_removal(self.kit, self.data, "sample", set(), self.game)

        self.assertTrue(impact.is_deployed)
        self.assertIn("Apply to Steam", library.removal_message("Sample", impact))

    def test_archive_rolls_back_if_a_later_package_move_fails(self):
        bundled = self._package(self.kit, "sample", "1.0.0")
        imported = self._package(self.data, "sample", "2.0.0")
        moved = []
        rename = Path.rename

        def fail_second_forward_move(source, destination):
            if source in (bundled, imported):
                if moved:
                    raise PermissionError("simulated package move failure")
                moved.append(source)
            return rename(source, destination)

        with patch.object(Path, "rename", fail_second_forward_move):
            with self.assertRaises((OSError, ValueError)):
                self._archive("sample")

        self.assertEqual(len(moved), 1)
        self.assertEqual((bundled / "notes.txt").read_text(encoding="utf-8"), "1.0.0")
        self.assertEqual((imported / "notes.txt").read_text(encoding="utf-8"), "2.0.0")
        self.assertFalse(self._archived())

    def test_failed_restore_rolls_back_replacement(self):
        original = self._package(self.kit, "sample", "1.0.0")
        self._archive("sample")
        archived, = self._archived()
        replacement = self._package(self.data, "sample", "2.0.0")
        moved = []
        rename = Path.rename

        def fail_restore(source, destination):
            if source == replacement:
                moved.append(source)
            if source == archived.mod.root_dir:
                raise PermissionError("simulated restore failure")
            return rename(source, destination)

        with patch.object(Path, "rename", fail_restore):
            with self.assertRaises((OSError, ValueError)):
                self._restore(archived, replace=True)

        self.assertEqual(moved, [replacement])
        self.assertFalse(original.exists())
        self.assertEqual((replacement / "notes.txt").read_text(encoding="utf-8"), "2.0.0")
        self.assertEqual(self._archived(), [archived])

    def test_restore_never_overwrites_different_package_at_original_path(self):
        path = self._package(self.data, "sample", dirname="occupied")
        self._archive("sample")
        archived, = self._archived()
        self._package(self.data, "different", "2.0.0", dirname="occupied")

        with self.assertRaises((OSError, ValueError)):
            self._restore(archived, replace=True)

        self.assertEqual((path / "notes.txt").read_text(encoding="utf-8"), "2.0.0")
        self.assertEqual(core.load_mod_manifest(path).id, "different")
        self.assertEqual(self._archived(), [archived])
