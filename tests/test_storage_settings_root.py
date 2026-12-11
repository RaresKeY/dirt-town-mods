"""Tests for locating the game's shared SettingsDir without following final links."""

import os
from pathlib import Path
import stat
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "loader"))

import steam  # noqa: E402


_PFX_ROAMING = Path("pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town")


class TestStorageSettingsRoot(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()

    def test_windows_root_exists_before_any_account_profile(self):
        appdata = self.root / "Roaming"
        settings = appdata / "Dirt Town"
        settings.mkdir(parents=True)
        with patch.object(steam.sys, "platform", "win32"), patch.dict(os.environ, {"APPDATA": str(appdata)}):
            self.assertEqual(steam.discover_settings_dirs(self.root / "game"), [settings])
            self.assertEqual(steam.discover_profile_dirs(self.root / "game"), [])

    def test_windows_missing_appdata_uses_home_roaming(self):
        settings = self.root / "AppData" / "Roaming" / "Dirt Town"
        profile = settings / "101"
        profile.mkdir(parents=True)
        with (
            patch.object(steam.sys, "platform", "win32"),
            patch.dict(os.environ, {"APPDATA": ""}),
            patch.object(Path, "home", return_value=self.root),
        ):
            self.assertEqual(steam.discover_settings_dirs(self.root / "game"), [settings])
            self.assertEqual(steam.discover_profile_dirs(), [profile])

    def test_explicit_numeric_profile_associates_only_its_own_settings_root(self):
        appdata = self.root / "LiveRoaming"
        (appdata / "Dirt Town" / "101").mkdir(parents=True)
        copy_settings = self.root / "CopiedRoaming" / "Dirt Town"
        profile = copy_settings / "202"
        profile.mkdir(parents=True)
        arbitrary = self.root / "Arbitrary" / "202"
        arbitrary.mkdir(parents=True)
        nonnumeric = copy_settings / "Local"
        nonnumeric.mkdir()
        with patch.object(steam.sys, "platform", "win32"), patch.dict(os.environ, {"APPDATA": str(appdata)}):
            self.assertEqual(steam.discover_settings_dirs(self.root / "game", profile), [copy_settings])
            self.assertEqual(steam.discover_settings_dirs(self.root / "game", arbitrary), [])
            self.assertEqual(steam.discover_settings_dirs(self.root / "game", nonnumeric), [])

    def test_proton_sibling_and_discovered_secondary_library_fallback(self):
        steamapps = self.root / "Secondary" / "steamapps"
        game = steamapps / "common" / "Dirt Town"
        game.mkdir(parents=True)
        primary = self.root / "Primary"
        proton_settings = Path("compatdata") / steam.APP_ID / _PFX_ROAMING
        primary_settings = primary / "steamapps" / proton_settings
        primary_profile = primary_settings / "101"
        primary_profile.mkdir(parents=True)
        with patch.object(steam.sys, "platform", "linux"), patch.object(steam, "steam_roots", return_value=[primary]):
            with patch.object(steam, "discover", return_value=[]):
                self.assertEqual(steam.discover_settings_dirs(game), [])
                self.assertEqual(steam.discover_profile_dirs(game), [])
            with patch.object(steam, "discover", return_value=[game]):
                self.assertEqual(steam.discover_settings_dirs(game), [primary_settings])
                self.assertEqual(steam.discover_profile_dirs(game), [primary_profile])
            sibling_settings = steamapps / proton_settings
            sibling_settings.mkdir(parents=True)
            with patch.object(steam, "discover", side_effect=AssertionError("sibling Proton prefix takes priority")):
                self.assertEqual(steam.discover_settings_dirs(game), [sibling_settings])
                self.assertEqual(steam.discover_profile_dirs(game), [])

    def test_proton_profile_discovery_without_game_keeps_secondary_libraries(self):
        steamapps = self.root / "Primary" / "steamapps"
        steamapps.mkdir(parents=True)
        secondary = self.root / "Secondary"
        (steamapps / "libraryfolders.vdf").write_text(
            f'"libraryfolders" {{ "1" {{ "path" "{secondary.as_posix()}" }} }}', encoding="utf-8",
        )
        settings = secondary / "steamapps" / "compatdata" / steam.APP_ID / _PFX_ROAMING
        profile = settings / "101"
        profile.mkdir(parents=True)
        with patch.object(steam.sys, "platform", "linux"), patch.object(steam, "steam_roots", return_value=[steamapps.parent]):
            self.assertEqual(steam.discover_profile_dirs(), [profile])

    def test_copied_game_uses_its_own_proton_bench(self):
        bench = self.root / "bench"
        game = bench / "game"
        game.mkdir(parents=True)
        settings = bench / "compat" / _PFX_ROAMING
        profile = settings / "202"
        profile.mkdir(parents=True)
        with patch.object(steam.sys, "platform", "linux"):
            self.assertEqual(steam.discover_settings_dirs(game), [settings])
            self.assertEqual(steam.discover_profile_dirs(game), [profile])

    def test_final_settings_or_explicit_profile_link_is_not_followed(self):
        appdata = self.root / "Roaming"
        appdata.mkdir()
        target = self.root / "Target"
        existing_profile = target / "101"
        existing_profile.mkdir(parents=True)
        linked_settings = appdata / "Dirt Town"
        plain_settings = self.root / "Copied" / "Dirt Town"
        plain_settings.mkdir(parents=True)
        linked_profile = plain_settings / "202"
        try:
            linked_settings.symlink_to(target, target_is_directory=True)
            linked_profile.symlink_to(existing_profile, target_is_directory=True)
        except OSError:
            self.skipTest("Directory symlinks require permission")
        with patch.object(steam.sys, "platform", "win32"), patch.dict(os.environ, {"APPDATA": str(appdata)}):
            self.assertEqual(steam.discover_settings_dirs(self.root / "game"), [])
            self.assertEqual(steam.discover_settings_dirs(self.root / "game", linked_settings / "101"), [])
            self.assertEqual(steam.discover_settings_dirs(self.root / "game", linked_profile), [])

    def test_final_windows_reparse_is_rejected_before_resolution(self):
        with patch.object(steam.sys, "platform", "win32"), patch.dict(os.environ, {"APPDATA": str(self.root)}):
            directory_reparse = SimpleNamespace(st_mode=stat.S_IFDIR, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
            with patch.object(Path, "lstat", return_value=directory_reparse) as lstat:
                with patch.object(Path, "resolve", side_effect=AssertionError("reparse path must never be resolved")):
                    self.assertEqual(steam.discover_settings_dirs(self.root / "game"), [])
                    self.assertEqual(steam.discover_profile_dirs(self.root / "game"), [])
            self.assertEqual(lstat.call_count, 2)

    def test_automatic_profile_discovery_skips_account_reparse_points(self):
        settings = self.root / "Dirt Town"
        profile = settings / "101"
        linked = settings / "102"
        profile.mkdir(parents=True)
        linked.mkdir()
        original_lstat = Path.lstat

        def lstat(path):
            if path == linked:
                return SimpleNamespace(st_mode=stat.S_IFDIR, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
            return original_lstat(path)

        with (patch.object(steam.sys, "platform", "win32"),
              patch.dict(os.environ, {"APPDATA": str(self.root)}),
              patch.object(Path, "lstat", lstat)):
            self.assertEqual(steam.discover_profile_dirs(self.root / "game"), [profile])
