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

from deployment_journal import (
    DeploymentJournal,
    DeploymentRecoveryError,
    pending_deployment,
    recover_deployment,
    validate_offline_profile,
)


class DeploymentJournalTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        sandbox = Path(temp.name).resolve()
        self.game = sandbox / "game"
        self.profile = sandbox / "profile"
        self.offline = self.game / Path("out", "home", "local")
        self.data = sandbox / "data"
        for path in (self.game, self.profile, self.data):
            path.mkdir()

    def run_interrupted_writer(self, changes: str, *, offline: bool = False) -> None:
        child = """
from pathlib import Path
import os, sys
sys.path.insert(0, sys.argv[1])
from deployment_journal import DeploymentJournal
data, game, profile = map(Path, sys.argv[2:])
"""
        if offline:
            child += "with DeploymentJournal(data, game, offline_profile=profile) as journal:\n"
        else:
            child += "with DeploymentJournal(data, game, [profile]) as journal:\n"
        child += "".join(f"    {line}\n" for line in changes.splitlines())
        child += "    os._exit(9)\n"
        selected_profile = self.offline if offline else self.profile
        result = subprocess.run(
            [sys.executable, "-B", "-c", child, str(LOADER), str(self.data), str(self.game), str(selected_profile)],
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

    def test_offline_profile_only_accepts_explicitly_scoped_deployment_paths(self):
        self.offline.mkdir(parents=True)
        self.assertEqual(validate_offline_profile(self.game, self.offline), self.offline)
        with self.assertRaisesRegex(ValueError, "exact offline profile"):
            validate_offline_profile(self.game, self.offline.parent)
        with self.assertRaisesRegex(ValueError, "disjoint"):
            DeploymentJournal(self.data, self.game, [self.offline])

        game_file = self.game / "mods/same/mod.json"
        profile_file = self.offline / "mods/same/mod.json"
        with DeploymentJournal(self.data, self.game, [self.offline], offline_profile=self.offline) as journal:
            with self.assertRaisesRegex(ValueError, "protected path"):
                journal.remember(profile_file)
            for root in (self.profile, self.game, self.offline.parent):
                with self.subTest(root=root), self.assertRaisesRegex(ValueError, "explicitly selected profile"):
                    journal.remember(profile_file, profile_root=root)
            for name in ("saves/test.save", "player/bindings.toml", "backup/progress.save", "settings.toml"):
                with self.subTest(name=name), self.assertRaisesRegex(ValueError, "protected path"):
                    journal.remember(self.offline / name, profile_root=self.offline)
            with self.assertRaisesRegex(ValueError, "Steam Cloud marker"):
                journal.remember(self.offline / "sites/map/steam_autocloud.vdf", profile_root=self.offline)
            with self.assertRaisesRegex(ValueError, "shared directory"):
                journal.remember(self.offline / "sites", recursive=True, profile_root=self.offline)

            journal.remember(game_file)
            journal.remember(profile_file, profile_root=self.offline)
            game_file.parent.mkdir(parents=True)
            profile_file.parent.mkdir(parents=True)
            game_file.write_bytes(b"native")
            profile_file.write_bytes(b"official")
            journal.commit()

        self.assertEqual(game_file.read_bytes(), b"native")
        self.assertEqual(profile_file.read_bytes(), b"official")
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_interrupted_offline_apply_requires_explicit_authorization_in_both_scopes(self):
        profile_file = self.offline / "sites/map/site.toml"
        profile_file.parent.mkdir(parents=True)
        profile_file.write_bytes(b"original")
        game_file = self.game / "dt_mods.toml"
        self.run_interrupted_writer(
            'journal.remember(profile / "sites/map/site.toml", profile_root=profile)\n'
            '(profile / "sites/map/site.toml").write_bytes(b"partial site")\n'
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial game")',
            offline=True,
        )
        with self.assertRaisesRegex(DeploymentRecoveryError, "explicit authorization"):
            recover_deployment(self.data, self.game)
        with self.assertRaisesRegex(DeploymentRecoveryError, "disjoint"):
            recover_deployment(self.data, self.game, [self.offline])
        with self.assertRaisesRegex(DeploymentRecoveryError, "exact offline profile"):
            recover_deployment(self.data, self.game, offline_profile=self.profile)
        self.assertEqual(game_file.read_bytes(), b"partial game")
        self.assertEqual(profile_file.read_bytes(), b"partial site")

        kept = self.offline / "saves/kept.save"
        kept.parent.mkdir()
        kept.write_bytes(b"independent progress")
        self.assertEqual(recover_deployment(self.data, self.game, offline_profile=self.offline), 2)
        self.assertFalse(game_file.exists())
        self.assertEqual(profile_file.read_bytes(), b"original")
        self.assertEqual(kept.read_bytes(), b"independent progress")
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_offline_enrollment_is_required_even_when_interruption_wrote_game_files_only(self):
        self.offline.mkdir(parents=True)
        path = self.game / "dt_mods.toml"
        self.run_interrupted_writer(
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")',
            offline=True,
        )
        with self.assertRaisesRegex(DeploymentRecoveryError, "explicit authorization"):
            recover_deployment(self.data, self.game)
        self.offline.rename(self.offline.with_name("previous"))
        self.offline.mkdir()
        with self.assertRaisesRegex(DeploymentRecoveryError, "root has changed"):
            recover_deployment(self.data, self.game, offline_profile=self.offline)
        self.assertEqual(path.read_bytes(), b"partial")
        self.assertTrue(pending_deployment(self.data, self.game))

    def test_offline_enrollment_detects_replaced_game_even_with_the_same_profile(self):
        self.offline.mkdir(parents=True)
        game_file = self.game / "dt_mods.toml"
        game_file.write_bytes(b"original")
        previous = self.game.with_name("previous-game")
        replacement = self.game.with_name("replacement-game")
        with DeploymentJournal(self.data, self.game, offline_profile=self.offline) as journal:
            journal.remember(game_file)
            game_file.write_bytes(b"partial")
            self.game.rename(previous)
            self.game.mkdir()
            (previous / "out").rename(self.game / "out")
            game_file.write_bytes(b"independent installation")
            try:
                with self.assertRaisesRegex(ValueError, "root has changed"):
                    journal.remember(game_file)
                with self.assertRaisesRegex(ValueError, "root has changed"):
                    journal.remember(self.offline / "sites/map/site.toml", profile_root=self.offline)
                with self.assertRaisesRegex(ValueError, "root has changed"):
                    journal.commit()
            finally:
                (self.game / "out").rename(previous / "out")
                self.game.rename(replacement)
                previous.rename(self.game)

        self.assertEqual(game_file.read_bytes(), b"original")
        self.assertEqual((replacement / game_file.name).read_bytes(), b"independent installation")
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_forged_offline_target_under_the_game_scope_is_rejected(self):
        target = self.offline / "mods/map/mod.json"
        target.parent.mkdir(parents=True)
        target.write_bytes(b"independent mod")
        self.run_interrupted_writer(
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")',
            offline=True,
        )
        journal = next(path for path in (self.data / "deployment-journals").iterdir() if path.is_dir())
        record = journal / "records/00000000.json"
        metadata = json.loads(record.read_text())
        metadata["path"] = target.relative_to(self.game).as_posix()
        record.write_text(json.dumps(metadata))
        with self.assertRaisesRegex(DeploymentRecoveryError, "protected path"):
            recover_deployment(self.data, self.game, offline_profile=self.offline)
        self.assertEqual(target.read_bytes(), b"independent mod")
        self.assertTrue(pending_deployment(self.data, self.game))

    def test_offline_root_rechecks_linked_ancestors_during_deployment_and_recovery(self):
        self.offline.mkdir(parents=True)
        home = self.offline.parent
        original = home.with_name("previous-home")

        def link_ancestor():
            home.rename(original)
            try:
                home.symlink_to(original, target_is_directory=True)
            except (NotImplementedError, OSError) as error:
                original.rename(home)
                self.skipTest(f"Cannot create filesystem links: {error}")

        def restore_ancestor():
            home.unlink()
            original.rename(home)

        with DeploymentJournal(self.data, self.game, offline_profile=self.offline) as journal:
            link_ancestor()
            try:
                with self.assertRaisesRegex(ValueError, "link or reparse point"):
                    journal.remember(self.offline / "mods/new/mod.json", profile_root=self.offline)
                with self.assertRaisesRegex(ValueError, "link or reparse point"):
                    journal.commit()
            finally:
                restore_ancestor()
            journal.commit()

        self.run_interrupted_writer(
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")',
            offline=True,
        )
        link_ancestor()
        try:
            with self.assertRaisesRegex(DeploymentRecoveryError, "link or reparse point"):
                recover_deployment(self.data, self.game, offline_profile=self.offline)
            self.assertTrue((self.game / "dt_mods.toml").is_file())
        finally:
            restore_ancestor()
        self.assertEqual(recover_deployment(self.data, self.game, offline_profile=self.offline), 1)

    def test_offline_hard_links_are_rejected_before_recording_or_replay(self):
        path = self.offline / "sites/map/site.toml"
        path.parent.mkdir(parents=True)
        path.write_bytes(b"original")
        other = self.profile / "linked.toml"
        try:
            os.link(path, other)
        except (NotImplementedError, OSError) as error:
            self.skipTest(f"Cannot create filesystem hard links: {error}")
        with DeploymentJournal(self.data, self.game, offline_profile=self.offline) as journal:
            with self.assertRaisesRegex(ValueError, "hard-linked offline profile file"):
                journal.remember(path, profile_root=self.offline)
            journal.commit()
        other.unlink()

        self.run_interrupted_writer(
            'journal.remember(profile / "sites/map/site.toml", profile_root=profile)\n'
            'journal.remember(game / "dt_mods.toml")\n'
            '(game / "dt_mods.toml").write_bytes(b"partial")',
            offline=True,
        )
        os.link(path, other)
        with self.assertRaisesRegex(DeploymentRecoveryError, "hard-linked offline profile file"):
            recover_deployment(self.data, self.game, offline_profile=self.offline)
        self.assertEqual(other.read_bytes(), b"original")
        self.assertEqual((self.game / "dt_mods.toml").read_bytes(), b"partial")
        other.unlink()
        self.assertEqual(recover_deployment(self.data, self.game, offline_profile=self.offline), 2)


if __name__ == "__main__":
    unittest.main()
