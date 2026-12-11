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
import packs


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

    def test_restore_approval_rejects_same_version_edit_to_archived_package(self):
        self._package(self.data, "sample")
        self._archive("sample")
        archived, = self._archived()
        current_path = self._package(self.data, "sample", "2.0.0")
        current, approval = library.preview_archive_restore(self.kit, self.data, archived)
        self.assertEqual(current.root_dir, current_path)
        edited = archived.mod.root_dir / "notes.txt"
        edited.write_bytes(b"changed after review")

        with self.assertRaisesRegex(ValueError, "archive or library copies changed"):
            library.restore_archived(
                self.kit, self.data, archived, replace=True, expected_replacement=approval,
            )
        self.assertEqual((current_path / "notes.txt").read_bytes(), b"2.0.0")
        self.assertEqual(edited.read_bytes(), b"changed after review")
        self.assertEqual(self._archived(), [archived])

        _, fresh_approval = library.preview_archive_restore(self.kit, self.data, archived)
        restored = library.restore_archived(
            self.kit, self.data, archived, replace=True, expected_replacement=fresh_approval,
        )
        self.assertEqual((restored.root_dir / "notes.txt").read_bytes(), b"changed after review")

    def test_restore_approval_covers_every_displaced_copy(self):
        self._package(self.data, "sample")
        self._archive("sample")
        archived, = self._archived()
        bundled = self._package(self.kit, "sample")
        imported = self._package(self.data, "sample", "2.0.0")
        current, approval = library.preview_archive_restore(self.kit, self.data, archived)
        self.assertEqual(current.root_dir, imported)
        (bundled / "notes.txt").write_bytes(b"bundled copy changed after review")
        with self.assertRaisesRegex(ValueError, "archive or library copies changed"):
            library.restore_archived(
                self.kit, self.data, archived, replace=True, expected_replacement=approval,
            )

        _, fresh_approval = library.preview_archive_restore(self.kit, self.data, archived)
        alternate = self._package(self.data, "sample", "3.0.0", dirname="alternate")
        with self.assertRaisesRegex(ValueError, "archive or library copies changed"):
            library.restore_archived(
                self.kit, self.data, archived, replace=True, expected_replacement=fresh_approval,
            )
        self.assertEqual((bundled / "notes.txt").read_bytes(), b"bundled copy changed after review")
        self.assertEqual((imported / "notes.txt").read_bytes(), b"2.0.0")
        self.assertEqual((alternate / "notes.txt").read_bytes(), b"3.0.0")
        self.assertEqual(self._archived(), [archived])

    def test_import_preserves_same_version_with_user_edits(self):
        original = self._package(self.data, "sample", "0.2.0")
        settings = original / "settings.toml"
        original_settings = b"volume = 0.25\r\n"
        settings.write_bytes(original_settings)
        source = self.root / "sample.zip"
        imported_bytes = make_synthetic_plugin_zip(source, "sample", "Sample", "plugin.dll", self.stock_sha)

        imported = core.import_mod_zip(source, self.data)

        self.assertEqual(imported.root_dir, original)
        self.assertEqual((original / "plugin.dll").read_bytes(), imported_bytes)
        self.assertFalse(settings.exists())
        archived, = self._archived()
        self.assertEqual(archived.mod.version, imported.version)
        self.assertEqual((archived.mod.root_dir / settings.name).read_bytes(), original_settings)
        self.assertEqual(core.discover_mods(self.kit, self.data), [imported])

        restored = self._restore(archived, replace=True)
        self.assertEqual(restored.root_dir, original)
        self.assertEqual(settings.read_bytes(), original_settings)
        self.assertNotEqual((original / "plugin.dll").read_bytes(), imported_bytes)

    def test_pack_replacement_archives_old_import(self):
        original = self._package(self.data, "sample")
        (original / "settings.toml").write_bytes(b"volume = 0.25\n")
        sender = self.root / "sender"
        updated = self._package(sender, "sample", "2.0.0")
        source = self.root / "sample.dtpack.zip"
        packs.export_pack_zip(source, "Sample", [core.load_mod_manifest(updated)], ["sample"])

        result = packs.apply_pack_import(source, self.kit, self.data, overwrite_existing=True)

        imported, = result.imported_mods
        self.assertEqual((imported.root_dir, imported.version), (original, "2.0.0"))
        archived, = self._archived()
        self.assertEqual(archived.mod.version, "1.0.0")
        self.assertEqual((archived.mod.root_dir / "settings.toml").read_bytes(), b"volume = 0.25\n")

    def test_foreign_dll_replacement_archives_old_import(self):
        self.game.mkdir()
        source = self.game / "winmm.dll"
        old_dll = make_synthetic_win64_dll(b"FOREIGN-OLD")
        source.write_bytes(old_dll)
        original = core.import_foreign_dll_from_game(self.game, self.data, source.name)
        (original.root_dir / "settings.ini").write_bytes(b"[User]\nenabled=1\n")
        new_dll = make_synthetic_win64_dll(b"FOREIGN-NEW")
        source.write_bytes(new_dll)

        imported = core.import_foreign_dll_from_game(self.game, self.data, source.name)

        self.assertEqual(imported.root_dir, original.root_dir)
        self.assertEqual((imported.root_dir / source.name).read_bytes(), new_dll)
        archived, = self._archived()
        self.assertEqual((archived.mod.root_dir / source.name).read_bytes(), old_dll)
        self.assertEqual((archived.mod.root_dir / "settings.ini").read_bytes(), b"[User]\nenabled=1\n")

    def test_import_rolls_back_when_move_or_final_validation_fails(self):
        rename = Path.rename
        load = core.load_mod_manifest
        for mod_id, fail_move in (("failed-move", True), ("failed-validation", False)):
            with self.subTest(mod_id=mod_id):
                original = self._package(self.data, mod_id)
                old_dll = (original / "plugin.dll").read_bytes()
                source = self.root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(source, mod_id, "Sample", "plugin.dll", self.stock_sha)

                def attempt_rename(path, target):
                    if fail_move and target == original and path.name == "pkg":
                        raise OSError("cannot move staged package")
                    return rename(path, target)

                def attempt_load(path):
                    if not fail_move and path == original:
                        raise ValueError("cannot load installed package")
                    return load(path)

                with patch.object(Path, "rename", attempt_rename), patch.object(core, "load_mod_manifest", attempt_load):
                    with self.assertRaisesRegex((OSError, ValueError), r"cannot (move|load)"):
                        core.import_mod_zip(source, self.data)

                self.assertEqual((original / "plugin.dll").read_bytes(), old_dll)
                self.assertEqual((original / "notes.txt").read_bytes(), b"1.0.0")
                self.assertFalse(self._archived())

    def test_failed_import_reports_archive_when_rollback_fails(self):
        original = self._package(self.data, "sample")
        source = self.root / "sample.zip"
        make_synthetic_plugin_zip(source, "sample", "Sample", "plugin.dll", self.stock_sha)
        rename = Path.rename

        def fail_move(path, target):
            if target == original:
                raise PermissionError("cannot move to active path")
            return rename(path, target)

        with patch.object(Path, "rename", fail_move):
            with self.assertRaisesRegex(ValueError, "Some copies still need recovery from:") as failed:
                core.import_mod_zip(source, self.data)

        archived, = self._archived()
        self.assertFalse(original.exists())
        self.assertIn(str(archived.mod.root_dir), str(failed.exception))
        self.assertEqual(self._restore(archived).root_dir, original)

    def test_import_does_not_archive_through_a_link(self):
        original = self._package(self.data, "sample")
        outside = self.root / "outside"
        outside.mkdir()
        try:
            (self.data / "archived-mods").symlink_to(outside, target_is_directory=True)
        except (NotImplementedError, OSError):
            self.skipTest("directory symlinks are unavailable")
        source = self.root / "sample.zip"
        make_synthetic_plugin_zip(source, "sample", "Sample", "plugin.dll", self.stock_sha)

        with self.assertRaisesRegex(ValueError, "Archive directory must be a local folder"):
            core.import_mod_zip(source, self.data)

        self.assertEqual((original / "notes.txt").read_bytes(), b"1.0.0")
        self.assertFalse(list(outside.iterdir()))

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
