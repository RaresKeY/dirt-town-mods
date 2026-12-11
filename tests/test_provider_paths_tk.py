"""Exercise shared provider selections through the portable Tk desktop."""

from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import LOADER_DIR, _make_native_zip, _make_steam_fixture, _make_win64_dll, core, sha256_bytes


class TestTkProviderPaths(unittest.TestCase):
    def _open_app(self, root: Path, *, conflicting: bool = False):
        try:
            import tkinter as tk
        except ImportError:
            self.skipTest("Tkinter unavailable")
        try:
            window = tk.Tk()
        except tk.TclError as error:
            self.skipTest(f"Tk display unavailable: {error}")
        window.withdraw()
        self.addCleanup(window.destroy)

        import ui_tk

        stock = b"provider path fixture"
        kit, game, _ = _make_steam_fixture(root, stock)
        stock_sha = sha256_bytes(stock)
        data = root / "loader data"
        tk_provider = root / "Tk provider.dll"
        qt_provider = root / "Qt provider.dll"
        for file in (tk_provider, qt_provider):
            file.write_bytes(_make_win64_dll(file.stem.encode("ascii")))
        mod_id = "provider-test"
        providers = [{"id": "ngx", "filename": "nvngx_dlss.dll", "sha256": "1" * 64}]
        if not conflicting:
            providers.append({"id": "fsr", "filename": "amd_fidelityfx_upscaler_dx12.dll", "sha256": "2" * 64})
        manifest = {
            "schema": 2, "id": mod_id, "name": "Provider Test", "version": "1.0",
            "steam_app_id": "5275590", "steam_build_id": "27184849", "stock_exe_sha256": stock_sha,
            "plugin": {"dll": "provider_test.dll", "abi_version": 1, "priority": 50},
            "providers": providers,
        }
        package = core.import_mod_zip(
            _make_native_zip(root / "mod.zip", mod_id, "Provider Test", stock_sha,
                             extra_files={"mod.json": json.dumps(manifest).encode("utf-8")}),
            data,
        )
        (data / "loader-prefs.json").write_text(json.dumps({
            f"enabled:{mod_id}": True,
            "provider:ngx": str(tk_provider),
        }), encoding="utf-8")
        qt_id = "ngx" if conflicting else "fsr"
        old_qt = f"[provider]\n{qt_id}={qt_provider.as_posix()}\n"
        (data / "loader.ini").write_text(old_qt, encoding="utf-8")
        with patch("steam.discover", return_value=[game]):
            app = ui_tk.TkLoaderApp(window, kit, data, LOADER_DIR)
        self.assertEqual([mod.id for mod in app.enabled_mods()], [mod_id])
        return app, ui_tk, data, package, tk_provider, qt_provider, old_qt

    def test_apply_promotes_legacy_and_respects_a_new_clear(self) -> None:
        from provider_paths import load_provider_choices, save_provider_choices

        with tempfile.TemporaryDirectory() as directory:
            app, ui_tk, data, package, tk_provider, qt_provider, _ = self._open_app(Path(directory))
            self.assertEqual(Path(app.provider_vars["ngx"].get()), tk_provider)
            self.assertEqual(Path(app.provider_vars["fsr"].get()), qt_provider)
            with patch.object(ui_tk, "save_provider_choices", wraps=save_provider_choices) as save:
                app.rebuild_providers()
                save.assert_not_called()

                save_provider_choices(data, {"ngx": ""})
                self.assertEqual(Path(app.provider_vars["ngx"].get()), tk_provider)
                self.assertEqual(app._provider_map(), {"ngx": None, "fsr": qt_provider})
                save.assert_called_once()
                self.assertEqual(save.call_args.args, (data, {}))
                self.assertEqual(set(save.call_args.kwargs["legacy"]), {"fsr"})
                self.assertEqual(Path(save.call_args.kwargs["legacy"]["fsr"]), qt_provider)
                choices = load_provider_choices(data, ["ngx", "fsr"])
                self.assertEqual(choices["ngx"].value, "")
                self.assertFalse(choices["fsr"].legacy)

                save.reset_mock()
                self.assertEqual(app.provider_vars["ngx"].get(), "")
                app.rebuild_providers()
                app._provider_map()
                save.assert_not_called()

                save_provider_choices(data, {"ngx": str(tk_provider)})
                app.rebuild_providers()
                save_provider_choices(data, {"ngx": ""})
                self.assertEqual(Path(app.provider_vars["ngx"].get()), tk_provider)
                with patch.object(ui_tk.filedialog, "askopenfilename", return_value=str(tk_provider)):
                    app._browse_provider(package.providers[0])
                save.assert_called_once_with(data, {"ngx": str(tk_provider)}, legacy={})
                self.assertEqual(app._provider_map(), {"ngx": tk_provider, "fsr": qt_provider})

    def test_browse_and_clear_saved_choices_without_changing_legacy_preferences(self) -> None:
        from provider_paths import load_provider_choices, save_provider_choices

        with tempfile.TemporaryDirectory() as directory:
            app, ui_tk, data, package, tk_provider, qt_provider, old_qt = self._open_app(
                Path(directory), conflicting=True,
            )
            self.assertEqual(app.provider_vars["ngx"].get(), "")
            self.assertTrue(app._provider_warnings["ngx"].winfo_manager())
            self.assertEqual(app._provider_warnings["ngx"].cget("text"), load_provider_choices(data, ["ngx"])["ngx"].warning)

            with patch.object(ui_tk, "save_provider_choices", wraps=save_provider_choices) as save, \
                 patch.object(ui_tk.filedialog, "askopenfilename", return_value=str(qt_provider)):
                app._browse_provider(package.providers[0])
                save.assert_called_once_with(data, {"ngx": str(qt_provider)}, legacy={})
                self.assertFalse(app._provider_warnings["ngx"].winfo_manager())
                self.assertEqual(app._provider_map(), {"ngx": qt_provider})
                save.assert_called_once()

                var = app.provider_vars["ngx"]
                var.set("")
                app._commit_provider_field("ngx", var)
                self.assertEqual(save.call_args.args, (data, {"ngx": ""}))
                save.reset_mock()
                app.rebuild_providers()
                self.assertEqual(app._provider_map(), {"ngx": None})
                save.assert_not_called()
            prefs = json.loads((data / "loader-prefs.json").read_text(encoding="utf-8"))
            self.assertEqual(prefs["provider:ngx"], str(tk_provider))
            self.assertEqual((data / "loader.ini").read_text(encoding="utf-8"), old_qt)

    def test_failed_save_keeps_intentional_draft_available_for_apply(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            app, ui_tk, _, _, _, qt_provider, _ = self._open_app(Path(directory), conflicting=True)
            with patch.object(ui_tk, "save_provider_choices", side_effect=PermissionError("fixture denied")) as save:
                var = app.provider_vars["ngx"]
                var.set(str(qt_provider))
                app._commit_provider_field("ngx", var)
                self.assertIn("fixture denied", app.status_var.get())
                save.assert_called_once()
                app.rebuild_providers()
                save.assert_called_once()
                self.assertEqual(app.provider_vars["ngx"].get(), str(qt_provider))
                with patch.object(ui_tk, "inspect_mod_build_compatibility", return_value=("Fixture", [])), \
                     patch.object(app, "confirm_untrusted_dlls", return_value=True), \
                     patch.object(ui_tk, "deploy_to_steam", return_value={"enabled_mods": ["provider-test"]}) as deploy, \
                     patch.object(ui_tk.messagebox, "showerror", side_effect=AssertionError("Apply failed")):
                    app.on_apply()
                self.assertEqual(deploy.call_args.kwargs["provider_paths"], {"ngx": qt_provider})
                self.assertEqual(save.call_count, 2)


if __name__ == "__main__":
    unittest.main()
