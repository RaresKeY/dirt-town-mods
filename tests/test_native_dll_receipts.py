"""Check that native deployment receipts record the verified DLL bytes."""

import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import LOADER_DIR, core, make_synthetic_plugin_zip, make_synthetic_win64_dll, sha256_file


class NativeDllReceiptTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.game.mkdir()
        exe = self.game / "dirttown.exe"
        exe.write_bytes(b"synthetic stock executable")
        self.stock_sha = sha256_file(exe)
        self.profile = self.root / "profile"
        self.profile.mkdir()
        self.kit = self.root / "kit"
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime" / "version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.data = self.root / "data"
        archive = self.root / "fixture.zip"
        make_synthetic_plugin_zip(archive, "fixture", "Fixture", "fixture.dll", self.stock_sha)
        self.package = core.import_mod_zip(archive, self.data)
        self.dll_key = "mods/fixture/fixture.dll"
        self.dll = self.game / self.dll_key
        self.receipt = self.game / core.STATE_FILENAME

    def apply(self):
        with (
            patch.object(core, "KNOWN_STOCK_BUILDS", {self.stock_sha: ("27140130", "stock-files-27140130.sha256")}),
            patch.object(core, "ensure_proton_dll_override", return_value=None),
        ):
            return core.deploy_to_steam(
                self.game, [self.package], self.kit, self.data, LOADER_DIR, verify_depot=False,
                profile_dir=self.profile, backup_saves=False,
            )

    def test_apply_records_exact_dll_and_repairs_a_stat_preserving_edit(self) -> None:
        result = self.apply()
        digest = sha256_file(self.package.plugin_dll)
        self.assertEqual(result["native_plugin_sha256"], {self.dll_key: digest})
        self.assertEqual(json.loads(self.receipt.read_text())["native_plugin_sha256"], {self.dll_key: digest})
        previous = self.dll.stat()
        self.apply()
        self.assertEqual(self.dll.stat().st_mtime_ns, previous.st_mtime_ns)
        self.assertEqual(self.dll.stat().st_ino, previous.st_ino)

        original = self.dll.read_bytes()
        self.dll.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        os.utime(self.dll, ns=(previous.st_atime_ns, previous.st_mtime_ns))
        edited = self.dll.stat()
        self.assertEqual((edited.st_size, edited.st_mtime_ns, edited.st_ino),
                         (previous.st_size, previous.st_mtime_ns, previous.st_ino))

        self.apply()
        self.assertEqual(self.dll.read_bytes(), original)
        self.assertEqual(json.loads(self.receipt.read_text())["native_plugin_sha256"], {self.dll_key: digest})

    def test_unverified_copy_restores_the_previous_dll_and_receipt(self) -> None:
        self.apply()
        before_dll = self.dll.read_bytes()
        before_receipt = self.receipt.read_bytes()
        self.package.plugin_dll.write_bytes(make_synthetic_win64_dll(b"changed source"))
        real_copy = core.atomic_copy_file

        def corrupt_copy(source: Path, destination: Path, **kwargs):
            real_copy(source, destination, **kwargs)
            if destination == self.dll:
                destination.write_bytes(b"corrupt DLL copy")

        with patch.object(core, "atomic_copy_file", side_effect=corrupt_copy):
            with self.assertRaisesRegex(ValueError, "DLL content changed"):
                self.apply()
        self.assertEqual(self.dll.read_bytes(), before_dll)
        self.assertEqual(self.receipt.read_bytes(), before_receipt)
