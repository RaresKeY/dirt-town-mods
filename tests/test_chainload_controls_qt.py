"""Exercise the preserved version DLL choice through the offscreen Qt loader."""

from contextlib import contextmanager
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import core, make_synthetic_win64_dll, sha256_file

import saves


class ChainloadControlsQtTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            raise unittest.SkipTest("PySide6 unavailable")
        cls.app = QApplication.instance() or QApplication([])
        if cls.app.platformName() != "offscreen":
            raise unittest.SkipTest("These checks require the Qt offscreen platform")

    def setUp(self) -> None:
        import ui

        self.ui = ui
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        root = Path(scratch.name)
        self.data = root / "data"
        self.kit = root / "kit"
        self.profile = root / "profile"
        self.profile.mkdir()
        self.games = [self._make_game(root / folder) for folder in ("SteamA", "SteamB")]
        exe, pack = (self.games[0] / name for name in ("dirttown.exe", "data.pack"))
        runtime = self.kit / "runtime"
        runtime.mkdir(parents=True)
        (runtime / "version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        manifest = "fixture-stock.sha256"
        (self.kit / manifest).write_text(
            "".join(f"{sha256_file(path)}  {path.name}\n" for path in (exe, pack)), encoding="utf-8"
        )

        environment = {key: str(root / name) for key, name in (
            ("HOME", "home"), ("XDG_DATA_HOME", "xdg-data"), ("XDG_CONFIG_HOME", "xdg-config"),
            ("XDG_CACHE_HOME", "xdg-cache"),
        )}
        for value in environment.values():
            Path(value).mkdir()
        for setting in (
            patch.dict(os.environ, environment),
            patch.dict(core.KNOWN_STOCK_BUILDS, {sha256_file(exe): ("27184849", manifest)}),
            patch("steam.steam_roots", return_value=[root / "SteamA", root / "SteamB"]),
            patch("steam.discover", return_value=self.games),
            patch("steam.discover_profile_dirs", return_value=[self.profile]),
            patch.object(saves, "is_dirt_town_running", return_value=False),
        ):
            setting.start()
            self.addCleanup(setting.stop)
        core.save_trust_prefs(self.data, {"suppress_unknown_dll_warning": True})

    @staticmethod
    def _make_game(steam_root: Path) -> Path:
        steamapps = steam_root / "steamapps"
        game = steamapps / "common" / "Dirt Town"
        game.mkdir(parents=True)
        (game / "dirttown.exe").write_bytes(b"synthetic stock executable")
        (game / "data.pack").write_bytes(b"synthetic stock data")
        (game / "version.dll").write_bytes(make_synthetic_win64_dll(steam_root.name.encode()))
        registry = steamapps / "compatdata" / "5275590" / "pfx" / "user.reg"
        registry.parent.mkdir(parents=True)
        registry.write_text("WINE REGISTRY Version 2\n", encoding="utf-8")
        return game

    @contextmanager
    def _window(self):
        from PySide6.QtCore import QEvent

        window = self.ui.Window(self.kit, self.data, self.kit)
        try:
            yield window
        finally:
            window.prefs.sync()
            window.close()
            window.deleteLater()
            self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def _applied(self, window, game: Path) -> dict:
        self.assertIn("Applied", window.status.text())
        self.assertEqual(window.chainload_sources_lbl.text(), core.format_chainload_sources(window._last_status))
        return json.loads((game / core.STATE_FILENAME).read_bytes())

    def test_disable_apply_restart_enable_and_restore_original(self) -> None:
        game = self.games[0]
        original = (game / "version.dll").read_bytes()
        manual = game / "manual.dll"
        backup = game / core.PRESERVED_FOREIGN_HOST_NAME
        manual.write_bytes(make_synthetic_win64_dll(b"Independent manual chainload"))
        with self._window() as window:
            self.assertFalse(window.load_preserved_chainload_chk.isHidden())
            self.assertTrue(window.load_preserved_chainload_chk.isChecked())
            window.chainload_edit.setText(manual.name)
            window.load_preserved_chainload_chk.click()
            window.refresh_state()
            self.assertFalse(window.load_preserved_chainload_chk.isChecked())
            self.assertFalse(backup.exists())
            self.assertFalse((game / core.STATE_FILENAME).exists())

            window.on_apply()
            applied = self._applied(window, game)
            self.assertEqual(applied["chainload_dlls"], [manual.name])
            sources = window.chainload_sources_lbl.text()
            self.assertIn("version.dll · Dirt Town Native Mod Loader host", sources)
            self.assertIn(f"{manual.name} · Manual · Configured", sources)
            self.assertIn(f"{backup.name} · Preserved · Retained for restore", sources)
            self.assertEqual(backup.read_bytes(), original)
            self.assertEqual(window.chainload_edit.text(), manual.name)
            effective, disabled, _ = core.parse_chainload_toml_ex(
                (game / core.CONFIG_FILENAME).read_text(encoding="utf-8")
            )
            self.assertEqual(effective, (manual.name,))
            self.assertIn(backup.name.casefold(), disabled)

        with self._window() as window:
            self.assertFalse(window.load_preserved_chainload_chk.isHidden())
            self.assertFalse(window.load_preserved_chainload_chk.isChecked())
            self.assertEqual(window.chainload_edit.text(), manual.name)
            window.load_preserved_chainload_chk.click()
            window.on_apply()
            applied = self._applied(window, game)
            self.assertEqual(applied["chainload_dlls"], [backup.name, manual.name])
            window.on_uninstall(interactive=False)
            self.assertEqual((game / "version.dll").read_bytes(), original)
            self.assertEqual(window.chainload_edit.text(), manual.name)
            self.assertTrue(manual.is_file())

    def test_drafts_survive_refresh_and_failures_without_leaking_to_other_games(self) -> None:
        first, second = self.games
        with self._window() as window:
            window.load_preserved_chainload_chk.click()
            window.game_edit.setText(str(second))
            self.assertTrue(window.load_preserved_chainload_chk.isChecked())
            with patch.object(self.ui, "deploy_to_steam", wraps=core.deploy_to_steam) as deploy:
                window.on_apply()
            self.assertIsNone(deploy.call_args.kwargs.get("load_preserved_chainload"))
            self.assertEqual(self._applied(window, second)["chainload_dlls"], [core.PRESERVED_FOREIGN_HOST_NAME])
            self.assertFalse((first / core.STATE_FILENAME).exists())

            window.game_edit.setText(str(first))
            self.assertFalse(window.load_preserved_chainload_chk.isChecked())
            with patch.object(self.ui, "deploy_to_steam", side_effect=OSError("fixture Apply failure")) as deploy:
                window.on_apply()
            self.assertIs(deploy.call_args.kwargs["load_preserved_chainload"], False)
            self.assertIn("fixture Apply failure", window.status.text())
            window.refresh_state()
            self.assertFalse(window.load_preserved_chainload_chk.isChecked())
            self.assertFalse((first / core.STATE_FILENAME).exists())

            with patch.object(self.ui, "deploy_to_steam", wraps=core.deploy_to_steam) as deploy:
                window.on_apply()
            self.assertIs(deploy.call_args.kwargs["load_preserved_chainload"], False)
            self.assertEqual(self._applied(window, first)["chainload_dlls"], [])

            with patch.object(self.ui, "deploy_to_steam", wraps=core.deploy_to_steam) as deploy:
                window.on_apply()
            self.assertIsNone(deploy.call_args.kwargs.get("load_preserved_chainload"))

    def test_managed_import_preserves_only_a_passive_restore_copy(self) -> None:
        game = self.games[0]
        original = (game / "version.dll").read_bytes()
        with self._window() as window:
            self.assertFalse(window.load_preserved_chainload_chk.isHidden())
            mod = window.import_foreign_dll()
            self.assertIsNotNone(mod)
            window.on_apply()
            applied = self._applied(window, game)
            alias, = window._last_status.managed_chainload_dlls
            self.assertEqual(applied["chainload_dlls"], [alias])
            self.assertEqual((game / alias).read_bytes(), original)
            self.assertEqual((game / core.RESTORE_ONLY_FOREIGN_HOST_NAME).read_bytes(), original)
            self.assertTrue(window.load_preserved_chainload_chk.isHidden())
            self.assertIn(alias, window.chainload_sources_lbl.text())
            self.assertEqual(window.chainload_edit.text(), "")

    def test_importing_an_already_preserved_dll_configures_only_its_library_copy(self) -> None:
        game = self.games[0]
        original = (game / "version.dll").read_bytes()
        backup = game / core.PRESERVED_FOREIGN_HOST_NAME
        with self._window() as window:
            window.on_apply()
            self.assertEqual(self._applied(window, game)["chainload_dlls"], [backup.name])
            self.assertEqual(backup.read_bytes(), original)
            window.chainload_edit.setText(backup.name)
            mod = window.import_foreign_dll(backup.name)
            self.assertIsNotNone(mod)
            window.on_apply()
            applied = self._applied(window, game)
            alias, = window._last_status.managed_chainload_dlls
            self.assertEqual(applied["chainload_dlls"], [alias])
            self.assertEqual((game / alias).read_bytes(), original)
            self.assertEqual(backup.read_bytes(), original)
            self.assertEqual(window.chainload_edit.text(), backup.name)


if __name__ == "__main__":
    unittest.main()
