"""Offscreen PySide6 UI tests for Dirt Town modpack/preset export, sharing, and trust-preview import."""

from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
from verify import sha256_bytes  # noqa: E402


def _make_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(max(0x240, 0x1E0 + len(tag)))
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x180:0x180 + len(tag)] = tag
    return bytes(buf)


def _make_native_zip(
    dest: Path,
    mod_id: str,
    name: str,
    stock_sha: str,
    *,
    version: str = "1.0.0",
    priority: int = 50,
    requires: list[str] | None = None,
    providers: list[dict] | None = None,
    multiplayer: dict | str | None = None,
) -> Path:
    dll_name = f"{mod_id.replace('-', '_')}.dll"
    dll_bytes = _make_win64_dll(mod_id.encode("ascii")[:24])
    manifest: dict = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": version,
        "summary": f"Synthetic native mod {name}",
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": stock_sha,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": priority},
        "conflicts": [],
        "requires": requires or [],
        "providers": providers or [],
    }
    if multiplayer is not None:
        manifest["multiplayer"] = multiplayer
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


def _make_steam_fixture(root: Path, exe_bytes: bytes) -> tuple[Path, Path]:
    steamapps = root / "steamapps"
    game_dir = steamapps / "common" / "Dirt Town"
    game_dir.mkdir(parents=True)
    (game_dir / "dirttown.exe").write_bytes(exe_bytes)
    (steamapps / "appmanifest_5275590.acf").write_text(
        '"AppState"\n{\n  "appid" "5275590"\n  "installdir" "Dirt Town"\n  "buildid" "27184849"\n}\n',
        encoding="utf-8",
    )
    kit_dir = root / "kit"
    (kit_dir / "runtime").mkdir(parents=True)
    (kit_dir / "runtime" / "version.dll").write_bytes(_make_win64_dll(b"DT_HOST_V1"))
    return kit_dir, game_dir


def _make_synthetic_inspection(*, with_dll: bool = True, with_configs: bool = True, mode: str = "bundled"):
    """Build a PackInspection-compatible payload covering all 4 per-mod statuses."""
    mods = (
        SimpleNamespace(
            entry=SimpleNamespace(
                id="vehicle-framework",
                name="Vehicle Framework",
                version="1.4.0",
                kind="plugin",
                multiplayer_scope="all_players",
                multiplayer_note="Host and all players need Vehicle Framework.",
                content_sha256="a" * 64,
                bundled=(mode == "bundled"),
                contains_dll=with_dll,
                source_hint="",
                needs_provider=False,
            ),
            status="new_bundled",
            local_version="",
            local_sha256="",
            local_from_kit=False,
            overwrite_risk="none",
            contains_dll=with_dll,
            bundled_bytes=262144 if mode == "bundled" else 0,
        ),
        SimpleNamespace(
            entry=SimpleNamespace(
                id="outlines",
                name="Outline Toggle",
                version="1.0.0",
                kind="plugin",
                multiplayer_scope="client_only",
                multiplayer_note="Client-side shader toggle only.",
                content_sha256="b" * 64,
                bundled=False,
                contains_dll=False,
                source_hint="",
                needs_provider=False,
            ),
            status="exact_match",
            local_version="1.0.0",
            local_sha256="b" * 64,
            local_from_kit=True,
            overwrite_risk="none",
            contains_dll=False,
            bundled_bytes=0,
        ),
        SimpleNamespace(
            entry=SimpleNamespace(
                id="cat-mini",
                name="Mini Excavator",
                version="2.1.0",
                kind="official",
                multiplayer_scope="all_players",
                multiplayer_note="Official 0.2.0 mod hash must match all peers.",
                content_sha256="c" * 64,
                bundled=(mode == "bundled"),
                contains_dll=False,
                source_hint="",
                needs_provider=False,
            ),
            status="version_mismatch",
            local_version="2.0.0",
            local_sha256="d" * 64,
            local_from_kit=False,
            overwrite_risk="different_version" if mode == "bundled" else "none",
            contains_dll=False,
            bundled_bytes=12000 if mode == "bundled" else 0,
        ),
        SimpleNamespace(
            entry=SimpleNamespace(
                id="ridge10-glider",
                name="RIDGE 10 Hang Glider",
                version="1.2.0",
                kind="plugin",
                multiplayer_scope="solo_only",
                multiplayer_note="Unsynced in co-op.",
                content_sha256="e" * 64,
                bundled=False,
                contains_dll=False,
                source_hint="https://example.invalid/ridge10",
                needs_provider=False,
            ),
            status="missing",
            local_version="",
            local_sha256="",
            local_from_kit=False,
            overwrite_risk="none",
            contains_dll=False,
            bundled_bytes=0,
        ),
    )
    configs = (SimpleNamespace(relpath="dt_vehicle_opt.toml"),) if with_configs else ()
    return SimpleNamespace(
        source_kind="pack_zip" if mode == "bundled" else "preset_json",
        source_label="friday-coop.dtpack.zip" if mode == "bundled" else "friday-coop.dtpreset.json",
        mode=mode,
        name="Friday Coop",
        description="4-player vehicle co-op pack",
        author="HostPlayer",
        created_utc="2026-12-10T04:00:00Z",
        loader_version="0.6.1",
        game_build="27184849",
        steam_branch="public",
        scope_filter="all",
        overlay_order=(),
        chainload_dlls=(),
        mods=mods,
        configs=configs,
        dll_mod_ids=("vehicle-framework",) if with_dll else (),
        solo_only_ids=("ridge10-glider",),
        provider_mod_ids=(),
        warnings=("Game build verified for 27184849.",),
        manifest={},
    )


