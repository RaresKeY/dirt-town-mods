"""Verify preserved version.dll choices through Tk's real Apply callback."""

from contextlib import ExitStack
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import _make_steam_fixture, _make_win64_dll, core, sha256_bytes


class TestTkPreservedChainload(unittest.TestCase):
    def setUp(self) -> None:
        import tkinter as tk

        import ui_tk

        cleanup = ExitStack()
        self.addCleanup(cleanup.close)
        self.root = Path(cleanup.enter_context(tempfile.TemporaryDirectory())).resolve()
        stock = b"preserved proxy Tk fixture"
        stock_sha = sha256_bytes(stock)
        self.loader_dir = self.root / "loader"
        self.loader_dir.mkdir()
        (self.loader_dir / core.STOCK_MANIFEST).write_text(
            f"{stock_sha}  dirttown.exe\n", encoding="utf-8",
        )
        self.kit, self.game, _ = _make_steam_fixture(self.root, stock, with_profile=False)
        _, self.other_game, _ = _make_steam_fixture(self.root / "other steam", stock, with_profile=False)
        self.data = self.root / "data"
        self.payload = _make_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.4.0\x00")
        self.foreign_root = self.game / core.HOST_DLL_NAME
        self.foreign_root.write_bytes(self.payload)

        cleanup.enter_context(patch.dict(
            core.KNOWN_STOCK_BUILDS, {stock_sha: ("27184849", core.STOCK_MANIFEST)},
        ))
        cleanup.enter_context(patch("steam.discover", return_value=[self.game, self.other_game]))
        cleanup.enter_context(patch("steam.discover_profile_dirs", return_value=[]))
        cleanup.enter_context(patch("saves.is_dirt_town_running", return_value=False))
        cleanup.enter_context(patch.object(core, "ensure_proton_dll_override", return_value=None))
        self.showerror = cleanup.enter_context(patch.object(ui_tk.messagebox, "showerror"))
        self.ui_tk = ui_tk

        try:
            self.window = tk.Tk()
        except tk.TclError as error:
            self.skipTest(f"Tk display unavailable: {error}")
        cleanup.callback(self.window.destroy)
        self.window.withdraw()

    def _open_app(self):
        app = self.ui_tk.TkLoaderApp(self.window, self.kit, self.data, self.loader_dir)
        self.assertEqual(Path(app.game_var.get()), self.game)
        trust = patch.object(app, "confirm_untrusted_dlls", return_value=True)
        self.addCleanup(trust.stop)
        self.confirm_trust = trust.start()
        self.assertFalse(app.preserved_chainload_check.winfo_manager())
        app.advanced_toggle_btn.invoke()
        return app

    def _receipt(self, game: Path) -> dict:
        return json.loads((game / core.STATE_FILENAME).read_text(encoding="utf-8"))

    def test_choice_stages_per_game_and_survives_failed_apply(self) -> None:
        (self.other_game / core.HOST_DLL_NAME).write_bytes(self.payload)
        app = self._open_app()
        control = app.preserved_chainload_check
        self.assertEqual(control.winfo_manager(), "pack")
        self.assertTrue(app.preserved_chainload_var.get())

        control.invoke()
        app.refresh_state()
        app.advanced_toggle_btn.invoke()
        app.advanced_toggle_btn.invoke()
        self.assertFalse(app.preserved_chainload_var.get())
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        self.assertEqual(self.foreign_root.read_bytes(), self.payload)
        self.assertEqual(app.chainload_var.get(), "")

        app.game_var.set(str(self.other_game))
        self.assertTrue(app.preserved_chainload_var.get())
        app.on_apply()
        self.showerror.assert_not_called()
        self.assertIn(core.PRESERVED_FOREIGN_HOST_NAME, self._receipt(self.other_game)["chainload_dlls"])

        app.game_var.set(str(self.game))
        self.assertFalse(app.preserved_chainload_var.get())
        with patch.object(self.ui_tk, "deploy_to_steam", side_effect=OSError("test Apply error")) as deploy:
            app.on_apply()
        self.assertIs(deploy.call_args.kwargs["load_preserved_chainload"], False)
        self.showerror.assert_called_once()
        self.showerror.reset_mock()
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        self.assertFalse(app.preserved_chainload_var.get())

        backup = self.game / core.PRESERVED_FOREIGN_HOST_NAME
        app.on_apply()
        self.showerror.assert_not_called()
        reviewed = self.confirm_trust.call_args.args[0]
        self.assertTrue(any(entry.filename == core.HOST_DLL_NAME for entry in reviewed))
        self.assertEqual(backup.read_bytes(), self.payload)
        self.assertNotIn(backup.name, self._receipt(self.game)["chainload_dlls"])
        self.assertFalse(app.preserved_chainload_var.get())
        self.assertIn(f'"{backup.name}" = false', (self.game / core.CONFIG_FILENAME).read_text())
        self.assertEqual(app.chainload_var.get(), "")
        self.assertEqual(app.prefs["chainload"], "")

        with patch.object(self.ui_tk, "deploy_to_steam", wraps=core.deploy_to_steam) as deploy:
            app.on_apply()
        self.showerror.assert_not_called()
        self.assertIsNone(deploy.call_args.kwargs["load_preserved_chainload"])
        self.assertNotIn(backup.name, self._receipt(self.game)["chainload_dlls"])
        self.assertFalse(app.preserved_chainload_var.get())

        control.invoke()
        app.on_apply()
        self.showerror.assert_not_called()
        self.assertIn(backup.name, self._receipt(self.game)["chainload_dlls"])
        self.assertTrue(app.preserved_chainload_var.get())
        self.assertEqual(app.prefs["chainload"], "")

        app.on_uninstall(interactive=False)
        self.showerror.assert_not_called()
        self.assertEqual(self.foreign_root.read_bytes(), self.payload)
        self.assertFalse(backup.exists())

    def test_applied_sources_include_passive_managed_and_manual_dlls(self) -> None:
        proxy = core.import_foreign_dll_from_game(self.game, self.data, core.HOST_DLL_NAME)
        manual = "manual.dll"
        (self.game / manual).write_bytes(_make_win64_dll(b"Explicit chainload fixture"))
        app = self._open_app()
        self.assertEqual(app.preserved_chainload_check.winfo_manager(), "pack")
        app.mod_check_vars[proxy.id].set(True)
        app.chainload_var.set(manual)
        app.on_apply()
        self.showerror.assert_not_called()

        state = self._receipt(self.game)
        managed, = state["managed_proxy_version_dlls"]
        self.assertCountEqual(state["chainload_dlls"], [manual, managed])
        backup = self.game / core.RESTORE_ONLY_FOREIGN_HOST_NAME
        self.assertEqual(backup.read_bytes(), self.payload)
        self.assertFalse(app.preserved_chainload_check.winfo_manager())

        status = core.inspect_game(self.game, self.kit, self.loader_dir, data_dir=self.data)
        details = core.format_chainload_sources(status)
        for name in (core.HOST_DLL_NAME, backup.name, managed, manual):
            self.assertIn(name, details)
        self.assertIn(details, app.badge_var.get())
        self.assertEqual(app.chainload_var.get(), manual)
        self.assertEqual(app.prefs["chainload"], manual)


if __name__ == "__main__":
    unittest.main()
