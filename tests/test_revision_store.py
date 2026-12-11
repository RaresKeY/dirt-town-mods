"""Exact retained package snapshots and their filesystem boundaries."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from test_loader import make_synthetic_plugin_zip

import core
import library
import revisions


class TestRevisionStore(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.data = self.root / "loader-data"
        self.kit = self.root / "kit"
        archive = self.root / "sample.zip"
        make_synthetic_plugin_zip(archive, "sample", "Sample", "plugin.dll", "a" * 64)
        self.mod = core.import_mod_zip(archive, self.data)
        self.store = self.data / "mod-revisions" / self.mod.id

    def test_snapshot_keeps_edited_files_and_deduplicates_exact_content(self):
        config = self.mod.root_dir / "configs" / "settings.toml"
        config.parent.mkdir()
        config.write_bytes(b"volume = 0.25\r\n")
        (self.mod.root_dir / "empty").mkdir()
        media = self.mod.root_dir / "media"
        media.mkdir()
        (media / "local.txt").write_bytes(b"local media")

        first = revisions.retain_revision(self.data, self.mod)
        with patch.object(tempfile, "TemporaryDirectory", side_effect=AssertionError("wrote a duplicate")):
            self.assertEqual(revisions.retain_revision(self.data, self.mod), first)

        config.write_bytes(b"volume = 0.75\r\n")
        second = revisions.retain_revision(self.data, self.mod)
        self.assertNotEqual(first, second)
        older = revisions.load_revision(self.data, self.mod.id, first)
        newer = revisions.load_revision(self.data, self.mod.id, second)
        self.assertEqual((older.root_dir, newer.root_dir), (self.store / first, self.store / second))
        self.assertEqual(older.plugin_dll, older.root_dir / "plugin.dll")
        self.assertEqual(older.version, newer.version)
        self.assertEqual((older.root_dir / "configs" / "settings.toml").read_bytes(), b"volume = 0.25\r\n")
        self.assertEqual((newer.root_dir / "configs" / "settings.toml").read_bytes(), b"volume = 0.75\r\n")
        self.assertEqual((older.root_dir / "media" / "local.txt").read_bytes(), b"local media")
        self.assertTrue((older.root_dir / "empty").is_dir())
        self.assertEqual(revisions.list_revisions(self.data, self.mod.id), sorted([(first, older), (second, newer)]))
        self.assertEqual(core.discover_mods(self.kit, self.data), [self.mod])

    def test_normalized_tree_identity_includes_paths_and_universal_metadata(self):
        original = self.root / "universal"
        original.mkdir()
        (original / core.PKG_META_FILENAME).write_text(json.dumps({
            "schema": 1, "id": "third-party", "kind": "overlay", "version": "1.0.0",
            "deploy_meta": {"overlay_files": []}, "default_priority": 50,
        }), encoding="utf-8")
        (original / "first.txt").write_bytes(b"identical contents")
        later = self.root / "alternate-source"
        shutil.copytree(original, later)
        first = revisions.retain_revision(self.data, core.load_pkg_metadata(original))
        self.assertEqual(revisions.retain_revision(self.data, core.load_pkg_metadata(later)), first)

        (later / "first.txt").rename(later / "other.txt")
        changed_path = revisions.retain_revision(self.data, core.load_pkg_metadata(later))
        self.assertNotEqual(changed_path, first)

        metadata = later / core.PKG_META_FILENAME
        metadata.write_text(metadata.read_text(encoding="utf-8").replace("50", "60"), encoding="utf-8")
        changed_metadata = revisions.retain_revision(self.data, core.load_pkg_metadata(later))
        self.assertNotIn(changed_metadata, {first, changed_path})
        self.assertEqual(revisions.load_revision(self.data, "third-party", changed_metadata).default_priority, 60)

    def test_atomically_written_package_metadata_can_be_retained(self):
        package = self.root / "overlay"
        package.mkdir()
        metadata = json.dumps({
            "schema": 1, "id": "overlay", "kind": "overlay", "version": "1.0.0",
            "deploy_meta": {"overlay_files": []},
        }).encode()
        core.atomic_write(package / core.PKG_META_FILENAME, metadata)
        overlay = core.load_pkg_metadata(package)
        digest = revisions.retain_revision(self.data, overlay)
        restored = revisions.load_revision(self.data, overlay.id, digest)
        self.assertEqual((restored.root_dir / core.PKG_META_FILENAME).read_bytes(), metadata)
        self.assertEqual(revisions.package_tree_sha256(package), digest)

    def test_windows_descriptor_ctime_must_stay_stable_after_open(self):
        original_digest = revisions.package_tree_sha256(self.mod.root_dir)
        expected = self.mod.plugin_dll.lstat()
        fstat = os.fstat
        calls = 0
        changing = False

        def descriptor_info(fd):
            nonlocal calls
            info = fstat(fd)
            if not os.path.samestat(expected, info):
                return info
            calls += 1
            return SimpleNamespace(
                st_dev=info.st_dev, st_ino=info.st_ino, st_mode=info.st_mode,
                st_size=info.st_size, st_mtime_ns=info.st_mtime_ns,
                st_ctime_ns=info.st_ctime_ns + (2 if changing and calls == 2 else 1) * 100,
            )

        with patch.object(revisions.sys, "platform", "win32"), patch.object(revisions.os, "fstat", descriptor_info):
            self.assertEqual(revisions.package_tree_sha256(self.mod.root_dir), original_digest)
            self.assertEqual(calls, 2)
            calls = 0
            changing = True
            with self.assertRaisesRegex(ValueError, "Revision file changed while being read"):
                revisions.package_tree_sha256(self.mod.root_dir)
            self.assertEqual(calls, 2)

    def test_missing_and_corrupt_revisions_fail_verification(self):
        self.assertEqual(revisions.list_revisions(self.data, self.mod.id), [])
        with self.assertRaisesRegex(ValueError, "missing"):
            revisions.load_revision(self.data, self.mod.id, "f" * 64)
        digest = revisions.retain_revision(self.data, self.mod)
        dll = self.store / digest / "plugin.dll"
        recorded = dll.stat()
        data = dll.read_bytes()
        dll.write_bytes(data[:-1] + b"x")
        os.utime(dll, ns=(recorded.st_atime_ns, recorded.st_mtime_ns))

        with self.assertRaisesRegex(ValueError, "corrupt"):
            revisions.load_revision(self.data, self.mod.id, digest)
        with self.assertRaisesRegex(ValueError, "corrupt"):
            revisions.list_revisions(self.data, self.mod.id)
        with self.assertRaisesRegex(ValueError, "corrupt"):
            revisions.retain_revision(self.data, self.mod)
        self.assertEqual((self.mod.root_dir / dll.name).read_bytes(), data)

    def test_reads_work_under_operation_lock(self):
        digest = revisions.retain_revision(self.data, self.mod)
        with core.operation_lock(self.data):
            mod = revisions.load_revision(self.data, self.mod.id, digest)
            self.assertEqual(revisions.list_revisions(self.data, self.mod.id), [(digest, mod)])
            with self.assertRaisesRegex(ValueError, "Another loader operation"):
                revisions.retain_revision(self.data, self.mod)

    def test_retaining_an_explicit_archive_keeps_the_original_archive(self):
        library.archive_mod(self.kit, self.data, self.mod.id)
        archived, = library.list_archived(self.kit, self.data)
        digest = revisions.retain_revision(self.data, archived.mod)

        retained = revisions.load_revision(self.data, self.mod.id, digest)
        self.assertEqual(library.list_archived(self.kit, self.data), [archived])
        self.assertEqual(core.discover_mods(self.kit, self.data), [])
        self.assertEqual(retained.plugin_dll.read_bytes(), archived.mod.plugin_dll.read_bytes())

    def test_source_changes_during_save_do_not_publish_partial_snapshot(self):
        config = self.mod.root_dir / "settings.toml"
        config.write_bytes(b"enabled = true\n")
        tree_digest = revisions._tree_digest

        def edit_after_hash(root, *, copy_to=None):
            digest = tree_digest(root, copy_to=copy_to)
            if copy_to is None:
                config.write_bytes(b"enabled = false\n")
            return digest

        with patch.object(revisions, "_tree_digest", edit_after_hash):
            with self.assertRaisesRegex(ValueError, "Package changed"):
                revisions.retain_revision(self.data, self.mod)

        self.assertEqual(list(self.store.iterdir()), [])
        self.assertEqual(config.read_bytes(), b"enabled = false\n")

    def test_failed_promotion_leaves_active_package_and_no_snapshot(self):
        original = (self.mod.root_dir / "plugin.dll").read_bytes()
        rename = Path.rename

        def fail_publish(path, target):
            if target.parent == self.store:
                raise OSError("simulated revision promotion failure")
            return rename(path, target)

        with patch.object(Path, "rename", fail_publish):
            with self.assertRaisesRegex(OSError, "simulated revision promotion failure"):
                revisions.retain_revision(self.data, self.mod)

        self.assertEqual(list(self.store.iterdir()), [])
        self.assertEqual((self.mod.root_dir / "plugin.dll").read_bytes(), original)

    def test_case_collisions_are_rejected(self):
        upper = self.mod.root_dir / "Foo"
        lower = self.mod.root_dir / "foo"
        upper.mkdir()
        if lower.exists():
            self.skipTest("case-insensitive filesystem")
        lower.write_bytes(b"distinct spelling")
        with self.assertRaisesRegex(ValueError, "Conflicting case-insensitive revision paths"):
            revisions.retain_revision(self.data, self.mod)
        self.assertEqual(revisions.list_revisions(self.data, self.mod.id), [])

    @unittest.skipUnless(hasattr(os, "mkfifo"), "FIFOs unavailable")
    def test_special_nodes_are_rejected(self):
        os.mkfifo(self.mod.root_dir / "named-pipe")
        with self.assertRaisesRegex(ValueError, "Only regular files and folders"):
            revisions.retain_revision(self.data, self.mod)

    def test_store_and_package_reject_links(self):
        outside = self.root / "outside"
        outside.mkdir()
        linked = self.mod.root_dir / "link"
        try:
            linked.symlink_to(outside, target_is_directory=True)
        except (NotImplementedError, OSError):
            self.skipTest("directory symlinks unavailable")
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            revisions.retain_revision(self.data, self.mod)
        linked.unlink()
        self.store.parent.symlink_to(outside, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            revisions.retain_revision(self.data, self.mod)
        with self.assertRaisesRegex(ValueError, "Links and junctions"):
            revisions.list_revisions(self.data, self.mod.id)
        self.assertEqual(list(outside.iterdir()), [])

    def test_ids_and_digests_do_not_admit_paths(self):
        for invalid_id in ("../sample", "sample/mod", "CON", "con"):
            with self.assertRaises(ValueError):
                revisions.list_revisions(self.data, invalid_id)
        for invalid_digest in ("../outside", "a" * 63, "A" * 64):
            with self.assertRaisesRegex(ValueError, "Invalid retained revision digest"):
                revisions.load_revision(self.data, self.mod.id, invalid_digest)


if __name__ == "__main__":
    unittest.main()
