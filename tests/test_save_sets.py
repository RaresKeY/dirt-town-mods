"""Isolated tests for exact, opt-in Dirt Town save-set switches."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))
import save_sets


def write(root: Path, rel: str, value: str) -> Path:
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding="utf-8")
    return path


class SaveSetTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        self.profile = root / "profile"
        self.game = root / "game"
        self.profile.mkdir()
        self.game.mkdir()

    def prepare(self, source, target, **kwargs):
        return save_sets.prepare_save_switch(self.profile, self.game, source, target, **kwargs)

    def read(self, rel):
        return (self.profile / rel).read_text(encoding="utf-8")

    def test_exact_round_trips_preserve_latest_progress_edits_and_controls(self):
        save = "saves/flower_hill.save"
        extra = "saves/vanilla-only.SAVE"
        sidecars = {
            "dt_vf_abcd1234.vfsave": "modded machines",
            "dt_vf_abcd1234.vfsave.bak": "earlier modded machines",
            "dt_qh400_abcd1234.qhsave": "standalone helicopter",
            "dt_qh400_abcd1234.qhsave.bak": "earlier helicopter",
        }
        shared = write(self.profile.parent, "dt_vf_abcd1234.vfsave", "another profile's vehicles")
        pending_write = "dt_qh400_abcd1234.qhsave.tmp"
        marker = "saves/steam_autocloud.vdf"
        book = "player/logbook.toml"
        controls = "player/bindings.toml"
        site = "sites/quarry/quarry.toml"
        generated = "sites/quarry/generated.txt"
        unrelated = "sites/other/notes.txt"
        write(self.profile, save, "vanilla-1")
        write(self.profile, extra, "vanilla-only")
        write(self.profile, marker, "never touch")
        write(self.profile, controls, "control-1")
        write(self.profile, book, "vanilla-progress")
        write(self.profile, unrelated, "separate site")

        change = self.prepare("vanilla", "mods", target_sites=("quarry",), source_deployment="stock")
        write(self.profile, site, "deployed")
        write(self.profile, generated, "deployed")
        self.assertEqual(save_sets.finish_save_switch(change, target_deployment="modded")["save_set_status"], "parked")
        self.assertFalse((self.profile / save).exists())
        self.assertFalse((self.profile / extra).exists())
        self.assertEqual(self.read(site), "deployed")
        write(self.profile, save, "modded-1")
        for name, content in sidecars.items():
            write(self.profile, name, content)
        write(self.profile, pending_write, "unfinished write")
        write(self.profile, book, "modded-progress")
        write(self.profile, controls, "control-2")
        write(self.profile, site, "edited")
        write(self.profile, "sites/quarry/nested/player_notes.txt", "new file")
        (self.profile / generated).unlink()

        change = self.prepare("mods", "vanilla", source_sites=("quarry",), source_deployment="modded")
        shutil.rmtree(self.profile / "sites/quarry")
        result = save_sets.finish_save_switch(change, target_deployment="stock")
        self.assertTrue(result["switched"])
        self.assertIsNotNone(result["restored_snapshot"])
        self.assertEqual((self.read(save), self.read(extra)), ("vanilla-1", "vanilla-only"))
        self.assertEqual(self.read(book), "vanilla-progress")
        for name in sidecars:
            self.assertFalse((self.profile / name).exists())
        self.assertEqual(self.read(pending_write), "unfinished write")
        self.assertEqual(shared.read_text(encoding="utf-8"), "another profile's vehicles")
        write(self.profile, save, "vanilla-2")

        change = self.prepare("vanilla", "mods", target_sites=("quarry",), source_deployment="stock")
        write(self.profile, site, "deployed")
        write(self.profile, generated, "deployed")
        with self.assertRaisesRegex(ValueError, "installed loadout does not match"):
            save_sets.finish_save_switch(change, target_deployment="wrong deployment")
        self.assertEqual((self.read(save), self.read(site)), ("vanilla-2", "deployed"))
        self.assertEqual(save_sets.finish_save_switch(change, target_deployment="modded")["save_set_status"], "resumed")
        self.assertEqual(self.read(save), "modded-1")
        self.assertEqual(self.read(book), "modded-progress")
        self.assertEqual({name: self.read(name) for name in sidecars}, sidecars)
        self.assertEqual(self.read(pending_write), "unfinished write")
        self.assertEqual(self.read(site), "edited")
        self.assertEqual(self.read("sites/quarry/nested/player_notes.txt"), "new file")
        self.assertFalse((self.profile / generated).exists())
        self.assertFalse((self.profile / extra).exists())

        write(self.profile, save, "modded-2")
        change = self.prepare("mods", "vanilla", source_sites=("quarry",), source_deployment="modded")
        shutil.rmtree(self.profile / "sites/quarry")
        save_sets.finish_save_switch(change, target_deployment="stock")
        self.assertEqual(self.read(save), "vanilla-2")
        self.assertEqual(self.read(controls), "control-2")
        self.assertEqual(self.read(marker), "never touch")
        self.assertEqual(self.read(unrelated), "separate site")

    def test_case_only_slot_changes_survive_interrupted_switch_and_round_trip(self):
        stock, modded = "saves/Flower_Hill.SAVE", "saves/flower_hill.save"
        write(self.profile, stock, "stock")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        write(self.profile, modded, "modded")
        transition = self.prepare("mods", "vanilla")
        replace = os.replace

        def fail_after_restore(source, target):
            replace(source, target)
            if Path(target).as_posix() == (self.profile.resolve() / stock).as_posix():
                raise OSError("interrupted after changing the slot's spelling")

        with patch.object(save_sets.os, "replace", side_effect=fail_after_restore):
            with self.assertRaisesRegex(ValueError, "rolled back"):
                save_sets.finish_save_switch(transition)

        def slots():
            return {p.name: p.read_bytes() for p in (self.profile / "saves").iterdir()}

        self.assertEqual(slots(), {"flower_hill.save": b"modded"})
        save_sets.finish_save_switch(self.prepare(None, "vanilla"))
        self.assertEqual(slots(), {"Flower_Hill.SAVE": b"stock"})
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        self.assertEqual(slots(), {"flower_hill.save": b"modded"})

    def test_same_set_still_rejects_case_collisions(self):
        record = save_sets._File("0" * 64, 0, 0)
        with self.assertRaisesRegex(ValueError, "collide by case"):
            save_sets._validate_inventory({"saves/A.save": record, "saves/a.SAVE": record}, ())

    def test_partial_inventory_cannot_hide_a_saved_slot(self):
        save = "saves/main.save"
        write(self.profile, save, "stock")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        write(self.profile, save, "modded")
        storage = self.profile / "dt_save_backups/save-sets"
        snapshot = storage / save_sets._read_state(storage)["sets"]["vanilla"] / "snapshot.json"
        metadata = json.loads(snapshot.read_text(encoding="utf-8"))
        del metadata["files"][save]
        snapshot.write_text(json.dumps(metadata), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "snapshot failed verification"):
            self.prepare("mods", "vanilla")
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))
        self.assertEqual(self.read(save), "modded")

    def test_lost_pending_target_cannot_turn_a_resume_into_a_fresh_loadout(self):
        save = "saves/main.save"
        write(self.profile, save, "vanilla")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        write(self.profile, save, "modded")
        transition = self.prepare("mods", "vanilla")
        journal = self.profile / "dt_save_backups/save-sets/state.json"
        valid = journal.read_bytes()
        state = json.loads(valid)
        state["pending"]["target_snapshot"] = None
        journal.write_text(json.dumps(state), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "pending save switch"):
            save_sets.finish_save_switch(transition)
        self.assertEqual(self.read(save), "modded")
        journal.write_bytes(valid)
        save_sets.finish_save_switch(self.prepare(None, "vanilla"))
        self.assertEqual(self.read(save), "vanilla")

    def test_upgrade_finishes_legacy_pending_switch_and_preserves_uncaptured_sidecars(self):
        save = "saves/flower_hill.save"
        recovery = "dt_qh400_abcd1234.qhsave.bak"
        write(self.profile, save, "vanilla")
        transition = self.prepare("vanilla", "mods")
        storage = self.profile / "dt_save_backups/save-sets"
        state = json.loads((storage / "state.json").read_text(encoding="utf-8"))
        snapshot = storage / state["pending"]["source_snapshot"] / "snapshot.json"
        legacy = json.loads(snapshot.read_text(encoding="utf-8"))
        del legacy["tracks_all_sidecars"]
        snapshot.write_text(json.dumps(legacy), encoding="utf-8")

        write(self.profile, recovery, "existing recovery")
        self.assertEqual(save_sets.finish_save_switch(transition)["save_set_status"], "parked")
        self.assertFalse((self.profile / save).exists())
        self.assertEqual(self.read(recovery), "existing recovery")

        write(self.profile, save, "modded")
        write(self.profile, recovery, "modded recovery")
        result = save_sets.finish_save_switch(self.prepare("mods", "vanilla"))
        self.assertEqual(result["save_set_status"], "resumed")
        self.assertEqual(self.read(save), "vanilla")
        self.assertEqual(self.read(recovery), "modded recovery")

        write(self.profile, recovery, "new vanilla recovery")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        self.assertEqual(self.read(save), "modded")
        self.assertEqual(self.read(recovery), "modded recovery")
        save_sets.finish_save_switch(self.prepare("mods", "vanilla"))
        self.assertEqual(self.read(recovery), "new vanilla recovery")

    def test_linked_vehicle_recovery_file_blocks_snapshot(self):
        outside = write(self.profile.parent, "other-profile-sidecar", "another profile")
        backup = self.profile / "dt_qh400_abcd1234.qhsave.bak"
        try:
            os.link(outside, backup)
        except OSError:
            self.skipTest("Hard links require filesystem support")
        with self.assertRaisesRegex(ValueError, "unlinked vehicle sidecar"):
            self.prepare("vanilla", "mods")
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))
        self.assertEqual(backup.read_bytes(), b"another profile")

    def test_pending_reuses_archive_and_requires_same_game_and_target(self):
        with self.assertRaisesRegex(ValueError, "Verify the active"):
            self.prepare(None, "mods")
        self.assertIsNone(self.prepare("vanilla", "vanilla"))
        change = self.prepare("vanilla", "mods", keep_if_new=True)
        self.assertTrue(save_sets.has_pending_save_switch(self.profile))
        with self.assertRaisesRegex(ValueError, "pending save switch"):
            self.prepare(None, "different")
        other_game = self.game.with_name("other")
        other_game.mkdir()
        with self.assertRaisesRegex(ValueError, "different Dirt Town game"):
            save_sets.prepare_save_switch(self.profile, other_game, None, "mods")
        retry = self.prepare(None, "mods")
        self.assertEqual(retry, change)
        first = save_sets.finish_save_switch(retry)
        self.assertEqual(first["save_set_status"], "kept")
        self.assertEqual(save_sets.finish_save_switch(retry), first)
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

    def test_failed_write_rolls_back_then_retry_protects_intervening_save(self):
        save = "saves/flower_hill.save"
        late = "saves/second.save"
        write(self.profile, save, "vanilla")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods", keep_if_new=True))
        # Save switching resolves the profile path before replacing its files.
        live = write(self.profile, save, "modded").resolve()
        extra = write(self.profile, late, "modded extra")
        vehicle_backup = "dt_vf_abcd1234.vfsave.bak"
        write(self.profile, vehicle_backup, "modded backup")
        mtimes = live.stat().st_mtime_ns, extra.stat().st_mtime_ns
        transition = self.prepare("mods", "vanilla")
        replace = os.replace
        failed = False

        def fail_after_change(source, target):
            nonlocal failed
            replace(source, target)
            if not failed and Path(target) == live:
                failed = True
                raise OSError("simulated replacement failure")

        with patch.object(save_sets.os, "replace", side_effect=fail_after_change):
            with self.assertRaisesRegex(ValueError, "rolled back"):
                save_sets.finish_save_switch(transition)
        self.assertTrue(failed)
        self.assertEqual((self.read(save), self.read(late)), ("modded", "modded extra"))
        self.assertEqual(self.read(vehicle_backup), "modded backup")
        self.assertEqual((live.stat().st_mtime_ns, extra.stat().st_mtime_ns), mtimes)
        self.assertTrue(save_sets.has_pending_save_switch(self.profile))
        write(self.profile, vehicle_backup, "intervening progress")
        with self.assertRaisesRegex(ValueError, "Profile changed"):
            save_sets.finish_save_switch(self.prepare(None, "vanilla"))
        self.assertEqual((self.read(save), self.read(vehicle_backup)), ("modded", "intervening progress"))
        write(self.profile, vehicle_backup, "modded backup")
        save_sets.finish_save_switch(self.prepare(None, "vanilla"))
        self.assertEqual(self.read(save), "vanilla")
        self.assertFalse(extra.exists())
        self.assertFalse((self.profile / vehicle_backup).exists())

    def test_interruption_after_removing_a_slot_can_resume_from_the_journal(self):
        save = "saves/main.save"
        extra = "saves/modded-only.save"
        write(self.profile, save, "vanilla")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods", keep_if_new=True))
        write(self.profile, save, "modded")
        source_only = write(self.profile, extra, "extra progress").resolve()
        transition = self.prepare("mods", "vanilla")
        replace = os.replace

        def interrupt_after_parking(source, destination):
            replace(source, destination)
            if Path(source) == source_only:
                raise KeyboardInterrupt

        with patch.object(save_sets.os, "replace", side_effect=interrupt_after_parking):
            with self.assertRaises(KeyboardInterrupt):
                save_sets.finish_save_switch(transition)
        self.assertEqual(self.read(save), "modded")
        self.assertFalse(source_only.exists())
        self.assertTrue(save_sets.has_pending_save_switch(self.profile))
        save_sets.finish_save_switch(self.prepare(None, "vanilla"))
        self.assertEqual(self.read(save), "vanilla")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods"))
        self.assertEqual(self.read(extra), "extra progress")

    def test_linked_profile_directory_is_never_used_for_progress(self):
        unrelated = self.profile.with_name("unrelated")
        external_save = write(unrelated, "main.save", "outside profile")
        try:
            (self.profile / "saves").symlink_to(unrelated, target_is_directory=True)
        except (NotImplementedError, OSError):
            self.skipTest("Creating a directory link requires permission on this platform")
        with self.assertRaisesRegex(ValueError, "link or reparse point"):
            self.prepare("vanilla", "mods")
        self.assertEqual(external_save.read_text(encoding="utf-8"), "outside profile")
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

    def test_corrupt_target_is_rejected_before_a_new_transition(self):
        destination = write(self.profile, "saves/flower_hill.save", "vanilla")
        save_sets.finish_save_switch(self.prepare("vanilla", "mods", keep_if_new=True))
        write(self.profile, "saves/flower_hill.save", "modded")
        # The original progress is the only committed set. Read the manifest to
        # avoid using directory order to distinguish it from rollback evidence.
        storage = self.profile / "dt_save_backups/save-sets"
        state = save_sets._read_state(storage)
        snapshot = storage / state["sets"]["vanilla"] / "files/saves/flower_hill.save"
        snapshot.write_text("corrupt", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "snapshot failed verification"):
            self.prepare("mods", "vanilla")
        self.assertEqual(destination.read_text(encoding="utf-8"), "modded")
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))


if __name__ == "__main__":
    unittest.main()
