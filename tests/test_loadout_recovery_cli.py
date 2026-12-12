"""Exercise loadout recovery CLI wiring without loading a GUI."""

from contextlib import redirect_stderr, redirect_stdout
from dataclasses import dataclass, replace
from io import StringIO
import json
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core
import main as cli


@dataclass(frozen=True)
class Preview:
    available: bool = True
    build_changed: bool = True
    current_exe_sha256: str = "a" * 64
    safe_ids: tuple[str, ...] = ("overlay", "base")
    omitted_ids: tuple[str, ...] = ("recent", "dependent")
    overlay_order: tuple[str, ...] = ("overlay",)
    chainload_dlls: tuple[str, ...] = ("third-party.dll",)
    chainload_mods_dirs: tuple[tuple[str, str], ...] = (("third-party.dll", "dt_loader_mods/third-party"),)
    profile_dir: Path | None = Path("Recorded profile").resolve()
    blockers: tuple[str, ...] = ()
    revision_pins: tuple[tuple[str, str], ...] = ()

    @property
    def can_stage(self):
        return self.available and self.build_changed and not self.blockers


class TestLoadoutRecoveryCLI(unittest.TestCase):
    def setUp(self):
        self.game = Path("Dirt Town")
        self.kit = Path("Loader kit").resolve()
        self.data = Path("Loader data").resolve()
        self.mods = [SimpleNamespace(id=mod_id) for mod_id in ("base", "overlay", "recent", "dependent", "unrelated")]
        self.plan = Preview()
        self.inspect = self.enterContext(patch.object(core, "inspect_loadout_recovery", return_value=self.plan, create=True))
        self.format = self.enterContext(patch.object(core, "format_loadout_recovery", return_value="Loadout preview", create=True))
        self.discover = self.enterContext(patch.object(cli, "discover_mods", return_value=self.mods))
        self.trust = self.enterContext(patch.object(cli, "collect_untrusted_dll_entries", return_value=[]))
        self.deploy = self.enterContext(patch.object(cli, "deploy_to_steam", return_value={"enabled_mods": ["base", "overlay"]}))
        self.enterContext(patch.object(cli, "run_gui", side_effect=AssertionError("Unexpected GUI entry point")))

    def _invoke(self, command, *args):
        output, error = StringIO(), StringIO()
        argv = ["--kit", str(self.kit), "--data", str(self.data), command, "--game", str(self.game), *args]
        with redirect_stdout(output), redirect_stderr(error):
            code = cli.main(argv)
        return code, output.getvalue(), error.getvalue()

    def _assert_read_only(self):
        self.trust.assert_not_called()
        self.deploy.assert_not_called()

    def test_read_only_human_preview_for_selected_game_and_profile(self):
        self.assertEqual(self._invoke("preview-loadout", "--profile-dir", "Chosen profile"), (0, "Loadout preview\n", ""))
        self.discover.assert_called_once_with(self.kit, self.data)
        self.inspect.assert_called_once_with(
            self.game, self.mods, cli.LOADER_DIR, data_dir=self.data, profile_dir=Path("Chosen profile"),
        )
        self.format.assert_called_once_with(self.plan)
        self._assert_read_only()

    def test_json_preview_includes_derived_stage_status_and_profile_path(self):
        code, output, error = self._invoke("preview-loadout", "--json")
        self.assertEqual((code, error), (0, ""))
        preview = json.loads(output)
        self.assertTrue(preview["can_stage"])
        self.assertEqual(preview["safe_ids"], ["overlay", "base"])
        self.assertEqual(preview["omitted_ids"], ["recent", "dependent"])
        self.assertEqual(preview["profile_dir"], str(self.plan.profile_dir))
        self.format.assert_not_called()
        self._assert_read_only()

    def test_apply_preview_reports_blocked_plan_without_deploying(self):
        self.inspect.return_value = replace(self.plan, build_changed=False, blockers=("The game build has not changed.",))
        self.assertEqual(self._invoke("apply", "--without-recent", "--preview"), (0, "Loadout preview\n", ""))
        self.format.assert_called_once_with(self.inspect.return_value)
        self._assert_read_only()

    def test_apply_uses_recorded_selections_through_trust_and_deploy(self):
        with (
            patch.object(cli, "_default_enabled_mods", side_effect=AssertionError("Unexpected default selection")),
            patch.object(cli, "load_overlay_order", side_effect=AssertionError("Unexpected default overlay order")),
        ):
            code, output, error = self._invoke(
                "apply", "--without-recent", "--profile-dir", "Chosen profile", "--provider", "addon=Addon.dll",
                "--ngx", "NVIDIA.dll", "--skip-depot-verify", "--no-save-backup", "--no-survival",
            )
        self.assertEqual((code, error), (0, ""))
        self.assertIn("Loadout preview", output)
        chosen = [self.mods[1], self.mods[0]]
        omitted = {"recent", "dependent"}
        self.trust.assert_called_once_with(
            game_dir=self.game, enabled_mods=chosen, chainload_dlls=self.plan.chainload_dlls,
            preserve_foreign_host=True, kit_dir=self.kit, data_dir=self.data, loader_dir=cli.LOADER_DIR,
            omitted_mod_ids=omitted,
        )
        self.deploy.assert_called_once_with(
            self.game, chosen, self.kit, self.data, cli.LOADER_DIR,
            provider_paths={"ngx": Path("NVIDIA.dll"), "addon": Path("Addon.dll")}, verify_depot=False,
            chainload_dlls=self.plan.chainload_dlls, chainload_mods_dirs=dict(self.plan.chainload_mods_dirs),
            preserve_foreign_host=True, overlay_order=["overlay"], profile_dir=self.plan.profile_dir,
            allow_unknown_build_survival=False, backup_saves=False, omitted_mod_ids=omitted, switch_saves=False,
            expected_profile_exe_sha256=self.plan.current_exe_sha256,
        )

    def test_empty_recovery_selection_stays_empty_and_keeps_explicit_save_switch(self):
        self.inspect.return_value = replace(self.plan, safe_ids=(), overlay_order=(), chainload_dlls=(), chainload_mods_dirs=())
        self.deploy.return_value = {"enabled_mods": []}
        code, output, error = self._invoke("install", "--without-recent", "--switch-saves")
        self.assertEqual((code, error), (0, ""))
        self.assertIn("(host only)", output)
        self.assertEqual(self.trust.call_args.kwargs["enabled_mods"], [])
        self.assertEqual(self.deploy.call_args.args[1], [])
        self.assertEqual(self.deploy.call_args.kwargs["overlay_order"], [])
        self.assertEqual(self.deploy.call_args.kwargs["chainload_dlls"], ())
        self.assertEqual(self.deploy.call_args.kwargs["chainload_mods_dirs"], {})
        self.assertTrue(self.deploy.call_args.kwargs["switch_saves"])

    def test_preserved_chainload_flag_changes_loading_but_keeps_preservation(self):
        code, _, error = self._invoke("apply", "--without-recent", "--preserved-chainload", "disable")
        self.assertEqual((code, error), (0, ""))
        self.assertFalse(self.deploy.call_args.kwargs["load_preserved_chainload"])
        self.assertTrue(self.deploy.call_args.kwargs["preserve_foreign_host"])

    def test_refuses_same_build_or_missing_recent_history_before_trust(self):
        for plan in (
            replace(self.plan, build_changed=False, blockers=("The game build has not changed.",)),
            replace(self.plan, available=False, blockers=("No recent additions were recorded.",)),
        ):
            with self.subTest(blockers=plan.blockers):
                self.inspect.return_value = plan
                code, output, error = self._invoke("apply", "--without-recent")
                self.assertEqual((code, output), (1, ""))
                self.assertIn(plan.blockers[0], error)
        self._assert_read_only()

    def test_rejects_selection_overrides_before_planning(self):
        for flag in ("--mod", "--official-only", "--order", "--chainload", "--chainload-mods-dir"):
            with self.subTest(flag=flag):
                code, output, error = self._invoke("apply", "--without-recent", "--preview", flag, "value")
                self.assertEqual((code, output), (1, ""))
                self.assertIn(flag, error)
        self.discover.assert_not_called()
        self.inspect.assert_not_called()
        self._assert_read_only()

    def test_normal_apply_still_accepts_explicit_selections(self):
        with patch.object(cli, "load_overlay_order", side_effect=AssertionError("Unexpected default overlay order")):
            code, _, error = self._invoke(
                "apply", "--mod", "recent", "--order", "overlay",
                "--chainload", "other.dll", "--chainload-mods-dir", "other.dll=dt_loader_mods/other",
            )
        self.assertEqual((code, error), (0, ""))
        self.inspect.assert_not_called()
        self.assertEqual(self.deploy.call_args.args[1], [self.mods[2]])
        self.assertEqual(self.deploy.call_args.kwargs["overlay_order"], ["overlay"])
        self.assertEqual(self.deploy.call_args.kwargs["chainload_dlls"], ["other.dll"])
        self.assertEqual(self.deploy.call_args.kwargs["chainload_mods_dirs"], ["other.dll=dt_loader_mods/other"])


if __name__ == "__main__":
    unittest.main()
