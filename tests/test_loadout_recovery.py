from contextlib import redirect_stderr, redirect_stdout
from dataclasses import replace
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
from deployment_journal import DeploymentJournal


class LoadoutRecoveryTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.game = self.root / "steamapps/common/Dirt Town"
        self.profile = self.root / "profile"
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        self.game.mkdir(parents=True)
        self.profile.mkdir()
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.exe = self.game / "dirttown.exe"
        self.exe.write_bytes(b"prior game")
        self.old_sha = core.sha256_bytes(b"prior game")
        self.new_sha = core.sha256_bytes(b"updated game")
        stock = patch.object(core, "KNOWN_STOCK_BUILDS", {
            self.old_sha: ("27184849", "old-stock.sha256"),
            self.new_sha: ("27290801", "new-stock.sha256"),
        })
        stock.start()
        self.addCleanup(stock.stop)

    def _install(self, mod_id, *, both_builds=True):
        archive = self.root / f"{mod_id}.zip"
        make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", self.old_sha)
        package = core.import_mod_zip(archive, self.data)
        return replace(package, supported_exe_sha256=(self.new_sha,)) if both_builds else package

    def _apply(self, packages, **options):
        return core.deploy_to_steam(
            self.game, packages, self.kit, self.data, LOADER_DIR,
            profile_dir=self.profile, verify_depot=False, backup_saves=False, **options,
        )

    def _preview(self, packages, profile=None):
        return core.inspect_loadout_recovery(self.game, packages, LOADER_DIR, data_dir=self.data, profile_dir=profile)

    def _health_codes(self):
        status = core.inspect_game(self.game, self.kit, LOADER_DIR, data_dir=self.data)
        return {issue.code for issue in status.health_issues}

    def test_last_apply_preview_and_reduced_deployment_after_an_update(self):
        kept = self._install("kept")
        dependent = self._install("dependent")
        pinned = self._install("pinned", both_builds=False)
        unavailable = self._install("unavailable")
        recent = self._install("recent")
        old_proxy_file = self.root / "old-hud.dll"
        old_proxy_file.write_bytes(make_synthetic_win64_dll(b"old hud"))
        kept_proxy = core.import_mod_source(old_proxy_file, self.data, allow_chainload_override=True)
        kept_alias = f"dt_chainload_{kept_proxy.id}.dll"
        proxy_file = self.root / "recent-hud.dll"
        proxy_file.write_bytes(make_synthetic_win64_dll(b"recent hud"))
        recent_proxy = core.import_mod_source(proxy_file, self.data, allow_chainload_override=True)
        manual = self.game / "external.dll"
        manual.write_bytes(make_synthetic_win64_dll(b"external"))
        chain_config = {"chainload_dlls": [manual.name], "chainload_mods_dirs": {
            manual.name: "dt_loader_mods/external", kept_alias: "dt_loader_mods/old-hud",
        }}
        first = self._apply([kept, kept_proxy, dependent, pinned, unavailable], **chain_config)
        self.assertNotIn("recently_added_mods", first)

        dependent = replace(dependent, requires=(recent.id,))
        installed = [kept, kept_proxy, dependent, pinned, unavailable, recent, recent_proxy]
        state = self._apply(installed, **chain_config)
        managed_alias, = set(state["managed_proxy_version_dlls"]) - {kept_alias}
        self.assertIn(managed_alias, state["chainload_dlls"])
        self.assertEqual(state["recently_added_mods"], [recent.id, recent_proxy.id])
        self.assertEqual(self._apply(list(reversed(installed)), **chain_config)["recently_added_mods"],
                         [recent.id, recent_proxy.id])

        appmanifest = self.game.parents[1] / "appmanifest_5275590.acf"
        appmanifest.write_text('"AppState" { "buildid" "27290801" }', encoding="utf-8")
        self.assertNotIn("game_build_changed", self._health_codes())

        self.exe.write_bytes(b"updated game")
        self.assertIn("game_build_changed", self._health_codes())
        state_path = self.game / core.STATE_FILENAME
        before = state_path.read_bytes()
        preview = self._preview([m for m in installed if m.id != unavailable.id])
        self.assertTrue(preview.can_stage)
        self.assertEqual((preview.applied_build, preview.current_build), ("27184849", "27290801"))
        self.assertEqual(preview.current_exe_sha256, self.new_sha)
        self.assertEqual(set(preview.applied_ids), {mod.id for mod in installed})
        self.assertEqual(preview.recent_ids, (recent.id, recent_proxy.id))
        self.assertEqual(preview.safe_ids, (kept.id, kept_proxy.id))
        self.assertEqual(set(preview.omitted_ids), {recent.id, recent_proxy.id, dependent.id, unavailable.id, pinned.id})
        self.assertEqual(preview.chainload_dlls, (manual.name,))
        self.assertEqual(dict(preview.chainload_mods_dirs), chain_config["chainload_mods_dirs"])
        self.assertIn("Missing from library", core.format_loadout_recovery(preview))
        self.assertIn("Unchecked dependent (missing required recent).", preview.notes)
        self.assertEqual(state_path.read_bytes(), before)

        import main as cli

        cli_options = ["--data", str(self.data), "--kit", str(self.kit)]
        library = [mod for mod in installed if mod.id != unavailable.id]
        with patch.object(cli, "discover_mods", return_value=library):
            with redirect_stdout(io.StringIO()) as output:
                self.assertEqual(cli.main([*cli_options, "preview-loadout", "--game", str(self.game), "--json"]), 0)
            self.assertEqual(json.loads(output.getvalue())["safe_ids"], [kept.id, kept_proxy.id])
            with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()) as errors:
                result = cli.main([*cli_options, "apply", "--game", str(self.game), "--without-recent",
                                   "--skip-depot-verify", "--no-save-backup"])
            self.assertEqual(result, 0, errors.getvalue())
        reduced = json.loads(state_path.read_text(encoding="utf-8"))
        self.assertEqual(reduced["exe_sha256"], self.new_sha)
        self.assertEqual(reduced["enabled_mods"], [kept.id, kept_proxy.id])
        self.assertEqual(reduced["chainload_mods_dirs"], chain_config["chainload_mods_dirs"])
        self.assertTrue(manual.exists())
        self.assertTrue((self.game / "dt_mods/kept/kept.dll").is_file())
        self.assertFalse((self.game / "dt_mods/recent").exists())
        self.assertFalse((self.game / managed_alias).exists())
        self.assertNotIn("game_build_changed", self._health_codes())

    def test_cli_recovery_rejects_executable_change_with_no_pinned_revisions(self):
        kept = self._install("kept")
        recent = self._install("recent")
        self._apply([kept])
        self._apply([kept, recent])
        self.exe.write_bytes(b"updated game")
        preview = self._preview([kept, recent])
        self.assertTrue(preview.can_stage)
        self.assertEqual(preview.current_exe_sha256, self.new_sha)
        self.assertEqual(preview.revision_pins, ())
        self.assertEqual(preview.safe_ids, (kept.id,))

        receipt = self.game / core.STATE_FILENAME
        config = self.game / core.CONFIG_FILENAME
        recent_dll = self.game / "mods" / recent.id / "recent.dll"
        baseline = {path: path.read_bytes() for path in (receipt, config, recent_dll)}

        def roll_back_executable(**kwargs):
            self.exe.write_bytes(b"prior game")
            return []

        import main as cli

        with (
            patch.object(cli, "discover_mods", return_value=[kept, recent]),
            patch.object(cli, "collect_untrusted_dll_entries", side_effect=roll_back_executable),
            redirect_stdout(io.StringIO()),
            redirect_stderr(io.StringIO()) as errors,
        ):
            result = cli.main([
                "--data", str(self.data), "--kit", str(self.kit), "apply", "--game", str(self.game),
                "--without-recent", "--skip-depot-verify", "--no-save-backup",
            ])
        self.assertEqual(result, 1)
        self.assertIn("changed since the profile was resolved", errors.getvalue())
        self.assertEqual(self.exe.read_bytes(), b"prior game")
        self.assertEqual({path: path.read_bytes() for path in baseline}, baseline)

    def test_old_receipt_previews_without_assuming_a_recent_selection(self):
        kept = self._install("kept")
        receipt = self._apply([kept])
        receipt.pop("exe_sha256")
        receipt["stock_fingerprints"].clear()
        (self.game / core.STATE_FILENAME).write_text(json.dumps(receipt), encoding="utf-8")
        self.exe.write_bytes(b"updated game")
        self.assertIn("game_build_changed", self._health_codes())
        wrong_profile = self.root / "different profile"
        wrong_profile.mkdir()

        preview = self._preview([kept], wrong_profile)

        self.assertTrue(preview.available)
        self.assertTrue(preview.build_changed)
        self.assertFalse(preview.can_stage)
        self.assertIsNone(preview.recent_ids)
        self.assertEqual(preview.applied_ids, (kept.id,))
        self.assertEqual(preview.profile_dir, self.profile)
        self.assertTrue(any("previous selection" in message for message in preview.blockers))
        self.assertTrue(any("Select the profile" in message for message in preview.blockers))

    def test_interrupted_apply_hides_tentative_receipt(self):
        kept = self._install("kept")
        self._apply([kept])
        with DeploymentJournal(self.data, self.game) as journal:
            preview = self._preview([kept])
            self.assertFalse(preview.available)
            self.assertIn("interrupted Apply", preview.blockers[0])
            self.assertNotIn("game_build_changed", self._health_codes())
            journal.commit()
