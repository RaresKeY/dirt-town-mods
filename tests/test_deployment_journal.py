"""Filesystem-only checks for deployment undo and interrupted Apply recovery."""

from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest


LOADER = Path(__file__).resolve().parents[1] / "loader"
sys.path.insert(0, str(LOADER))

from deployment_journal import DeploymentJournal, DeploymentRecoveryError, pending_deployment, recover_deployment


class DeploymentJournalTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        sandbox = Path(temp.name).resolve()
        self.game = sandbox / "game"
        self.profile = sandbox / "profile"
        self.data = sandbox / "data"
        for path in (self.game, self.profile, self.data):
            path.mkdir()

    def run_interrupted_writer(self, changes: str) -> None:
        child = """
from pathlib import Path
import os, sys
sys.path.insert(0, sys.argv[1])
from deployment_journal import DeploymentJournal
data, game, profile = map(Path, sys.argv[2:])
with DeploymentJournal(data, game, [profile]) as journal:
"""
        child += "".join(f"    {line}\n" for line in changes.splitlines())
        child += "    os._exit(9)\n"
        result = subprocess.run(
            [sys.executable, "-B", "-c", child, str(LOADER), str(self.data), str(self.game), str(self.profile)],
            capture_output=True,
            check=False,
        )
        self.assertEqual(result.returncode, 9, result.stderr.decode(errors="replace"))
        self.assertTrue(pending_deployment(self.data, self.game))

    def test_failure_restores_files_tree_and_missing_parents(self):
        game_file = self.game / "version.dll"
        game_file.write_bytes(b"old content" * 90)
        os.utime(game_file, ns=(1_700_000_000_000_000_000, 1_700_000_012_000_000_000))
        original_time = game_file.stat().st_mtime_ns
        old_map = self.profile / "sites/retired"
        old_map.mkdir(parents=True)
        old_content = old_map / "user-edits.toml"
        old_content.write_bytes(b"editable")
        unrelated = self.profile / "sites/manual.map"
        unrelated.write_bytes(b"elsewhere")
        new_file = self.game / "mods/new/assets/local.bin"
        original_error = OSError("synthetic Apply fault")

        with self.assertRaises(OSError) as raised:
            with DeploymentJournal(self.data, self.game, [self.profile]) as journal:
                journal.remember(game_file)
                game_file.write_bytes(b"replacement")
                journal.remember(old_map, recursive=True)
                shutil.rmtree(old_map)
                journal.remember(new_file)
                new_file.parent.mkdir(parents=True)
                new_file.write_bytes(b"new")
                raise original_error

        self.assertIs(raised.exception, original_error)
        self.assertEqual(game_file.read_bytes(), b"old content" * 90)
        self.assertEqual(game_file.stat().st_mtime_ns, original_time)
        self.assertEqual(old_content.read_bytes(), b"editable")
        self.assertEqual(unrelated.read_bytes(), b"elsewhere")
        self.assertFalse((self.game / "mods").exists())
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_commit_keeps_changes_and_releases_exclusive_journal(self):
        path = self.game / "dt_mods.toml"
        with DeploymentJournal(self.data, self.game) as journal:
            with self.assertRaisesRegex(DeploymentRecoveryError, "Another Apply"):
                with DeploymentJournal(self.data, self.game):
                    self.fail("concurrent journal unexpectedly acquired")
            journal.remember(path)
            path.write_bytes(b"enabled")
            journal.commit()
        self.assertEqual(path.read_bytes(), b"enabled")
        self.assertFalse(pending_deployment(self.data, self.game))
        self.assertEqual(recover_deployment(self.data, self.game), 0)

    def test_interruption_requires_exact_profile_and_preserves_unrelated_files(self):
        settings = self.profile / "mods/old/settings.toml"
        settings.parent.mkdir(parents=True)
        settings.write_bytes(b"original")
        self.run_interrupted_writer(
            'journal.remember(profile / "mods/old/settings.toml")\n'
            '(profile / "mods/old/settings.toml").write_bytes(b"partial")\n'
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")'
        )
        unattended = self.profile / "mods/manual.dll"
        unattended.write_bytes(b"independent")
        with self.assertRaisesRegex(DeploymentRecoveryError, "exact profile"):
            recover_deployment(self.data, self.game)
        self.assertEqual(settings.read_bytes(), b"partial")
        self.assertTrue((self.game / "dt_mods.toml").is_file())
        self.assertEqual(recover_deployment(self.data, self.game, [self.profile]), 2)
        self.assertEqual(settings.read_bytes(), b"original")
        self.assertEqual(unattended.read_bytes(), b"independent")
        self.assertFalse((self.game / "dt_mods.toml").exists())
        self.assertEqual(recover_deployment(self.data, self.game, [self.profile]), 0)

    def test_unexpected_directory_occupant_leaves_journal_for_retry(self):
        new = self.game / "mods/new"
        foreign = new / "manual.dll"
        with self.assertRaisesRegex(DeploymentRecoveryError, "without losing its contents"):
            with DeploymentJournal(self.data, self.game) as journal:
                journal.remember(new)
                new.mkdir(parents=True)
                foreign.write_bytes(b"manual")
                raise OSError("Apply failed")
        self.assertEqual(foreign.read_bytes(), b"manual")
        self.assertTrue(pending_deployment(self.data, self.game))
        foreign.unlink()
        self.assertEqual(recover_deployment(self.data, self.game), 2)
        self.assertFalse((self.game / "mods").exists())

    def test_malformed_record_is_rejected_before_replaying_any_path(self):
        self.run_interrupted_writer(
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")\n'
            'journal.remember(game / "dt_materials.toml")\n'
            '(game / "dt_materials.toml").write_bytes(b"partial")'
        )
        state = next(path for path in (self.data / "deployment-journals").iterdir() if path.is_dir())
        saved = state / "records/00000000.json"
        record = json.loads(saved.read_text())
        record["path"] = "data.pack."
        saved.write_text(json.dumps(record))
        with self.assertRaisesRegex(DeploymentRecoveryError, "Invalid deployment recovery path"):
            recover_deployment(self.data, self.game)
        self.assertTrue((self.game / "dt_materials.toml").is_file())
        self.assertTrue(pending_deployment(self.data, self.game))

    def test_replaced_installation_path_is_rejected(self):
        self.run_interrupted_writer(
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")'
        )
        self.game.rename(self.game.with_name("previous-game"))
        self.game.mkdir()
        file = self.game / "dt_mods.toml"
        file.write_bytes(b"other installation")
        with self.assertRaisesRegex(DeploymentRecoveryError, "different installation"):
            recover_deployment(self.data, self.game)
        self.assertEqual(file.read_bytes(), b"other installation")

    def test_ancestors_above_game_are_outside_scope_but_links_inside_are_rejected(self):
        external = self.game.with_name("external")
        external.mkdir()
        alias = self.game.with_name("alias")
        try:
            alias.symlink_to(self.game.parent, target_is_directory=True)
            (self.game / "mods").symlink_to(external, target_is_directory=True)
        except (NotImplementedError, OSError) as error:
            self.skipTest(f"Cannot create filesystem links: {error}")
        selected = alias / self.game.name
        with DeploymentJournal(self.data, selected) as journal:
            self.assertTrue(pending_deployment(self.data, self.game))
            with self.assertRaisesRegex(ValueError, "link or reparse point"):
                journal.remember(selected / "mods/foreign.dll")
            journal.commit()
        self.assertEqual(list(external.iterdir()), [])

    def test_protected_paths_and_shared_recursive_snapshot_are_rejected(self):
        with DeploymentJournal(self.data, self.game, [self.profile]) as journal:
            for path in (
                self.game / "data.pack", self.game / "shaders/example.dxil",
                self.game / "out/saves/example.save", self.profile / "saves/example.save",
                self.profile / "mods/steam_autocloud.vdf", self.game / "aux.txt",
            ):
                with self.subTest(path=path), self.assertRaises(ValueError):
                    journal.remember(path)
            with self.assertRaisesRegex(ValueError, "shared directory"):
                journal.remember(self.profile / "mods", recursive=True)
            journal.commit()


if __name__ == "__main__":
    unittest.main()
