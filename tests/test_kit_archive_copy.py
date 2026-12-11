"""Check that kit-local archive history survives an upgrade to a new kit."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from test_loader import LOADER_DIR, core

import library
from revisions import package_tree_sha256


class KitArchiveCopyTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.old = self.root / "Previous Kit"
        self.kit = self.root / "Current Kit"
        self.data = self.root / "Loader Data"

    def _map(self, root: Path, version: str, payload: bytes) -> Path:
        with tempfile.TemporaryDirectory(dir=self.root) as scratch:
            path = Path(scratch) / "fixture.zip"
            with ZipFile(path, "w") as fixture:
                fixture.writestr("mod.toml", f'id = "fixture"\nname = "Fixture"\nversion = "{version}"\n')
                fixture.writestr("override/sites/quarry.toml", payload)
            package = core.import_mod_zip(path, root).root_dir
        return package

    def _archived(self, group: str, payload: bytes = b"value = 1\n") -> Path:
        package = self._map(self.old, "1.0", payload)
        target = self.old / "archived-mods" / group / "fixture"
        target.parent.mkdir(parents=True)
        return package.rename(target)

    def _copy(self) -> library.ArchiveCopyResult:
        return library.copy_archives_from_kit(self.old, self.data)

    def _cli(self, *args: str) -> str:
        result = subprocess.run(
            [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(self.kit),
             "--data", str(self.data), *args],
            check=True, capture_output=True, text=True, encoding="utf-8",
            env={**os.environ, "PYTHONIOENCODING": "utf-8"},
        )
        return result.stdout

    def test_cli_reuses_data_and_copies_history_without_changing_selection(self) -> None:
        source = self._archived("20251101-first")
        original = package_tree_sha256(source)
        current = self._map(self.kit, "2.0", b"value = 2\n")
        self._cli("profile", "save", "Existing Loadout", "--mod", "fixture")
        retained = self._cli("profile", "retain", "fixture").strip()
        self._cli("profile", "pin", "Existing Loadout", "fixture", retained)
        profile = self.data / "profiles.json"
        before = profile.read_bytes()

        self.assertIn("1 copied, 0 already present", self._cli("carry-archives", str(self.old)))
        self.assertIn("0 copied, 1 already present", self._cli("carry-archives", str(self.old)))
        archived, = library.list_archived(self.kit, self.data)
        self.assertEqual(archived.source, "Previous Kit")
        self.assertEqual(package_tree_sha256(archived.mod.root_dir), original)
        self.assertEqual(package_tree_sha256(source), original)
        self.assertEqual(core.discover_mods(self.kit, self.data)[0].root_dir, current)
        self.assertEqual(profile.read_bytes(), before)
        self.assertIn(retained, self._cli("profile", "revisions", "fixture"))

        restored = library.restore_archived(self.kit, self.data, archived, replace=True)
        self.assertEqual(restored.root_dir, self.data / "mods" / "fixture")
        self.assertEqual(package_tree_sha256(restored.root_dir), original)
        self.assertEqual(package_tree_sha256(source), original)

    def test_deduplicates_older_identical_copies_but_keeps_distinct_edits(self) -> None:
        self._archived("first")
        self._archived("duplicate")
        changed = self._archived("same-version-edit", b"value = 9\n")
        self._map(self.data, "1.0", b"value = 1\n")
        library.archive_mod(self.kit, self.data, "fixture")

        self.assertEqual(self._copy(), library.ArchiveCopyResult(1, 2))
        self.assertEqual(self._copy(), library.ArchiveCopyResult(0, 3))
        archived = library.list_archived(self.kit, self.data)
        self.assertEqual(len(archived), 2)
        copied = next(item for item in archived if item.source == "Previous Kit")
        self.assertEqual(package_tree_sha256(copied.mod.root_dir), package_tree_sha256(changed))

    def test_can_carry_after_restoring_the_previous_copy(self) -> None:
        first = self._archived("first")
        first_digest = package_tree_sha256(first)
        self.assertEqual(self._copy(), library.ArchiveCopyResult(1, 0))
        archived, = library.list_archived(self.kit, self.data)
        restored = library.restore_archived(self.kit, self.data, archived)
        self.assertEqual(library.list_archived(self.kit, self.data), [])

        second = self._archived("second", b"value = 2\n")
        second_digest = package_tree_sha256(second)
        self.assertEqual(self._copy(), library.ArchiveCopyResult(2, 0))
        self.assertEqual(self._copy(), library.ArchiveCopyResult(0, 2))
        copies = library.list_archived(self.kit, self.data)
        self.assertCountEqual(
            [(entry.source, package_tree_sha256(entry.mod.root_dir)) for entry in copies],
            [("Previous Kit", first_digest), ("Previous Kit", second_digest)],
        )
        self.assertEqual(package_tree_sha256(restored.root_dir), first_digest)
        self.assertEqual(package_tree_sha256(first), first_digest)
        self.assertEqual(package_tree_sha256(second), second_digest)

    def test_preserves_other_files_in_an_occupied_copy_group(self) -> None:
        self._archived("first")
        self.assertEqual(self._copy(), library.ArchiveCopyResult(1, 0))
        archived, = library.list_archived(self.kit, self.data)
        note = archived.mod.root_dir.parent / "player.txt"
        note.write_bytes(b"keep these notes")
        library.restore_archived(self.kit, self.data, archived)

        self.assertEqual(self._copy(), library.ArchiveCopyResult(1, 0))
        self.assertEqual(self._copy(), library.ArchiveCopyResult(0, 1))
        copied, = library.list_archived(self.kit, self.data)
        self.assertNotEqual(copied.mod.root_dir.parent, note.parent)
        self.assertEqual(note.read_bytes(), b"keep these notes")

    def test_failed_second_promotion_rolls_back_the_batch(self) -> None:
        self._archived("first")
        self._archived("second", b"value = 2\n")
        rename = Path.rename
        promoted = []

        def fail_second(source: Path, target: Path):
            if target.name.startswith("kit-copy-"):
                promoted.append(target)
                if len(promoted) == 2:
                    raise OSError("simulated write failure")
            return rename(source, target)

        with patch.object(Path, "rename", fail_second):
            with self.assertRaisesRegex(OSError, "simulated write failure"):
                self._copy()
        self.assertEqual(library.list_archived(self.kit, self.data), [])
        self.assertEqual(self._copy(), library.ArchiveCopyResult(2, 0))

    def test_refuses_linked_source_content(self) -> None:
        source = self._archived("first")
        outside = self.root / "outside.txt"
        outside.write_bytes(b"outside the archive")
        try:
            (source / "linked.txt").symlink_to(outside)
        except OSError:
            self.skipTest("symlinks unavailable")
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            self._copy()
        self.assertEqual(outside.read_bytes(), b"outside the archive")
        self.assertEqual(library.list_archived(self.kit, self.data), [])
