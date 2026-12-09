"""Offscreen UI tests for PySide6 and tkinter unified Dirt Town Mod Loader flows."""

from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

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


def _make_native_zip(
    dest: Path,
    mod_id: str,
    name: str,
    stock_sha: str,
    *,
    priority: int = 50,
    conflicts: list[str] | None = None,
    requires: list[str] | None = None,
    allow_unknown_build: bool = False,
) -> Path:
    dll_name = f"{mod_id.replace('-', '_')}.dll"
    dll_bytes = _make_win64_dll(mod_id.encode("ascii")[:24])
    manifest = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": "1.0.0",
        "summary": f"Synthetic native mod {name}",
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": stock_sha,
        "allow_unknown_build": allow_unknown_build,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": priority},
        "conflicts": conflicts or [],
        "requires": requires or [],
        "providers": [],
    }
    files = {
        "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
        dll_name: dll_bytes,
    }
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
                win.dropEvent(drop_ev)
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
                win.health_action_buttons["foreign_version_dll"].click()
                self.app.processEvents()
                self.assertIn("community-modloader", [m.id for m in win.mods])
                self.assertIn("community-modloader", [m.id for m in win.enabled_mods()])
                self.assertEqual(win.mods[win.mod_list.currentRow()].id, "community-modloader")
                self.assertFalse(win.health_action_buttons["foreign_version_dll"].isEnabled())

                # 1-click Import winmm.dll.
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
                self.assertTrue(win.save_current_profile("TweakRun"))
                self.assertEqual(win.profile_combo.currentText(), "TweakRun")
                self.assertTrue(win.delete_profile_btn.isEnabled())

                # Uncheck ov-b and clear chainload, then switch back to TweakRun.
                ov_b_row = next(i for i, m in enumerate(win.mods) if m.id == "ov-b")
                win.mod_list.item(ov_b_row).setCheckState(Qt.CheckState.Unchecked)
                win.chainload_edit.setText("")
                self.assertNotIn("ov-b", {m.id for m in win.enabled_mods()})

                self.assertTrue(win.apply_profile_by_name("TweakRun"))
                self.assertIn("ov-b", {m.id for m in win.enabled_mods()})
                self.assertEqual(win.chainload_edit.text(), "extra_chain.dll")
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
                win.profile_edit.setText(str(profile_dir))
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
                captured_deploy = {}
                captured_uninstall = {}

                def fake_deploy(*args, **kwargs):
                    captured_deploy.update(kwargs)
                    return {"enabled_mods": ["asset-overlay", "ov2", "ov1"], "host_dll": "version.dll"}

                def fake_uninstall(*args, **kwargs):
                    captured_uninstall.update(kwargs)
                    return {"restored_foreign_host": False, "restored_foreign_winmm": False}

                import ui
                with patch.object(ui, "deploy_to_steam", side_effect=fake_deploy), \
                     patch.object(ui, "uninstall_from_steam", side_effect=fake_uninstall):
                    win.on_apply()
                    win.on_uninstall()

                self.assertEqual(captured_deploy["overlay_order"], ["ov2", "ov1"])
                self.assertEqual(captured_deploy["profile_dir"], profile_dir)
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


class TestTkUI(unittest.TestCase):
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
                pkg = app.import_foreign_dll("version.dll")
                self.assertIsNotNone(pkg)
                self.assertIn("community-modloader", [m.id for m in app.mods])

                # Multi-ZIP import in Tk (including conflicting dlss/fsr pair).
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
                self.assertEqual(dlss_lbl.cget("fg"), "#6c6463")
                app.select_mod("dlss")
                self.assertFalse(app.mod_check_vars["dlss"].get())
                self.assertIn("Conflict", app.mod_state_pill.cget("text"))
                self.assertIn("Dirt Town DLSS", app.summary_var.get())

                # Select ov-a, verify conflict detection + reorder.
                app.select_mod("ov-a")
                self.assertEqual(app._effective_overlay_order(), ["ov-a", "ov-b"])
                self.assertTrue(app.move_selected_overlay(1))
                self.assertEqual(app._effective_overlay_order(), ["ov-b", "ov-a"])
                self.assertTrue(any(c["resolution"] == "same-key override" for c in app._overlay_conflict_items))

                # Named profile save / load / delete in Tk.
                self.assertTrue(app.save_current_profile("TkPreset"))
                app.mod_check_vars["ov-b"].set(False)
                self.assertTrue(app.apply_profile_by_name("TkPreset"))
                self.assertTrue(app.mod_check_vars["ov-b"].get())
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
                with patch.object(ui_tk, "deploy_to_steam", side_effect=lambda *a, **kw: (seen_apply.update(kw), {"enabled_mods": ["ov-a"], "host_dll": "version.dll"})[1]), \
                     patch.object(ui_tk, "uninstall_from_steam", side_effect=lambda *a, **kw: (seen_un.update(kw), {"restored_foreign_host": False, "restored_foreign_winmm": False})[1]):
                    app.on_apply()
                    app.on_uninstall()
                self.assertEqual(seen_apply["overlay_order"], ["ov-b", "ov-a"])
                self.assertEqual(seen_apply["profile_dir"], profile_dir)
                self.assertEqual(seen_un["profile_dir"], profile_dir)
            finally:
                root_tk.destroy()


if __name__ == "__main__":
    unittest.main(verbosity=2)
