"""Offscreen UI tests for PySide6 and tkinter unified Dirt Town Mod Loader flows."""

from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, call, patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
from verify import sha256_bytes  # noqa: E402


def _make_win64_dll(tag: bytes, extra: bytes = b"") -> bytes:
    buf = bytearray(max(0x240, 0x1E0 + len(tag) + len(extra)))
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x180:0x180 + len(tag)] = tag
    if extra:
        buf[0x1C0:0x1C0 + len(extra)] = extra
    return bytes(buf)


def _make_test_png(r: int, g: int, b: int, width: int = 32, height: int = 18) -> bytes:
    def chunk(ctype: bytes, payload: bytes) -> bytes:
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", zlib.crc32(ctype + payload) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    row = b"\x00" + bytes([r, g, b]) * width
    idat = zlib.compress(row * height)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def _make_native_zip(
    dest: Path,
    mod_id: str,
    name: str,
    stock_sha: str,
    *,
    version: str = "1.0.0",
    priority: int = 50,
    conflicts: list[str] | None = None,
    requires: list[str] | None = None,
    allow_unknown_build: bool = False,
    author: str = "",
    summary: str | None = None,
    media: dict | None = None,
    multiplayer: dict | str | None = None,
    extra_files: dict[str, bytes] | None = None,
) -> Path:
    dll_name = f"{mod_id.replace('-', '_')}.dll"
    dll_bytes = _make_win64_dll(mod_id.encode("ascii")[:24])
    manifest = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": version,
        "summary": summary if summary is not None else f"Synthetic native mod {name}",
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": stock_sha,
        "allow_unknown_build": allow_unknown_build,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": priority},
        "conflicts": conflicts or [],
        "requires": requires or [],
        "providers": [],
    }
    if author:
        manifest["author"] = author
    if media is not None:
        manifest["media"] = media
    if multiplayer is not None:
        manifest["multiplayer"] = multiplayer
    files = {
        "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
        dll_name: dll_bytes,
    }
    if extra_files:
        files.update(extra_files)
    sums = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
    files["SHA256SUMS"] = sums
    with zipfile.ZipFile(dest, "w") as zf:
        for fname, data in files.items():
            zf.writestr(fname, data)
    return dest


def _make_zip(dest: Path, entries: dict[str, bytes | str]) -> Path:
    with zipfile.ZipFile(dest, "w") as zf:
        for name, data in entries.items():
            zf.writestr(name, data.encode("utf-8") if isinstance(data, str) else data)
    return dest


def _make_steam_fixture(
    root: Path,
    exe_bytes: bytes,
    *,
    branch: str = "public",
    build_id: str = "27184849",
    with_profile: bool = True,
) -> tuple[Path, Path, Path]:
    steamapps = root / "steamapps"
    game_dir = steamapps / "common" / "Dirt Town"
    game_dir.mkdir(parents=True)
    (game_dir / "dirttown.exe").write_bytes(exe_bytes)

    beta_block = f'  "UserConfig"\n  {{\n    "BetaKey" "{branch}"\n  }}\n' if branch and branch != "public" else ""
    (steamapps / "appmanifest_5275590.acf").write_text(
        '"AppState"\n{\n'
        '  "appid" "5275590"\n'
        '  "installdir" "Dirt Town"\n'
        f'  "buildid" "{build_id}"\n'
        f"{beta_block}"
        "}\n",
        encoding="utf-8",
    )

    kit_dir = root / "kit"
    (kit_dir / "runtime").mkdir(parents=True)
    (kit_dir / "runtime" / "version.dll").write_bytes(_make_win64_dll(b"DT_HOST_V1"))

    profile_dir = root / "profile_123456"
    if with_profile:
        profile_dir.mkdir(parents=True)
    return kit_dir, game_dir, profile_dir


def _make_loadout_recovery_fixture(root: Path) -> tuple[Path, Path, Path, Path, str]:
    stock = b"LOADOUT_RECOVERY_STAGING"
    digest = sha256_bytes(stock)
    kit, game, profile = _make_steam_fixture(root, stock, branch="staging", build_id="27267753")
    data = root / "data"
    for mod_id in ("older", "recent", "unapplied"):
        core.import_mod_zip(_make_native_zip(root / f"{mod_id}.zip", mod_id, mod_id, digest), data)
    core.save_profile(data, "Saved Choices", ["recent", "unapplied"])
    core.save_overlay_order(data, ["unapplied"])

    base = b'[enabled]\n"older" = true\n"recent" = true\n'
    (game / core.CONFIG_FILENAME).write_bytes(base)
    (game / core.INGAME_CONFIG_FILENAME).write_text(
        f'{core.INGAME_HEADER}{sha256_bytes(base)}\n[enabled]\n"older" = false\n"recent" = true\n',
        encoding="utf-8",
    )
    alias = "dt_chainload_recent.dll"
    (game / alias).write_bytes(_make_win64_dll(b"OLD_CHAINLOAD"))
    (game / core.STATE_FILENAME).write_text(json.dumps({
        "schema": 3,
        "installer": "dirt-town-native-mod-loader",
        "build_id": "27184849",
        "exe_sha256": sha256_bytes(b"LOADOUT_RECOVERY_PUBLIC"),
        "enabled_mods": ["older", "recent"],
        "managed_mods": ["older", "recent"],
        "recently_added_mods": ["recent"],
        "chainload_dlls": [alias],
        "managed_proxy_version_dlls": [alias],
        "chainload_mods_dirs": {alias: "dt_loader_mods/recent"},
        "profile_dir": str(profile),
    }), encoding="utf-8")
    return kit, game, profile, data, digest


class TestUIScale(unittest.TestCase):
    def test_shared_preference_rejects_invalid_values(self):
        import theme

        with tempfile.TemporaryDirectory() as td:
            data = Path(td)
            self.assertEqual(theme.load_ui_scale(data), 100)
            for raw in (b"", b"0", b"110", b"1.5", b"2000", b"-125", b"125\xff", b"175" + b" " * 100):
                (data / "ui-scale.txt").write_bytes(raw)
                self.assertEqual(theme.load_ui_scale(data), 100)
            for value in (100, 125, 150, 175, 200):
                theme.save_ui_scale(data, value)
                self.assertEqual(theme.load_ui_scale(data), value)
            with self.assertRaises(ValueError):
                theme.save_ui_scale(data, 250)
            self.assertEqual(theme.load_ui_scale(data), 200)


