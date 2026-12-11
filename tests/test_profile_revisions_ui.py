"""Verify retained profile revisions through both desktop loaders."""

from __future__ import annotations

from contextlib import nullcontext
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import LOADER_DIR, _make_native_zip, _make_steam_fixture, core, sha256_bytes


class TestProfileRevisionsUI(unittest.TestCase):
    def _check_profile_revisions(self, backend: str) -> None:
        from revisions import retain_revision

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            public_bytes, staging_bytes = b"PUBLIC", b"STAGING"
            public_sha, staging_sha = sha256_bytes(public_bytes), sha256_bytes(staging_bytes)
            kit, public, _ = _make_steam_fixture(root / "public", public_bytes)
            _, staging, _ = _make_steam_fixture(
                root / "staging", staging_bytes, branch="staging", build_id="27290801",
            )
            data = root / "data"
            mod_id = "retained-mod"
            digests = []
            for version, stock_sha in (("1.0", public_sha), ("2.0", staging_sha), ("3.0", public_sha)):
                archive = _make_native_zip(
                    root / f"{version}.zip", mod_id, "Retained Mod", stock_sha, version=version,
                )
                package = core.import_mod_zip(archive, data)
                if version != "3.0":
                    digests.append(retain_revision(data, package))
            optional_id = "optional-mod"
            optional_archive = _make_native_zip(
                root / "optional-old.zip", optional_id, "Optional Mod", staging_sha, version="1.0",
            )
            optional_digest = retain_revision(data, core.import_mod_zip(optional_archive, data))
            core.import_mod_zip(_make_native_zip(
                root / "optional-new.zip", optional_id, "Optional Mod", staging_sha, version="2.0",
            ), data)
            pins = {
                mod_id: {"default": digests[0], "builds": {"27290801": digests[1]}},
                optional_id: {"default": optional_digest, "builds": {}},
            }
            core.save_profile(data, "Pinned", [mod_id], revision_pins=pins)
            stock_builds = {
                public_sha: ("27184849", core.STOCK_MANIFEST),
                staging_sha: ("27290801", core.STOCK_MANIFEST),
            }

            with patch.dict(core.KNOWN_STOCK_BUILDS, stock_builds), patch("steam.discover", return_value=[public]):
                if backend == "qt":
                    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                    try:
                        from PySide6.QtCore import Qt
                        from PySide6.QtWidgets import QApplication
                    except ImportError:
                        self.skipTest("PySide6 unavailable")
                    import ui as ui_module

                    qt_app = QApplication.instance() or QApplication([])
                    self.assertEqual(qt_app.platformName(), "offscreen")
                    window = ui_module.Window(kit, data, LOADER_DIR)
                    close = window.close
                    set_game = window.game_edit.setText
                    select_profile = window.profile_combo.setCurrentText

                    def set_mod_checked(mod_id: str, enabled: bool) -> None:
                        row = next(index for index, mod in enumerate(window.mods) if mod.id == mod_id)
                        state = Qt.CheckState.Checked if enabled else Qt.CheckState.Unchecked
                        window.mod_list.item(row).setCheckState(state)
                else:
                    import tkinter as tk
                    import ui_tk as ui_module

                    try:
                        tk_root = tk.Tk()
                    except tk.TclError as err:
                        self.skipTest(f"Tk display unavailable: {err}")
                    tk_root.withdraw()
                    window = ui_module.TkLoaderApp(tk_root, kit, data, LOADER_DIR)
                    close = tk_root.destroy
                    set_game = window.game_var.set

                    def select_profile(name: str) -> None:
                        window.profile_var.set(name)
                        window._on_profile_selected(name)

                    def set_mod_checked(mod_id: str, enabled: bool) -> None:
                        window.mod_check_vars[mod_id].set(enabled)

                try:
                    select_profile("Pinned")
                    self.assertEqual([mod.version for mod in window.enabled_mods()], ["1.0"])
                    self.assertTrue(window.save_current_profile("Copied"))
                    self.assertEqual(core.load_profiles(data)["Copied"]["revision_pins"], pins)

                    set_game(str(staging))
                    self.assertEqual([mod.version for mod in window.enabled_mods()], ["2.0"])
                    preset = root / "selected.dtpreset.json"
                    set_mod_checked(optional_id, True)
                    window.export_pack_to_file(preset, "Selection", mode="preset")
                    pack_mods = json.loads(preset.read_text())["mods"]
                    self.assertEqual({mod["id"]: mod["version"] for mod in pack_mods}, {mod_id: "2.0", optional_id: "1.0"})

                    with patch.object(window, "confirm_untrusted_dlls", return_value=True), \
                         patch.object(ui_module, "deploy_to_steam", return_value={"enabled_mods": [mod_id]}) as deploy:
                        window.on_apply()
                        deployed = {mod.id: mod.version for mod in deploy.call_args.args[1]}
                        self.assertEqual(deployed, {mod_id: "2.0", optional_id: "1.0"})
                        self.assertEqual(deploy.call_args.kwargs["expected_profile_exe_sha256"], staging_sha)
                        deploy.reset_mock()

                        pinned = next(mod for mod in window.enabled_mods() if mod.id == mod_id)
                        (pinned.root_dir / "mod.json").unlink()
                        error_dialog = patch.object(ui_module.messagebox, "showerror") if backend == "tk" else nullcontext()
                        with error_dialog:
                            window.on_apply()
                        deploy.assert_not_called()
                        with self.assertRaises(ValueError):
                            window.export_pack_to_file(root / "blocked.dtpreset.json", "Blocked", mode="preset")
                        set_mod_checked(mod_id, False)
                        window.on_apply()
                        deployed = {mod.id: mod.version for mod in deploy.call_args.args[1]}
                        self.assertEqual(deployed, {optional_id: "1.0"})

                    select_profile(ui_module.DEFAULT_PROFILE_LABEL)
                    self.assertEqual({mod.id: mod.version for mod in window.mods}, {mod_id: "3.0", optional_id: "2.0"})
                finally:
                    close()

    def test_qt_uses_exact_revisions_for_apply_and_share(self) -> None:
        self._check_profile_revisions("qt")

    def test_tk_uses_exact_revisions_for_apply_and_share(self) -> None:
        self._check_profile_revisions("tk")


if __name__ == "__main__":
    unittest.main()
