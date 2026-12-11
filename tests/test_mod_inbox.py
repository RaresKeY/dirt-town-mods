"""Filesystem integration tests for the explicit Mod Inbox."""

from pathlib import Path
import os
import tempfile
import unittest
from unittest.mock import Mock, patch
from zipfile import ZipFile

from tests.test_loader import make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import library
from verify import sha256_bytes


class ModInboxTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.kit = self.root / "kit"
        self.data = self.root / "data"
        self.inbox = library.mod_inbox_path(self.data)

    def _open_inbox(self) -> None:
        library.list_inbox_entries(self.data, create=True)

    def _mod_zip(self, filename: str, *, priority: int = 50) -> Path:
        self._open_inbox()
        path = self.inbox / filename
        make_synthetic_plugin_zip(path, "sample", "Sample", "sample.dll", "a" * 64, priority=priority)
        return path

    def _import(
        self, name: str, *, confirm=None, replace_existing: bool = False,
        expected_replacement: library.InboxReplacementToken | None = None,
    ) -> library.InboxImportResult:
        return library.import_inbox_entry(
            self.kit, self.data, name, confirm_dlls=confirm if confirm is not None else lambda *_: True,
            replace_existing=replace_existing, expected_replacement=expected_replacement,
        )

    def test_listing_never_creates_a_missing_inbox_and_only_lists_top_level_inputs(self) -> None:
        self.assertEqual(self.inbox, self.data / "inbox")
        self.assertEqual(library.list_inbox_entries(self.data), ())
        self.assertFalse(self.data.exists())
        self._open_inbox()
        self.assertTrue(self.inbox.is_dir())
        folder = self.inbox / "Extracted Folder"
        folder.mkdir()
        for name in ("mod.ZIP", "other.7z", "test.RAR", "addon.dll", "download.partial", "profile.dtpreset.json",
                     "collection.dtpack.zip", ".hidden.zip"):
            (self.inbox / name).write_bytes(b"source")
        (folder / "nested.zip").write_bytes(b"not a separate entry")
        self.assertEqual(
            tuple(path.name for path in library.list_inbox_entries(self.data)),
            ("addon.dll", "Extracted Folder", "mod.ZIP", "other.7z", "test.RAR"),
        )
        self.assertFalse((self.data / "mods").exists())
        self.assertFalse((self.data / "loader.lock").exists())
        with self.assertRaises(ValueError):
            self._import("../download.zip")

    def test_zip_and_extracted_copy_do_not_replace_an_exact_active_package(self) -> None:
        original = self._mod_zip("sample.zip")
        archive_bytes = original.read_bytes()
        first = self._import(original.name)
        self.assertEqual(first.status, "imported")
        active = first.package.root_dir
        manifest_time = (active / "mod.json").stat().st_mtime_ns
        folder = self.inbox / "sample-copy"
        with ZipFile(original) as archive:
            archive.extractall(folder / "mods" / "sample")
        self.assertEqual(self._import(original.name).package, first.package)
        self.assertEqual(self._import(original.name).status, "unchanged")
        self.assertEqual(self._import(folder.name).status, "unchanged")
        self.assertEqual((active / "mod.json").stat().st_mtime_ns, manifest_time)
        self.assertEqual(original.read_bytes(), archive_bytes)
        self.assertTrue((folder / "mods" / "sample" / "sample.dll").is_file())
        self.assertEqual(library.list_archived(self.kit, self.data), [])
        self.assertFalse((self.data / library.ARCHIVED_MODS_DIR_NAME).exists())
        self.assertFalse((self.data / "mod-revisions").exists())

    def test_atomically_moved_inbox_zip_uses_stable_file_identity(self) -> None:
        download = self._mod_zip("sample.zip.part")
        expected = download.read_bytes()
        ready = self.inbox / "sample.zip"
        os.replace(download, ready)

        self.assertEqual(self._import(ready.name).status, "imported")
        self.assertEqual(self._import(ready.name).status, "unchanged")
        self.assertEqual(ready.read_bytes(), expected)
        self.assertEqual(library.list_archived(self.kit, self.data), [])

    def test_identical_bundled_and_archived_packages_are_not_copied(self) -> None:
        source = self._mod_zip("sample.zip")
        bundled = self.kit / "mods" / "sample"
        with ZipFile(source) as archive:
            archive.extractall(bundled)
        current = self._import(source.name)
        self.assertEqual((current.status, current.package.root_dir), ("unchanged", bundled))
        self.assertFalse((self.data / "mods" / "sample").exists())

        library.archive_mod(self.kit, self.data, "sample")
        archived, = library.list_archived(self.kit, self.data)
        result = self._import(source.name, replace_existing=True)
        self.assertEqual((result.status, result.package.root_dir), ("archived", archived.mod.root_dir))
        self.assertEqual(library.list_archived(self.kit, self.data), [archived])
        self.assertFalse(bundled.exists())
        self.assertFalse((self.data / "mods" / "sample").exists())

    def test_same_version_with_different_bytes_requires_explicit_replacement(self) -> None:
        first = self._mod_zip("sample.zip")
        second = self._mod_zip("different.zip", priority=80)
        active = self._import(first.name).package
        prior_manifest = (active.root_dir / "mod.json").read_bytes()
        with self.assertRaises(library.InboxReplacementRequired) as raised:
            self._import(second.name)
        self.assertEqual(raised.exception.current.id, "sample")
        self.assertEqual(raised.exception.current.version, raised.exception.incoming.version)
        self.assertEqual((active.root_dir / "mod.json").read_bytes(), prior_manifest)
        self.assertEqual(library.list_archived(self.kit, self.data), [])

        result = self._import(second.name, replace_existing=True)
        self.assertEqual((result.status, result.package.default_priority), ("imported", 80))
        archived, = library.list_archived(self.kit, self.data)
        self.assertEqual((archived.mod.root_dir / "mod.json").read_bytes(), prior_manifest)
        self.assertEqual(self._import(first.name, replace_existing=True).status, "archived")
        self.assertEqual(self._import(second.name, replace_existing=True).status, "unchanged")
        self.assertEqual(library.list_archived(self.kit, self.data), [archived])
        self.assertTrue(first.is_file() and second.is_file())

    def test_full_tree_identity_and_approved_replacement_of_alternate_directory(self) -> None:
        source = self._mod_zip("sample.zip")
        canonical = self._import(source.name).package.root_dir
        alternate = canonical.with_name("z-renamed")
        canonical.rename(alternate)
        media = alternate / "media"
        media.mkdir()
        (media / "local.txt").write_bytes(b"player media")
        with self.assertRaises(library.InboxReplacementRequired):
            self._import(source.name)
        result = self._import(source.name, replace_existing=True)
        self.assertEqual((result.status, result.package.root_dir), ("imported", canonical))
        self.assertEqual(core.discover_mods(self.kit, self.data), [result.package])
        archived, = library.list_archived(self.kit, self.data)
        self.assertEqual((archived.mod.root_dir / "media" / "local.txt").read_bytes(), b"player media")
        self.assertFalse(alternate.exists())

    def test_failed_replacement_restores_previous_package(self) -> None:
        first = self._mod_zip("sample.zip")
        second = self._mod_zip("different.zip", priority=80)
        active = self._import(first.name).package
        previous = (active.root_dir / "mod.json").read_bytes()
        load_manifest = core.load_mod_manifest

        def fail_final_load(path):
            package = load_manifest(path)
            if path == active.root_dir and package.default_priority == 80:
                raise ValueError("injected final validation failure")
            return package

        with patch.object(core, "load_mod_manifest", side_effect=fail_final_load):
            with self.assertRaisesRegex(ValueError, "injected final validation failure"):
                self._import(second.name, replace_existing=True)
        self.assertEqual((active.root_dir / "mod.json").read_bytes(), previous)
        self.assertEqual(library.list_archived(self.kit, self.data), [])
        self.assertTrue(second.is_file())

    def test_replacement_approval_tracks_incoming_and_current_package(self) -> None:
        first = self._mod_zip("sample.zip")
        source = self._mod_zip("offered.zip", priority=80)
        active = self._import(first.name).package
        with self.assertRaises(library.InboxReplacementRequired) as offered:
            self._import(source.name)
        self._mod_zip(source.name, priority=90)
        with self.assertRaises(library.InboxReplacementRequired) as changed_source:
            self._import(source.name, expected_replacement=offered.exception.replacement_token)

        (active.root_dir / "local-notes.txt").write_bytes(b"recent library edit")
        with self.assertRaises(library.InboxReplacementRequired) as changed_current:
            self._import(source.name, expected_replacement=changed_source.exception.replacement_token)
        self.assertEqual(core.discover_mods(self.kit, self.data)[0].default_priority, 50)
        self.assertEqual(library.list_archived(self.kit, self.data), [])

        result = self._import(source.name, expected_replacement=changed_current.exception.replacement_token)
        self.assertEqual((result.status, result.package.default_priority), ("imported", 90))
        archived, = library.list_archived(self.kit, self.data)
        self.assertEqual((archived.mod.root_dir / "local-notes.txt").read_bytes(), b"recent library edit")

    def test_replacement_approval_cannot_import_a_changed_new_id(self) -> None:
        first = self._mod_zip("sample.zip")
        source = self._mod_zip("offered.zip", priority=80)
        active = self._import(first.name).package
        with self.assertRaises(library.InboxReplacementRequired) as offered:
            self._import(source.name)
        make_synthetic_plugin_zip(source, "another-id", "Another", "another.dll", "a" * 64)
        with self.assertRaisesRegex(ValueError, "review it again"):
            self._import(source.name, expected_replacement=offered.exception.replacement_token)
        self.assertEqual(core.discover_mods(self.kit, self.data), [active])
        self.assertEqual(library.list_archived(self.kit, self.data), [])

    def test_zip_trust_review_uses_a_private_snapshot(self) -> None:
        source = self._mod_zip("sample.zip")
        original = source.read_bytes()
        with ZipFile(source) as archive:
            dll = archive.read("sample.dll")
        decline = Mock(return_value=False)
        with self.assertRaises(core.ModImportCancelled):
            self._import(source.name, confirm=decline)
        decline.assert_called_once_with(
            [core.UntrustedDllEntry("sample.dll", "Native mod DLL", source.name, sha256_bytes(dll))], False,
        )
        self.assertFalse((self.data / "mods" / "sample").exists())
        self.assertEqual(source.read_bytes(), original)

        def replace_drop(entries, override):
            self.assertEqual(entries[0].sha256, sha256_bytes(dll))
            self.assertFalse(override)
            source.write_bytes(b"simulated concurrent change to original")
            return True

        result = self._import(source.name, confirm=replace_drop)
        self.assertEqual((result.package.root_dir / "sample.dll").read_bytes(), dll)
        self.assertEqual(source.read_bytes(), b"simulated concurrent change to original")

    def test_linked_inbox_and_entry_are_rejected(self) -> None:
        outside = self.root / "other-user"
        outside.mkdir()
        payload = outside / "sample.zip"
        make_synthetic_plugin_zip(payload, "sample", "Sample", "sample.dll", "a" * 64)
        self._open_inbox()
        linked_entry = self.inbox / payload.name
        other_data = self.root / "other-library"
        other_data.mkdir()
        try:
            linked_entry.symlink_to(payload)
            library.mod_inbox_path(other_data).symlink_to(outside, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("Creating symlinks requires permission")
        self.assertEqual(library.list_inbox_entries(self.data), ())
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            self._import(linked_entry.name)
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            library.list_inbox_entries(other_data)
        self.assertFalse((self.data / "mods").exists())

    def test_pack_and_bundle_zip_remain_separate(self) -> None:
        self._open_inbox()
        sources = {
            "renamed-pack.zip": {"dt-pack.json": '{"format": "dirt-town-modpack"}'},
            "renamed-bundle.zip": {"Bundle/loader/main.py": "entry point", "Bundle/runtime/version.dll": "host"},
        }
        for name, members in sources.items():
            with self.subTest(name=name):
                with ZipFile(self.inbox / name, "w") as archive:
                    for member, content in members.items():
                        archive.writestr(member, content)
                with self.assertRaisesRegex(ValueError, "(?i)separately"):
                    self._import(name)
        self.assertFalse((self.data / "mods").exists())

    def test_loose_dll_and_extract_first_fallback_use_existing_consent(self) -> None:
        self._open_inbox()
        dll = self.inbox / "addon.dll"
        payload = make_synthetic_win64_dll(b"synthetic loose plugin")
        dll.write_bytes(payload)
        decline = Mock(return_value=False)
        with self.assertRaises(core.ModImportCancelled):
            self._import(dll.name, confirm=decline)
        decline.assert_called_once_with(
            [core.UntrustedDllEntry(dll.name, "Chainload DLL", dll.name, sha256_bytes(payload))], True,
        )
        accepted = self._import(dll.name)
        self.assertEqual(accepted.package.source_format, "chainload_dll_override")
        self.assertEqual(self._import(dll.name).status, "unchanged")
        self.assertEqual(dll.read_bytes(), payload)

        for extension in (".7z", ".rar"):
            archive = self.inbox / ("sample" + extension)
            archive.write_bytes(b"unneeded compressed data")
            with patch.object(core, "can_import_direct_archives", return_value=False):
                with self.assertRaisesRegex(ValueError, "Extract this archive first"):
                    self._import(archive.name)
        self.assertEqual(library.list_archived(self.kit, self.data), [])