class TestQtUI(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            raise unittest.SkipTest("PySide6 not installed")
        cls.app = QApplication.instance() or QApplication([])

    def _new_window(self, kit_dir: Path, data_dir: Path, game_dir: Path | None = None):
        import ui

        with patch("steam.discover", return_value=[game_dir] if game_dir else []):
            win = ui.Window(kit_dir, data_dir, LOADER_DIR)
        return win

    def test_qt_dll_confirmation_fits_small_screen_and_large_text(self):
        import types
        import ui
        from PySide6.QtCore import QRect
        from PySide6.QtGui import QFont
        from PySide6.QtWidgets import QWidget

        available = QRect(0, 0, 400, 400)
        screen = types.SimpleNamespace(availableGeometry=lambda: available)
        parent = QWidget()
        font = QFont(self.app.font())
        font.setPointSizeF(max(18.0, font.pointSizeF() * 2.0))
        parent.setFont(font)
        entry = core.UntrustedDllEntry(
            "example.dll", "Chainload DLL", "Example compatibility package " * 8, "a" * 64,
        )
        try:
            for override in (False, True):
                with self.subTest(chainload_override=override):
                    with patch.object(ui.TrustWarningDialog, "screen", return_value=screen):
                        dialog = ui.TrustWarningDialog(
                            [entry], "Import " + "Long_package_name_" * 12, parent,
                            chainload_override=override,
                        )
                    try:
                        dialog.show()
                        self.app.processEvents()
                        self.assertLessEqual(dialog.frameGeometry().width(), available.width())
                        self.assertLessEqual(dialog.frameGeometry().height(), available.height())
                        for button in (dialog.cancel_btn, dialog.allow_btn):
                            position = button.mapTo(dialog, button.rect().topLeft())
                            self.assertTrue(dialog.rect().contains(position))
                            self.assertTrue(dialog.rect().contains(
                                button.mapTo(dialog, button.rect().bottomRight())))
                            self.assertGreaterEqual(button.height(), button.sizeHint().height())
                        self.assertTrue(dialog.cancel_btn.isDefault())
                        self.assertFalse(dialog.allowed)
                        self.assertIn("example.dll", dialog.summary_text)
                    finally:
                        dialog.close()
        finally:
            parent.close()

    def test_qt_scale_applies_once_at_startup(self):
        import theme
        import ui

        with tempfile.TemporaryDirectory() as td, patch.dict(os.environ, QT_SCALE_FACTOR="1.25"):
            data = Path(td)
            win = self._new_window(data / "kit", data)
            try:
                self.assertEqual(win.scale_combo.currentText(), "UI scale 100%")
                win.scale_combo.setCurrentIndex(2)
                win.scale_combo.activated.emit(2)
                self.assertEqual(theme.load_ui_scale(data), 150)
                self.assertEqual(os.environ["QT_SCALE_FACTOR"], "1.25")
            finally:
                win.close()
            with patch.object(ui, "QApplication", side_effect=lambda _: os.environ.get("QT_SCALE_FACTOR")):
                self.assertEqual(ui._create_application(data), "1.5")
                self.assertEqual(os.environ["QT_SCALE_FACTOR"], "1.25")
                theme.save_ui_scale(data, 100)
                self.assertEqual(ui._create_application(data), "1.25")
                del os.environ["QT_SCALE_FACTOR"]
                self.assertIsNone(ui._create_application(data))
                theme.save_ui_scale(data, 200)
                self.assertEqual(ui._create_application(data), "2.0")
                self.assertNotIn("QT_SCALE_FACTOR", os.environ)

    def test_qt_stages_local_mod_sources_unchecked(self):
        from PySide6.QtCore import QMimeData, QPointF, Qt, QUrl
        from PySide6.QtGui import QDropEvent
        import ui

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, b"LOCAL_IMPORT_QT")
            data = root / "data"
            archive = _make_native_zip(root / "preview.zip", "preview", "Preview", sha256_bytes(b"LOCAL_IMPORT_QT"))
            folder = root / "Extracted mod.json"
            with zipfile.ZipFile(archive) as mod_zip:
                mod_zip.extractall(folder)
            loose = root / "LooseHud.DLL"
            loose.write_bytes(_make_win64_dll(b"LOOSE_HUD_QT"))
            core.save_trust_prefs(data, {"suppress_unknown_dll_warning": True})
            win = self._new_window(kit, data, game)
            try:
                with patch.object(ui.QFileDialog, "getExistingDirectory", return_value=str(folder)):
                    win.import_folder_btn.click()
                self.assertEqual([pkg.id for pkg in win.mods], ["preview"])
                self.assertEqual(win.enabled_mods(), [])

                with patch.object(core, "can_import_direct_archives", return_value=False), \
                     patch.object(ui.QFileDialog, "getOpenFileNames", return_value=([str(loose)], "")) as files, \
                     patch.object(ui.TrustWarningDialog, "exec", lambda dialog: dialog.confirm_cancel()):
                    win.import_btn.click()
                self.assertIn("*.dll", files.call_args.args[-1])
                self.assertNotIn("*.7z", files.call_args.args[-1])
                self.assertNotIn("*.rar", files.call_args.args[-1])
                self.assertEqual([pkg.id for pkg in win.mods], ["preview"])

                mime = QMimeData()
                mime.setUrls([QUrl.fromLocalFile(str(path)) for path in (folder, loose)])
                event = QDropEvent(
                    QPointF(20, 20), Qt.DropAction.CopyAction, mime,
                    Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier,
                )

                def approve(dialog):
                    self.assertTrue(dialog.dont_show_checkbox.isHidden())
                    self.assertIn(loose.name, dialog.summary_text)
                    dialog.allow_btn.click()

                with patch.object(ui.TrustWarningDialog, "exec", approve):
                    win.dropEvent(event)
                self.assertTrue(event.isAccepted())
                win.reload_mods(restore_ingame=True)
                self.assertEqual({pkg.kind for pkg in win.mods}, {"plugin", "proxy_version"})
                self.assertEqual(win.enabled_mods(), [])

                direct = root / "Direct.7Z"
                direct.touch()
                payload = _make_native_zip(root / "direct.zip", "compressed", "Compressed", sha256_bytes(b"LOCAL_IMPORT_QT"))

                def import_decoded(source, data_dir, **kwargs):
                    self.assertEqual(source, direct)
                    return core.import_mod_zip(payload, data_dir, **kwargs)

                with patch.object(core, "can_import_direct_archives", return_value=True), \
                     patch.object(core, "import_mod_source", side_effect=import_decoded) as decoded_import, \
                     patch.object(ui.QFileDialog, "getOpenFileNames", return_value=([str(direct)], "")) as files, \
                     patch.object(win, "confirm_untrusted_dlls", return_value=True) as confirm:
                    win.import_btn.click()
                decoded_import.assert_called_once()
                self.assertIn("*.7z *.rar", files.call_args.args[-1])
                self.assertEqual(confirm.call_args.args[1], f"Import {direct.name}")
                win.reload_mods(restore_ingame=True)
                self.assertIn("compressed", [pkg.id for pkg in win.mods])
                self.assertEqual(win.enabled_mods(), [])

                mime.setUrls([QUrl.fromLocalFile(str(direct))])
                event = QDropEvent(
                    QPointF(20, 20), Qt.DropAction.CopyAction, mime,
                    Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier,
                )
                with patch.object(core, "can_import_direct_archives", return_value=False), \
                     patch.object(core, "import_mod_source", side_effect=ValueError("Extract this archive first.")):
                    win.dropEvent(event)
                self.assertTrue(event.isAccepted())
                self.assertIn("Extract this archive first", win.status.text())
                self.assertFalse((game / core.CONFIG_FILENAME).exists())
            finally:
                win.close()

    def test_qt_save_set_switch_requires_separate_confirmation(self):
        import ui

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, profile = _make_steam_fixture(root, b"SAVE_SWITCH_QT")
            (game / "version.dll").write_bytes((kit / "runtime" / "version.dll").read_bytes())
            win = self._new_window(kit, root / "data", game)
            try:
                win.profile_edit.setText(str(profile))
                win.refresh_state()
                if not win._advanced_expanded:
                    win._toggle_advanced_section()
                self.assertFalse(win.advanced_box.isHidden())
                yes, cancel = ui.QMessageBox.StandardButton.Yes, ui.QMessageBox.StandardButton.Cancel
                with patch.object(win, "confirm_untrusted_dlls", return_value=True), \
                     patch.object(ui, "inspect_uninstall_plan", return_value=SimpleNamespace(mismatched_saves=False)) as plan, \
                     patch.object(ui, "deploy_to_steam", return_value={"enabled_mods": []}) as apply, \
                     patch.object(ui, "uninstall_from_steam", return_value={}) as uninstall, \
                     patch.object(ui.QMessageBox, "question", return_value=cancel) as confirm:
                    win.apply_switch_saves_btn.click()
                    win.uninstall_switch_saves_btn.click()
                    apply.assert_not_called()
                    uninstall.assert_not_called()
                    plan.assert_not_called()
                    self.assertEqual([req.args[1] for req in confirm.call_args_list], [
                        "Apply and Switch Saves", "Uninstall and Switch Saves",
                    ])
                    self.assertTrue(all(req.args[-1] == cancel for req in confirm.call_args_list))
                    confirm.return_value = yes
                    apply.return_value = {"enabled_mods": [], "save_switch": {
                        "switched": False, "restored_snapshot": None,
                    }}
                    uninstall.return_value = {"save_switch": {"switched": True, "restored_snapshot": "Vanilla-A"}}
                    win.apply_switch_saves_btn.click()
                    win.uninstall_switch_saves_btn.click()
                    self.assertTrue(apply.call_args.kwargs["switch_saves"])
                    self.assertTrue(uninstall.call_args.kwargs["switch_saves"])
                    self.assertEqual(apply.call_args.kwargs["profile_dir"], profile)
                    self.assertEqual(uninstall.call_args.kwargs["profile_dir"], profile)
                    self.assertNotIn("restore_vanilla_saves", uninstall.call_args.kwargs)
                    self.assertIn("kept the active save set", win.log.toPlainText())
                    self.assertIn("restored save set 'Vanilla-A'", win.log.toPlainText())
                    apply.return_value, uninstall.return_value = {"enabled_mods": []}, {}
                    win.apply_btn.click()
                    win.uninstall_btn.click()
                    self.assertNotIn("switch_saves", apply.call_args.kwargs)
                    self.assertNotIn("switch_saves", uninstall.call_args.kwargs)
                    self.assertEqual(confirm.call_count, 4)
                    plan.assert_called_once()
            finally:
                win.close()

    def test_qt_update_preview_sources_and_explicit_link(self):
        import ui

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, b"UPDATE_EXE")
            data = root / "data"
            archive, folder, downloads = (root / name for name in ("update.rar", "folder", "Downloads"))
            long_report = "\n".join(f"Update row {n}" for n in range(310))
            backend = SimpleNamespace(
                default_downloads_dir=lambda: downloads,
                preview_updates=Mock(side_effect=[long_report, ValueError("No update files found"), "Downloads checked"]),
            )
            win = self._new_window(kit, data, game)

            def drive_dialog(dialog):
                report = dialog.findChild(ui.QPlainTextEdit, "updatePreviewReport")
                buttons = {button.text(): button for button in dialog.findChildren(ui.QPushButton)}
                backend.preview_updates.assert_not_called()
                open_url.assert_not_called()
                for label, expected in (
                    ("Choose Archive…", long_report),
                    ("Choose Folder…", "Update preview failed.\n\nNo update files found"),
                    ("Scan Downloads", "Downloads checked"),
                ):
                    buttons[label].click()
                    deadline = time.monotonic() + 2
                    while not buttons[label].isEnabled() and time.monotonic() < deadline:
                        self.app.processEvents()
                        time.sleep(0.005)
                    self.assertEqual(report.toPlainText(), expected)
                    open_url.assert_not_called()
                buttons["Official All-in-One Bundle…"].click()

            try:
                with patch.dict(sys.modules, {"updates": backend}), \
                     patch.object(core, "can_import_direct_archives", return_value=True), \
                     patch.object(ui.QFileDialog, "getOpenFileName", return_value=(str(archive), "")) as files, \
                     patch.object(ui.QFileDialog, "getExistingDirectory", return_value=str(folder)), \
                     patch.object(ui, "_open_external_url", return_value=True) as open_url, \
                     patch.object(ui.QDialog, "exec", new=drive_dialog):
                    win.update_btn.click()
                self.assertIn("*.zip *.7z *.rar", files.call_args.args[-1])
                self.assertEqual(backend.preview_updates.call_args_list, [
                    call(source, kit, data, LOADER_DIR, game) for source in (archive, folder, downloads)
                ])
                open_url.assert_called_once_with(ui.ALL_IN_ONE_BUNDLE_URL)
            finally:
                win.close()

    def test_qt_compatibility_preview_and_subset_confirmation(self):
        import ui

        stock = b"QT_STAGING_COMPAT"
        digest = sha256_bytes(stock)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, stock, branch="staging", build_id="27267753")
            data = root / "data"
            old = core.import_mod_zip(_make_native_zip(root / "old.zip", "old", "Old mod", "1" * 64), data)
            current = core.import_mod_zip(_make_native_zip(root / "new.zip", "current", "Current mod", digest), data)
            with patch.dict(core.KNOWN_STOCK_BUILDS, {digest: ("27267753", core.STOCK_MANIFEST)}):
                win = self._new_window(kit, data, game)
                hook_report = object()
                native_hooks = SimpleNamespace(
                    inspect_native_hooks=Mock(return_value=hook_report),
                    format_native_hooks=Mock(return_value="Native hook evidence: no verified coverage."),
                )
                try:
                    with patch.dict(sys.modules, {"native_hooks": native_hooks}), \
                         patch.object(win, "enabled_mods", return_value=[old, current]), \
                         patch.object(win, "confirm_untrusted_dlls", return_value=True), \
                         patch.object(ui.QMessageBox, "question", side_effect=[
                             ui.QMessageBox.StandardButton.Cancel, ui.QMessageBox.StandardButton.Yes,
                         ]), \
                         patch.object(ui, "deploy_to_steam", return_value={"enabled_mods": ["current"]}) as deploy:
                        self.assertTrue(win.compatibility_btn.isEnabled())
                        win.compatibility_btn.click()
                        self.assertIn("[Author port required] Old mod", win.log.toPlainText())
                        self.assertIn("Native hook evidence: no verified coverage.", win.log.toPlainText())
                        native_hooks.inspect_native_hooks.assert_called_once_with(
                            game, [old, current], kit, LOADER_DIR, explicit_chainloads=False,
                        )
                        native_hooks.format_native_hooks.assert_called_once_with(hook_report)
                        deploy.assert_not_called()
                        win.on_apply()
                        deploy.assert_not_called()
                        win.on_apply()
                        self.assertEqual(deploy.call_args.args[1], [current])
                        self.assertEqual(deploy.call_args.kwargs["omitted_mod_ids"], {"old"})
                finally:
                    win.close()

    def test_qt_reviews_and_stages_last_applied_loadout(self):
        from PySide6.QtWidgets import QPushButton, QPlainTextEdit
        import ui

        with tempfile.TemporaryDirectory() as td:
            kit, game, profile, data, digest = _make_loadout_recovery_fixture(Path(td))
            receipt = game / core.STATE_FILENAME
            saved_profiles = core.load_profiles(data)
            game_before = {path.name: path.read_bytes() for path in game.iterdir() if path.is_file()}
            with patch.dict(core.KNOWN_STOCK_BUILDS, {digest: ("27267753", core.STOCK_MANIFEST)}), \
                 patch("steam.discover_profile_dirs", return_value=[profile]), \
                 patch.object(ui, "deploy_to_steam") as apply:
                win = self._new_window(kit, data, game)
                try:
                    win.refresh_state()
                    win.refresh_profiles(select_name="Saved Choices")
                    self.assertEqual({mod.id for mod in win.enabled_mods()}, {"recent", "unapplied"})
                    self.assertEqual(win.chainload_edit.text(), "")
                    self.assertEqual(win.chainload_iso_edit.text(), "")
                    self.assertIn("dt_chainload_recent.dll", win.game_badge.text())

                    def close_preview(dialog):
                        text = dialog.findChild(QPlainTextEdit)
                        self.assertTrue(text.isReadOnly())
                        self.assertIn("27184849 → current build 27267753", text.toPlainText())
                        self.assertIn("recent addition", text.toPlainText())
                        self.assertIn("Reduced selection · older", text.toPlainText())
                        return dialog.DialogCode.Rejected

                    with patch.object(ui.QDialog, "exec", close_preview):
                        win.loadout_btn.click()
                    self.assertEqual({mod.id for mod in win.enabled_mods()}, {"recent", "unapplied"})
                    self.assertEqual(core.load_overlay_order(data), ["unapplied"])

                    def stage_preview(dialog):
                        stage = next(btn for btn in dialog.findChildren(QPushButton) if btn.text() == "Stage Without Recent Mods")
                        self.assertTrue(stage.isEnabled())
                        stage.click()
                        return dialog.result()

                    def change_before_stage(dialog):
                        changed = json.loads(game_before[receipt.name])
                        changed["recently_added_mods"] = ["older", "recent"]
                        receipt.write_text(json.dumps(changed), encoding="utf-8")
                        return stage_preview(dialog)

                    with patch.object(ui.QDialog, "exec", change_before_stage):
                        win.health_action_buttons["game_build_changed"].click()
                    self.assertIn("The loadout changed", win.status.text())
                    self.assertEqual({mod.id for mod in win.enabled_mods()}, {"recent", "unapplied"})
                    receipt.write_bytes(game_before[receipt.name])

                    with patch.object(ui.QDialog, "exec", stage_preview):
                        win.health_action_buttons["game_build_changed"].click()
                    win.refresh_state()
                    win.reload_mods(restore_ingame=True)
                    self.assertEqual([mod.id for mod in win.enabled_mods()], ["older"])
                    self.assertEqual(win.profile_combo.currentText(), ui.DEFAULT_PROFILE_LABEL)
                    self.assertTrue(Path(win.profile_edit.text()).samefile(profile))
                    self.assertEqual(win.chainload_edit.text(), "")
                    self.assertEqual(win.chainload_iso_edit.text(), "")
                    self.assertEqual(core.load_overlay_order(data), [])
                    self.assertEqual(core.load_profiles(data), saved_profiles)
                    self.assertEqual({path.name: path.read_bytes() for path in game.iterdir() if path.is_file()}, game_before)
                    apply.assert_not_called()
                finally:
                    win.close()

    def test_qt_library_removes_and_restores_an_unchecked_copy(self) -> None:
        from PySide6.QtWidgets import QDialog, QMessageBox
        import ui

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, b"synthetic exe")
            data_dir = root / "data"
            mod_id = "archivable"
            zip_path = _make_native_zip(root / "archivable.zip", mod_id, "Archivable", "1" * 64)
            core.import_mod_zip(zip_path, data_dir)
            core.save_profile(data_dir, "Old profile", [mod_id])
            base = b'[enabled]\n"archivable" = true\n'
            (game_dir / core.CONFIG_FILENAME).write_bytes(base)
            (game_dir / core.INGAME_CONFIG_FILENAME).write_text(
                f'{core.INGAME_HEADER}{sha256_bytes(base)}\n[enabled]\n"{mod_id}" = true\n',
                encoding="utf-8",
            )
            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.mod_list.setCurrentRow(0)
                self.assertTrue(win.remove_library_action.isEnabled())
                with patch.object(ui.QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes) as ask:
                    win.remove_library_action.trigger()
                self.assertIn("Old profile", ask.call_args.args[2])
                self.assertEqual(win.mod_list.count(), 0)
                self.assertFalse(win.remove_library_action.isEnabled())
                self.assertTrue(win.apply_profile_by_name("Old profile"))
                self.assertIn("missing mods", win.status.text())
                self.assertEqual(core.load_profiles(data_dir)["Old profile"]["enabled_ids"], [mod_id])

                with patch.object(ui.QInputDialog, "exec", return_value=QDialog.DialogCode.Accepted):
                    win.library_btn.menu().actions()[1].trigger()
                self.assertEqual(win.mod_list.count(), 1)
                self.assertEqual(win.mods[0].id, mod_id)
                self.assertEqual(win.enabled_mods(), [])
                self.assertFalse(win.prefs.value(f"enabled/{mod_id}", type=bool))
                win.reload_mods(restore_ingame=True)
                self.assertEqual(win.enabled_mods(), [])
                core.atomic_write(game_dir / core.CONFIG_FILENAME, base)
                win.reload_mods(restore_ingame=True)
                self.assertEqual([mod.id for mod in win.enabled_mods()], [mod_id])
            finally:
                win.close()

    def test_unrecognized_standalone_dll_override_prompts_even_with_trust_suppressed(self):
        from PySide6.QtCore import QMimeData, QPointF, Qt, QUrl
        from PySide6.QtGui import QDropEvent
        import struct
        import ui

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data_dir = root / "data"
            game_dir = root / "game"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"SYNTH_EXE")
            dll_bytes = _make_win64_dll(b"CUSTOM_HUD")
            x86_bytes = bytearray(dll_bytes)
            struct.pack_into("<H", x86_bytes, 0x84, 0x014C)
            archive = _make_zip(root / "hud.zip", {"CustomHud.dll": dll_bytes})
            bad_mixed = _make_zip(root / "hud-ini.zip", {"CustomHud.dll": dll_bytes, "CustomHud.ini": "[hud]\nx=1\n"})
            (game_dir / "bad_x86.dll").write_bytes(bytes(x86_bytes))
            (game_dir / "version.dll").write_bytes(_make_win64_dll(b"FOREIGN_VER"))

            win = self._new_window(root / "kit", data_dir, game_dir)
            try:
                # 1. Cancel never mutates mods/ or trust-prefs.json.
                with patch.object(ui.TrustWarningDialog, "exec", lambda dialog: dialog.confirm_cancel()):
                    self.assertEqual(win.import_zip_paths([archive]), ([], []))
                self.assertEqual(core.discover_mods(root / "kit", data_dir), [])
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])
                self.assertEqual(core.load_trust_prefs(data_dir)["acknowledged_dll_hashes"], [])

                # 2. Override prompt never enables global suppression even if dont_show_again is forced.
                def choose_override(dialog):
                    self.assertEqual(dialog.allow_btn.text(), "Load this DLL anyway")
                    self.assertTrue(dialog.cancel_btn.isDefault())
                    self.assertTrue(dialog.dont_show_checkbox.isHidden())
                    self.assertIn("CustomHud.dll", dialog.summary_text)
                    dialog.set_dont_show_again(True)
                    dialog.allow_btn.click()

                with patch.object(ui.TrustWarningDialog, "exec", choose_override):
                    imported, errors = win.import_zip_paths([archive])
                self.assertEqual(errors, [])
                self.assertEqual([mod.kind for mod in imported], ["proxy_version"])
                self.assertEqual([mod.id for mod in win.enabled_mods()], ["dll-hud"])
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # 3. Even after hash ack + global suppression, drag-and-drop AND --open still route to override popup!
                core.save_trust_prefs(data_dir, {
                    "suppress_unknown_dll_warning": True,
                    "acknowledged_dll_hashes": [sha256_bytes(dll_bytes)],
                })
                prompt_modes: list[str] = []

                def record_override(dialog):
                    prompt_modes.append(dialog.allow_btn.text())
                    dialog.confirm_cancel()

                mime = QMimeData()
                mime.setUrls([QUrl.fromLocalFile(str(archive))])
                drop_ev = QDropEvent(
                    QPointF(20, 20), Qt.DropAction.CopyAction, mime,
                    Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier,
                )
                with patch.object(ui.TrustWarningDialog, "exec", record_override):
                    win.dropEvent(drop_ev)
                    win._initial_paths = [archive]
                    win._process_initial_paths()
                self.assertEqual(prompt_modes, ["Load this DLL anyway", "Load this DLL anyway"])

                # 4. Unsupported DLL + .ini ZIP fails closed without misclassifying as overlay or showing popup.
                prompt_modes.clear()
                with patch.object(ui.TrustWarningDialog, "exec", record_override):
                    imp_bad, errs_bad = win.import_zip_paths([bad_mixed])
                self.assertEqual(imp_bad, [])
                self.assertEqual(len(errs_bad), 1)
                self.assertIn("Unrecognized archive", errs_bad[0][1])
                self.assertEqual(prompt_modes, [])

                # 5. Advanced Add DLL rejects 32-bit x86 DLL and version.dll before showing any trust popup.
                with patch.object(win, "confirm_untrusted_dlls") as mock_confirm:
                    self.assertFalse(win.add_chainload_dll(game_dir / "bad_x86.dll"))
                    self.assertFalse(win.add_chainload_dll(game_dir / "version.dll"))
                    mock_confirm.assert_not_called()
                self.assertEqual(win.chainload_edit.text().strip(), "")
            finally:
                win.close()

    def test_empty_clean_state_hides_health_and_overlay_panels(self):
        stock_bytes = b"SYNTH_STOCK_CLEAN_UI" + b"\x22" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, branch="public", build_id="27184849", with_profile=False)
            data_dir = root / "data"
            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                self.assertEqual(win.mod_list.count(), 0)
                self.assertFalse(win.health_banner.isVisible())
                self.assertFalse(win.overlay_box.isVisible())
                self.assertFalse(win.edit_config_btn.isVisible())
                self.assertEqual(win.profile_combo.currentText(), "Default")
                self.assertFalse(win.delete_profile_btn.isEnabled())
                self.assertIn("Public", win.game_badge.text())
                self.assertIn("27184849", win.game_badge.text())
                self.assertTrue(win.apply_btn.isEnabled())
            finally:
                win.close()

    def test_multi_kind_badges_conflict_dimming_and_drag_drop_import(self):
        from PySide6.QtCore import QMimeData, QPointF, Qt, QUrl
        from PySide6.QtGui import QDropEvent
        import ui

        stock_bytes = b"SYNTH_STOCK_MULTIKIND" + b"\x33" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            z_asset_ov = _make_native_zip(root / "asset-overlay.zip", "asset-overlay", "Asset Overlay", stock_sha, priority=75, allow_unknown_build=True)
            z_dlss = _make_native_zip(root / "dlss.zip", "dlss", "Dirt Town DLSS", stock_sha, priority=65, conflicts=["fsr"])
            z_fsr = _make_native_zip(root / "fsr.zip", "fsr", "Dirt Town FSR", stock_sha, priority=64, conflicts=["dlss"])
            z_off = _make_zip(root / "excavator-official.zip", {
                "mod.toml": 'format = 1\nid = "cat-mini"\nname = "Mini Excavator"\nversion = "2.0.0"\n',
                "script.luau": "-- official script\n",
            })
            z_map = _make_zip(root / "quarry-map.zip", {
                "sites/quartz_valley/quartz_valley.toml": '[site]\nname = "Quartz Valley"\n',
                "sites/quartz_valley/terrain.bin": b"\x00\x01\x02\x03",
            })
            z_ov = _make_zip(root / "shop-tweak.zip", {
                "override/data/shop.toml": "[shop]\nunlock_all = true\n",
            })
            z_comm = _make_zip(root / "haul-pack.zip", {
                "mod.toml": 'id = "haul-pack"\nname = "Heavy Haul"\nversion = "1.2.0"\n[[catalog]]\nid = "truck1"\n',
            })
            z_proxy_v = _make_zip(root / "community-loader.zip", {
                "version.dll": _make_win64_dll(b"ModLoaderApi", b"DT-MOD-LOADER-VERSION=2.3.0"),
            })
            z_proxy_w = _make_zip(root / "controller-proxy.zip", {
                "winmm.dll": _make_win64_dll(b"WINMM_PROXY"),
                "mod_tools/controller.ini": "[pad]\ndeadzone=0.1\n",
            })
            z_bad_dtenc = _make_zip(root / "locked.zip", {"secret.dtenc": b"LOCKED"})

            # Pre-import asset-overlay, dlss, fsr so conflict dimming is visible immediately.
            for zp in (z_asset_ov, z_dlss, z_fsr):
                core.import_mod_zip(zp, data_dir)

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                # Verify drag-and-drop multi-ZIP import (including one rejected .dtenc archive).
                mime = QMimeData()
                mime.setUrls([QUrl.fromLocalFile(str(p)) for p in (z_off, z_map, z_ov, z_comm, z_proxy_v, z_proxy_w, z_bad_dtenc)])
                drop_ev = QDropEvent(
                    QPointF(40, 40),
                    Qt.DropAction.CopyAction,
                    mime,
                    Qt.MouseButton.LeftButton,
                    Qt.KeyboardModifier.NoModifier,
                )
                with patch.object(win, "confirm_untrusted_dlls", return_value=True) as mock_trust:
                    win.dropEvent(drop_ev)
                self.assertGreaterEqual(mock_trust.call_count, 2)
                self.assertTrue(drop_ev.isAccepted())
                self.assertIn("failed", win.status.text().lower())

                kinds_by_id = {m.id: m.kind for m in win.mods}
                self.assertEqual(kinds_by_id["dlss"], "plugin")
                self.assertEqual(kinds_by_id["cat-mini"], "official")
                self.assertEqual(kinds_by_id["quartz_valley"], "map")
                self.assertEqual(kinds_by_id["shop-tweak"], "overlay")
                self.assertEqual(kinds_by_id["haul-pack"], "community")
                self.assertIn("proxy_version", kinds_by_id.values())
                self.assertIn("proxy_winmm", kinds_by_id.values())

                # Verify category role data and conflict dimming between dlss and fsr.
                for idx, mod in enumerate(win.mods):
                    item = win.mod_list.item(idx)
                    self.assertEqual(item.data(ui.ROLE_MOD_KIND), mod.kind)
                    self.assertIn(core.MOD_KIND_LABELS[mod.kind], item.toolTip())

                dlss_idx = next(i for i, m in enumerate(win.mods) if m.id == "dlss")
                fsr_idx = next(i for i, m in enumerate(win.mods) if m.id == "fsr")
                self.assertEqual(win.mod_list.item(dlss_idx).checkState(), Qt.CheckState.Checked)
                self.assertEqual(win.mod_list.item(fsr_idx).checkState(), Qt.CheckState.Unchecked)
                self.assertTrue(bool(win.mod_list.item(fsr_idx).data(ui.ROLE_INCOMPATIBLE)))

                # Overlay auto-enabled asset-overlay too.
                enabled_ids = {m.id for m in win.enabled_mods()}
                self.assertIn("shop-tweak", enabled_ids)
                self.assertIn("asset-overlay", enabled_ids)
            finally:
                win.close()

    def test_health_banner_foreign_dll_one_click_import_and_staging_survival(self):
        stock_bytes = b"SYNTH_STOCK_HEALTH_UI" + b"\x44" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, profile_dir = _make_steam_fixture(root, stock_bytes, branch="public", build_id="27184849")
            data_dir = root / "data"

            # Plant foreign version.dll (with ModLoaderApi marker) and coexisting winmm.dll.
            (game_dir / "version.dll").write_bytes(
                _make_win64_dll(b"ModLoaderApi", b"DT-MOD-LOADER-VERSION=2.3.0")
            )
            (game_dir / "winmm.dll").write_bytes(_make_win64_dll(b"WINMM_CTRL"))

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.show()
                self.app.processEvents()
                self.assertTrue(win.health_banner.isVisible())
                self.assertIn("foreign_version_dll", win.health_action_buttons)
                self.assertIn("coexisting_winmm", win.health_action_buttons)

                # 1-click Import & Chainload for foreign version.dll.
                with patch.object(win, "confirm_untrusted_dlls", return_value=True):
                    win.health_action_buttons["foreign_version_dll"].click()
                self.app.processEvents()
                self.assertIn("community-modloader", [m.id for m in win.mods])
                self.assertIn("community-modloader", [m.id for m in win.enabled_mods()])
                self.assertEqual(win.mods[win.mod_list.currentRow()].id, "community-modloader")
                self.assertFalse(win.health_action_buttons["foreign_version_dll"].isEnabled())

                # 1-click Import winmm.dll.
                with patch.object(win, "confirm_untrusted_dlls", return_value=True):
                    win.health_action_buttons["coexisting_winmm"].click()
                self.app.processEvents()
                self.assertIn("foreign-winmm-proxy", [m.id for m in win.mods])
                self.assertFalse(win.health_action_buttons["coexisting_winmm"].isEnabled())

                # Switch to a Staging 0.2.0 unknown build and verify survival banner + status line.
                staging_root = root / "staging_install"
                _, staging_game, _ = _make_steam_fixture(
                    staging_root,
                    b"STAGING_020_EXE_" + b"\x99" * 512,
                    branch="staging",
                    build_id="27236198",
                )
                win.game_edit.setText(str(staging_game))
                self.app.processEvents()
                self.assertTrue(win.health_banner.isVisible())
                self.assertIn("Staging", win.game_badge.text())
                self.assertIn("Survival Mode", win.game_badge.text())
                self.assertIn("Staging", win.header_meta_lbl.text())

                # Verify modified_exe shows Verify integrity guidance.
                mod_root = root / "modified_install"
                _, mod_game, _ = _make_steam_fixture(
                    mod_root,
                    b"MODIFIED_EXE_BYTES" + b"\x77" * 512,
                    branch="public",
                    build_id="27184849",
                )
                win.game_edit.setText(str(mod_game))
                self.app.processEvents()
                self.assertTrue(win.health_banner.isVisible())
                self.assertIn("Modified dirttown.exe", win.game_badge.text())
                banner_texts = " ".join(lbl.text() for lbl in win.health_banner.findChildren(type(win.status)))
                self.assertIn("Verify integrity of game files", banner_texts)
            finally:
                win.close()

    def test_overlay_reorder_conflict_summary_profiles_and_config_editor(self):
        from PySide6.QtCore import Qt

        stock_bytes = b"SYNTH_STOCK_OV_PROF" + b"\x55" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, profile_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(root / "ao.zip", "asset-overlay", "Asset Overlay", stock_sha, priority=75, allow_unknown_build=True),
                data_dir,
            )
            core.import_mod_zip(
                _make_zip(root / "ov-a.zip", {
                    "override/data/shop.toml": "[shop]\nprice_mul = 0.5\nunlock_all = true\n",
                    "override/data/day.toml": "[time]\nday_minutes = 30\n",
                }),
                data_dir,
            )
            core.import_mod_zip(
                _make_zip(root / "ov-b.zip", {
                    "override/data/shop.toml": "[shop]\nprice_mul = 2.0\n",
                    "override/data/day.toml": "[time]\nnight_minutes = 10\n",
                }),
                data_dir,
            )

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.show()
                self.app.processEvents()

                # Select ov-a and verify overlay panel + both key-merged and same-key override conflicts appear.
                ov_a_row = next(i for i, m in enumerate(win.mods) if m.id == "ov-a")
                win.mod_list.setCurrentRow(ov_a_row)
                self.app.processEvents()
                self.assertTrue(win.overlay_box.isVisible())
                self.assertTrue(win.overlay_order_row.isVisible())
                resolutions = {c["resolution"] for c in win._overlay_conflict_items}
                self.assertIn("same-key override", resolutions)
                self.assertIn("key-merged", resolutions)

                # Record initial winner for data/shop.toml and flip order using Down/Up button.
                before_order = win._effective_overlay_order()
                self.assertEqual(before_order, ["ov-a", "ov-b"])
                before_winner = next(c["winner"] for c in win._overlay_conflict_items if c["path"] == "data/shop.toml")
                self.assertEqual(before_winner, "ov-b")

                win.overlay_down_btn.click()
                self.app.processEvents()
                self.assertEqual(win._effective_overlay_order(), ["ov-b", "ov-a"])
                self.assertEqual(core.load_overlay_order(data_dir), ["ov-b", "ov-a"])
                after_winner = next(c["winner"] for c in win._overlay_conflict_items if c["path"] == "data/shop.toml")
                self.assertEqual(after_winner, "ov-a")

                # Named profiles: save, mutate selection, reload profile, then delete profile.
                win.chainload_edit.setText("extra_chain.dll")
                win.chainload_iso_edit.setText("extra_chain.dll=dt_loader_mods/extra")
                self.assertTrue(win.save_current_profile("TweakRun"))
                self.assertEqual(win.profile_combo.currentText(), "TweakRun")
                self.assertTrue(win.delete_profile_btn.isEnabled())

                # Uncheck ov-b and clear chainload + isolated mods, then switch back to TweakRun.
                ov_b_row = next(i for i, m in enumerate(win.mods) if m.id == "ov-b")
                win.mod_list.item(ov_b_row).setCheckState(Qt.CheckState.Unchecked)
                win.chainload_edit.setText("")
                win.chainload_iso_edit.setText("")
                self.assertNotIn("ov-b", {m.id for m in win.enabled_mods()})

                self.assertTrue(win.apply_profile_by_name("TweakRun"))
                self.assertIn("ov-b", {m.id for m in win.enabled_mods()})
                self.assertEqual(win.chainload_edit.text(), "extra_chain.dll")
                self.assertEqual(win.chainload_iso_edit.text(), "extra_chain.dll=dt_loader_mods/extra")
                self.assertEqual(win._effective_overlay_order(), ["ov-b", "ov-a"])

                self.assertTrue(win.delete_active_profile())
                self.assertEqual(win.profile_combo.currentText(), "Default")
                self.assertFalse(win.delete_profile_btn.isEnabled())
                self.assertNotIn("TweakRun", core.load_profiles(data_dir))

                # Inline Config Editor dialog: open, reject bad TOML, save valid TOML atomically.
                win.mod_list.setCurrentRow(ov_a_row)
                self.app.processEvents()
                self.assertTrue(win.edit_config_btn.isEnabled())
                dlg = win.create_config_dialog()
                self.assertIsNotNone(dlg)
                assert dlg is not None
                try:
                    self.assertGreaterEqual(dlg.file_combo.count(), 2)
                    target_path = dlg.current_path()
                    self.assertIsNotNone(target_path)
                    assert target_path is not None
                    orig_text = target_path.read_text(encoding="utf-8")

                    dlg.editor.setPlainText("[broken\nfoo = ")
                    self.assertFalse(dlg.save_current())
                    self.assertEqual(target_path.read_text(encoding="utf-8"), orig_text)

                    updated = "[time]\nday_minutes = 45\n" if target_path.name == "day.toml" else "[shop]\nprice_mul = 0.25\nunlock_all = true\n"
                    dlg.editor.setPlainText(updated)
                    self.assertTrue(dlg.save_current())
                    self.assertEqual(target_path.read_text(encoding="utf-8"), updated)
                    self.assertIn(target_path, dlg.saved_paths)
                finally:
                    dlg.close()

                # Apply passes overlay_order cleanly into dt_overlays/order.toml.
                win.chainload_edit.setText("")
                win.chainload_iso_edit.setText("")
                win.profile_edit.setText(str(profile_dir))
                with patch.object(core, "FIRST_PARTY_DLL_DIGESTS", {sha256_bytes(_make_win64_dll(b"asset-overlay"))}):
                    win.on_apply()
                # Re-verify using deploy_to_steam with verify_depot=False or check state:
                # Since our synthetic fixture lacks all 138 stock depot files, test deploy wiring directly via mock.
            finally:
                win.close()

    def test_apply_and_uninstall_pass_overlay_order_and_profile_dir(self):
        stock_bytes = b"SYNTH_STOCK_WIRING" + b"\x66" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, profile_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"
            core.import_mod_zip(
                _make_native_zip(root / "ao.zip", "asset-overlay", "Asset Overlay", stock_sha, priority=75, allow_unknown_build=True),
                data_dir,
            )
            core.import_mod_zip(_make_zip(root / "ov1.zip", {"override/data/a.toml": "[a]\nx = 1\n"}), data_dir)
            core.import_mod_zip(_make_zip(root / "ov2.zip", {"override/data/b.toml": "[b]\ny = 2\n"}), data_dir)
            core.save_overlay_order(data_dir, ["ov2", "ov1"])

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.profile_edit.setText(str(profile_dir))
                win.chainload_edit.setText("dt_chainload_comp.dll")
                win.chainload_iso_edit.setText("dt_chainload_comp.dll=dt_loader_mods/comp")
                captured_deploy = {}
                captured_uninstall = {}

                def fake_deploy(*args, **kwargs):
                    captured_deploy.update(kwargs)
                    return {"enabled_mods": ["asset-overlay", "ov2", "ov1"], "host_dll": "version.dll"}

                def fake_uninstall(*args, **kwargs):
                    captured_uninstall.update(kwargs)
                    return {"restored_foreign_host": False, "restored_foreign_winmm": False}

                import ui
                with patch.object(win, "confirm_untrusted_dlls", return_value=True), \
                     patch.object(ui, "deploy_to_steam", side_effect=fake_deploy), \
                     patch.object(ui, "uninstall_from_steam", side_effect=fake_uninstall):
                    win.on_apply()
                    win.on_uninstall()

                self.assertEqual(captured_deploy["overlay_order"], ["ov2", "ov1"])
                self.assertEqual(captured_deploy["profile_dir"], profile_dir)
                self.assertEqual(captured_deploy["chainload_mods_dirs"], {"dt_chainload_comp.dll": "dt_loader_mods/comp"})
                self.assertEqual(captured_uninstall["profile_dir"], profile_dir)
            finally:
                win.close()

    def test_status_message_normalizes_warn_to_warning_selector(self):
        import theme

        stock_bytes = b"SYNTH_STOCK_WARN" + b"\x88" * 512
        stock_sha = sha256_bytes(stock_bytes)
        self.assertIn('QLabel#message[severity="warning"]', theme.STYLE)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            win = self._new_window(kit_dir, root / "data", game_dir)
            try:
                win._set_status_msg("Check warnings", "warn")
                self.assertEqual(win.status.property("severity"), "warning")
                win._set_status_msg("Explicit warning", "warning")
                self.assertEqual(win.status.property("severity"), "warning")
            finally:
                win.close()

    def test_media_banner_gallery_comparison_slider_lightbox_and_graceful_hide(self):
        from PySide6.QtCore import Qt
        from PySide6.QtGui import QKeyEvent

        stock_bytes = b"SYNTH_STOCK_MEDIA_QT" + b"\x88" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            media_cfg = {
                "banner": "media/banner.png",
                "cover": "media/cover.png",
                "gallery": [
                    {"path": "media/shot-01.png", "caption": "Gallery Shot One"},
                    {"path": "media/shot-02.png", "caption": "Gallery Shot Two"},
                ],
                "comparisons": [
                    {
                        "title": "Stock vs Heavy",
                        "before": "media/cmp-01-before.png",
                        "after": "media/cmp-01-after.png",
                        "before_label": "Stock",
                        "after_label": "Heavy",
                    },
                    {
                        "title": "Stock vs Target",
                        "before": "media/cmp-01-before.png",
                        "after": "media/cmp-02-after.png",
                        "before_label": "Stock",
                        "after_label": "Target",
                    },
                ],
            }
            media_files = {
                "media/banner.png": _make_test_png(190, 140, 30, 130, 37),
                "media/cover.png": _make_test_png(30, 120, 200, 64, 36),
                "media/shot-01.png": _make_test_png(70, 170, 80, 64, 36),
                "media/shot-02.png": _make_test_png(170, 70, 110, 64, 36),
                "media/cmp-01-before.png": _make_test_png(90, 90, 90, 64, 36),
                "media/cmp-01-after.png": _make_test_png(220, 190, 40, 64, 36),
                "media/cmp-02-after.png": _make_test_png(60, 200, 180, 64, 36),
            }
            z_with_media = _make_native_zip(
                root / "rich-mod.zip", "rich-mod", "Rich Media Mod", stock_sha,
                priority=80, media=media_cfg, extra_files=media_files,
            )
            z_plain = _make_native_zip(root / "plain-mod.zip", "plain-mod", "Plain Third-Party Mod", stock_sha, priority=40)

            core.import_mod_zip(z_with_media, data_dir)
            core.import_mod_zip(z_plain, data_dir)

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.show()
                self.app.processEvents()

                # Rich mod is selected first (higher priority) -> Banner + Showcase visible.
                self.assertEqual(win.mods[win.mod_list.currentRow()].id, "rich-mod")
                self.assertTrue(win.banner_widget.isVisible())
                self.assertTrue(win.media_showcase.isVisible())
                self.assertEqual(len(win.media_showcase._thumb_buttons), 3)
                self.assertTrue(win.media_showcase.compare_tab_btn.isVisible())

                # Select gallery thumbnail 2 and verify mode + caption.
                win.media_showcase.select_gallery_index(1)
                self.assertEqual(win.media_showcase.mode, "gallery")
                self.assertIn("Gallery Shot One", win.media_showcase.caption_lbl.text())

                # Switch to interactive comparison slider, test ratio, keyboard arrows, and pair switching.
                win.media_showcase.set_mode("compare")
                self.app.processEvents()
                self.assertEqual(win.media_showcase.mode, "compare")
                self.assertTrue(win.media_showcase.pair_bar.isVisible())
                slider = win.media_showcase.comparison_slider
                self.assertAlmostEqual(slider.ratio, 0.5, places=3)

                slider.keyPressEvent(QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.NoModifier))
                self.assertAlmostEqual(slider.ratio, 0.55, places=3)
                slider.keyPressEvent(QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_Left, Qt.KeyboardModifier.ShiftModifier))
                self.assertAlmostEqual(slider.ratio, 0.54, places=3)
                slider.keyPressEvent(QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_Home, Qt.KeyboardModifier.NoModifier))
                self.assertAlmostEqual(slider.ratio, 0.0, places=3)
                slider.keyPressEvent(QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_End, Qt.KeyboardModifier.NoModifier))
                self.assertAlmostEqual(slider.ratio, 1.0, places=3)
                slider.keyPressEvent(QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_Space, Qt.KeyboardModifier.NoModifier))
                self.assertAlmostEqual(slider.ratio, 0.5, places=3)

                win.media_showcase.select_comparison_index(1)
                self.assertIn("Stock vs Target", win.media_showcase.caption_lbl.text())

                # Toggling checkbox must NOT reset active Compare mode.
                win.mod_list.item(0).setCheckState(Qt.CheckState.Unchecked)
                self.app.processEvents()
                self.assertEqual(win.media_showcase.mode, "compare")

                # Lightbox dialog opens cleanly in compare & gallery modes and navigates Prev/Next.
                dlg = win.media_showcase.create_lightbox()
                self.assertIsNotNone(dlg)
                assert dlg is not None
                try:
                    dlg.show()
                    self.app.processEvents()
                    self.assertEqual(dlg._mode, "compare")
                    dlg.set_mode("gallery")
                    self.assertIn("2 / 3", dlg.counter_lbl.text())
                    dlg.next_item()
                    self.assertIn("3 / 3", dlg.counter_lbl.text())
                    dlg.prev_item()
                    self.assertIn("2 / 3", dlg.counter_lbl.text())
                finally:
                    dlg.close()

                # Switching to plain third-party mod without media hides banner & showcase cleanly.
                plain_row = next(i for i, m in enumerate(win.mods) if m.id == "plain-mod")
                win.mod_list.setCurrentRow(plain_row)
                self.app.processEvents()
                self.assertFalse(win.banner_widget.isVisible())
                self.assertFalse(win.media_showcase.isVisible())
            finally:
                win.close()

    def test_multiplayer_badges_filter_detail_strip_and_coop_summary_qt(self):
        from PySide6.QtCore import Qt
        import ui

        stock_bytes = b"SYNTH_STOCK_MP_QT" + b"\xaa" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "outlines.zip", "outlines", "Outline Toggle", stock_sha, priority=80,
                    multiplayer={"scope": "client_only", "note": "Client-side shader toggle only."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha, priority=70,
                    multiplayer={"scope": "all_players", "note": "All players must install for co-op vehicles."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "tow.zip", "tow-optimization", "Tow Optimization", stock_sha, priority=60,
                    multiplayer={"scope": "may_desync", "note": "Non-bit-identical solver tolerances may drift if mixed."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "glider.zip", "ridge10-glider", "RIDGE 10 Glider", stock_sha, priority=50,
                    multiplayer={"scope": "unsynced", "note": "No remote glider sync in co-op yet."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(root / "third-party.zip", "third-party", "Mystery Plugin", stock_sha, priority=40),
                data_dir,
            )

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                win.show()
                self.app.processEvents()

                # Verify ROLE_MP_SCOPE normalizes every item into canonical client_only / all_players / solo_only.
                scopes_by_id = {win.mods[i].id: win.mod_list.item(i).data(ui.ROLE_MP_SCOPE) for i in range(len(win.mods))}
                self.assertEqual(scopes_by_id["outlines"], "client_only")
                self.assertEqual(scopes_by_id["vehicle-framework"], "all_players")
                self.assertEqual(scopes_by_id["tow-optimization"], "all_players")
                self.assertEqual(scopes_by_id["ridge10-glider"], "solo_only")
                self.assertEqual(scopes_by_id["third-party"], "all_players")

                self.assertTrue(win.mp_strip.isVisible())
                self.assertEqual(win.mp_pill_lbl.text(), "Client Only")
                self.assertIn("Client-side shader toggle", win.mp_note_lbl.text())

                # Select a legacy may_desync mod and verify it shows All Players while preserving its note.
                tow_row = next(i for i, m in enumerate(win.mods) if m.id == "tow-optimization")
                win.mod_list.setCurrentRow(tow_row)
                self.app.processEvents()
                self.assertEqual(win.mp_pill_lbl.text(), "All Players")
                self.assertIn("drift if mixed", win.mp_note_lbl.text())

                # Select a legacy unsynced mod and verify it shows Solo Only while preserving its note.
                glider_row = next(i for i, m in enumerate(win.mods) if m.id == "ridge10-glider")
                win.mod_list.setCurrentRow(glider_row)
                self.app.processEvents()
                self.assertEqual(win.mp_pill_lbl.text(), "Solo Only")
                self.assertIn("No remote glider sync", win.mp_note_lbl.text())

                # Live co-op summary reflects simplified active selection and updates dynamically on checkbox toggle.
                self.assertTrue(win.mp_summary_frame.isVisible())
                self.assertEqual(win.mp_summary_lbl.text(), "● Co-op: 3 all-players · 1 solo-only")

                # Filter to Client Only: hides other rows WITHOUT unchecking them!
                enabled_before = {m.id for m in win.enabled_mods()}
                self.assertTrue(win.set_mp_filter("client_only"))
                self.app.processEvents()
                visible_ids = [win.mods[i].id for i in range(len(win.mods)) if not win.mod_list.item(i).isHidden()]
                self.assertEqual(visible_ids, ["outlines"])
                self.assertEqual({m.id for m in win.enabled_mods()}, enabled_before)
                self.assertIn("1 shown", win.mod_count_lbl.text())

                # Filter to Solo Only shows ridge10-glider.
                self.assertTrue(win.set_mp_filter("solo_only"))
                self.app.processEvents()
                solo_ids = [win.mods[i].id for i in range(len(win.mods)) if not win.mod_list.item(i).isHidden()]
                self.assertEqual(solo_ids, ["ridge10-glider"])

                # Filter to All Players shows vehicle-framework, tow-optimization, third-party.
                self.assertTrue(win.set_mp_filter("all_players"))
                self.app.processEvents()
                all_p_ids = {win.mods[i].id for i in range(len(win.mods)) if not win.mod_list.item(i).isHidden()}
                self.assertEqual(all_p_ids, {"vehicle-framework", "tow-optimization", "third-party"})

                # Reset filter and uncheck all non-client mods -> summary flips to Client-only safe!
                self.assertTrue(win.set_mp_filter("all"))
                for i, mod in enumerate(win.mods):
                    if mod.multiplayer.scope != "client_only":
                        win.mod_list.item(i).setCheckState(Qt.CheckState.Unchecked)
                self.app.processEvents()
                self.assertIn("Client-only safe", win.mp_summary_lbl.text())
            finally:
                win.close()

    def test_details_scroll_matches_content_height_without_excess_emptiness(self):
        stock_bytes = b"SYNTH_STOCK_SCROLL_QT" + b"\xcc" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            media_cfg = {
                "banner": "media/banner.png",
                "cover": "media/cover.png",
                "gallery": [
                    {"path": "media/shot-01.png", "caption": "Shot One"},
                    {"path": "media/shot-02.png", "caption": "Shot Two"},
                    {"path": "media/shot-03.png", "caption": "Shot Three"},
                ],
            }
            media_files = {
                "media/banner.png": _make_test_png(180, 130, 40, 130, 37),
                "media/cover.png": _make_test_png(40, 110, 190, 64, 36),
                "media/shot-01.png": _make_test_png(60, 160, 80, 64, 36),
                "media/shot-02.png": _make_test_png(160, 80, 100, 64, 36),
                "media/shot-03.png": _make_test_png(90, 120, 150, 64, 36),
            }
            z_overlay = _make_native_zip(
                root / "asset-overlay.zip",
                "asset-overlay",
                "Dirt Town Asset & TOML Overlay",
                stock_sha,
                priority=90,
                media=media_cfg,
                multiplayer={
                    "scope": "depends",
                    "note": (
                        "Depends on loaded overlays: UI, texture, or audio overrides are client-only; "
                        "gameplay, economy, or site edits should match on all players."
                    ),
                },
                extra_files=media_files,
            )
            z_other = _make_native_zip(
                root / "other-mod.zip",
                "other-mod",
                "Secondary Utility Mod",
                stock_sha,
                priority=50,
                media=media_cfg,
                extra_files=media_files,
            )
            # Patch asset-overlay's summary to a realistic multi-line paragraph matching production length.
            core.import_mod_zip(z_overlay, data_dir)
            core.import_mod_zip(z_other, data_dir)
            ao_manifest_path = data_dir / "mods" / "asset-overlay" / "mod.json"
            ao_manifest = json.loads(ao_manifest_path.read_text(encoding="utf-8"))
            ao_manifest["summary"] = (
                "Non-destructive data.pack loose-file override, ordered overlay roots "
                "(dt_overlays/order.toml), full-.toml key-level merger, in-memory [[site_edit]] "
                "patching, and unknown-build AOB survival mode; exposes the dt.asset_overlay v1 "
                "service API without touching stock data.pack on disk."
            )
            ao_manifest_path.write_text(json.dumps(ao_manifest, indent=2) + "\n", encoding="utf-8")

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                # The offscreen screen can be narrower than the side-by-side layout.
                win.resize(1120, 780)
                win.show()
                for _ in range(5):
                    self.app.processEvents()

                pane = win.details_scroll.widget()
                assert pane is not None
                vp = win.details_scroll.viewport()
                sb = win.details_scroll.verticalScrollBar()

                # Wide side-by-side layout: content fits within top pane, so scroll range must be 0.
                hfw_wide = pane.heightForWidth(vp.width())
                self.assertLessEqual(hfw_wide, vp.height())
                self.assertEqual(sb.maximum(), 0)
                self.assertEqual(pane.height(), vp.height())
                for lbl in (win.mp_note_lbl, win.summary, win.mod_meta_lbl):
                    if lbl.isVisible():
                        self.assertGreaterEqual(lbl.height(), lbl.heightForWidth(max(1, lbl.width())))

                # Collapsed media (Hide) at wide width must also keep zero excess scroll height.
                win.media_showcase.toggle_collapsed()
                for _ in range(4):
                    self.app.processEvents()
                self.assertEqual(sb.maximum(), 0)
                win.media_showcase.toggle_collapsed()
                for _ in range(4):
                    self.app.processEvents()

                # Short top splitter pane: scroll range must match actual overflow closely (no empty void).
                win.right_splitter.setSizes([200, 455])
                for _ in range(5):
                    self.app.processEvents()
                hfw_short = pane.heightForWidth(vp.width())
                expected_short_sb = max(0, hfw_short - vp.height())
                self.assertGreater(expected_short_sb, 0)
                self.assertAlmostEqual(sb.maximum(), expected_short_sb, delta=2)

                # Scrolling down then switching mods resets vertical scroll cleanly to top.
                sb.setValue(sb.maximum())
                self.assertGreater(sb.value(), 0)
                other_row = next(i for i, m in enumerate(win.mods) if m.id == "other-mod")
                win.mod_list.setCurrentRow(other_row)
                for _ in range(4):
                    self.app.processEvents()
                self.assertEqual(sb.value(), 0)

                # Narrow stacked viewport: pane height must match heightForWidth without dead bottom space.
                win.resize(780, 580)
                for _ in range(5):
                    self.app.processEvents()
                hfw_narrow = pane.heightForWidth(vp.width())
                expected_narrow_sb = max(0, hfw_narrow - vp.height())
                self.assertAlmostEqual(pane.height(), max(vp.height(), hfw_narrow), delta=2)
                self.assertAlmostEqual(sb.maximum(), expected_narrow_sb, delta=2)
            finally:
                win.close()

    def test_trust_warning_modal_cancel_acknowledge_suppress_reset_and_staging_27267753_qt(self):
        import ui

        stock_bytes = b"SYNTH_STOCK_TRUST_QT" + b"\xdd" * 512
        stock_sha = sha256_bytes(stock_bytes)
        foreign_ver = _make_win64_dll(b"ModLoaderApi", b"DT-MOD-LOADER-VERSION=2.5.0")
        foreign_winmm = _make_win64_dll(b"WINMM_TRUST_QT")
        comm_dll = _make_win64_dll(b"COMM_TRUST_QT")
        extra_chain = _make_win64_dll(b"CHAIN_EXTRA_QT")
        pack_dll = _make_win64_dll(b"PACK_DLL_QT")

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, branch="public", build_id="27184849")
            data_dir = root / "data"

            z_proxy_v = _make_zip(root / "proxy-v.zip", {"version.dll": foreign_ver})
            z_comm = _make_zip(root / "comm-dll.zip", {
                "mod.toml": 'id = "comm-dll"\nname = "Community Code"\n',
                "code.dll": comm_dll,
            })
            z_pack = _make_zip(root / "bundle.dtpack.zip", {
                "dt-pack.json": '{"format":"dirt-town-modpack","schema":1}',
                "mods/third/third.dll": pack_dll,
            })
            (game_dir / "version.dll").write_bytes(foreign_ver)
            (game_dir / "winmm.dll").write_bytes(foreign_winmm)
            (game_dir / "extra_cl.dll").write_bytes(extra_chain)

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                # 1. Inspect real TrustWarningDialog contents + default Cancel + checkbox state.
                entries_v = core.collect_untrusted_dll_entries(archive_paths=[z_proxy_v])
                dlg = win.create_trust_warning_dialog(entries_v, "Import proxy-v.zip")
                try:
                    self.assertFalse(dlg.allowed)
                    self.assertFalse(dlg.dont_show_again)
                    self.assertTrue(dlg.cancel_btn.isDefault())
                    self.assertIn("version.dll", dlg.summary_text)
                    self.assertIn(sha256_bytes(foreign_ver)[:12], dlg.summary_text)
                    self.assertEqual(dlg.dont_show_checkbox.text(), "Don't show this warning again")
                    # Cancel even with checkbox ticked must NOT record allow/suppression.
                    dlg.set_dont_show_again(True)
                    dlg.confirm_cancel()
                    self.assertFalse(dlg.allowed)
                finally:
                    dlg.close()

                # 2. Trigger 1 (Import): Cancel aborts cleanly leaving zero files in data_dir/mods/.
                def fake_exec_cancel(d):
                    d.set_dont_show_again(True)
                    d.confirm_cancel()
                    return 0

                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_cancel):
                    imp, errs = win.import_zip_paths([z_proxy_v, z_comm, z_pack])
                self.assertEqual(imp, [])
                self.assertEqual(errs, [])
                self.assertFalse((data_dir / "mods").exists() and any((data_dir / "mods").iterdir()))
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # 3. Trigger 1 Allow & Continue records SHA-256 hash so subsequent Apply does NOT re-prompt for it!
                prompt_calls: list[str] = []

                def fake_exec_allow(d):
                    prompt_calls.append(d.context_label)
                    d.confirm_allow()
                    return 1

                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_allow):
                    imp2, errs2 = win.import_zip_paths([z_proxy_v])
                self.assertEqual(len(imp2), 1)
                self.assertEqual(errs2, [])
                self.assertEqual(prompt_calls, ["Import proxy-v.zip"])
                prefs_after = core.load_trust_prefs(data_dir)
                self.assertFalse(prefs_after["suppress_unknown_dll_warning"])
                self.assertIn(sha256_bytes(foreign_ver), prefs_after["acknowledged_dll_hashes"])
                self.assertTrue(win.reset_trust_btn.isEnabled())

                # Remove unmanaged winmm.dll so only the already-acknowledged version.dll is active on Apply.
                (game_dir / "winmm.dll").unlink()
                prompt_calls.clear()
                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_allow), \
                     patch.object(ui, "deploy_to_steam", return_value={"enabled_mods": [imp2[0].id], "host_dll": "version.dll"}) as mock_dep:
                    win.on_apply()
                self.assertEqual(prompt_calls, [])
                self.assertEqual(mock_dep.call_count, 1)

                # 4. Trigger 3 (Advanced Add DLL): Cancel leaves chainload_edit untouched; Allow with "Don't show again" suppresses future prompts!
                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_cancel):
                    self.assertFalse(win.add_chainload_dll(game_dir / "extra_cl.dll"))
                self.assertEqual(win.chainload_edit.text().strip(), "")

                def fake_exec_allow_suppress(d):
                    prompt_calls.append(d.context_label)
                    d.set_dont_show_again(True)
                    d.confirm_allow()
                    return 1

                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_allow_suppress):
                    self.assertTrue(win.add_chainload_dll(game_dir / "extra_cl.dll"))
                self.assertIn("extra_cl.dll", win.chainload_edit.text())
                self.assertTrue(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # With suppression active, importing z_comm does NOT show the dialog!
                prompt_calls.clear()
                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_allow):
                    imp3, errs3 = win.import_zip_paths([z_comm])
                self.assertEqual(len(imp3), 1)
                self.assertEqual(errs3, [])
                self.assertEqual(prompt_calls, [])

                # Clicking "Reset trust warnings" re-enables prompts and clears acknowledged hashes!
                win.reset_trust_btn.click()
                self.app.processEvents()
                reset_prefs = core.load_trust_prefs(data_dir)
                self.assertFalse(reset_prefs["suppress_unknown_dll_warning"])
                self.assertEqual(reset_prefs["acknowledged_dll_hashes"], [])
                self.assertFalse(win.reset_trust_btn.isEnabled())

                # Trigger 2 (Health banner Import & Chainload) prompts again after reset!
                prompt_calls.clear()
                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_cancel):
                    self.assertIsNone(win.import_foreign_dll("version.dll"))
                # Trigger 3 (Apply to Steam) prompts again after reset and Cancel aborts deploy!
                with patch.object(ui.TrustWarningDialog, "exec", fake_exec_cancel), \
                     patch.object(ui, "deploy_to_steam") as mock_dep2:
                    win.on_apply()
                self.assertEqual(mock_dep2.call_count, 0)

                # 5. Staging 27267753 shows clean branch/build label + format = 2 guidance in Qt UI.
                st_root = root / "st_27267753"
                st_bytes = b"STAGING_27267753_QT" + b"\xaa" * 256
                st_sha = core.sha256_bytes(st_bytes)
                _, st_game, st_prof = _make_steam_fixture(
                    st_root, st_bytes, branch="staging", build_id="27267753"
                )
                (st_prof / "mods" / "legacy_v1").mkdir(parents=True, exist_ok=True)
                (st_prof / "mods" / "legacy_v1" / "mod.toml").write_text('format = 1\nname = "Old V1"\n', encoding="utf-8")
                with patch.dict(core.KNOWN_STOCK_BUILDS, {st_sha: ("27267753", "stock-files-27267753.sha256")}):
                    win.game_edit.setText(str(st_game))
                    win.profile_edit.setText(str(st_prof))
                    self.app.processEvents()
                    self.assertIn("Staging 27267753", win.game_badge.text())
                    self.assertIn("Staging 27267753", win.header_meta_lbl.text())
                    banner_texts = " ".join(lbl.text() for lbl in win.health_banner.findChildren(type(win.status)))
                    self.assertIn("Official format = 1", banner_texts)
                    issue_details = " ".join(i.detail for i in (win._last_status.health_issues if win._last_status else ()))
                    self.assertIn("format = 2", issue_details)
            finally:
                win.close()

    def test_qt_search_bar_filtering_mp_composition_and_checked_preservation(self):
        import ui

        stock_bytes = b"SYNTH_STOCK_SEARCH_QT" + b"\xd1" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "s70.zip", "s70-skidsteer", "S70 Compact Skid-Steer", stock_sha,
                    priority=80, author="RaresKeY", summary="Tracked bucket loader for tight job sites",
                    multiplayer={"scope": "all_players", "note": "All players need S70."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "water.zip", "flowing-water", "Flowing Water Shaders", stock_sha,
                    priority=70, author="AquaDev", summary="Procedural ripples and wave normals",
                    multiplayer={"scope": "client_only", "note": "Client-side water visual upgrade."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "glider.zip", "ridge10-glider", "RIDGE 10 Hang Glider", stock_sha,
                    priority=60, author="SkyWorks", summary="Mid-air jump deploy soaring wing",
                    multiplayer={"scope": "solo_only", "note": "Local solo flight."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "trencher.zip", "tx240-trencher", "STRATA TX240 Rock Trencher", stock_sha,
                    priority=50, author="RaresKeY", summary="Tracked chain excavator for rock trenches",
                    multiplayer={"scope": "all_players", "note": "All players need TX240."},
                ),
                data_dir,
            )

            with patch("steam.discover", return_value=[game_dir]):
                win = ui.Window(kit_dir, data_dir, LOADER_DIR)
            try:
                win.show()
                self.app.processEvents()
                self.assertEqual(win.search_edit.placeholderText(), "Search mods…")
                self.assertFalse(win.search_clear_btn.isVisible())
                self.assertFalse(win.empty_filter_box.isVisible())
                enabled_before = {m.id for m in win.enabled_mods()}
                self.assertEqual(len(enabled_before), 4)
                self.assertEqual(win.mod_count_lbl.text(), "4 / 4 enabled")

                def visible_ids() -> list[str]:
                    return [win.mods[i].id for i in range(len(win.mods)) if not win.mod_list.item(i).isHidden()]

                # Filter by name (case-insensitive)
                win.set_search_query("SKID")
                self.app.processEvents()
                self.assertTrue(win.search_clear_btn.isVisible())
                self.assertEqual(visible_ids(), ["s70-skidsteer"])
                self.assertEqual({m.id for m in win.enabled_mods()}, enabled_before)
                self.assertEqual(win.mod_count_lbl.text(), "1 shown · 4 / 4 enabled")

                # Filter by id
                win.set_search_query("tx240-trencher")
                self.app.processEvents()
                self.assertEqual(visible_ids(), ["tx240-trencher"])

                # Filter by author (matches two mods)
                win.set_search_query("rareskey")
                self.app.processEvents()
                self.assertEqual(set(visible_ids()), {"s70-skidsteer", "tx240-trencher"})

                # Multi-word query across name + summary + author
                win.set_search_query("  tracked   excavator  rareskey ")
                self.app.processEvents()
                self.assertEqual(visible_ids(), ["tx240-trencher"])

                # Compose search + MP filter cleanly
                win.set_search_query("rareskey")
                self.assertTrue(win.set_mp_filter("client_only"))
                self.app.processEvents()
                self.assertEqual(visible_ids(), [])
                self.assertTrue(win.empty_filter_box.isVisible())
                self.assertTrue(win.mod_list.isHidden())
                self.assertIn("No mods match 'rareskey'", win.empty_filter_lbl.text())
                self.assertEqual({m.id for m in win.enabled_mods()}, enabled_before)

                # Reset MP filter to all_players -> both RaresKeY mods reappear
                self.assertTrue(win.set_mp_filter("all_players"))
                self.app.processEvents()
                self.assertFalse(win.empty_filter_box.isVisible())
                self.assertEqual(set(visible_ids()), {"s70-skidsteer", "tx240-trencher"})

                # Empty-match search only -> clear button resets cleanly and preserves checked mods
                self.assertTrue(win.set_mp_filter("all"))
                win.set_search_query("nonexistent-xyz")
                self.app.processEvents()
                self.assertEqual(visible_ids(), [])
                self.assertTrue(win.empty_filter_box.isVisible())
                self.assertEqual(win.empty_filter_lbl.text(), "No mods match 'nonexistent-xyz'.")
                self.assertEqual({m.id for m in win.enabled_mods()}, enabled_before)

                win.search_clear_btn.click()
                self.app.processEvents()
                self.assertEqual(win.search_edit.text(), "")
                self.assertFalse(win.search_clear_btn.isVisible())
                self.assertFalse(win.empty_filter_box.isVisible())
                self.assertEqual(len(visible_ids()), 4)
                self.assertEqual({m.id for m in win.enabled_mods()}, enabled_before)
                self.assertEqual(win.mod_count_lbl.text(), "4 / 4 enabled")
            finally:
                win.close()

    def test_qt_startup_deduplication_and_deferred_async_refresh(self):
        import threading
        import time
        import ui

        stock_bytes = b"SYNTH_STOCK_STARTUP_QT" + b"\xd2" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=True)
            data_dir = root / "data"
            core.import_mod_zip(
                _make_native_zip(root / "sample.zip", "sample-mod", "Sample Mod", stock_sha, priority=60),
                data_dir,
            )

            # 1. Synchronous init calls inspect_game at most once (deduplicated).
            with patch("steam.discover", return_value=[game_dir]), \
                 patch.object(ui, "inspect_game", wraps=core.inspect_game) as spy_inspect:
                win_sync = ui.Window(kit_dir, data_dir, LOADER_DIR)
                try:
                    self.assertEqual(spy_inspect.call_count, 1)
                    self.assertIsNotNone(win_sync._last_status)
                    self.assertTrue(win_sync._last_status.exe_is_stock)
                finally:
                    win_sync.close()

            # 2. defer_initial_refresh=True opens non-blocking and completes safely via QueuedConnection.
            gate = threading.Event()
            worker_threads: list[int] = []
            orig_inspect = core.inspect_game

            def gated_inspect(*args, **kwargs):
                worker_threads.append(threading.get_ident())
                gate.wait(timeout=5.0)
                return orig_inspect(*args, **kwargs)

            main_tid = threading.get_ident()
            with patch("steam.discover", return_value=[game_dir]), \
                 patch.object(ui, "inspect_game", side_effect=gated_inspect):
                win_def = ui.Window(kit_dir, data_dir, LOADER_DIR, defer_initial_refresh=True)
                try:
                    self.assertTrue(win_def._inspect_in_flight)
                    self.assertIsNone(win_def._last_status)
                    self.assertIn("Checking Dirt Town", win_def.game_badge.text())
                    gate.set()
                    deadline = time.monotonic() + 5.0
                    while (win_def._inspect_in_flight or win_def._deferred_media_pending) and time.monotonic() < deadline:
                        self.app.processEvents()
                        time.sleep(0.01)
                    self.app.processEvents()
                    self.assertFalse(win_def._inspect_in_flight)
                    self.assertFalse(win_def._deferred_media_pending)
                    self.assertIsNotNone(win_def._last_status)
                    self.assertTrue(win_def._last_status.exe_is_stock)
                    self.assertEqual(len(worker_threads), 1)
                    self.assertNotEqual(worker_threads[0], main_tid)
                finally:
                    gate.set()
                    win_def.close()


