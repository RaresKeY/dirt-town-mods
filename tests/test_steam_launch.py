from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

from tests.test_loader import core

import diagnostics
import steam


class SteamLaunchTests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        home = Path(folder.name).resolve()
        self.native = home / "native"
        self.flatpak = home / "flatpak"
        self.secondary = home / "other"
        self.game = self.secondary / "steamapps/common/Dirt Town"
        self.game.mkdir(parents=True)
        (self.game / "dirttown.exe").touch()
        (self.secondary / "steamapps/appmanifest_5275590.acf").write_text(
            '"AppState" { "appid" "5275590" "installdir" "Dirt Town" }'
        )
        self.pfx = Path("steamapps/compatdata/5275590/pfx")
        self.native_reg = self.registry(self.native)
        self.flatpak_reg = self.registry(self.flatpak)
        self.register(self.flatpak)
        for obj in (patch.object(steam.sys, "platform", "linux"),
                    patch.object(steam, "steam_roots", return_value=[self.native, self.flatpak]),
                    patch.object(steam, "_last_launch_issue", None)):
            obj.start()
            self.addCleanup(obj.stop)

    def registry(self, root):
        file = root / self.pfx / "user.reg"
        file.parent.mkdir(parents=True)
        file.write_text("WINE REGISTRY Version 2\n")
        return file

    def register(self, root):
        (root / "steamapps/libraryfolders.vdf").write_text(
            f'"libraryfolders" {{ "1" {{ "path" "{self.secondary.as_posix()}" }} }}'
        )

    def test_only_owner_of_secondary_library_gets_override_and_settings(self):
        roaming = self.pfx / "drive_c/users/steamuser/AppData/Roaming/Dirt Town"
        for root in (self.native, self.flatpak):
            (root / roaming / "42").mkdir(parents=True)
        self.assertEqual(steam.discover_profile_dirs(self.game), [self.flatpak / roaming / "42"])
        self.assertEqual(core.ensure_proton_dll_override(self.game), self.flatpak_reg)
        self.assertEqual(self.native_reg.read_text(), "WINE REGISTRY Version 2\n")
        self.assertTrue(diagnostics._collect_proton_info(self.game)["version_dll_override_present"])
        self.register(self.native)
        self.assertIsNone(core.find_proton_user_reg(self.game))
        sibling = self.registry(self.secondary)
        self.assertEqual(core.find_proton_user_reg(self.game), sibling)

    def test_case_insensitive_steam_manifests_keep_library_and_profile_detection(self):
        (self.flatpak / "steamapps/libraryfolders.vdf").write_text(
            f'"LibraryFolders" {{ "1" {{ "Path" "{self.secondary.as_posix()}" }} }}'
        )
        (self.secondary / "steamapps/appmanifest_5275590.acf").write_text(
            '"appstate" { "AppID" "5275590" "InstallDir" "Dirt Town" }'
        )
        roaming = self.pfx / "drive_c/users/steamuser/AppData/Roaming/Dirt Town"
        profile = self.flatpak / roaming / "42"
        profile.mkdir(parents=True)
        self.assertEqual(steam.discover([self.flatpak]), [self.game])
        self.assertEqual(steam.discover_profile_dirs(self.game), [profile])
        self.assertEqual(steam.discover_profile_dirs(), [profile])
        self.assertEqual(core.ensure_proton_dll_override(self.game), self.flatpak_reg)
        self.assertEqual(self.native_reg.read_text(), "WINE REGISTRY Version 2\n")

    def test_mixed_case_library_keys_find_unscoped_secondary_profiles(self):
        (self.flatpak / "steamapps/libraryfolders.vdf").write_text(
            f'"LIBRARYFOLDERS" {{ "1" {{ "PATH" "{self.secondary.as_posix()}" }} }}'
        )
        profile = self.secondary / self.pfx / "drive_c/users/steamuser/AppData/Roaming/Dirt Town/42"
        profile.mkdir(parents=True)
        self.assertEqual(steam.discover_profile_dirs(), [profile])

    def test_uri_dispatch_failure_reports_recovery_without_relaunch(self):
        queue = []
        failed = Mock()
        with patch.object(steam.subprocess, "Popen") as start:
            start.return_value.poll.side_effect = [None, 4]
            request = steam.launch_via_steam()
            steam.monitor_launch(request, lambda delay, fn: queue.append(fn), failed)
            failed.assert_not_called()
            queue.pop()()
            start.assert_called_once_with(["xdg-open", "steam://rungameid/5275590"], start_new_session=True)
        failed.assert_called_once_with(steam.last_launch_issue())
        self.assertIn("exit 4", steam.last_launch_issue())
        self.assertIn("Play in Steam", steam.last_launch_issue())

    def test_missing_handler_and_later_success(self):
        with patch.object(steam.subprocess, "Popen", side_effect=FileNotFoundError):
            with self.assertRaisesRegex(RuntimeError, "Steam URI handler"):
                steam.launch_via_steam()
        with patch.object(steam.subprocess, "Popen") as start:
            start.return_value.poll.return_value = 0
            steam.monitor_launch(steam.launch_via_steam(), self.fail, self.fail)
        self.assertIsNone(steam.last_launch_issue())
