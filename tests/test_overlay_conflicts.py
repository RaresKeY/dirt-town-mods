"""Headless coverage of the overlay conflict report."""

from dataclasses import replace
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core


class TestOverlayConflicts(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def _overlay(self, name, files, manifest=None):
        archive = self.root / f"{name}.zip"
        with ZipFile(archive, "w") as zip_file:
            for path, contents in files.items():
                zip_file.writestr(f"override/{path}", contents)
            if manifest is not None:
                zip_file.writestr("mod.toml", manifest)
        return core.import_mod_zip(archive, self.root / "library")

    def _report(self, *mods):
        order = [mod.id for mod in mods]
        return core.detect_overlay_conflicts(list(mods), set(order), overlay_order=order)

    def test_disjoint_later_overlay_does_not_take_the_contested_key(self):
        early = self._overlay("early", {"data/shop.toml": "[shop]\nprice = 1\n"})
        middle = self._overlay("middle", {"data/shop.toml": "[shop]\nprice = 2\n"})
        late = self._overlay("late", {"data/shop.toml": "[shop]\nrepairs = true\n"})

        report, = self._report(early, middle, late)
        self.assertEqual(report["path"], "data/shop.toml")
        self.assertEqual(report["winner"], "middle")
        self.assertEqual(report["colliding_keys"], ["[shop].price"])
        self.assertEqual(report["key_conflicts"], [
            {"key": "[shop].price", "mods": ["early", "middle"], "winner": "middle"},
        ])
        self.assertIn("middle takes precedence for [shop].price", report["summary"])
        self.assertNotIn("late", report["summary"])

        report, = self._report(middle, early, late)
        self.assertEqual(report["winner"], "early")

    def test_multiple_keys_report_their_own_winners_and_full_contender_lists(self):
        early = self._overlay("early", {"shop.toml": "[shop]\nprice = 1\ntax = 10\n"})
        middle = self._overlay("middle", {"shop.toml": "[shop]\nprice = 2\ntax = 20\n"})
        late = self._overlay("late", {"shop.toml": "[shop]\ntax = 30\n"})
        report, = self._report(early, middle, late)
        self.assertIsNone(report["winner"])
        self.assertEqual(report["key_conflicts"], [
            {"key": "[shop].price", "mods": ["early", "middle"], "winner": "middle"},
            {"key": "[shop].tax", "mods": ["early", "middle", "late"], "winner": "late"},
        ])
        self.assertIn("middle takes precedence for [shop].price", report["summary"])
        self.assertIn("late takes precedence for [shop].tax", report["summary"])

    def test_disjoint_keys_have_no_winner_and_binary_file_overrides_still_do(self):
        early = self._overlay("early", {"shop.toml": "price = 1\n", "textures/sign.dds": b"old"})
        late = self._overlay("late", {"shop.toml": "repairs = true\n", "textures/sign.dds": b"new"})
        reports = {entry["path"]: entry for entry in self._report(early, late)}
        self.assertEqual(reports["shop.toml"]["resolution"], "key-merged")
        self.assertIsNone(reports["shop.toml"]["winner"])
        self.assertEqual(reports["shop.toml"]["key_conflicts"], [])
        self.assertEqual(reports["textures/sign.dds"]["resolution"], "file-override")
        self.assertEqual(reports["textures/sign.dds"]["winner"], "late")

    def test_patch_targets_use_runtime_path_without_guessing_a_mixed_winner(self):
        early = self._overlay("early", {"data/shop.toml": "[shop]\nprice = 1\n"})
        late = self._overlay("late", {"shop.toml.patch": "[shop]\nprice = 2\n"})
        report, = self._report(early, late)
        self.assertEqual(report["winner"], "late")
        self.assertEqual(report["key_conflicts"], [
            {"key": "[shop].price", "mods": ["early", "late"], "winner": "late"},
        ])

        replacement = replace(early, deploy_meta={**early.deploy_meta, "merge_toml": False})
        report, = self._report(replacement, late)
        self.assertIsNone(report["winner"])
        self.assertEqual(report["resolution"], "TOML replacement and merge")

    def test_quoted_dotted_key_does_not_masquerade_as_a_bare_dotted_key(self):
        quoted = self._overlay("quoted", {"shop.toml": '"feature.enabled" = false\n'})
        dotted = self._overlay("dotted", {"shop.toml": "feature.enabled = true\n"})
        report, = self._report(quoted, dotted)
        self.assertEqual(report["resolution"], "Unverified TOML overlap")
        self.assertIsNone(report["winner"])
        self.assertEqual(report["key_conflicts"], [])

    def test_site_edits_with_the_same_find_text_do_not_predict_a_winner(self):
        fixture = (
            '[[site_edit]]\nfile = "sites/yard/yard.toml"\n'
            'find = "speed = 1"\nreplace = "speed = %s"\n'
        )
        early = self._overlay("early", {}, fixture % 2)
        late = self._overlay("late", {}, fixture % 3)
        report, = self._report(early, late)
        self.assertEqual(report["path"], "sites/yard/yard.toml")
        self.assertEqual(report["mods"], ["early", "late"])
        self.assertEqual(report["severity"], "warn")
        self.assertIsNone(report["winner"])
        self.assertEqual(report["key_conflicts"], [])
        self.assertIn("Results depend on the site text and earlier edits", report["summary"])

    def test_order_json_limits_profile_conflicts_to_enabled_overlays(self):
        early = self._overlay("early", {"shop.toml": "[shop]\nprice = 1\n"})
        middle = self._overlay("middle", {"shop.toml": "[shop]\nprice = 2\n"})
        extra = self._overlay("extra", {"shop.toml": "[shop]\nprice = 3\n"})
        data_dir = self.root / "library"
        core.save_profile(data_dir, "Selected", [early.id, middle.id], overlay_order=[early.id, middle.id, extra.id])
        profile_path = data_dir / core.PROFILES_FILENAME
        before = profile_path.read_bytes()

        command = [
            sys.executable, str(LOADER_DIR / "main.py"), "--data", str(data_dir),
            "--kit", str(self.root / "kit"), "order", "--profile", "Selected", "--json",
        ]
        inspected = subprocess.run(command, capture_output=True, text=True, check=True)
        report = json.loads(inspected.stdout)
        self.assertEqual(report["effective_order"], ["early", "middle"])
        self.assertEqual(report["conflicts"][0]["key_conflicts"], [
            {"key": "[shop].price", "mods": ["early", "middle"], "winner": "middle"},
        ])
        self.assertEqual(profile_path.read_bytes(), before)

        saved = subprocess.run(
            command + ["middle", "early", "extra"], capture_output=True, text=True, check=True,
        )
        self.assertEqual(json.loads(saved.stdout)["conflicts"][0]["winner"], "early")
        self.assertEqual(core.load_profiles(data_dir)["Selected"]["overlay_order"], ["middle", "early", "extra"])


if __name__ == "__main__":
    unittest.main()