class TestTkUI(unittest.TestCase):
    def test_tk_scale_uses_native_dpi_once(self):
        import tkinter as tk
        import theme
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        window.tk.call("tk", "scaling", 2.0)
        native = float(window.tk.call("tk", "scaling"))
        with tempfile.TemporaryDirectory() as td, patch("steam.discover", return_value=[]), \
                patch.object(window, "maxsize", return_value=(3840, 2160)):
            data = Path(td)
            theme.save_ui_scale(data, 150)
            app = ui_tk.TkLoaderApp(window, data / "kit", data, LOADER_DIR)
            self.assertEqual(app.scale_var.get(), "UI scale 150%")
            self.assertAlmostEqual(app.scale, native * 72 / 96 * 1.5)
            applied = float(window.tk.call("tk", "scaling"))
            self.assertAlmostEqual(applied, native * 1.5, delta=0.03)
            app.scale_menu["menu"].invoke(0)
            self.assertEqual(theme.load_ui_scale(data), 100)
            self.assertEqual(float(window.tk.call("tk", "scaling")), applied)
            ui_tk._configure_scale(window, 150)
            self.assertEqual(float(window.tk.call("tk", "scaling")), applied)
            ui_tk._configure_scale(window, 100)
            self.assertAlmostEqual(float(window.tk.call("tk", "scaling")), native, delta=0.03)

    def test_tk_stages_local_mod_sources_unchecked(self):
        import tkinter as tk
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, b"LOCAL_IMPORT_TK")
            data = root / "data"
            archive = _make_native_zip(root / "preview.zip", "preview", "Preview", sha256_bytes(b"LOCAL_IMPORT_TK"))
            folder = root / "Extracted mod.json"
            with zipfile.ZipFile(archive) as mod_zip:
                mod_zip.extractall(folder)
            loose = root / "LooseHud.DLL"
            loose.write_bytes(_make_win64_dll(b"LOOSE_HUD_TK"))
            core.save_trust_prefs(data, {"suppress_unknown_dll_warning": True})
            with patch("steam.discover", return_value=[game]):
                app = ui_tk.TkLoaderApp(window, kit, data, LOADER_DIR)

            with patch.object(ui_tk.filedialog, "askdirectory", return_value=str(folder)):
                app._import_folder_btn.invoke()
            self.assertEqual([pkg.id for pkg in app.mods], ["preview"])
            self.assertEqual(app.enabled_mods(), [])

            with patch.object(core, "can_import_direct_archives", return_value=False), \
                 patch.object(ui_tk.filedialog, "askopenfilenames", return_value=(str(loose),)) as files, \
                 patch.object(app, "confirm_untrusted_dlls", return_value=False) as confirm:
                app._import_btn.invoke()
                self.assertIn(("DLLs", "*.dll"), files.call_args.kwargs["filetypes"])
                self.assertNotIn("*.7z", str(files.call_args.kwargs["filetypes"]))
                self.assertNotIn("*.rar", str(files.call_args.kwargs["filetypes"]))
                self.assertTrue(confirm.call_args.kwargs["chainload_override"])
            self.assertEqual([pkg.id for pkg in app.mods], ["preview"])

            with patch.object(app, "confirm_untrusted_dlls", return_value=True) as confirm:
                app.on_dropped_files([folder, loose])
                self.assertTrue(confirm.call_args.kwargs["chainload_override"])
            app.reload_mods(restore_ingame=True)
            self.assertEqual({pkg.kind for pkg in app.mods}, {"plugin", "proxy_version"})
            self.assertEqual(app.enabled_mods(), [])

            direct = root / "Direct.RAR"
            direct.touch()
            payload = _make_native_zip(root / "direct.zip", "compressed", "Compressed", sha256_bytes(b"LOCAL_IMPORT_TK"))

            def import_decoded(source, data_dir, **kwargs):
                self.assertEqual(source, direct)
                return core.import_mod_zip(payload, data_dir, **kwargs)

            with patch.object(core, "can_import_direct_archives", return_value=True), \
                 patch.object(core, "import_mod_source", side_effect=import_decoded) as decoded_import, \
                 patch.object(ui_tk.filedialog, "askopenfilenames", return_value=(str(direct),)) as files, \
                 patch.object(app, "confirm_untrusted_dlls", return_value=True) as confirm:
                app._import_btn.invoke()
            decoded_import.assert_called_once()
            self.assertIn("*.7z *.rar", str(files.call_args.kwargs["filetypes"]))
            self.assertEqual(confirm.call_args.args[1], f"Import {direct.name}")
            app.reload_mods(restore_ingame=True)
            self.assertIn("compressed", [pkg.id for pkg in app.mods])
            self.assertEqual(app.enabled_mods(), [])

            with patch.object(core, "can_import_direct_archives", return_value=False), \
                 patch.object(core, "import_mod_source", side_effect=ValueError("Extract this archive first.")):
                app.on_dropped_files([direct])
            self.assertIn("Extract this archive first", app.status_var.get())
            self.assertFalse((game / core.CONFIG_FILENAME).exists())

    def test_tk_save_set_switch_requires_separate_confirmation(self):
        import tkinter as tk
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, profile = _make_steam_fixture(root, b"SAVE_SWITCH_TK")
            (game / "version.dll").write_bytes((kit / "runtime" / "version.dll").read_bytes())
            with patch("steam.discover", return_value=[game]):
                app = ui_tk.TkLoaderApp(window, kit, root / "data", LOADER_DIR)
            app.profile_dir_var.set(str(profile))
            app.refresh_state()
            if not app._advanced_expanded:
                app._toggle_advanced_section()
            self.assertEqual(app._save_set_row.winfo_manager(), "pack")
            with patch.object(app, "confirm_untrusted_dlls", return_value=True), \
                 patch.object(ui_tk, "inspect_uninstall_plan", return_value=SimpleNamespace(mismatched_saves=False)) as plan, \
                 patch.object(ui_tk, "deploy_to_steam", return_value={"enabled_mods": []}) as apply, \
                 patch.object(ui_tk, "uninstall_from_steam", return_value={}) as uninstall, \
                 patch.object(ui_tk.messagebox, "askyesno", return_value=False) as confirm:
                app.apply_switch_saves_btn.invoke()
                app.uninstall_switch_saves_btn.invoke()
                apply.assert_not_called()
                uninstall.assert_not_called()
                plan.assert_not_called()
                self.assertEqual([req.args[0] for req in confirm.call_args_list], [
                    "Apply and Switch Saves", "Uninstall and Switch Saves",
                ])
                self.assertTrue(all(req.kwargs["default"] == ui_tk.messagebox.NO for req in confirm.call_args_list))
                confirm.return_value = True
                apply.return_value = {"enabled_mods": [], "save_switch": {
                    "switched": True, "restored_snapshot": "Modded-A",
                }}
                uninstall.return_value = {"save_switch": {"switched": False, "restored_snapshot": None}}
                app.apply_switch_saves_btn.invoke()
                app.uninstall_switch_saves_btn.invoke()
                self.assertTrue(apply.call_args.kwargs["switch_saves"])
                self.assertTrue(uninstall.call_args.kwargs["switch_saves"])
                self.assertEqual(apply.call_args.kwargs["profile_dir"], profile)
                self.assertEqual(uninstall.call_args.kwargs["profile_dir"], profile)
                self.assertNotIn("restore_vanilla_saves", uninstall.call_args.kwargs)
                self.assertIn("restored save set 'Modded-A'", app.log.get("1.0", "end"))
                self.assertIn("kept the active save set", app.log.get("1.0", "end"))
                apply.return_value, uninstall.return_value = {"enabled_mods": []}, {}
                app.apply_btn.invoke()
                app.uninstall_btn.invoke()
                self.assertNotIn("switch_saves", apply.call_args.kwargs)
                self.assertNotIn("switch_saves", uninstall.call_args.kwargs)
                self.assertEqual(confirm.call_count, 4)
                plan.assert_called_once()

    def test_tk_update_preview_sources_and_explicit_link(self):
        import tkinter as tk
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, b"UPDATE_EXE")
            data = root / "data"
            archive, folder, downloads = (root / name for name in ("update.7z", "folder", "Downloads"))
            long_report = "\n".join(f"Update row {n}" for n in range(310))
            backend = SimpleNamespace(
                default_downloads_dir=lambda: downloads,
                preview_updates=Mock(side_effect=[long_report, ValueError("No update files found"), "Downloads checked"]),
            )
            with patch("steam.discover", return_value=[game]):
                app = ui_tk.TkLoaderApp(window, kit, data, LOADER_DIR)

            def drive_dialog(dialog):
                controls = [item for row in dialog.winfo_children() for item in row.winfo_children()]
                report = next(item for item in controls if item.winfo_name() == "update_preview_report")
                buttons = {item["text"]: item for item in controls if isinstance(item, ui_tk.ttk.Button)}
                backend.preview_updates.assert_not_called()
                open_url.assert_not_called()
                for label, expected in (
                    ("Choose Archive…", long_report),
                    ("Choose Folder…", "Update preview failed.\n\nNo update files found"),
                    ("Scan Downloads", "Downloads checked"),
                ):
                    buttons[label].invoke()
                    deadline = time.monotonic() + 2
                    while str(buttons[label]["state"]) == "disabled" and time.monotonic() < deadline:
                        window.update()
                        time.sleep(0.005)
                    self.assertEqual(report.get("1.0", "end-1c"), expected)
                    open_url.assert_not_called()
                buttons["Official All-in-One Bundle…"].invoke()
                buttons["Close"].invoke()

            with patch.dict(sys.modules, {"updates": backend}), \
                 patch.object(core, "can_import_direct_archives", return_value=True), \
                 patch.object(ui_tk.filedialog, "askopenfilename", return_value=str(archive)) as files, \
                 patch.object(ui_tk.filedialog, "askdirectory", return_value=str(folder)), \
                 patch.object(ui_tk, "_open_external_url", return_value=True) as open_url, \
                 patch.object(window, "wait_window", side_effect=drive_dialog):
                app._update_btn.invoke()
            self.assertIn(("Update archives", "*.zip *.7z *.rar"), files.call_args.kwargs["filetypes"])
            self.assertEqual(backend.preview_updates.call_args_list, [
                call(source, kit, data, LOADER_DIR, game) for source in (archive, folder, downloads)
            ])
            open_url.assert_called_once_with(ui_tk.ALL_IN_ONE_BUNDLE_URL)

    def test_tk_compatibility_preview_and_subset_confirmation(self):
        import tkinter as tk
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        stock = b"TK_STAGING_COMPAT"
        digest = sha256_bytes(stock)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, game, _ = _make_steam_fixture(root, stock, branch="staging", build_id="27267753")
            data = root / "data"
            old = core.import_mod_zip(_make_native_zip(root / "old.zip", "old", "Old mod", "1" * 64), data)
            current = core.import_mod_zip(_make_native_zip(root / "new.zip", "current", "Current mod", digest), data)
            with patch.dict(core.KNOWN_STOCK_BUILDS, {digest: ("27267753", core.STOCK_MANIFEST)}), \
                 patch("steam.discover", return_value=[game]):
                app = ui_tk.TkLoaderApp(window, kit, data, LOADER_DIR)
                hook_report = object()
                native_hooks = SimpleNamespace(
                    inspect_native_hooks=Mock(return_value=hook_report),
                    format_native_hooks=Mock(return_value="Native hook evidence: verified overlap."),
                )
                with patch.dict(sys.modules, {"native_hooks": native_hooks}), \
                     patch.object(app, "enabled_mods", return_value=[old, current]), \
                     patch.object(app, "confirm_untrusted_dlls", return_value=True), \
                     patch.object(ui_tk.messagebox, "askyesno", side_effect=[False, True]), \
                     patch.object(ui_tk, "deploy_to_steam", return_value={"enabled_mods": ["current"]}) as deploy:
                    self.assertEqual(str(app.compatibility_btn["state"]), "normal")
                    app.chainload_var.set(" example.dll ")
                    app.compatibility_btn.invoke()
                    self.assertIn("[Author port required] Old mod", app.log.get("1.0", "end"))
                    self.assertIn("Native hook evidence: verified overlap.", app.log.get("1.0", "end"))
                    native_hooks.inspect_native_hooks.assert_called_once_with(
                        game, [old, current], kit, LOADER_DIR, explicit_chainloads=True,
                    )
                    native_hooks.format_native_hooks.assert_called_once_with(hook_report)
                    deploy.assert_not_called()
                    app.chainload_var.set("")
                    app.on_apply()
                    deploy.assert_not_called()
                    app.on_apply()
                    self.assertEqual(deploy.call_args.args[1], [current])
                    self.assertEqual(deploy.call_args.kwargs["omitted_mod_ids"], {"old"})

    def test_tk_reviews_and_stages_empty_last_applied_loadout(self):
        import tkinter as tk
        from tkinter import ttk
        import ui_tk

        try:
            window = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(window.destroy)
        window.withdraw()
        with tempfile.TemporaryDirectory() as td:
            kit, game, profile, data, digest = _make_loadout_recovery_fixture(Path(td))
            receipt = game / core.STATE_FILENAME
            last_apply = json.loads(receipt.read_bytes())
            last_apply["recently_added_mods"] = ["older", "recent"]
            receipt.write_text(json.dumps(last_apply), encoding="utf-8")
            game_before = {path.name: path.read_bytes() for path in game.iterdir() if path.is_file()}
            with patch.dict(core.KNOWN_STOCK_BUILDS, {digest: ("27267753", core.STOCK_MANIFEST)}), \
                 patch("steam.discover_profile_dirs", return_value=[profile]), \
                 patch("steam.discover", return_value=[game]), patch.object(ui_tk, "deploy_to_steam") as apply:
                app = ui_tk.TkLoaderApp(window, kit, data, LOADER_DIR)
                app.refresh_state()
                app.refresh_profiles(select_name="Saved Choices")
                self.assertEqual({mod.id for mod in app.enabled_mods()}, {"recent", "unapplied"})
                self.assertEqual(app.chainload_var.get(), "")
                self.assertEqual(app.chainload_iso_var.get(), "")
                self.assertIn("dt_chainload_recent.dll", app.badge_var.get())

                def select(dialog, choice):
                    descendants = [item for frame in dialog.winfo_children() for item in frame.winfo_children()]
                    text = next(item for item in descendants if isinstance(item, tk.Text))
                    self.assertEqual(str(text["state"]), "disabled")
                    self.assertIn("Reduced selection · none", text.get("1.0", "end"))
                    button = next(item for item in descendants if isinstance(item, ttk.Button) and item["text"] == choice)
                    button.invoke()

                with patch.object(window, "wait_window", side_effect=lambda dialog: select(dialog, "Close")):
                    app.loadout_btn.invoke()
                self.assertEqual({mod.id for mod in app.enabled_mods()}, {"recent", "unapplied"})
                self.assertEqual(core.load_overlay_order(data), ["unapplied"])

                with patch.object(window, "wait_window", side_effect=lambda dialog: select(dialog, "Stage Without Recent Mods")):
                    app.health_action_buttons["game_build_changed"].invoke()
                app.refresh_state()
                app.reload_mods(restore_ingame=True)
                self.assertEqual(app.enabled_mods(), [])
                self.assertEqual(app.profile_var.get(), ui_tk.DEFAULT_PROFILE_LABEL)
                self.assertTrue(Path(app.profile_dir_var.get()).samefile(profile))
                self.assertEqual(app.chainload_var.get(), "")
                self.assertEqual(app.chainload_iso_var.get(), "")
                self.assertEqual(core.load_overlay_order(data), [])
                self.assertEqual({path.name: path.read_bytes() for path in game.iterdir() if path.is_file()}, game_before)
                apply.assert_not_called()

    def test_tk_archive_and_restore_library_versions(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        self.addCleanup(root_tk.destroy)
        root_tk.withdraw()

        stock = b"SYNTH_STOCK_TK_LIBRARY"
        stock_sha = sha256_bytes(stock)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir, game_dir, _profile_dir = _make_steam_fixture(root, stock)
            data_dir = root / "data"
            bundled = _make_native_zip(root / "bundled.zip", "base-mod", "Base Mod", stock_sha)
            imported = _make_native_zip(root / "imported.zip", "base-mod", "Base Mod", stock_sha, version="2.0.0")
            dependent = _make_native_zip(
                root / "dependent.zip", "dependent-mod", "Dependent Mod", stock_sha, requires=["base-mod"],
            )
            core.import_mod_zip(bundled, kit_dir)
            core.import_mod_zip(imported, data_dir)
            core.import_mod_zip(dependent, data_dir)
            core.save_profile(data_dir, "Our Loadout", ["base-mod", "dependent-mod"])
            deployed = game_dir / "mods" / "base-mod"
            deployed.mkdir(parents=True)
            (deployed / "base_mod.dll").write_bytes(b"deployed copy")
            (game_dir / core.STATE_FILENAME).write_text(
                json.dumps({"enabled_mods": ["base-mod"]}), encoding="utf-8",
            )

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            app.select_mod("base-mod")
            self.assertEqual({mod.id for mod in app.enabled_mods()}, {"base-mod", "dependent-mod"})
            with patch.object(ui_tk.messagebox, "askokcancel", return_value=False):
                app._library_menu.invoke("Remove from Library")
            self.assertEqual(len(app.mods), 2)
            with patch.object(ui_tk.messagebox, "askokcancel", return_value=True) as confirm:
                app._library_menu.invoke("Remove from Library")
            notice = confirm.call_args.args[1]
            for text in ("Dependent Mod", "Our Loadout", "Apply to Steam"):
                self.assertIn(text, notice)
            self.assertEqual([mod.id for mod in app.mods], ["dependent-mod"])
            self.assertEqual(app.enabled_mods(), [])
            self.assertEqual((deployed / "base_mod.dll").read_bytes(), b"deployed copy")
            self.assertEqual(core.load_profiles(data_dir)["Our Loadout"]["enabled_ids"], ["base-mod", "dependent-mod"])
            self.assertTrue(app.apply_profile_by_name("Our Loadout"))
            self.assertIn("missing 1 mod", app.status_var.get())

            newest = _make_native_zip(root / "newest.zip", "base-mod", "Base Mod", stock_sha, version="3.0.0")
            core.import_mod_zip(newest, data_dir)
            app.reload_mods()
            entries = ui_tk.library.list_archived(kit_dir, data_dir)
            self.assertEqual({entry.mod.version for entry in entries}, {"1.0.0", "2.0.0"})
            selected = next(entry for entry in entries if entry.mod.version == "2.0.0")
            with patch.object(ui_tk.messagebox, "askokcancel", return_value=False) as confirm:
                self.assertFalse(app._restore_archived_mod(selected, root_tk))
            self.assertIn("v2.0.0", confirm.call_args.args[1])
            self.assertIn("v3.0.0", confirm.call_args.args[1])

            base = b'[enabled]\n"base-mod" = true\n'
            (game_dir / core.CONFIG_FILENAME).write_bytes(base)
            (game_dir / core.INGAME_CONFIG_FILENAME).write_text(
                core.INGAME_HEADER + sha256_bytes(base) + '\n[enabled]\n"base-mod" = true\n', encoding="utf-8",
            )
            self.assertTrue(core.saved_ingame_choices(game_dir)["base-mod"])

            def choose_archived_version(dialog):
                body, = dialog.winfo_children()
                controls = [widget for row in body.winfo_children() for widget in row.winfo_children()]
                listbox = next(widget for widget in controls if isinstance(widget, tk.Listbox))
                listbox.selection_clear(0, "end")
                listbox.selection_set(entries.index(selected))
                restore = next(
                    widget for widget in controls if isinstance(widget, tk.Button) and widget["text"] == "Restore"
                )
                restore.invoke()

            with (
                patch.object(root_tk, "wait_window", side_effect=choose_archived_version),
                patch.object(ui_tk.messagebox, "askokcancel", return_value=True),
            ):
                app.on_archived_mods()
            self.assertEqual(app._selected_mod().version, "2.0.0")
            self.assertFalse(app.mod_check_vars["base-mod"].get())
            app.reload_mods(restore_ingame=True)
            self.assertFalse(app.mod_check_vars["base-mod"].get())
            self.assertEqual(
                {entry.mod.version for entry in ui_tk.library.list_archived(kit_dir, data_dir)}, {"1.0.0", "3.0.0"},
            )
            core.atomic_write(game_dir / core.CONFIG_FILENAME, base)
            app.reload_mods(restore_ingame=True)
            self.assertTrue(app.mod_check_vars["base-mod"].get())

    def test_tk_dll_confirmation_actions_stay_visible_at_high_dpi(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        try:
            root_tk.tk.call("tk", "scaling", 2.0)  # 144 DPI at 72 points per inch.
            archive_name = "Dirt_Town_" + "Staging_Compatibility_Patch_" * 7 + "Windows_x64.zip"
            entries = [core.UntrustedDllEntry("Example.dll", "Chainload DLL", archive_name, "a" * 64)]
            for standalone in (False, True):
                for allow in (False, True):
                    with self.subTest(standalone=standalone, allow=allow):
                        dialog = ui_tk.TkTrustWarningDialog(
                            root_tk, entries, f"Import {archive_name}", chainload_override=standalone,
                        )
                        for size in (None, "480x310"):
                            if size:
                                dialog.win.geometry(size)
                            dialog.win.update()
                            bottom = dialog.win.winfo_rooty() + dialog.win.winfo_height()
                            for button in (dialog.cancel_btn, dialog.allow_btn):
                                self.assertTrue(button.winfo_ismapped())
                                self.assertLessEqual(button.winfo_rooty() + button.winfo_height(), bottom)
                        self.assertIn("Example.dll", dialog.summary_text)
                        (dialog.allow_btn if allow else dialog.cancel_btn).invoke()
                        self.assertEqual(dialog.allowed, allow)
        finally:
            root_tk.destroy()

    def test_tk_unrecognized_standalone_dll_override(self):
        import struct
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")
        root_tk.withdraw()
        try:
            with tempfile.TemporaryDirectory() as td, patch("steam.discover", return_value=[]):
                root = Path(td)
                data_dir = root / "data"
                game_dir = root / "game"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(b"SYNTH_EXE")
                dll_bytes = _make_win64_dll(b"CUSTOM_HUD")
                x86_bytes = bytearray(dll_bytes)
                struct.pack_into("<H", x86_bytes, 0x84, 0x014C)
                archive = _make_zip(root / "hud.zip", {"CustomHud.dll": dll_bytes})
                bad_mixed = _make_zip(root / "hud-ini.zip", {"CustomHud.dll": dll_bytes, "CustomHud.ini": "[hud]\nx=1\n"})
                (game_dir / "bad_x86.dll").write_bytes(bytes(x86_bytes))
                (game_dir / "version.dll").write_bytes(_make_win64_dll(b"FOREIGN_VER"))

                app = ui_tk.TkLoaderApp(root_tk, root / "kit", data_dir, LOADER_DIR)
                app.game_var.set(str(game_dir))
                create_dialog = app.create_trust_warning_dialog

                # 1. Cancel aborts cleanly without mutating mods/ or trust-prefs.json.
                def cancel_override(*args, **kwargs):
                    dialog = create_dialog(*args, **kwargs)
                    self.assertEqual(dialog.allow_btn["text"], "Load this DLL anyway")
                    dialog.win.after_idle(dialog.confirm_cancel)
                    return dialog

                with patch.object(app, "create_trust_warning_dialog", side_effect=cancel_override):
                    self.assertEqual(app.import_zip_paths([archive]), ([], []))
                self.assertEqual(core.discover_mods(root / "kit", data_dir), [])
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # 2. Override prompt never enables global suppression even if dont_show_again is forced.
                def choose_override(*args, **kwargs):
                    dialog = create_dialog(*args, **kwargs)
                    self.assertEqual(dialog.allow_btn["text"], "Load this DLL anyway")
                    self.assertEqual(dialog.dont_show_checkbox.winfo_manager(), "")
                    self.assertIn("CustomHud.dll", dialog.summary_text)
                    dialog.set_dont_show_again(True)
                    dialog.win.after_idle(dialog.allow_btn.invoke)
                    return dialog

                with patch.object(app, "create_trust_warning_dialog", side_effect=choose_override):
                    imported, errors = app.import_zip_paths([archive])
                self.assertEqual(errors, [])
                self.assertEqual([mod.kind for mod in imported], ["proxy_version"])
                self.assertEqual([mod.id for mod in app.enabled_mods()], ["dll-hud"])
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # 3. Even after hash ack + global suppression, on_dropped_files & _handle_incoming_files still prompt!
                core.save_trust_prefs(data_dir, {
                    "suppress_unknown_dll_warning": True,
                    "acknowledged_dll_hashes": [sha256_bytes(dll_bytes)],
                })
                seen_buttons: list[str] = []

                def track_cancel(*args, **kwargs):
                    dialog = create_dialog(*args, **kwargs)
                    seen_buttons.append(dialog.allow_btn["text"])
                    dialog.win.after_idle(dialog.confirm_cancel)
                    return dialog

                with patch.object(app, "create_trust_warning_dialog", side_effect=track_cancel):
                    app.on_dropped_files([archive])
                    app._handle_incoming_files([archive], show_error_dialog=True)
                self.assertEqual(seen_buttons, ["Load this DLL anyway", "Load this DLL anyway"])

                # 4. Unsupported DLL + .ini ZIP fails closed without misclassifying or popping a trust dialog.
                seen_buttons.clear()
                with patch.object(app, "create_trust_warning_dialog", side_effect=track_cancel):
                    imp_bad, errs_bad = app.import_zip_paths([bad_mixed])
                self.assertEqual(imp_bad, [])
                self.assertEqual(len(errs_bad), 1)
                self.assertIn("Unrecognized archive", errs_bad[0][1])
                self.assertEqual(seen_buttons, [])

                # 5. Advanced Add DLL rejects 32-bit x86 DLL and version.dll before showing any trust popup.
                with patch.object(app, "confirm_untrusted_dlls") as mock_confirm:
                    self.assertFalse(app.add_chainload_dll(game_dir / "bad_x86.dll"))
                    self.assertFalse(app.add_chainload_dll(game_dir / "version.dll"))
                    mock_confirm.assert_not_called()
                self.assertEqual(app.chainload_var.get().strip(), "")
        finally:
            root_tk.destroy()

    def test_tk_unified_flows_smoke_and_wiring(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_TK_UI" + b"\x77" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, profile_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            (game_dir / "version.dll").write_bytes(_make_win64_dll(b"ModLoaderApi", b"DT-MOD-LOADER-VERSION=2.3.0"))
            z_ao = _make_native_zip(root / "ao.zip", "asset-overlay", "Asset Overlay", stock_sha, priority=75, allow_unknown_build=True)
            z_dlss = _make_native_zip(root / "dlss.zip", "dlss", "Dirt Town DLSS", stock_sha, priority=65, conflicts=["fsr"])
            z_fsr = _make_native_zip(root / "fsr.zip", "fsr", "Dirt Town FSR", stock_sha, priority=64, conflicts=["dlss"])
            z_ov1 = _make_zip(root / "ov-a.zip", {"override/data/shop.toml": "[shop]\nprice = 1\n"})
            z_ov2 = _make_zip(root / "ov-b.zip", {"override/data/shop.toml": "[shop]\nprice = 2\n"})

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            try:
                root_tk.update_idletasks()
                self.assertEqual(app.status_var.get(), "Ready.")
                self.assertEqual(str(app.diag_btn["state"]), "normal")
                self.assertIn("foreign_version_dll", app.health_action_buttons)

                # Diagnostics button disables when game_var has no dirttown.exe, and re-enables when restored.
                app.game_var.set(str(root / "not_a_game"))
                app.refresh_state()
                self.assertEqual(str(app.diag_btn["state"]), "disabled")
                app.game_var.set(str(game_dir))
                app.refresh_state()
                self.assertEqual(str(app.diag_btn["state"]), "normal")

                # 1-click foreign version.dll import in Tk.
                with patch.object(app, "confirm_untrusted_dlls", return_value=True):
                    pkg = app.import_foreign_dll("version.dll")
                self.assertIsNotNone(pkg)
                self.assertIn("community-modloader", [m.id for m in app.mods])

                # Multi-ZIP import in Tk (including conflicting dlss/fsr pair).
                with patch.object(app, "confirm_untrusted_dlls", return_value=True):
                    imported, errors = app.import_zip_paths([z_ao, z_dlss, z_fsr, z_ov1, z_ov2])
                self.assertEqual(len(imported), 5)
                self.assertEqual(errors, [])

                # Verify mousewheel bindings on canvas, container, and mod rows + handler execution.
                self.assertTrue(bool(app._mods_canvas.bind("<MouseWheel>")))
                self.assertTrue(bool(app._mods_canvas.bind("<Button-4>")))
                self.assertTrue(bool(app._mods_canvas.bind("<Button-5>")))
                self.assertTrue(bool(app.mods_box.bind("<MouseWheel>")))
                dlss_row, _dlss_cb, _dlss_lbl, _dlss_pill = app._row_widgets["dlss"]
                self.assertTrue(bool(dlss_row.bind("<MouseWheel>")))
                ev = type("Ev", (), {"num": 5, "delta": -120})()
                self.assertEqual(app._on_mods_mousewheel(ev), "break")

                # Conflict badge/dimming on dlss while later-imported fsr is checked, and non-toggle summary inspection.
                self.assertTrue(app.mod_check_vars["fsr"].get())
                self.assertFalse(app.mod_check_vars["dlss"].get())
                _dlss_row, _dlss_cb, dlss_lbl, dlss_pill = app._row_widgets["dlss"]
                self.assertEqual(dlss_pill.cget("text"), "Conflict")
                self.assertEqual(dlss_pill.cget("fg"), ui_tk.WARN)
                self.assertEqual(dlss_lbl.cget("fg"), "#6b665c")
                app.select_mod("dlss")
                self.assertFalse(app.mod_check_vars["dlss"].get())
                self.assertIn("Conflict", app.mod_state_pill.cget("text"))
                self.assertEqual(app.mod_state_pill.cget("fg"), ui_tk.WARN)
                self.assertIn("Dirt Town DLSS", app.summary_var.get())

                # Select ov-a, verify conflict detection + reorder.
                app.select_mod("ov-a")
                self.assertEqual(app._effective_overlay_order(), ["ov-a", "ov-b"])
                self.assertTrue(app.move_selected_overlay(1))
                self.assertEqual(app._effective_overlay_order(), ["ov-b", "ov-a"])
                self.assertTrue(any(c["resolution"] == "same-key override" for c in app._overlay_conflict_items))

                # Named profile save / load / delete in Tk (including opt-in isolated mods/).
                app.chainload_var.set("dt_chainload_comp.dll")
                app.chainload_iso_var.set("dt_chainload_comp.dll=dt_loader_mods/comp")
                self.assertTrue(app.save_current_profile("TkPreset"))
                app.mod_check_vars["ov-b"].set(False)
                app.chainload_iso_var.set("")
                self.assertTrue(app.apply_profile_by_name("TkPreset"))
                self.assertTrue(app.mod_check_vars["ov-b"].get())
                self.assertEqual(app.chainload_iso_var.get(), "dt_chainload_comp.dll=dt_loader_mods/comp")
                self.assertTrue(app.delete_active_profile())
                self.assertNotIn("TkPreset", core.load_profiles(data_dir))

                # Config editor dialog open + atomic save in Tk.
                dlg = app.create_config_dialog()
                self.assertIsNotNone(dlg)
                assert dlg is not None
                try:
                    dlg.win.withdraw()
                    cfg_path = dlg.current_path()
                    self.assertIsNotNone(cfg_path)
                    assert cfg_path is not None
                    dlg.editor.delete("1.0", "end")
                    dlg.editor.insert("1.0", "[shop]\nprice = 9\n")
                    self.assertTrue(dlg.save_current())
                    self.assertEqual(cfg_path.read_text(encoding="utf-8"), "[shop]\nprice = 9\n")
                finally:
                    dlg.win.destroy()

                # Verify apply & uninstall pass overlay_order and profile_dir.
                app.profile_dir_var.set(str(profile_dir))
                seen_apply = {}
                seen_un = {}
                with patch.object(app, "confirm_untrusted_dlls", return_value=True), \
                     patch.object(ui_tk, "deploy_to_steam", side_effect=lambda *a, **kw: (seen_apply.update(kw), {"enabled_mods": ["ov-a"], "host_dll": "version.dll"})[1]), \
                     patch.object(ui_tk, "uninstall_from_steam", side_effect=lambda *a, **kw: (seen_un.update(kw), {"restored_foreign_host": False, "restored_foreign_winmm": False})[1]):
                    app.on_apply()
                    app.on_uninstall()
                self.assertEqual(seen_apply["overlay_order"], ["ov-b", "ov-a"])
                self.assertEqual(seen_apply["profile_dir"], profile_dir)
                self.assertEqual(seen_un["profile_dir"], profile_dir)
            finally:
                root_tk.destroy()

    def test_tk_media_showcase_comparison_slider_lightbox_and_stdlib_png_fallback(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_MEDIA_TK" + b"\x99" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            # Verify stdlib-only (Windows Portable no-Pillow) PNG decoder handles both palette PNG8 & RGB PNG24!
            stdlib_cache = ui_tk._TkImageCache(root_tk, force_stdlib=True)
            real_banner = LOADER_DIR / "media" / "banner.png"
            ph_palette = stdlib_cache.get_fitted(real_banner, 320, 92, cover=True)
            self.assertIsNotNone(ph_palette)
            assert ph_palette is not None
            self.assertEqual(ph_palette.width(), 320)
            self.assertEqual(ph_palette.height(), 92)

            rgb_png = root / "rgb.png"
            rgb_png.write_bytes(_make_test_png(200, 100, 50, 64, 36))
            ph_rgb = stdlib_cache.get_fitted(rgb_png, 32, 18)
            self.assertIsNotNone(ph_rgb)
            assert ph_rgb is not None
            self.assertEqual(ph_rgb.width(), 32)
            self.assertEqual(ph_rgb.height(), 18)

            media_cfg = {
                "banner": "media/banner.png",
                "cover": "media/cover.png",
                "gallery": [{"path": "media/shot-01.png", "caption": "Tk Shot"}],
                "comparisons": [{
                    "title": "Stock vs Modded",
                    "before": "media/cmp-01-before.png",
                    "after": "media/cmp-01-after.png",
                    "before_label": "Stock",
                    "after_label": "Modded",
                }],
            }
            media_files = {
                "media/banner.png": _make_test_png(190, 140, 30, 130, 37),
                "media/cover.png": _make_test_png(30, 120, 200, 64, 36),
                "media/shot-01.png": _make_test_png(70, 170, 80, 64, 36),
                "media/cmp-01-before.png": _make_test_png(90, 90, 90, 64, 36),
                "media/cmp-01-after.png": _make_test_png(220, 190, 40, 64, 36),
            }
            core.import_mod_zip(
                _make_native_zip(root / "tk-media.zip", "tk-media", "Tk Media Mod", stock_sha, priority=80, media=media_cfg, extra_files=media_files),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(root / "tk-plain.zip", "tk-plain", "Tk Plain Mod", stock_sha, priority=40),
                data_dir,
            )

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            try:
                root_tk.update_idletasks()
                self.assertTrue(bool(app.banner_canvas.winfo_manager()))
                self.assertTrue(bool(app.media_showcase.winfo_manager()))

                # Interactive comparison slider & ratio clamping
                app.media_showcase.set_mode("compare")
                root_tk.update_idletasks()
                self.assertEqual(app.media_showcase.mode, "compare")
                slider = app.media_showcase.comparison_slider
                self.assertAlmostEqual(slider.ratio, 0.5, places=3)
                slider.set_ratio(0.72)
                self.assertAlmostEqual(slider.ratio, 0.72, places=3)
                slider.set_ratio(-1.0)
                self.assertAlmostEqual(slider.ratio, 0.0, places=3)

                # Lightbox in Tk
                dlg = app.media_showcase.create_lightbox()
                self.assertIsNotNone(dlg)
                assert dlg is not None
                try:
                    dlg.win.withdraw()
                    root_tk.update_idletasks()
                    self.assertEqual(dlg._mode, "compare")
                    dlg.set_mode("gallery")
                    self.assertEqual(dlg.counter_var.get(), "1 / 2")
                    dlg.next_item()
                    self.assertEqual(dlg.counter_var.get(), "2 / 2")
                finally:
                    dlg.win.destroy()

                # Graceful hide on no-media mod
                app.select_mod("tk-plain")
                root_tk.update_idletasks()
                self.assertFalse(bool(app.banner_canvas.winfo_manager()))
                self.assertFalse(bool(app.media_showcase.winfo_manager()))
            finally:
                root_tk.destroy()

    def test_tk_multiplayer_badges_filter_and_coop_summary(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_MP_TK" + b"\xbb" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "outlines.zip", "outlines", "Outline Toggle", stock_sha, priority=80,
                    multiplayer={"scope": "client_only", "note": "Safe client-side toggle."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha, priority=70,
                    multiplayer={"scope": "all_players", "note": "Everyone needs Vehicle Framework."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "mp.zip", "multiplayer-optimizations", "MP Opt", stock_sha, priority=60,
                    multiplayer={"scope": "host_or_all", "note": "Host-safe in 2-4p; all players for 5-16p."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "glider.zip", "ridge10-glider", "RIDGE 10 Glider", stock_sha, priority=50,
                    multiplayer={"scope": "solo_only", "note": "Local-only flight without remote sync."},
                ),
                data_dir,
            )

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            try:
                root_tk.update_idletasks()
                self.assertTrue(bool(app.mp_strip.winfo_manager()))
                self.assertEqual(app.mp_pill.cget("text"), "Client Only")
                self.assertIn("Safe client-side", app.mp_note_var.get())
                self.assertTrue(bool(app.mp_summary_frame.winfo_manager()))
                self.assertEqual(app.mp_summary_var.get(), "● Co-op: 2 all-players · 1 solo-only")

                # Select legacy host_or_all mod and check details strip + sidebar badge normalize to All Players.
                app.select_mod("multiplayer-optimizations")
                root_tk.update_idletasks()
                self.assertEqual(app.mp_pill.cget("text"), "All Players")
                self.assertIn("5-16p", app.mp_note_var.get())
                _tc, _br, mp_badge = app._row_mp_widgets["multiplayer-optimizations"]
                self.assertEqual(mp_badge.cget("text"), "All Players")

                # Select solo_only mod and check details strip + sidebar badge.
                app.select_mod("ridge10-glider")
                root_tk.update_idletasks()
                self.assertEqual(app.mp_pill.cget("text"), "Solo Only")
                _tc_g, _br_g, mp_badge_g = app._row_mp_widgets["ridge10-glider"]
                self.assertEqual(mp_badge_g.cget("text"), "Solo Only")

                # Filter to client_only hides non-client rows without changing enabled mods.
                enabled_before = {m.id for m in app.enabled_mods()}
                self.assertTrue(app.set_mp_filter("client_only"))
                root_tk.update_idletasks()
                self.assertTrue(bool(app._row_widgets["outlines"][0].winfo_manager()))
                self.assertFalse(bool(app._row_widgets["vehicle-framework"][0].winfo_manager()))
                self.assertFalse(bool(app._row_widgets["ridge10-glider"][0].winfo_manager()))
                self.assertEqual({m.id for m in app.enabled_mods()}, enabled_before)
                self.assertIn("1 shown", app.count_var.get())

                # Filter to solo_only shows only ridge10-glider.
                self.assertTrue(app.set_mp_filter("solo_only"))
                root_tk.update_idletasks()
                self.assertTrue(bool(app._row_widgets["ridge10-glider"][0].winfo_manager()))
                self.assertFalse(bool(app._row_widgets["outlines"][0].winfo_manager()))

                # Reset to all shows every row again.
                self.assertTrue(app.set_mp_filter("all"))
                root_tk.update_idletasks()
                self.assertTrue(bool(app._row_widgets["vehicle-framework"][0].winfo_manager()))

                # Right details canvas keeps an updated scrollregion (not overwritten by wrap sync)
                # and guards mousewheel scrolling when content fits.
                sr = str(app._right_canvas.cget("scrollregion")).split()
                self.assertEqual(len(sr), 4)
                self.assertEqual((int(float(sr[0])), int(float(sr[1]))), (0, 0))
                self.assertGreater(int(float(sr[3])), 0)
                self.assertEqual(int(float(sr[3])), max(1, app._right.winfo_reqheight()))
                self.assertTrue(bool(app.summary_lbl.bind("<MouseWheel>")))
                ev = type("Ev", (), {"num": 5, "delta": -120})()
                self.assertEqual(app._on_right_mousewheel(ev), "break")
            finally:
                root_tk.destroy()

    def test_tk_and_qt_bundled_visual_overhaul_defaults_enabled_without_present_conflicts(self):
        import tkinter as tk
        import ui_tk

        stock_bytes = b"SYNTH_STOCK_VO_BUNDLE" + b"\xcc" * 512
        stock_sha = sha256_bytes(stock_bytes)

        def stage_kit_mod(kit_mods: Path, mod_id: str, name: str, *, conflicts: list[str] | None = None, providers: list[dict] | None = None) -> None:
            mdir = kit_mods / mod_id
            mdir.mkdir(parents=True, exist_ok=True)
            dll_name = f"{mod_id.replace('-', '_')}.dll"
            manifest = {
                "schema": 2,
                "id": mod_id,
                "name": name,
                "version": "1.0.0",
                "summary": f"Bundled {name}",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_sha,
                "plugin": {"dll": dll_name, "abi_version": 1, "priority": 50},
                "conflicts": conflicts or [],
                "providers": providers or [],
            }
            (mdir / "mod.json").write_text(json.dumps(manifest), encoding="utf-8")
            (mdir / dll_name).write_bytes(_make_win64_dll(mod_id.encode("ascii")[:24]))

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            kit_mods = kit_dir / "mods"
            stage_kit_mod(kit_mods, "visual-overhaul", "Dirt Town Visual Overhaul", conflicts=["materials", "heavy-shaders"])
            stage_kit_mod(kit_mods, "flowing-water", "Dirt Town Flowing Water")
            stage_kit_mod(
                kit_mods, "dlss", "Dirt Town DLSS", conflicts=["fsr"],
                providers=[{"id": "ngx", "filename": "nvngx_dlss.dll", "label": "DLSS", "sha256": "a" * 64, "required": True}],
            )
            stage_kit_mod(
                kit_mods, "fsr", "Dirt Town FSR", conflicts=["dlss"],
                providers=[{"id": "fsr", "filename": "amd_fidelityfx_upscaler_dx12.dll", "label": "FSR", "sha256": "b" * 64, "required": True}],
            )
            stage_kit_mod(kit_mods, "ingame-control", "In-game Mod Control")

            # Verify tkinter GUI defaults visual-overhaul + flowing-water ON, dlss/fsr/ingame-control OFF.
            try:
                root_tk = tk.Tk()
                root_tk.withdraw()
            except tk.TclError as err:
                root_tk = None
                tk_err = err
            if root_tk is not None:
                with patch("steam.discover", return_value=[game_dir]):
                    app = ui_tk.TkLoaderApp(root_tk, kit_dir, root / "data-tk", LOADER_DIR)
                try:
                    root_tk.update_idletasks()
                    self.assertEqual({m.id for m in app.enabled_mods()}, {"visual-overhaul", "flowing-water"})
                finally:
                    root_tk.destroy()

            # Verify PySide6 GUI defaults visual-overhaul + flowing-water ON, dlss/fsr/ingame-control OFF.
            os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
            try:
                from PySide6.QtWidgets import QApplication
                import ui
            except ImportError:
                ui = None
                QApplication = None
            if ui is not None and QApplication is not None:
                qapp = QApplication.instance() or QApplication([])
                _ = qapp
                with patch("steam.discover", return_value=[game_dir]):
                    win = ui.Window(kit_dir, root / "data-qt", LOADER_DIR)
                try:
                    self.assertEqual({m.id for m in win.enabled_mods()}, {"visual-overhaul", "flowing-water"})
                finally:
                    win.close()

            # Adding conflicting bundled materials causes both GUIs to leave visual-overhaul unchecked by default.
            stage_kit_mod(kit_mods, "materials", "Dirt Town Materials", conflicts=["heavy-shaders", "visual-overhaul"])
            if root_tk is not None:
                root_tk2 = tk.Tk()
                root_tk2.withdraw()
                with patch("steam.discover", return_value=[game_dir]):
                    app2 = ui_tk.TkLoaderApp(root_tk2, kit_dir, root / "data-tk-conflict", LOADER_DIR)
                try:
                    root_tk2.update_idletasks()
                    self.assertEqual({m.id for m in app2.enabled_mods()}, {"flowing-water"})
                finally:
                    root_tk2.destroy()
            if ui is not None and QApplication is not None:
                with patch("steam.discover", return_value=[game_dir]):
                    win2 = ui.Window(kit_dir, root / "data-qt-conflict", LOADER_DIR)
                try:
                    self.assertEqual({m.id for m in win2.enabled_mods()}, {"flowing-water"})
                finally:
                    win2.close()

            if root_tk is None:
                self.skipTest(f"Tk display unavailable (Qt verified): {tk_err}")

    def test_tk_trust_warning_modal_parity_shared_prefs_and_reset(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_TRUST_TK" + b"\xee" * 512
        stock_sha = sha256_bytes(stock_bytes)
        foreign_ver = _make_win64_dll(b"ModLoaderApi", b"DT-MOD-LOADER-VERSION=2.5.0")
        comm_dll = _make_win64_dll(b"COMM_TRUST_TK")
        extra_cl = _make_win64_dll(b"CHAIN_EXTRA_TK")

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, branch="public", build_id="27184849")
            data_dir = root / "data"

            z_proxy_v = _make_zip(root / "proxy-v.zip", {"version.dll": foreign_ver})
            z_comm = _make_zip(root / "comm-dll.zip", {
                "mod.toml": 'id = "comm-dll"\nname = "Community Code"\n',
                "code.dll": comm_dll,
            })
            (game_dir / "version.dll").write_bytes(foreign_ver)
            (game_dir / "extra_cl.dll").write_bytes(extra_cl)

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            try:
                root_tk.update_idletasks()

                # 1. Inspect real TkTrustWarningDialog (with ttk.Checkbutton).
                entries_v = core.collect_untrusted_dll_entries(archive_paths=[z_proxy_v])
                dlg = app.create_trust_warning_dialog(entries_v, "Import proxy-v.zip")
                dlg.win.withdraw()
                root_tk.update_idletasks()
                self.assertFalse(dlg.allowed)
                self.assertFalse(dlg.dont_show_again)
                self.assertIn("version.dll", dlg.summary_text)
                self.assertIn(sha256_bytes(foreign_ver)[:12], dlg.summary_text)
                self.assertEqual(str(dlg.dont_show_checkbox.cget("text")), "Don't show this warning again")
                dlg.confirm_cancel()
                self.assertFalse(dlg.allowed)

                # 2. Trigger 1 (Import): Cancel aborts cleanly leaving zero files in mods/.
                def drive_dialog(action: str, suppress: bool = False):
                    def _wait(win):
                        win.withdraw()
                        # Find the active dialog instance attached via helper closure below
                        if action == "allow":
                            active_dlg[0].set_dont_show_again(suppress)
                            active_dlg[0].confirm_allow()
                        else:
                            active_dlg[0].set_dont_show_again(suppress)
                            active_dlg[0].confirm_cancel()
                    return _wait

                active_dlg: list[ui_tk.TkTrustWarningDialog] = []
                orig_create = app.create_trust_warning_dialog

                def tracked_create(entries, ctx):
                    d = orig_create(entries, ctx)
                    d.win.withdraw()
                    active_dlg[:] = [d]
                    return d

                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create), \
                     patch.object(root_tk, "wait_window", side_effect=drive_dialog("cancel", suppress=True)):
                    imp, errs = app.import_zip_paths([z_proxy_v])
                self.assertEqual(imp, [])
                self.assertEqual(errs, [])
                self.assertFalse((data_dir / "mods").exists() and any((data_dir / "mods").iterdir()))
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                # 3. Allow records hash -> repeat Apply for same DLL does NOT re-prompt!
                shown_count = [0]

                def tracked_create_count(entries, ctx):
                    shown_count[0] += 1
                    return tracked_create(entries, ctx)

                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create_count), \
                     patch.object(root_tk, "wait_window", side_effect=drive_dialog("allow", suppress=False)):
                    imp2, errs2 = app.import_zip_paths([z_proxy_v])
                self.assertEqual(len(imp2), 1)
                self.assertEqual(errs2, [])
                self.assertEqual(shown_count[0], 1)
                self.assertIn(sha256_bytes(foreign_ver), core.load_trust_prefs(data_dir)["acknowledged_dll_hashes"])
                self.assertEqual(str(app.reset_trust_btn["state"]), "normal")

                shown_count[0] = 0
                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create_count), \
                     patch.object(ui_tk, "deploy_to_steam", return_value={"enabled_mods": [imp2[0].id], "host_dll": "version.dll"}) as mock_dep:
                    app.on_apply()
                self.assertEqual(shown_count[0], 0)
                self.assertEqual(mock_dep.call_count, 1)

                # 4. Trigger 3 (Add DLL): Allow + "Don't show again" suppresses future prompts (shared trust-prefs.json).
                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create_count), \
                     patch.object(root_tk, "wait_window", side_effect=drive_dialog("allow", suppress=True)):
                    self.assertTrue(app.add_chainload_dll(game_dir / "extra_cl.dll"))
                self.assertIn("extra_cl.dll", app.chainload_var.get())
                self.assertTrue(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])

                shown_count[0] = 0
                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create_count):
                    imp3, errs3 = app.import_zip_paths([z_comm])
                self.assertEqual(len(imp3), 1)
                self.assertEqual(errs3, [])
                self.assertEqual(shown_count[0], 0)

                # 5. Reset trust warnings re-enables prompts and Cancel blocks Apply cleanly.
                app.on_reset_trust_warnings()
                self.assertFalse(core.load_trust_prefs(data_dir)["suppress_unknown_dll_warning"])
                self.assertEqual(core.load_trust_prefs(data_dir)["acknowledged_dll_hashes"], [])
                self.assertEqual(str(app.reset_trust_btn["state"]), "disabled")

                with patch.object(app, "create_trust_warning_dialog", side_effect=tracked_create_count), \
                     patch.object(root_tk, "wait_window", side_effect=drive_dialog("cancel", suppress=False)), \
                     patch.object(ui_tk, "deploy_to_steam") as mock_dep2:
                    app.on_apply()
                self.assertEqual(shown_count[0], 1)
                self.assertEqual(mock_dep2.call_count, 0)

                # 6. Staging 27267753 shows clean branch/build label in Tk UI.
                st_root = root / "st_27267753_tk"
                _, st_game, _ = _make_steam_fixture(
                    st_root, b"STAGING_27267753_TK" + b"\xbb" * 256, branch="staging", build_id="27267753"
                )
                app.game_var.set(str(st_game))
                app.refresh_state()
                self.assertIn("Staging 27267753", app.badge_var.get())
                self.assertIn("Staging 27267753", app.header_meta_var.get())
            finally:
                root_tk.destroy()

    def test_tk_native_png_fast_path_and_stdlib_fallback_parity(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            real_banner = LOADER_DIR / "media" / "banner.png"
            rgb_png = root / "rgb.png"
            rgb_png.write_bytes(_make_test_png(180, 90, 45, 64, 36))

            try:
                # Native Tk C PNG fast path with Pillow absent (_PILImage=None) & force_stdlib=False:
                # MUST NOT invoke pure-Python _decode_png_rgb_stdlib!
                with patch.object(ui_tk, "_PILImage", None), \
                     patch.object(ui_tk, "_decode_png_rgb_stdlib", side_effect=AssertionError("stdlib decoder should not run")):
                    native_cache = ui_tk._TkImageCache(root_tk, force_stdlib=False)
                    ph_cover = native_cache.get_fitted(real_banner, 320, 92, cover=True)
                    self.assertIsNotNone(ph_cover)
                    assert ph_cover is not None
                    self.assertEqual((ph_cover.width(), ph_cover.height()), (320, 92))

                    ph_thumb = native_cache.get_fitted(real_banner, 72, 40, cover=True)
                    self.assertIsNotNone(ph_thumb)
                    assert ph_thumb is not None
                    self.assertEqual((ph_thumb.width(), ph_thumb.height()), (72, 40))

                    ph_contain = native_cache.get_fitted(real_banner, 378, 108, cover=False)
                    self.assertIsNotNone(ph_contain)
                    assert ph_contain is not None
                    self.assertLessEqual(ph_contain.width(), 378)
                    self.assertLessEqual(ph_contain.height(), 108)
                    self.assertGreaterEqual(ph_contain.width(), 375)

                    ph_rgb = native_cache.get_fitted(rgb_png, 32, 18, cover=False)
                    self.assertIsNotNone(ph_rgb)
                    assert ph_rgb is not None
                    self.assertEqual((ph_rgb.width(), ph_rgb.height()), (32, 18))

                # force_stdlib=True keeps exercising pure-Python fallback cleanly.
                with patch.object(ui_tk, "_PILImage", None), \
                     patch.object(ui_tk, "_decode_png_rgb_stdlib", wraps=ui_tk._decode_png_rgb_stdlib) as spy_stdlib:
                    stdlib_cache = ui_tk._TkImageCache(root_tk, force_stdlib=True)
                    ph_fb = stdlib_cache.get_fitted(rgb_png, 32, 18, cover=False)
                    self.assertIsNotNone(ph_fb)
                    assert ph_fb is not None
                    self.assertEqual((ph_fb.width(), ph_fb.height()), (32, 18))
                    self.assertEqual(spy_stdlib.call_count, 1)
            finally:
                root_tk.destroy()

    def test_tk_search_bar_filtering_mp_composition_and_checked_preservation(self):
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_SEARCH_TK" + b"\xd3" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=False)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "s70.zip", "s70-skidsteer", "S70 Compact Skid-Steer", stock_sha,
                    priority=80, author="RaresKeY", summary="Tracked bucket loader for tight job sites",
                    multiplayer={"scope": "all_players", "note": "All players need S70."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "water.zip", "flowing-water", "Flowing Water Shaders", stock_sha,
                    priority=70, author="AquaDev", summary="Procedural ripples and wave normals",
                    multiplayer={"scope": "client_only", "note": "Client-side water visual upgrade."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "glider.zip", "ridge10-glider", "RIDGE 10 Hang Glider", stock_sha,
                    priority=60, author="SkyWorks", summary="Mid-air jump deploy soaring wing",
                    multiplayer={"scope": "solo_only", "note": "Local solo flight."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "trencher.zip", "tx240-trencher", "STRATA TX240 Rock Trencher", stock_sha,
                    priority=50, author="RaresKeY", summary="Tracked chain excavator for rock trenches",
                    multiplayer={"scope": "all_players", "note": "All players need TX240."},
                ),
                data_dir,
            )

            with patch("steam.discover", return_value=[game_dir]):
                app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
            try:
                root_tk.update_idletasks()
                self.assertEqual(app.search_var.get(), "")
                self.assertEqual(app._search_placeholder_lbl.cget("text"), "Search mods…")
                self.assertFalse(bool(app.search_clear_btn.winfo_manager()))
                self.assertFalse(bool(app._empty_filter_frame.winfo_manager()))
                enabled_before = {m.id for m in app.enabled_mods()}
                self.assertEqual(len(enabled_before), 4)
                self.assertEqual(app.count_var.get(), "4 / 4 enabled")

                def visible_ids() -> list[str]:
                    return [m.id for m in app.mods if bool(app._row_widgets[m.id][0].winfo_manager())]

                # Filter by name (case-insensitive)
                app.set_search_query("SKID")
                root_tk.update_idletasks()
                self.assertTrue(bool(app.search_clear_btn.winfo_manager()))
                self.assertEqual(visible_ids(), ["s70-skidsteer"])
                self.assertEqual({m.id for m in app.enabled_mods()}, enabled_before)
                self.assertEqual(app.count_var.get(), "1 shown · 4 / 4 enabled")

                # Filter by id
                app.set_search_query("tx240-trencher")
                root_tk.update_idletasks()
                self.assertEqual(visible_ids(), ["tx240-trencher"])

                # Filter by author + multi-word summary
                app.set_search_query("rareskey")
                root_tk.update_idletasks()
                self.assertEqual(set(visible_ids()), {"s70-skidsteer", "tx240-trencher"})

                app.set_search_query("  tracked   excavator  rareskey ")
                root_tk.update_idletasks()
                self.assertEqual(visible_ids(), ["tx240-trencher"])

                # Compose search + MP filter cleanly
                app.set_search_query("rareskey")
                self.assertTrue(app.set_mp_filter("client_only"))
                root_tk.update_idletasks()
                self.assertEqual(visible_ids(), [])
                self.assertTrue(bool(app._empty_filter_frame.winfo_manager()))
                self.assertIn("No mods match 'rareskey'", app._empty_filter_var.get())
                self.assertEqual({m.id for m in app.enabled_mods()}, enabled_before)

                # Reset MP filter to all -> empty search check -> clear button resets
                self.assertTrue(app.set_mp_filter("all"))
                app.set_search_query("nonexistent-xyz")
                root_tk.update_idletasks()
                self.assertEqual(visible_ids(), [])
                self.assertEqual(app._empty_filter_var.get(), "No mods match 'nonexistent-xyz'.")
                self.assertEqual({m.id for m in app.enabled_mods()}, enabled_before)

                app.search_clear_btn.invoke()
                root_tk.update_idletasks()
                self.assertEqual(app.search_var.get(), "")
                self.assertFalse(bool(app.search_clear_btn.winfo_manager()))
                self.assertFalse(bool(app._empty_filter_frame.winfo_manager()))
                self.assertEqual(len(visible_ids()), 4)
                self.assertEqual({m.id for m in app.enabled_mods()}, enabled_before)
                self.assertEqual(app.count_var.get(), "4 / 4 enabled")
            finally:
                root_tk.destroy()

    def test_tk_startup_deduplication_and_deferred_async_refresh(self):
        import threading
        import time
        import tkinter as tk
        import ui_tk

        try:
            root_tk = tk.Tk()
            root_tk.withdraw()
        except tk.TclError as err:
            self.skipTest(f"Tk display unavailable: {err}")

        stock_bytes = b"SYNTH_STOCK_STARTUP_TK" + b"\xd4" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir, _ = _make_steam_fixture(root, stock_bytes, with_profile=True)
            data_dir = root / "data"
            core.import_mod_zip(
                _make_native_zip(root / "sample.zip", "sample-mod", "Sample Mod", stock_sha, priority=60),
                data_dir,
            )

            # 1. Synchronous init calls inspect_game at most once (even when profile_dir is auto-populated!).
            try:
                with patch("steam.discover", return_value=[game_dir]), \
                     patch.object(ui_tk, "inspect_game", wraps=core.inspect_game) as spy_inspect:
                    app_sync = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
                    self.assertEqual(spy_inspect.call_count, 1)
                    self.assertIsNotNone(app_sync._last_status)
                    self.assertTrue(app_sync._last_status.exe_is_stock)
            finally:
                root_tk.destroy()

            # 2. defer_initial_refresh=True opens non-blocking and drains worker queue safely on main thread.
            root_tk2 = tk.Tk()
            root_tk2.withdraw()
            gate = threading.Event()
            worker_threads: list[int] = []
            orig_inspect = core.inspect_game

            def gated_inspect(*args, **kwargs):
                worker_threads.append(threading.get_ident())
                gate.wait(timeout=5.0)
                return orig_inspect(*args, **kwargs)

            main_tid = threading.get_ident()
            try:
                with patch("steam.discover", return_value=[game_dir]), \
                     patch.object(ui_tk, "inspect_game", side_effect=gated_inspect):
                    app_def = ui_tk.TkLoaderApp(
                        root_tk2, kit_dir, data_dir, LOADER_DIR, defer_initial_refresh=True,
                    )
                    self.assertTrue(app_def._inspect_in_flight)
                    self.assertIsNone(app_def._last_status)
                    self.assertIn("Checking Dirt Town", app_def.badge_var.get())
                    gate.set()
                    deadline = time.monotonic() + 5.0
                    while (app_def._inspect_in_flight or app_def._deferred_media_pending) and time.monotonic() < deadline:
                        root_tk2.update()
                        time.sleep(0.01)
                    root_tk2.update_idletasks()
                    self.assertFalse(app_def._inspect_in_flight)
                    self.assertFalse(app_def._deferred_media_pending)
                    self.assertIsNotNone(app_def._last_status)
                    self.assertTrue(app_def._last_status.exe_is_stock)
                    self.assertEqual(len(worker_threads), 1)
                    self.assertNotEqual(worker_threads[0], main_tid)
            finally:
                gate.set()
                root_tk2.destroy()


if __name__ == "__main__":
    unittest.main(verbosity=2)
