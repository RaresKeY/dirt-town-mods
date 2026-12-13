"""Read-only status distinguishes installed native manifests from runtime activity."""
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import main as cli
from verify import sha256_file


class TestManualInstallStatus(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.game, self.kit, self.data = (self.root / name for name in ("game", "kit", "data"))
        self.profile, self.loader = self.root / "profile", self.root / "loader"
        for path in (self.game, self.kit / "runtime", self.data, self.profile, self.loader):
            path.mkdir(parents=True)
        (self.game / "dirttown.exe").write_bytes(b"inert manual-install stock fixture")
        digest = sha256_file(self.game / "dirttown.exe")
        (self.loader / "stock-files.sha256").write_text(f"{digest}  dirttown.exe\n")
        self.enterContext(patch.object(core, "KNOWN_STOCK_BUILDS", {
            digest: ("27184849", "stock-files.sha256"),
        }))
        host = make_synthetic_win64_dll(b"manual host fixture")
        (self.game / "version.dll").write_bytes(host)
        (self.kit / "runtime/version.dll").write_bytes(host)
        self.packages = []
        for mod_id in ("core-optimizations", "multiplayer-optimizations"):
            archive = self.root / (mod_id + ".zip")
            make_synthetic_plugin_zip(
                archive, mod_id, mod_id, mod_id + ".dll", digest,
                requires=["core-optimizations"] if mod_id == "multiplayer-optimizations" else [],
            )
            self.packages.append(core.import_mod_zip(archive, self.data))
            destination = self.game / "mods" / mod_id
            destination.mkdir(parents=True)
            with ZipFile(archive) as zipped:
                for name in zipped.namelist():
                    (destination / name).write_bytes(zipped.read(name))
        (self.game / core.CONFIG_FILENAME).write_text(
            '[enabled]\n"core-optimizations" = true\n"multiplayer-optimizations" = true\n'
        )

    def _inspect(self):
        return core.inspect_game(self.game, self.kit, self.loader,
                                 profile_dir=self.profile, data_dir=self.data)

    def _image(self):
        return {p.relative_to(self.game).as_posix(): (p.read_bytes(), p.stat().st_mtime_ns)
                for p in self.game.rglob("*") if p.is_file()}

    def test_manual_install_is_found_without_claiming_runtime_activation(self):
        before = self._image()
        status = self._inspect()
        message = core.format_game_status(status)
        self.assertIn("Host installed", message)
        self.assertIn("Native manifests on disk", message)
        for mod_id in ("core-optimizations", "multiplayer-optimizations"):
            self.assertIn(mod_id, message)
        self.assertIn("Runtime activation unverified", message)
        self.assertNotIn("Host active", message)
        self.assertNotIn("host only", message)
        self.assertEqual(status.active_mods, ())
        self.assertEqual(status.native_mods_on_disk, ("core-optimizations", "multiplayer-optimizations"))
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        self.assertEqual(self._image(), before)

    def test_disabled_manifest_and_existing_log_are_not_activation_evidence(self):
        (self.game / core.CONFIG_FILENAME).write_text(
            '[enabled]\n"core-optimizations" = true\n"multiplayer-optimizations" = false\n'
        )
        (self.game / core.LOG_FILENAME).write_text("A previous run initialized a plugin.\n")
        status = self._inspect()
        message = core.format_game_status(status)
        self.assertEqual(status.native_mods_on_disk, ("core-optimizations", "multiplayer-optimizations"))
        self.assertTrue(status.has_log)
        self.assertIn("Runtime activation unverified", message)
        self.assertNotIn("Host active", message)

    def test_native_roots_deduplicate_and_skip_unfinished_manifests(self):
        source = self.game / "mods/core-optimizations"
        shutil.copytree(source, self.game / core.NATIVE_ISOLATED_MODS_DIR / source.name)
        unfinished = self.game / "mods/unfinished"
        unfinished.mkdir()
        (unfinished / "mod.json").write_text('{"schema": 2,')
        data_only = self.game / "mods/data-only"
        data_only.mkdir()
        (data_only / "mod.json").write_text('{"schema": 2, "name": "Data"}')
        self.assertEqual(self._inspect().native_mods_on_disk,
                         ("core-optimizations", "multiplayer-optimizations"))

    def test_recorded_selection_and_disk_discovery_remain_distinct(self):
        (self.game / core.STATE_FILENAME).write_text(json.dumps({
            "enabled_mods": ["core-optimizations"],
            "managed_mods": ["core-optimizations"],
            "host_sha256": sha256_file(self.game / "version.dll"),
        }))
        status = self._inspect()
        message = core.format_game_status(status)
        self.assertEqual(status.active_mods, ("core-optimizations",))
        self.assertEqual(status.native_mods_on_disk, ("core-optimizations", "multiplayer-optimizations"))
        self.assertIn("Recorded selection (core-optimizations)", message)
        self.assertIn("Native manifests on disk (multiplayer-optimizations)", message)
        self.assertIn("Runtime activation unverified", message)

    def test_cli_status_reports_disk_manifests_and_unverified_activation(self):
        output, error = StringIO(), StringIO()
        with patch.object(cli, "LOADER_DIR", self.loader), redirect_stdout(output), redirect_stderr(error):
            code = cli.main(["--kit", str(self.kit), "--data", str(self.data), "status",
                             "--game", str(self.game), "--profile-dir", str(self.profile)])
        self.assertEqual((code, error.getvalue()), (0, ""))
        text = output.getvalue()
        self.assertIn("Recorded mods:", text)
        self.assertIn("Native manifests:", text)
        self.assertIn("core-optimizations, multiplayer-optimizations", text)
        self.assertIn("Runtime activation: unverified", text)
        self.assertNotIn("Active mods", text)

    def test_status_does_not_adopt_unmanaged_installations(self):
        self._inspect()
        before = self._image()
        with self.assertRaisesRegex(ValueError, "unmanaged mod directory"):
            core.deploy_to_steam(
                self.game, self.packages, self.kit, self.data, self.loader,
                profile_dir=self.profile, verify_depot=False, backup_saves=False,
            )
        self.assertEqual(self._image(), before)
        self.assertFalse((self.game / core.STATE_FILENAME).exists())


if __name__ == "__main__":
    unittest.main()