class TestPackUIQt(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            raise unittest.SkipTest("PySide6 not installed")
        cls.app = QApplication.instance() or QApplication([])

    def _new_window(self, kit_dir: Path, data_dir: Path, game_dir: Path | None = None, initial_paths=None):
        import ui

        with patch("steam.discover", return_value=[game_dir] if game_dir else []):
            return ui.Window(kit_dir, data_dir, LOADER_DIR, initial_paths=initial_paths)

    def _dispose(self, widget) -> None:
        from PySide6.QtCore import QEvent

        widget.close()
        widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_drag_and_drop_accepts_zip_and_preset_json_and_routes_packs_to_preview(self):
        from PySide6.QtCore import QMimeData, QPointF, Qt, QUrl
        from PySide6.QtGui import QDragEnterEvent, QDropEvent

        stock_bytes = b"SYNTH_STOCK_PACK_DND" + b"\x11" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            pack_zip = root / "crew.dtpack.zip"
            preset_json = root / "crew.dtpreset.json"
            other_txt = root / "readme.txt"
            other_txt.write_text("ignore me", encoding="utf-8")

            import packs

            src_data = root / "src_data"
            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip",
                    "vehicle-framework",
                    "Vehicle Framework",
                    stock_sha,
                    priority=80,
                    multiplayer={"scope": "all_players", "note": "All players."},
                ),
                src_data,
            )
            src_mods = core.discover_mods(kit_dir, src_data)
            packs.export_pack_zip(pack_zip, "Crew", src_mods, ["vehicle-framework"], kit_dir=kit_dir, data_dir=src_data)
            packs.export_preset_json(preset_json, "Crew", src_mods, ["vehicle-framework"], kit_dir=kit_dir, data_dir=src_data)

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                def fire_drag_enter(path: Path) -> bool:
                    mime = QMimeData()
                    mime.setUrls([QUrl.fromLocalFile(str(path))])
                    ev = QDragEnterEvent(
                        QPointF(20, 20),
                        Qt.DropAction.CopyAction,
                        mime,
                        Qt.MouseButton.LeftButton,
                        Qt.KeyboardModifier.NoModifier,
                    )
                    win.dragEnterEvent(ev)
                    return ev.isAccepted()

                self.assertTrue(fire_drag_enter(pack_zip))
                self.assertTrue(fire_drag_enter(preset_json))
                self.assertFalse(fire_drag_enter(other_txt))

                opened: list[Path] = []
                with patch.object(win, "open_pack_import", side_effect=lambda p: opened.append(Path(p))):
                    mime = QMimeData()
                    mime.setUrls([QUrl.fromLocalFile(str(pack_zip)), QUrl.fromLocalFile(str(preset_json))])
                    drop_ev = QDropEvent(
                        QPointF(24, 24),
                        Qt.DropAction.CopyAction,
                        mime,
                        Qt.MouseButton.LeftButton,
                        Qt.KeyboardModifier.NoModifier,
                    )
                    win.dropEvent(drop_ev)
                    self.assertTrue(drop_ev.isAccepted())

                self.assertEqual(opened, [pack_zip, preset_json])
            finally:
                self._dispose(win)

    def test_pack_import_preview_dialog_dll_trust_banner_and_all_statuses(self):
        import ui_pack_qt

        insp = _make_synthetic_inspection(with_dll=True, with_configs=True, mode="bundled")
        dlg = ui_pack_qt.PackImportPreviewDialog(insp, existing_profiles={"ExistingProfile"})
        try:
            dlg.show()
            self.app.processEvents()

            # Prominent amber DLL trust warning banner
            self.assertTrue(dlg.dll_warning_banner.isVisible())
            self.assertEqual(dlg.dll_warning_banner.property("bannerSeverity"), "warn")
            self.assertIn("1", dlg.dll_warning_title_lbl.text())
            self.assertIn("vehicle-framework", dlg.dll_warning_detail_lbl.text())
            self.assertIn("trust", dlg.dll_warning_detail_lbl.text().lower())

            # All 4 statuses rendered with accurate badge text
            self.assertEqual(dlg.mod_rows["outlines"].status_badge.text(), "Exact Match")
            self.assertEqual(dlg.mod_rows["vehicle-framework"].status_badge.text(), "Bundled (New)")
            self.assertEqual(dlg.mod_rows["cat-mini"].status_badge.text(), "Version/Hash Diff")
            self.assertEqual(dlg.mod_rows["ridge10-glider"].status_badge.text(), "Missing")

            # Explicit [DLL] badge only on DLL-bearing mod
            self.assertTrue(dlg.mod_rows["vehicle-framework"].dll_badge.isVisible())
            self.assertEqual(dlg.mod_rows["vehicle-framework"].dll_badge.text(), "[DLL]")
            self.assertFalse(dlg.mod_rows["cat-mini"].dll_badge.isVisible())

            # Canonical MP tags
            self.assertEqual(dlg.mod_rows["vehicle-framework"].mp_badge.text(), "All Players")
            self.assertEqual(dlg.mod_rows["outlines"].mp_badge.text(), "Client Only")
            self.assertEqual(dlg.mod_rows["ridge10-glider"].mp_badge.text(), "Solo Only")

            # Available mods pre-checked; missing mod unchecked & disabled
            self.assertTrue(dlg.mod_checkboxes["vehicle-framework"].isChecked())
            self.assertTrue(dlg.mod_checkboxes["outlines"].isChecked())
            self.assertTrue(dlg.mod_checkboxes["cat-mini"].isChecked())
            self.assertFalse(dlg.mod_checkboxes["ridge10-glider"].isChecked())
            self.assertFalse(dlg.mod_checkboxes["ridge10-glider"].isEnabled())

            # Options defaults & programmatic helper
            self.assertEqual(dlg.profile_name_edit.text(), "Friday Coop")
            self.assertTrue(dlg.include_client_only_cb.isChecked())
            self.assertFalse(dlg.overwrite_existing_cb.isChecked())
            self.assertFalse(dlg.import_configs_cb.isChecked())
            self.assertTrue(dlg.import_configs_cb.isEnabled())
            self.assertEqual(dlg.import_btn.text(), "Import Pack && Create Profile")

            opts_default = dlg.import_options()
            self.assertEqual(opts_default["profile_name"], "Friday Coop")
            self.assertTrue(opts_default["include_client_only"])
            self.assertFalse(opts_default["overwrite_existing"])
            self.assertFalse(opts_default["import_configs"])
            self.assertEqual(set(opts_default["selected_mod_ids"]), {"vehicle-framework", "outlines", "cat-mini"})

            # Unchecking include_client_only excludes pack client_only mods cleanly
            dlg.include_client_only_cb.setChecked(False)
            self.app.processEvents()
            opts_no_client = dlg.import_options()
            self.assertFalse(opts_no_client["include_client_only"])
            self.assertNotIn("outlines", opts_no_client["selected_mod_ids"])
            self.assertIn("vehicle-framework", opts_no_client["selected_mod_ids"])
        finally:
            self._dispose(dlg)

        insp.untrusted_dll_mod_ids = ()
        verified = ui_pack_qt.PackImportPreviewDialog(insp)
        try:
            verified.show()
            self.app.processEvents()
            self.assertTrue(verified.mod_rows["vehicle-framework"].dll_badge.isVisible())
            self.assertFalse(verified.dll_warning_banner.isVisible())
        finally:
            self._dispose(verified)

        # Preset with no DLLs and no configs hides trust banner, disables config checkbox, uses Preset button text
        insp_preset = _make_synthetic_inspection(with_dll=False, with_configs=False, mode="preset")
        dlg2 = ui_pack_qt.PackImportPreviewDialog(insp_preset)
        try:
            dlg2.show()
            self.app.processEvents()
            self.assertFalse(dlg2.dll_warning_banner.isVisible())
            self.assertFalse(dlg2.import_configs_cb.isEnabled())
            self.assertEqual(dlg2.import_btn.text(), "Apply Preset Profile")
        finally:
            self._dispose(dlg2)

    def test_pack_export_dialog_coop_filter_omit_media_and_share_code(self):
        from PySide6.QtWidgets import QApplication
        import ui_pack_qt

        stock_bytes = b"SYNTH_STOCK_EXPORT_DLG" + b"\x22" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip",
                    "vehicle-framework",
                    "Vehicle Framework",
                    stock_sha,
                    priority=80,
                    multiplayer={"scope": "all_players", "note": "All players required."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "buggy.zip",
                    "baja-buggy",
                    "Baja Buggy",
                    stock_sha,
                    priority=70,
                    requires=["vehicle-framework"],
                    multiplayer={"scope": "all_players", "note": "All players required."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "outlines.zip",
                    "outlines",
                    "Outline Toggle",
                    stock_sha,
                    priority=60,
                    multiplayer={"scope": "client_only", "note": "Client only."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "glider.zip",
                    "ridge10-glider",
                    "RIDGE 10 Hang Glider",
                    stock_sha,
                    priority=50,
                    multiplayer={"scope": "unsynced", "note": "Solo only."},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "dlss.zip",
                    "dlss",
                    "Dirt Town DLSS",
                    stock_sha,
                    priority=40,
                    providers=[
                        {
                            "id": "ngx",
                            "filename": "nvngx_dlss.dll",
                            "label": "NVIDIA DLSS",
                            "sha256": "a" * 64,
                            "required": True,
                        }
                    ],
                    multiplayer={"scope": "client_only", "note": "Client only."},
                ),
                data_dir,
            )

            mods = core.discover_mods(kit_dir, data_dir)
            all_ids = [m.id for m in mods]

            dlg = ui_pack_qt.PackExportDialog(
                mods,
                all_ids,
                default_name="Squad Night",
                kit_dir=kit_dir,
                data_dir=data_dir,
                game_dir=game_dir,
                game_build="27184849",
                steam_branch="public",
            )
            try:
                dlg.show()
                self.app.processEvents()

                # Co-op filter defaults ON because all_players mods are enabled
                self.assertTrue(dlg.coop_only_cb.isChecked())
                self.assertTrue(dlg.omit_media_cb.isChecked())
                self.assertTrue(dlg.omit_media_cb.isVisible())
                self.assertTrue(dlg.omit_media_cb.isEnabled())
                self.assertFalse(dlg.include_configs_cb.isChecked())

                opts_coop = dlg.export_options()
                self.assertEqual(set(opts_coop["included_mod_ids"]), {"vehicle-framework", "baja-buggy"})
                self.assertEqual(set(opts_coop["skipped_mod_ids"]), {"outlines", "ridge10-glider", "dlss"})
                self.assertIn("2 included", dlg.coop_preview_lbl.text())

                # Unchecking coop_only includes all enabled mods and reveals solo-only & vendor-DLL warnings
                dlg.coop_only_cb.setChecked(False)
                self.app.processEvents()
                opts_all = dlg.export_options()
                self.assertEqual(set(opts_all["included_mod_ids"]), set(all_ids))
                self.assertTrue(dlg.warning_lbl.isVisible())
                self.assertIn("ridge10-glider", dlg.warning_lbl.text())
                self.assertIn("dlss", dlg.warning_lbl.text())

                # Switching to Preset mode hides/disables omit_media
                dlg.set_mode("preset")
                self.app.processEvents()
                self.assertEqual(dlg.current_mode(), "preset")
                self.assertFalse(dlg.omit_media_cb.isEnabled())
                self.assertFalse(dlg.omit_media_cb.isVisible())
                self.assertEqual(dlg.export_btn.text(), "Export…")

                # Switching to Share Code mode shows code box and generates + copies DTPACK1:...
                dlg.set_mode("share_code")
                self.app.processEvents()
                self.assertEqual(dlg.current_mode(), "share_code")
                self.assertEqual(dlg.export_btn.text(), "Copy Share Code")
                self.assertTrue(dlg.share_code_box.isVisible())

                res = dlg.generate_share_code()
                self.assertIsNotNone(res)
                code_text = dlg.share_code_text()
                self.assertTrue(code_text.startswith(ui_pack_qt.SHARE_CODE_PREFIX))
                self.assertTrue(ui_pack_qt.is_share_code(code_text))
                cb = QApplication.clipboard()
                if cb is not None:
                    self.assertEqual(cb.text(), code_text)
            finally:
                self._dispose(dlg)

            # When enabled mods have NO all_players mods, coop_only defaults OFF
            dlg_client = ui_pack_qt.PackExportDialog(mods, ["outlines"], default_name="Visuals Only")
            try:
                self.assertFalse(dlg_client.coop_only_cb.isChecked())
                self.assertEqual(dlg_client.included_mod_ids(), ["outlines"])
            finally:
                self._dispose(dlg_client)

    def test_share_code_input_dialog_validates_prefix(self):
        import ui_pack_qt

        dlg = ui_pack_qt.ShareCodeInputDialog()
        try:
            self.assertFalse(dlg.preview_btn.isEnabled())
            dlg.code_edit.setPlainText("not-a-share-code")
            self.assertFalse(dlg.preview_btn.isEnabled())
            self.assertFalse(dlg.is_valid())

            sample_code = f"{ui_pack_qt.SHARE_CODE_PREFIX}eJwDAAAAAAE="
            with patch.object(ui_pack_qt, "is_share_code", side_effect=lambda s: s.startswith("DTPACK1:") and "\n" not in s and len(s) > 10):
                dlg.code_edit.setPlainText(f"  {sample_code[:12]}\n{sample_code[12:]}  ")
                self.assertTrue(dlg.is_valid())
                self.assertTrue(dlg.preview_btn.isEnabled())
                self.assertEqual(dlg.share_code(), sample_code)
        finally:
            self._dispose(dlg)

    def test_share_menu_and_initial_paths_startup_hook(self):
        stock_bytes = b"SYNTH_STOCK_SHARE_MENU" + b"\x33" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"
            preset = root / "startup.dtpreset.json"
            preset.write_text(json.dumps({"schema": 1, "name": "Startup", "mods": []}), encoding="utf-8")

            import ui

            routed: list[list[Path]] = []
            with patch.object(ui.Window, "import_zip_paths", side_effect=lambda paths, **kw: (routed.append(list(paths)), ([], []))[1]):
                win = self._new_window(kit_dir, data_dir, game_dir, initial_paths=[preset])
                try:
                    self.app.processEvents()
                    self.assertTrue(hasattr(win, "share_pack_btn"))
                    action_texts = [a.text() for a in win.share_pack_menu.actions() if not a.isSeparator()]
                    self.assertEqual(
                        action_texts,
                        [
                            "Export Modpack / Preset…",
                            "Copy Share Code",
                            "Import Pack / Preset File…",
                            "Paste Share Code…",
                        ],
                    )
                    self.assertEqual(routed, [[preset]])
                finally:
                    self._dispose(win)

    def test_window_pack_export_and_import_contract_wiring(self):
        """Verifies Window.export_pack_to_file and Window.import_pack_source contract wiring cleanly."""
        import ui

        stock_bytes = b"SYNTH_STOCK_PACK_WIRE" + b"\x55" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            z_vf = _make_native_zip(
                root / "vf.zip",
                "vehicle-framework",
                "Vehicle Framework",
                stock_sha,
                priority=80,
                multiplayer={"scope": "all_players", "note": "All players."},
            )
            z_hud = _make_native_zip(
                root / "hud.zip",
                "custom-hud",
                "Custom HUD",
                stock_sha,
                priority=50,
                multiplayer={"scope": "client_only", "note": "Local client mod."},
            )
            core.import_mod_zip(z_hud, data_dir)

            win = self._new_window(kit_dir, data_dir, game_dir)
            try:
                self.assertEqual({m.id for m in win.enabled_mods()}, {"custom-hud"})

                # Verify export_pack_to_file passes full metadata to export_pack_zip
                export_calls: list[dict] = []

                def fake_export_zip(out_path, name, mods, enabled_ids, **kwargs):
                    export_calls.append({"out_path": out_path, "name": name, "enabled_ids": list(enabled_ids), **kwargs})
                    return SimpleNamespace(
                        out_path=Path(out_path),
                        mode="bundled",
                        name=name,
                        manifest={},
                        share_code="",
                        mod_count=len(enabled_ids),
                        bundled_mod_count=len(enabled_ids),
                        config_count=0,
                        total_bytes=1024,
                        excluded_mod_ids=(),
                        warnings=(),
                    )

                pack_path = root / "squad.dtpack.zip"
                with patch.object(ui, "export_pack_zip", side_effect=fake_export_zip):
                    exp_res = win.export_pack_to_file(
                        pack_path,
                        "Squad Pack",
                        mode="zip",
                        coop_only=False,
                        omit_media=True,
                        include_configs=True,
                        description="Night run",
                    )
                self.assertEqual(exp_res.name, "Squad Pack")
                self.assertEqual(len(export_calls), 1)
                self.assertEqual(export_calls[0]["enabled_ids"], ["custom-hud"])
                self.assertEqual(export_calls[0]["game_build"], "27184849")
                self.assertEqual(export_calls[0]["steam_branch"], "public")
                self.assertTrue(export_calls[0]["omit_media"])
                self.assertTrue(export_calls[0]["include_configs"])

                # Verify import_pack_source passes preserve_local_client_only when include_client_only=False,
                # reloads newly unpacked mods, and applies the newly created profile cleanly.
                import_calls: list[dict] = []

                def fake_apply_import(source, kdir, ddir, **kwargs):
                    import_calls.append({"source": source, **kwargs})
                    pkg = core.import_mod_zip(z_vf, ddir)
                    preserved = list(kwargs.get("preserve_local_client_only") or ())
                    enabled = [pkg.id] + preserved
                    prof_name = kwargs.get("profile_name") or "Squad Pack"
                    core.save_profile(ddir, prof_name, enabled, overlay_order=[], chainload_dlls=[])
                    return SimpleNamespace(
                        profile_name=prof_name,
                        mode="bundled",
                        imported_mods=(pkg,),
                        skipped_existing_ids=(),
                        exact_match_ids=(),
                        mismatched_ids=(),
                        missing_ids=(),
                        enabled_ids=tuple(enabled),
                        overlay_order=(),
                        chainload_dlls=(),
                        configs_written=(),
                        warnings=(),
                    )

                with patch.object(ui, "apply_pack_import", side_effect=fake_apply_import):
                    imp_res = win.import_pack_source(
                        pack_path,
                        profile_name="Squad Pack",
                        include_client_only=False,
                    )

                self.assertEqual(imp_res.profile_name, "Squad Pack")
                self.assertEqual(import_calls[0]["preserve_local_client_only"], ["custom-hud"])
                self.assertEqual(win.profile_combo.currentText(), "Squad Pack")
                self.assertEqual({m.id for m in win.enabled_mods()}, {"vehicle-framework", "custom-hud"})
            finally:
                self._dispose(win)

    def test_window_export_and_import_pack_roundtrip_and_preserve_local_client_only(self):
        import packs
        import ui_pack_qt

        stock_bytes = b"SYNTH_STOCK_ROUNDTRIP" + b"\x44" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            host_data = root / "host_data"
            recv_data = root / "recv_data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip",
                    "vehicle-framework",
                    "Vehicle Framework",
                    stock_sha,
                    priority=80,
                    multiplayer={"scope": "all_players", "note": "All players required."},
                ),
                host_data,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "outlines.zip",
                    "outlines",
                    "Outline Toggle",
                    stock_sha,
                    priority=60,
                    multiplayer={"scope": "client_only", "note": "Client only."},
                ),
                host_data,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "audio.zip",
                    "engine-sounds",
                    "Engine Sounds",
                    stock_sha,
                    priority=55,
                    multiplayer={"scope": "client_only", "note": "Client only."},
                ),
                host_data,
            )

            # Receiver starts with its own local client_only mod checked
            core.import_mod_zip(
                _make_native_zip(
                    root / "hud.zip",
                    "custom-hud",
                    "Custom HUD",
                    stock_sha,
                    priority=50,
                    multiplayer={"scope": "client_only", "note": "Receiver local client mod."},
                ),
                recv_data,
            )

            pack_zip = root / "friday-coop.dtpack.zip"
            preset_json = root / "friday-coop.dtpreset.json"

            win_host = self._new_window(kit_dir, host_data, game_dir)
            try:
                exp_zip = win_host.export_pack_to_file(
                    pack_zip,
                    "Friday Coop",
                    mode="zip",
                    coop_only=False,
                    omit_media=True,
                    include_configs=False,
                    description="Host co-op bundle",
                )
                self.assertTrue(pack_zip.is_file())
                self.assertEqual(exp_zip.mod_count, 3)

                exp_preset = win_host.export_pack_to_file(
                    preset_json,
                    "Friday Coop Preset",
                    mode="preset",
                    coop_only=True,
                )
                self.assertTrue(preset_json.is_file())
                self.assertEqual(exp_preset.mod_count, 1)

                code_res = win_host.copy_share_code("Friday Code", coop_only=True)
                self.assertIsNotNone(code_res)
                assert code_res is not None
                share_code = code_res.share_code
                self.assertTrue(packs.is_share_code(share_code))
            finally:
                self._dispose(win_host)

            win_recv = self._new_window(kit_dir, recv_data, game_dir)
            try:
                self.assertEqual({m.id for m in win_recv.enabled_mods()}, {"custom-hud"})

                # Inspect real pack ZIP -> PackImportPreviewDialog shows real DLL trust banner + Bundled (New)
                real_insp = packs.inspect_pack(pack_zip, kit_dir, recv_data, current_game_build="27184849")
                preview_dlg = ui_pack_qt.PackImportPreviewDialog(real_insp, parent=win_recv)
                try:
                    preview_dlg.show()
                    self.app.processEvents()
                    self.assertTrue(preview_dlg.dll_warning_banner.isVisible())
                    self.assertIn("vehicle-framework", preview_dlg.dll_warning_detail_lbl.text())
                    self.assertEqual(preview_dlg.mod_rows["vehicle-framework"].status_badge.text(), "Bundled (New)")
                finally:
                    self._dispose(preview_dlg)

                # Import with include_client_only=False -> creates & applies profile, preserves local custom-hud!
                res = win_recv.import_pack_source(
                    pack_zip,
                    profile_name="Friday Coop",
                    include_client_only=False,
                    overwrite_existing=False,
                    import_configs=False,
                )
                self.assertEqual(res.profile_name, "Friday Coop")
                self.assertIn("Friday Coop", core.load_profiles(recv_data))
                self.assertEqual(win_recv.profile_combo.currentText(), "Friday Coop")
                self.assertTrue(win_recv.delete_profile_btn.isEnabled())

                enabled_after = {m.id for m in win_recv.enabled_mods()}
                self.assertIn("vehicle-framework", enabled_after)
                self.assertIn("custom-hud", enabled_after)
                self.assertNotIn("outlines", enabled_after)
                self.assertNotIn("engine-sounds", enabled_after)

                # Import with include_client_only=True into a second profile -> enables pack's client_only mods
                res_full = win_recv.import_pack_source(
                    pack_zip,
                    profile_name="Friday Full",
                    include_client_only=True,
                )
                self.assertEqual(res_full.profile_name, "Friday Full")
                self.assertEqual(win_recv.profile_combo.currentText(), "Friday Full")
                enabled_full = {m.id for m in win_recv.enabled_mods()}
                self.assertTrue({"vehicle-framework", "outlines", "engine-sounds"}.issubset(enabled_full))

                # Round-trip real DTPACK1 share code through ShareCodeInputDialog -> Window.import_pack_source
                sc_dlg = ui_pack_qt.ShareCodeInputDialog(parent=win_recv)
                try:
                    sc_dlg.code_edit.setPlainText(share_code)
                    self.assertTrue(sc_dlg.is_valid())
                    self.assertTrue(sc_dlg.preview_btn.isEnabled())
                    res_code = win_recv.import_pack_source(
                        sc_dlg.share_code(),
                        profile_name="Friday Code",
                        include_client_only=False,
                    )
                    self.assertEqual(res_code.profile_name, "Friday Code")
                    self.assertEqual(win_recv.profile_combo.currentText(), "Friday Code")
                    self.assertIn("vehicle-framework", {m.id for m in win_recv.enabled_mods()})
                finally:
                    self._dispose(sc_dlg)
            finally:
                self._dispose(win_recv)

    def test_export_dialog_clean_install_dtpack_zip_guidance(self):
        import ui_pack_qt

        stock_bytes = b"SYNTH_STOCK_EXPORT_TIP" + b"\x77" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, _ = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"
            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha,
                    multiplayer={"scope": "all_players"},
                ),
                data_dir,
            )
            mods = core.discover_mods(kit_dir, data_dir)
            dlg = ui_pack_qt.PackExportDialog(mods, ["vehicle-framework"], initial_mode="share_code")
            try:
                dlg.show()
                self.app.processEvents()
                self.assertTrue(dlg.sharing_tip_box.isVisible())
                tip = dlg.sharing_tip_lbl.text().lower()
                self.assertIn("share code", tip)
                self.assertIn(".dtpack.zip", tip)
                self.assertIn("clean install", tip)
                self.assertIn(".dtpack.zip", dlg.mode_hint_lbl.text().lower())
                dlg.set_mode("zip")
                self.app.processEvents()
                self.assertIn("clean install", dlg.mode_hint_lbl.text().lower())
            finally:
                self._dispose(dlg)

    def test_missing_mods_preview_partial_gating_and_first_party_popup(self):
        from PySide6.QtCore import QTimer
        from PySide6.QtWidgets import QApplication
        import packs
        import ui_pack_qt

        stock_bytes = b"SYNTH_STOCK_MISSING_QT" + b"\x88" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, _ = _make_steam_fixture(root, stock_bytes)
            host_data = root / "host"
            recv_partial = root / "recv_partial"
            recv_empty = root / "recv_empty"
            recv_opt_only = root / "recv_opt_only"

            z_vf = _make_native_zip(
                root / "vf.zip", "vehicle-framework", "Dirt Town Vehicle Framework", stock_sha,
                version="0.2.0", multiplayer={"scope": "all_players"},
            )
            z_outlines = _make_native_zip(
                root / "outlines.zip", "outlines", "Dirt Town Outline Toggle", stock_sha,
                version="0.5.0", multiplayer={"scope": "client_only"},
            )
            z_tp = _make_native_zip(
                root / "custom-truck.zip", "custom-truck", "Custom Truck", stock_sha,
                version="1.4.0", multiplayer={"scope": "all_players"},
            )
            z_tp_nosrc = _make_native_zip(
                root / "mystery-map.zip", "mystery-map", "Mystery Map", stock_sha,
                version="0.3.0", multiplayer={"scope": "client_only"},
            )
            for zp in (z_vf, z_outlines, z_tp, z_tp_nosrc):
                core.import_mod_zip(zp, host_data)

            host_mods = core.discover_mods(kit_dir, host_data)
            share_code = packs.export_share_code(
                "Friday Convoy",
                host_mods,
                ["vehicle-framework", "outlines", "custom-truck", "mystery-map"],
                source_hints={"custom-truck": "https://example.invalid/custom-truck"},
            ).share_code

            # Case 1: Partial receiver has outlines installed; vehicle-framework (1st party coop) & custom-truck (3rd party coop) missing.
            core.import_mod_zip(z_outlines, recv_partial)
            insp_partial = packs.inspect_pack(share_code, kit_dir, recv_partial)
            dlg = ui_pack_qt.PackImportPreviewDialog(insp_partial)
            try:
                dlg.show()
                self.app.processEvents()

                self.assertTrue(dlg.missing_mods_banner.isVisible())
                self.assertIn("required for co-op", dlg.missing_banner_title_lbl.text().lower())
                self.assertIn(".dtpack.zip", dlg.missing_banner_detail_lbl.text().lower())
                self.assertTrue(dlg.download_first_party_btn.isVisible())

                # Per-mod missing display: ID + required version + Co-op Required vs Client-only / Optional + source
                vf_row = dlg.mod_rows["vehicle-framework"]
                self.assertTrue(vf_row.coop_badge.isVisible())
                self.assertEqual(vf_row.coop_badge.text(), "Co-op Required")
                self.assertIn("vehicle-framework", vf_row.sub_lbl.text())
                self.assertIn("0.2.0", vf_row.sub_lbl.text())
                self.assertIn(packs.ALL_IN_ONE_BUNDLE_URL, vf_row.source_lbl.text())

                tp_row = dlg.mod_rows["custom-truck"]
                self.assertEqual(tp_row.coop_badge.text(), "Co-op Required")
                self.assertIn("https://example.invalid/custom-truck", tp_row.source_lbl.text())
                with patch.object(ui_pack_qt.webbrowser, "open", return_value=True) as mock_open:
                    tp_row.source_lbl.linkActivated.emit("https://example.invalid/custom-truck")
                    mock_open.assert_called_once_with("https://example.invalid/custom-truck")

                unk_row = dlg.mod_rows["mystery-map"]
                self.assertEqual(unk_row.coop_badge.text(), "Client-only / Optional")
                self.assertIn("Unknown source", unk_row.source_lbl.text())

                # Co-op missing requires explicit allow_partial opt-in before enabling Import!
                self.assertTrue(dlg.allow_partial_cb.isVisible())
                self.assertTrue(dlg.allow_partial_cb.isEnabled())
                self.assertFalse(dlg.allow_partial_cb.isChecked())
                self.assertFalse(dlg.import_btn.isEnabled())
                self.assertFalse(dlg.import_options()["allow_partial"])

                dlg.allow_partial_cb.setChecked(True)
                self.app.processEvents()
                self.assertTrue(dlg.import_btn.isEnabled())
                self.assertTrue(dlg.import_options()["allow_partial"])

                # Dedicated Missing First-Party Dirt Town Mods Pop-Up rendering & link clicks
                fp_dlg = dlg.create_missing_first_party_dialog()
                try:
                    fp_dlg.show()
                    self.app.processEvents()
                    self.assertEqual(len(fp_dlg.mod_rows), 1)
                    self.assertIn("vehicle-framework", fp_dlg.summary_text)
                    self.assertIn("0.2.0", fp_dlg.summary_text)
                    self.assertIn("Co-op Required", fp_dlg.summary_text)
                    self.assertIn(packs.ALL_IN_ONE_BUNDLE_URL, fp_dlg.all_in_one_link_lbl.text())
                    self.assertIn(packs.GITHUB_RELEASES_URL, fp_dlg.releases_link_lbl.text())
                    with patch.object(ui_pack_qt.webbrowser, "open", return_value=True) as mock_open:
                        fp_dlg.all_in_one_btn.click()
                        fp_dlg.releases_btn.click()
                        self.assertEqual(mock_open.call_count, 2)
                        mock_open.assert_any_call(packs.ALL_IN_ONE_BUNDLE_URL)
                        mock_open.assert_any_call(packs.GITHUB_RELEASES_URL)
                    fp_dlg.copy_all_in_one_btn.click()
                    cb = QApplication.clipboard()
                    if cb is not None:
                        self.assertEqual(cb.text(), packs.ALL_IN_ONE_BUNDLE_URL)
                    fp_dlg.resize(460, 380)
                    self.app.processEvents()
                    self.assertTrue(fp_dlg.close_btn.isVisible())
                finally:
                    self._dispose(fp_dlg)
            finally:
                self._dispose(dlg)

            # Auto-popup fires once cleanly when exec() runs interactively with missing first-party mods
            dlg_auto = ui_pack_qt.PackImportPreviewDialog(insp_partial)
            popup_calls: list[str] = []
            try:
                def fake_popup():
                    popup_calls.append("shown")
                    dlg_auto._first_party_popup_shown = True
                    dlg_auto.reject()
                    return None

                with patch.object(dlg_auto, "show_missing_first_party_popup", side_effect=fake_popup):
                    QTimer.singleShot(500, dlg_auto.reject)
                    dlg_auto.exec()
                self.assertEqual(popup_calls, ["shown"])
            finally:
                self._dispose(dlg_auto)

            # Case 2: All mods missing (can_import_partial=False) disables allow_partial and import_btn.
            insp_empty = packs.inspect_pack(share_code, kit_dir, recv_empty)
            dlg_empty = ui_pack_qt.PackImportPreviewDialog(insp_empty)
            try:
                dlg_empty.show()
                self.app.processEvents()
                self.assertFalse(dlg_empty.allow_partial_cb.isEnabled())
                self.assertFalse(dlg_empty.allow_partial_cb.isChecked())
                self.assertFalse(dlg_empty.import_btn.isEnabled())
            finally:
                self._dispose(dlg_empty)

            # Case 3: Only optional/client-only mods missing -> allow_partial defaults checked, import enabled.
            core.import_mod_zip(z_vf, recv_opt_only)
            core.import_mod_zip(z_tp, recv_opt_only)
            insp_opt = packs.inspect_pack(share_code, kit_dir, recv_opt_only)
            dlg_opt = ui_pack_qt.PackImportPreviewDialog(insp_opt)
            try:
                dlg_opt.show()
                self.app.processEvents()
                self.assertTrue(dlg_opt.missing_mods_banner.isVisible())
                self.assertTrue(dlg_opt.download_first_party_btn.isVisible())
                self.assertTrue(dlg_opt.allow_partial_cb.isChecked())
                self.assertTrue(dlg_opt.import_btn.isEnabled())
                self.assertEqual(dlg_opt.mod_rows["outlines"].coop_badge.text(), "Client-only / Optional")
            finally:
                self._dispose(dlg_opt)

            # Case 4: Third-party only missing -> no first-party button, no auto-popup.
            tp_only_code = packs.export_share_code("Third Party Only", host_mods, ["custom-truck"]).share_code
            insp_tp = packs.inspect_pack(tp_only_code, kit_dir, recv_partial)
            dlg_tp = ui_pack_qt.PackImportPreviewDialog(insp_tp)
            try:
                dlg_tp.show()
                self.app.processEvents()
                self.assertFalse(dlg_tp.download_first_party_btn.isVisible())
                self.assertFalse(dlg_tp._should_auto_popup_first_party())
            finally:
                self._dispose(dlg_tp)


if __name__ == "__main__":
    unittest.main(verbosity=2)
