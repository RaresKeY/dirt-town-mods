"""Offscreen/headless tkinter UI tests for Modpack Export, Share Code, Import Preview, and DnD routing."""

from __future__ import annotations

import json
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import MagicMock, patch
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
    version: str = "1.0.0",
    priority: int = 50,
    conflicts: list[str] | None = None,
    requires: list[str] | None = None,
    allow_unknown_build: bool = False,
    multiplayer: dict | str | None = None,
    providers: list[dict] | None = None,
) -> Path:
    dll_name = f"{mod_id.replace('-', '_')}.dll"
    dll_bytes = _make_win64_dll(mod_id.encode("ascii")[:24])
    manifest = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": version,
        "summary": f"Synthetic native mod {name}",
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": stock_sha,
        "allow_unknown_build": allow_unknown_build,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": priority},
        "conflicts": conflicts or [],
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


def _make_zip(dest: Path, entries: dict[str, bytes | str]) -> Path:
    with zipfile.ZipFile(dest, "w") as zf:
        for name, data in entries.items():
            zf.writestr(name, data.encode("utf-8") if isinstance(data, str) else data)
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


def _make_synthetic_mod(
    mod_id: str,
    name: str,
    *,
    scope: str = "all_players",
    kind: str = "plugin",
    requires: tuple[str, ...] = (),
    root_dir: Path | None = None,
) -> core.ModPackage:
    base_dir = root_dir if root_dir is not None else Path(f"/tmp/{mod_id}")
    dll_name = f"{mod_id.replace('-', '_')}.dll" if kind == "plugin" else ""
    return core.ModPackage(
        id=mod_id,
        name=name,
        version="1.0.0",
        summary=f"Summary for {name}",
        steam_app_id="5275590",
        steam_build_id="27184849",
        stock_exe_sha256="a" * 64,
        plugin_dll=(base_dir / dll_name) if kind == "plugin" else None,
        plugin_dll_name=dll_name,
        abi_version=1,
        default_priority=50,
        conflicts=(),
        providers=(),
        root_dir=base_dir,
        requires=requires,
        kind=kind,
        multiplayer=core.MultiplayerCompat(scope=scope, declared=True),
    )


def _new_hidden_tk(testcase: unittest.TestCase):
    import tkinter as tk

    try:
        root_tk = tk.Tk()
        root_tk.withdraw()
        return root_tk
    except tk.TclError as err:
        testcase.skipTest(f"Tk display unavailable: {err}")


class TestPackUITk(unittest.TestCase):
    def test_smoke_test_and_share_menu_wiring(self):
        import tkinter as tk
        import ui_tk

        # Probe Tk availability first so headless CI without DISPLAY skips cleanly.
        probe = _new_hidden_tk(self)
        probe.destroy()

        stock_bytes = b"SYNTH_STOCK_SMOKE_PACK" + b"\x11" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"
            with patch("steam.discover", return_value=[game_dir]):
                rc = ui_tk.smoke_test(kit_dir, data_dir, LOADER_DIR)
            self.assertEqual(rc, 0)

            root_tk = _new_hidden_tk(self)
            try:
                with patch("steam.discover", return_value=[game_dir]):
                    app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
                root_tk.update_idletasks()
                self.assertEqual(app.status_var.get(), "Ready.")
                self.assertIsInstance(app.share_pack_btn, tk.Menubutton)
                self.assertEqual(app.share_pack_btn.cget("text"), "Share…")
                # Verify all 4 Share menu items are present cleanly.
                end_idx = app.share_pack_menu.index("end")
                self.assertIsNotNone(end_idx)
                labels = [
                    app.share_pack_menu.entrycget(i, "label")
                    for i in range(int(end_idx) + 1)
                    if app.share_pack_menu.type(i) == "command"
                ]
                self.assertEqual(
                    labels,
                    [
                        "Export Modpack / Preset…",
                        "Copy Share Code",
                        "Import Pack / Preset File…",
                        "Paste Share Code…",
                    ],
                )
            finally:
                root_tk.destroy()

    def test_export_dialog_options_coop_preview_and_share_code_copy(self):
        import tkinter as tk
        from ui_pack_tk import TkPackExportDialog

        root_tk = _new_hidden_tk(self)
        try:
            mods = [
                _make_synthetic_mod("vehicle-framework", "Vehicle Framework", scope="all_players"),
                _make_synthetic_mod(
                    "qh400-helicopter", "QH-400 Helicopter",
                    scope="all_players", requires=("vehicle-framework",),
                ),
                _make_synthetic_mod("asset-overlay", "Asset Overlay", scope="depends"),
                _make_synthetic_mod(
                    "shop-tweak", "Shop Tweak",
                    scope="all_players", kind="overlay", requires=("asset-overlay",),
                ),
                _make_synthetic_mod("outlines", "Outline Toggle", scope="client_only"),
                _make_synthetic_mod("ridge10-glider", "RIDGE 10 Glider", scope="unsynced"),
            ]
            enabled = {m.id for m in mods}
            captured: list[dict] = []

            def fake_code_gen(opts: dict) -> str:
                captured.append(dict(opts))
                return "DTPACK1:SYNTHETIC_SHARE_CODE_PAYLOAD"

            dlg = TkPackExportDialog(
                root_tk,
                mods,
                enabled,
                default_name="Friday Co-op",
                game_build="27184849",
                steam_branch="public",
                on_copy_share_code=fake_code_gen,
            )
            dlg.withdraw()
            root_tk.update_idletasks()
            try:
                self.assertIsInstance(dlg, tk.Toplevel)
                opts = dlg.export_options()
                self.assertEqual(opts["mode"], "zip")
                self.assertEqual(opts["name"], "Friday Co-op")
                self.assertFalse(opts["coop_only"])
                self.assertTrue(opts["omit_media"])
                self.assertFalse(opts["include_configs"])
                self.assertEqual(len(opts["included_mod_ids"]), 6)
                self.assertEqual(str(dlg.omit_media_cb["state"]), "normal")

                # Co-op Required Only keeps all_players + transitive requires (asset-overlay), drops client_only & solo_only.
                dlg.coop_only_var.set(True)
                dlg.description_var.set("Weekend convoy session")
                dlg.include_configs_var.set(True)
                root_tk.update_idletasks()
                opts_coop = dlg.export_options()
                self.assertTrue(opts_coop["coop_only"])
                self.assertTrue(opts_coop["include_configs"])
                self.assertEqual(opts_coop["description"], "Weekend convoy session")
                self.assertEqual(
                    set(opts_coop["included_mod_ids"]),
                    {"vehicle-framework", "qh400-helicopter", "asset-overlay", "shop-tweak"},
                )
                self.assertEqual(set(opts_coop["excluded_mod_ids"]), {"outlines", "ridge10-glider"})
                self.assertIn("4 / 6", dlg.preview_var.get())

                # Preset mode disables omit_media checkbox.
                dlg.mode_var.set("preset")
                root_tk.update_idletasks()
                self.assertEqual(str(dlg.omit_media_cb["state"]), "disabled")
                self.assertEqual(dlg.export_options()["mode"], "preset")

                # Share Code mode reveals share code box and generates/copies via callback.
                dlg.mode_var.set("share_code")
                root_tk.update_idletasks()
                self.assertTrue(bool(dlg.share_code_frame.winfo_manager()))
                self.assertTrue(dlg.confirm())
                self.assertEqual(len(captured), 1)
                self.assertEqual(dlg.last_share_code, "DTPACK1:SYNTHETIC_SHARE_CODE_PAYLOAD")
                self.assertEqual(dlg.share_code_var.get(), "DTPACK1:SYNTHETIC_SHARE_CODE_PAYLOAD")
                self.assertEqual(str(dlg.copy_code_btn["state"]), "normal")
            finally:
                if dlg.winfo_exists():
                    dlg.destroy()
        finally:
            root_tk.destroy()

    def test_import_preview_dialog_dll_warning_badges_and_options(self):
        import tkinter as tk
        from ui_pack_tk import TkPackImportPreviewDialog

        root_tk = _new_hidden_tk(self)
        try:
            mods_insp = (
                SimpleNamespace(
                    entry=SimpleNamespace(
                        id="vehicle-framework",
                        name="Vehicle Framework",
                        version="1.4.0",
                        kind="plugin",
                        multiplayer_scope="all_players",
                        multiplayer_note="Required by all players.",
                        content_sha256="1" * 64,
                        bundled=True,
                        contains_dll=True,
                        source_hint="",
                        needs_provider=False,
                    ),
                    status="new_bundled",
                    local_version="",
                    local_sha256="",
                    local_from_kit=False,
                    overwrite_risk=False,
                    contains_dll=True,
                    bundled_bytes=262144,
                ),
                SimpleNamespace(
                    entry=SimpleNamespace(
                        id="outlines",
                        name="Outline Toggle",
                        version="1.0.0",
                        kind="plugin",
                        multiplayer_scope="client_only",
                        multiplayer_note="Client side.",
                        content_sha256="2" * 64,
                        bundled=True,
                        contains_dll=True,
                        source_hint="",
                        needs_provider=False,
                    ),
                    status="exact_match",
                    local_version="1.0.0",
                    local_sha256="2" * 64,
                    local_from_kit=False,
                    overwrite_risk=False,
                    contains_dll=True,
                    bundled_bytes=65536,
                ),
                SimpleNamespace(
                    entry=SimpleNamespace(
                        id="dlss",
                        name="Dirt Town DLSS",
                        version="2.0.0",
                        kind="plugin",
                        multiplayer_scope="client_only",
                        multiplayer_note="Upscaler.",
                        content_sha256="3" * 64,
                        bundled=True,
                        contains_dll=True,
                        source_hint="",
                        needs_provider=True,
                    ),
                    status="version_mismatch",
                    local_version="1.9.0",
                    local_sha256="9" * 64,
                    local_from_kit=False,
                    overwrite_risk=True,
                    contains_dll=True,
                    bundled_bytes=98304,
                ),
                SimpleNamespace(
                    entry=SimpleNamespace(
                        id="quarry-map",
                        name="Quartz Quarry",
                        version="1.0.0",
                        kind="map",
                        multiplayer_scope="all_players",
                        multiplayer_note="Map",
                        content_sha256="4" * 64,
                        bundled=False,
                        contains_dll=False,
                        source_hint="Nexus #42",
                        needs_provider=False,
                    ),
                    status="missing",
                    local_version="",
                    local_sha256="",
                    local_from_kit=False,
                    overwrite_risk=False,
                    contains_dll=False,
                    bundled_bytes=0,
                ),
            )
            inspection = SimpleNamespace(
                source_kind="zip",
                source_label="coop.dtpack.zip",
                mode="bundled",
                name="Convoy Pack",
                description="Heavy equipment co-op loadout.",
                author="HostPlayer",
                created_utc="2026-12-10T00:00:00Z",
                loader_version="0.6.1",
                game_build="27184849",
                steam_branch="public",
                scope_filter="all",
                overlay_order=(),
                chainload_dlls=(),
                mods=mods_insp,
                configs=(),
                dll_mod_ids=("vehicle-framework", "outlines", "dlss"),
                solo_only_ids=("ridge10-glider",),
                provider_mod_ids=("dlss",),
                warnings=("Game build differs from local installation.",),
                manifest={},
            )

            dlg = TkPackImportPreviewDialog(root_tk, inspection, existing_profiles={"Existing"})
            dlg.withdraw()
            root_tk.update_idletasks()
            try:
                self.assertIsInstance(dlg, tk.Toplevel)
                # Prominent amber DLL trust banner visible and highlights every DLL mod ID.
                self.assertTrue(bool(dlg.dll_warning_frame.winfo_manager()))
                for mid in ("vehicle-framework", "outlines", "dlss"):
                    self.assertIn(mid, dlg.dll_warning_var.get())

                # Warnings frame covers build mismatch + missing + mismatch + solo + provider notices.
                self.assertTrue(bool(dlg.warnings_frame.winfo_manager()))
                joined_warnings = " ".join(dlg.warnings_lines).lower()
                self.assertIn("build", joined_warnings)
                self.assertIn("missing", joined_warnings)
                self.assertIn("ridge10-glider", joined_warnings)
                self.assertIn("dlss", joined_warnings)

                # Per-mod status badges and [DLL] tags.
                self.assertEqual(dlg._mod_rows["vehicle-framework"]["status_lbl"].cget("text"), "Bundled (New)")
                self.assertEqual(dlg._mod_rows["outlines"]["status_lbl"].cget("text"), "Exact Match")
                self.assertEqual(dlg._mod_rows["dlss"]["status_lbl"].cget("text"), "Version/Hash Diff")
                self.assertEqual(dlg._mod_rows["quarry-map"]["status_lbl"].cget("text"), "Missing")
                self.assertIsNotNone(dlg._mod_rows["vehicle-framework"]["dll_lbl"])
                self.assertEqual(dlg._mod_rows["vehicle-framework"]["dll_lbl"].cget("text"), "[DLL]")
                self.assertIsNone(dlg._mod_rows["quarry-map"]["dll_lbl"])

                # Default options: overwrite False, configs disabled & False, missing unchecked.
                opts = dlg.import_options()
                self.assertEqual(opts["profile_name"], "Convoy Pack")
                self.assertTrue(opts["include_client_only"])
                self.assertFalse(opts["overwrite_existing"])
                self.assertFalse(opts["import_configs"])
                self.assertEqual(str(dlg.import_configs_cb["state"]), "disabled")
                self.assertEqual(opts["selected_mod_ids"], ["vehicle-framework", "outlines", "dlss"])

                # Unchecking Include Client-Only auto-unchecks client_only mods from selection.
                dlg.include_client_only_var.set(False)
                root_tk.update_idletasks()
                opts2 = dlg.import_options()
                self.assertFalse(opts2["include_client_only"])
                self.assertEqual(opts2["selected_mod_ids"], ["vehicle-framework"])

                # Re-checking restores them; toggling overwrite updates options.
                dlg.include_client_only_var.set(True)
                dlg.overwrite_existing_var.set(True)
                dlg.profile_name_var.set("My Convoy")
                root_tk.update_idletasks()
                opts3 = dlg.import_options()
                self.assertEqual(opts3["profile_name"], "My Convoy")
                self.assertTrue(opts3["overwrite_existing"])
                self.assertEqual(opts3["selected_mod_ids"], ["vehicle-framework", "outlines", "dlss"])
            finally:
                dlg.destroy()

            inspection.untrusted_dll_mod_ids = ()
            verified = TkPackImportPreviewDialog(root_tk, inspection)
            try:
                self.assertIsNotNone(verified._mod_rows["vehicle-framework"]["dll_lbl"])
                self.assertFalse(verified.dll_warning_frame.winfo_manager())
            finally:
                verified.destroy()

            # Non-DLL pack with bundled configs hides DLL banner and enables configs toggle (default False).
            clean_insp = SimpleNamespace(
                source_kind="zip",
                source_label="overlays.dtpack.zip",
                mode="bundled",
                name="Overlay Pack",
                description="",
                author="",
                created_utc="",
                loader_version="0.6.1",
                game_build="27184849",
                steam_branch="public",
                scope_filter="all",
                overlay_order=(),
                chainload_dlls=(),
                mods=(mods_insp[3],),
                configs=(SimpleNamespace(rel_path="dt_mods.toml"),),
                dll_mod_ids=(),
                solo_only_ids=(),
                provider_mod_ids=(),
                warnings=(),
                manifest={},
            )
            dlg2 = TkPackImportPreviewDialog(root_tk, clean_insp)
            dlg2.withdraw()
            root_tk.update_idletasks()
            try:
                self.assertFalse(bool(dlg2.dll_warning_frame.winfo_manager()))
                self.assertEqual(str(dlg2.import_configs_cb["state"]), "normal")
                self.assertFalse(dlg2.import_options()["import_configs"])
                dlg2.import_configs_var.set(True)
                self.assertTrue(dlg2.import_options()["import_configs"])
            finally:
                dlg2.destroy()
        finally:
            root_tk.destroy()

    def test_share_code_dialog_validation(self):
        import tkinter as tk
        from ui_pack_tk import TkShareCodeDialog

        root_tk = _new_hidden_tk(self)
        try:
            dlg = TkShareCodeDialog(root_tk)
            dlg.withdraw()
            root_tk.update_idletasks()
            try:
                self.assertIsInstance(dlg, tk.Toplevel)
                self.assertFalse(dlg.is_valid())
                self.assertEqual(str(dlg.confirm_btn["state"]), "disabled")

                self.assertFalse(dlg.set_code("not-a-valid-code"))
                self.assertEqual(str(dlg.confirm_btn["state"]), "disabled")

                # Generate a real share code from an on-disk mod directory.
                valid_code = "DTPACK1:eJzLSM3JyQcAA5cBZg"
                with tempfile.TemporaryDirectory() as td:
                    mod_root = Path(td) / "vehicle-framework"
                    mod_root.mkdir(parents=True)
                    (mod_root / "mod.json").write_text('{"id": "vehicle-framework"}\n', encoding="utf-8")
                    (mod_root / "vehicle_framework.dll").write_bytes(_make_win64_dll(b"vehicle-framework"))
                    try:
                        import packs  # type: ignore[import-not-found]
                        mod = _make_synthetic_mod(
                            "vehicle-framework", "Vehicle Framework", scope="all_players", root_dir=mod_root,
                        )
                        valid_code = packs.export_share_code("Test", [mod], ["vehicle-framework"]).share_code
                    except ImportError:
                        pass

                # Chat-wrapped multi-line paste is normalized and validated cleanly.
                wrapped = valid_code[:12] + "\n  " + valid_code[12:]
                self.assertTrue(dlg.set_code(wrapped))
                self.assertEqual(dlg.get_code(), valid_code)
                self.assertEqual(str(dlg.confirm_btn["state"]), "normal")
                self.assertTrue(dlg.confirm())
                self.assertTrue(dlg.accepted)
                self.assertEqual(dlg.share_code, valid_code)
            finally:
                if dlg.winfo_exists():
                    dlg.destroy()
        finally:
            root_tk.destroy()

    def test_dropped_files_routing_win_dnd_and_initial_paths(self):
        import ui_tk

        root_tk = _new_hidden_tk(self)
        stock_bytes = b"SYNTH_STOCK_DND_TK" + b"\x22" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            pack_zip = root / "convoy.dtpack.zip"
            pack_zip.write_bytes(b"PK\x05\x06" + b"\x00" * 18)
            preset_json = root / "convoy.dtpreset.json"
            preset_json.write_text('{"schema": 1, "name": "Convoy"}\n', encoding="utf-8")
            single_mod_zip = _make_native_zip(root / "outlines.zip", "outlines", "Outline Toggle", stock_sha)
            ignored_txt = root / "readme.txt"
            ignored_txt.write_text("hello", encoding="utf-8")

            cleanup_spy = MagicMock()
            fake_dnd = SimpleNamespace(
                is_supported=lambda: True,
                install_tk_file_drop=MagicMock(return_value=cleanup_spy),
            )

            try:
                with patch("steam.discover", return_value=[game_dir]), \
                     patch.object(ui_tk, "win_dnd", fake_dnd):
                    app = ui_tk.TkLoaderApp(
                        root_tk, kit_dir, data_dir, LOADER_DIR,
                        initial_paths=[single_mod_zip],
                    )
                fake_dnd.install_tk_file_drop.assert_called_once()
                self.assertIs(app._dnd_uninstall, cleanup_spy)

                # Run queued initial_paths callback via root.update().
                with patch.object(core, "FIRST_PARTY_DLL_DIGESTS", {sha256_bytes(_make_win64_dll(b"outlines"))}):
                    root_tk.update()
                self.assertIn("outlines", [m.id for m in app.mods])

                # Route mixed drop: pack & preset -> open_pack_import, regular zip -> import_zip_paths, txt ignored.
                other_mod_zip = _make_native_zip(root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha)
                seen_packs: list[Path] = []
                seen_zips: list[list[Path]] = []
                with patch.object(app, "open_pack_import", side_effect=lambda p: seen_packs.append(Path(p))), \
                     patch.object(app, "import_zip_paths", side_effect=lambda ps: (seen_zips.append(list(ps)), ([], []))[1]), \
                     patch.object(app, "_is_pack_file_path", side_effect=lambda p: p in (pack_zip, preset_json)):
                    app.on_dropped_files([pack_zip, other_mod_zip, preset_json, ignored_txt])

                self.assertEqual(seen_packs, [pack_zip, preset_json])
                self.assertEqual(seen_zips, [[other_mod_zip]])
            finally:
                root_tk.destroy()
            cleanup_spy.assert_called_once()

    def test_programmatic_export_and_import_contract_wiring(self):
        import ui_tk

        root_tk = _new_hidden_tk(self)
        stock_bytes = b"SYNTH_STOCK_CONTRACT_TK" + b"\x33" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            data_dir = root / "data"

            core.import_mod_zip(
                _make_native_zip(
                    root / "outlines.zip", "outlines", "Outline Toggle", stock_sha,
                    multiplayer={"scope": "client_only"},
                ),
                data_dir,
            )
            core.import_mod_zip(
                _make_native_zip(
                    root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha,
                    multiplayer={"scope": "all_players"},
                ),
                data_dir,
            )

            recorded_export: dict = {}
            recorded_import: dict = {}

            def fake_canonical(scope: str) -> str:
                if scope == "client_only":
                    return "client_only"
                if scope in ("unsynced", "solo_only"):
                    return "solo_only"
                return "all_players"

            def fake_export_zip(out_path, name, mods, enabled_ids, **kwargs):
                recorded_export.update({"fn": "zip", "out_path": out_path, "name": name, "enabled_ids": list(enabled_ids), **kwargs})
                return SimpleNamespace(
                    out_path=Path(out_path), mode="bundled", name=name, manifest={}, share_code="",
                    mod_count=len(enabled_ids), bundled_mod_count=len(enabled_ids), config_count=0,
                    total_bytes=4096, excluded_mod_ids=(), warnings=(),
                )

            def fake_apply_import(source, kit_d, data_d, **kwargs):
                recorded_import.update({"source": source, "kit_dir": kit_d, "data_dir": data_d, **kwargs})
                prof = kwargs.get("profile_name") or "Friend Pack"
                final_enabled = ["vehicle-framework"] + list(kwargs.get("preserve_local_client_only") or ())
                core.save_profile(data_d, prof, final_enabled, overlay_order=[], chainload_dlls=[])
                return SimpleNamespace(
                    profile_name=prof, mode="bundled", imported_mods=(), skipped_existing_ids=(),
                    exact_match_ids=("vehicle-framework",), mismatched_ids=(), missing_ids=(),
                    enabled_ids=tuple(final_enabled), overlay_order=(), chainload_dlls=(),
                    configs_written=(), warnings=(),
                )

            fake_packs = SimpleNamespace(
                canonical_mp_scope=fake_canonical,
                export_pack_zip=fake_export_zip,
                apply_pack_import=fake_apply_import,
            )

            try:
                with patch("steam.discover", return_value=[game_dir]):
                    app = ui_tk.TkLoaderApp(root_tk, kit_dir, data_dir, LOADER_DIR)
                root_tk.update_idletasks()
                self.assertEqual({m.id for m in app.enabled_mods()}, {"outlines", "vehicle-framework"})

                with patch.object(ui_tk, "packs", fake_packs):
                    out_zip = root / "test.dtpack.zip"
                    exp = app.export_pack_to_file(
                        out_zip, "Convoy", mode="zip", coop_only=True, omit_media=False,
                        include_configs=True, description="Desc", author="Me",
                    )
                    self.assertEqual(exp.out_path, out_zip)
                    self.assertTrue(recorded_export["coop_only"])
                    self.assertFalse(recorded_export["omit_media"])
                    self.assertTrue(recorded_export["include_configs"])
                    self.assertEqual(recorded_export["description"], "Desc")
                    self.assertEqual(recorded_export["author"], "Me")

                    imp = app.import_pack_source(
                        out_zip, profile_name="Friend Convoy", include_client_only=False,
                        overwrite_existing=False, import_configs=False,
                    )
                    self.assertEqual(imp.profile_name, "Friend Convoy")
                    self.assertEqual(recorded_import["preserve_local_client_only"], ["outlines"])
                    self.assertEqual(app.profile_var.get(), "Friend Convoy")
                    self.assertEqual(str(app.delete_profile_btn["state"]), "normal")
                    self.assertEqual({m.id for m in app.enabled_mods()}, {"outlines", "vehicle-framework"})
            finally:
                root_tk.destroy()

    def test_real_pack_round_trip_and_dropped_file_routing(self):
        try:
            import packs  # type: ignore[import-not-found]
        except ImportError:
            self.skipTest("loader/packs.py not yet merged on this branch")

        import ui_tk

        root_tk = _new_hidden_tk(self)
        stock_bytes = b"SYNTH_STOCK_REAL_ROUNDTRIP" + b"\x44" * 512
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir, game_dir = _make_steam_fixture(root, stock_bytes)
            host_data = root / "host_data"
            guest_data = root / "guest_data"

            z_vf = _make_native_zip(
                root / "vf.zip", "vehicle-framework", "Vehicle Framework", stock_sha,
                priority=70, multiplayer={"scope": "all_players", "note": "All players required."},
            )
            z_host_client = _make_native_zip(
                root / "host-visuals.zip", "host-visuals", "Host Visuals", stock_sha,
                priority=60, multiplayer={"scope": "client_only", "note": "Client-side visuals."},
            )
            z_guest_client = _make_native_zip(
                root / "guest-audio.zip", "guest-audio", "Guest Engine Audio", stock_sha,
                priority=55, multiplayer={"scope": "client_only", "note": "Client-side audio."},
            )
            z_extra_mod = _make_native_zip(
                root / "extra-mod.zip", "extra-mod", "Extra Single Mod", stock_sha,
                priority=40, multiplayer={"scope": "client_only"},
            )

            core.import_mod_zip(z_vf, host_data)
            core.import_mod_zip(z_host_client, host_data)
            core.import_mod_zip(z_guest_client, guest_data)

            pack_out = root / "friday-convoy.dtpack.zip"
            # Host exports bundled .dtpack.zip containing both all_players + host client_only mods.
            try:
                with patch("steam.discover", return_value=[game_dir]):
                    host_app = ui_tk.TkLoaderApp(root_tk, kit_dir, host_data, LOADER_DIR)
                root_tk.update_idletasks()
                exp_res = host_app.export_pack_to_file(
                    pack_out,
                    "Friday Convoy",
                    mode="zip",
                    coop_only=False,
                    omit_media=True,
                )
                self.assertTrue(pack_out.is_file())
                self.assertEqual(exp_res.mod_count, 2)
                self.assertTrue(packs.is_pack_file(pack_out))
                self.assertFalse(packs.is_pack_file(z_extra_mod))
            finally:
                root_tk.destroy()

            # Guest imports pack with include_client_only=False -> preserves local guest-audio,
            # imports & enables vehicle-framework, leaves host-visuals disabled, and activates profile!
            guest_root = _new_hidden_tk(self)
            try:
                with patch("steam.discover", return_value=[game_dir]):
                    guest_app = ui_tk.TkLoaderApp(guest_root, kit_dir, guest_data, LOADER_DIR)
                guest_root.update_idletasks()
                self.assertEqual({m.id for m in guest_app.enabled_mods()}, {"guest-audio"})

                imp_res = guest_app.import_pack_source(
                    pack_out,
                    profile_name="Friday Convoy",
                    include_client_only=False,
                )
                self.assertEqual(imp_res.profile_name, "Friday Convoy")
                self.assertEqual(guest_app.profile_var.get(), "Friday Convoy")
                self.assertEqual(str(guest_app.delete_profile_btn["state"]), "normal")
                enabled_ids = {m.id for m in guest_app.enabled_mods()}
                self.assertIn("vehicle-framework", enabled_ids)
                self.assertIn("guest-audio", enabled_ids)
                self.assertNotIn("host-visuals", enabled_ids)

                # Dropped files routing with real packs.is_pack_file: pack vs single-mod ZIP.
                routed_packs: list[Path] = []
                with patch.object(guest_app, "open_pack_import", side_effect=lambda p: routed_packs.append(Path(p))):
                    with patch.object(guest_app, "confirm_untrusted_dlls", return_value=True):
                        guest_app.on_dropped_files([pack_out, z_extra_mod])
                self.assertEqual(routed_packs, [pack_out])
                self.assertIn("extra-mod", [m.id for m in guest_app.mods])
            finally:
                guest_root.destroy()

    def test_export_dialog_clean_install_tip_and_high_dpi_footer(self):
        from ui_pack_tk import TkPackExportDialog

        root_tk = _new_hidden_tk(self)
        try:
            # Windows keeps a transient dialog hidden while its owner is withdrawn.
            root_tk.deiconify()
            root_tk.update_idletasks()
            root_tk.tk.call("tk", "scaling", 2.0)
            mods = [_make_synthetic_mod("vehicle-framework", "Vehicle Framework", scope="all_players")]
            dlg = TkPackExportDialog(root_tk, mods, {"vehicle-framework"}, default_mode="share_code")
            try:
                tip_txt = dlg.sharing_tip_lbl.cget("text").lower()
                self.assertIn("share code", tip_txt)
                self.assertIn(".dtpack.zip", tip_txt)
                self.assertIn("clean install", tip_txt)
                self.assertIn("clean install", dlg.mode_buttons["zip"].cget("text").lower())

                for size in (None, "500x380"):
                    if size:
                        dlg.geometry(size)
                    dlg.update()
                    bottom = dlg.winfo_rooty() + dlg.winfo_height()
                    for btn in (dlg.cancel_btn, dlg.export_btn):
                        self.assertTrue(btn.winfo_ismapped())
                        self.assertLessEqual(btn.winfo_rooty() + btn.winfo_height(), bottom)
            finally:
                if dlg.winfo_exists():
                    dlg.destroy()
        finally:
            root_tk.destroy()

    def test_missing_mods_preview_partial_gating_first_party_popup_and_high_dpi(self):
        import packs
        import ui_pack_tk
        from ui_pack_tk import TkMissingFirstPartyModsDialog, TkPackImportPreviewDialog

        root_tk = _new_hidden_tk(self)
        stock_bytes = b"SYNTH_STOCK_MISSING_TK" + b"\x99" * 512
        stock_sha = sha256_bytes(stock_bytes)
        try:
            with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
                root = Path(td)
                kit_dir, _ = _make_steam_fixture(root, stock_bytes)
                host_data = root / "host"
                recv_partial = root / "recv_partial"
                recv_empty = root / "recv_empty"
                recv_opt = root / "recv_opt"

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
                z_unk = _make_native_zip(
                    root / "mystery-hud.zip", "mystery-hud", "Mystery HUD", stock_sha,
                    version="0.4.0", multiplayer={"scope": "client_only"},
                )
                for zp in (z_vf, z_outlines, z_tp, z_unk):
                    core.import_mod_zip(zp, host_data)

                host_mods = core.discover_mods(kit_dir, host_data)
                share_code = packs.export_share_code(
                    "Convoy Share",
                    host_mods,
                    ["vehicle-framework", "outlines", "custom-truck", "mystery-hud"],
                    source_hints={"custom-truck": "https://example.invalid/custom-truck"},
                ).share_code

                # 1. Partial receiver: outlines installed, co-op mods missing -> explicit allow_partial required.
                core.import_mod_zip(z_outlines, recv_partial)
                insp_partial = packs.inspect_pack(share_code, kit_dir, recv_partial)
                dlg = TkPackImportPreviewDialog(root_tk, insp_partial)
                dlg.withdraw()
                root_tk.update_idletasks()
                try:
                    self.assertTrue(bool(dlg.missing_mods_frame.winfo_manager()))
                    self.assertIn("required for co-op", dlg.missing_banner_title_var.get().lower())
                    self.assertIn(".dtpack.zip", dlg.missing_banner_detail_var.get().lower())
                    self.assertTrue(bool(dlg.download_first_party_btn.winfo_manager()))

                    # Missing mod badges & resolved sources
                    self.assertEqual(dlg._mod_rows["vehicle-framework"]["coop_lbl"].cget("text"), "Co-op Required")
                    self.assertEqual(dlg._mod_rows["vehicle-framework"]["source_url"], packs.ALL_IN_ONE_BUNDLE_URL)
                    self.assertEqual(dlg._mod_rows["custom-truck"]["coop_lbl"].cget("text"), "Co-op Required")
                    self.assertEqual(dlg._mod_rows["custom-truck"]["source_url"], "https://example.invalid/custom-truck")
                    self.assertEqual(dlg._mod_rows["mystery-hud"]["coop_lbl"].cget("text"), "Client-only / Optional")
                    self.assertIn("Unknown source", dlg._mod_rows["mystery-hud"]["source_label"])

                    # Co-op missing blocks confirm() until allow_partial is explicitly checked
                    self.assertFalse(dlg.allow_partial_var.get())
                    self.assertEqual(str(dlg.import_btn["state"]), "disabled")
                    self.assertFalse(dlg.confirm())
                    self.assertTrue(dlg.winfo_exists())

                    dlg.allow_partial_var.set(True)
                    root_tk.update_idletasks()
                    self.assertEqual(str(dlg.import_btn["state"]), "normal")
                    self.assertTrue(dlg.import_options()["allow_partial"])
                    self.assertTrue(dlg.confirm())
                    self.assertTrue(dlg.accepted)
                    self.assertTrue(dlg.result["allow_partial"])
                finally:
                    if dlg.winfo_exists():
                        dlg.destroy()

                # 2. All mods missing -> can_import_partial=False disables checkbox and blocks confirm().
                insp_empty = packs.inspect_pack(share_code, kit_dir, recv_empty)
                dlg_empty = TkPackImportPreviewDialog(root_tk, insp_empty)
                dlg_empty.withdraw()
                root_tk.update_idletasks()
                try:
                    self.assertEqual(str(dlg_empty.allow_partial_cb["state"]), "disabled")
                    self.assertEqual(str(dlg_empty.import_btn["state"]), "disabled")
                    self.assertFalse(dlg_empty.confirm())
                finally:
                    if dlg_empty.winfo_exists():
                        dlg_empty.destroy()

                # 3. Only optional/client-only mods missing -> allow_partial defaults True and import enabled.
                core.import_mod_zip(z_vf, recv_opt)
                core.import_mod_zip(z_tp, recv_opt)
                insp_opt = packs.inspect_pack(share_code, kit_dir, recv_opt)
                dlg_opt = TkPackImportPreviewDialog(root_tk, insp_opt)
                dlg_opt.withdraw()
                root_tk.update_idletasks()
                try:
                    self.assertTrue(dlg_opt.allow_partial_var.get())
                    self.assertEqual(str(dlg_opt.import_btn["state"]), "normal")
                    self.assertEqual(dlg_opt._mod_rows["outlines"]["coop_lbl"].cget("text"), "Client-only / Optional")
                finally:
                    if dlg_opt.winfo_exists():
                        dlg_opt.destroy()

                # 4. Auto-popup fires cleanly when show_modal() runs interactively with missing first-party mods.
                dlg_auto = TkPackImportPreviewDialog(root_tk, insp_partial)
                popup_hits: list[str] = []
                try:
                    def fake_popup():
                        popup_hits.append("shown")
                        dlg_auto._first_party_popup_shown = True
                        dlg_auto._on_cancel()
                        return None

                    with patch.object(dlg_auto, "show_missing_first_party_popup", side_effect=fake_popup):
                        fallback = root_tk.after(500, dlg_auto._on_cancel)
                        try:
                            dlg_auto.show_modal()
                        finally:
                            root_tk.after_cancel(fallback)
                    self.assertEqual(popup_hits, ["shown"])
                finally:
                    if dlg_auto.winfo_exists():
                        dlg_auto.destroy()

                # 5. Dedicated TkMissingFirstPartyModsDialog + TkPackImportPreviewDialog high-DPI visibility (100%, 150%, 200%).
                root_tk.deiconify()
                root_tk.update_idletasks()
                for scale in (1.0, 1.5, 2.0):
                    with self.subTest(tk_scaling=scale):
                        root_tk.tk.call("tk", "scaling", scale)
                        fp_dlg = TkMissingFirstPartyModsDialog(
                            root_tk,
                            insp_empty.missing_first_party_mods,
                            pack_name="Convoy Share " + ("LongTitle " * 4),
                            other_missing_count=2,
                        )
                        try:
                            self.assertEqual(len(fp_dlg.mod_rows), 2)
                            self.assertIn("vehicle-framework", fp_dlg.summary_text)
                            self.assertIn("outlines", fp_dlg.summary_text)
                            self.assertIn("0.2.0", fp_dlg.summary_text)
                            self.assertIn("Co-op Required", fp_dlg.summary_text)
                            self.assertIn("Client-only / Optional", fp_dlg.summary_text)
                            self.assertEqual(fp_dlg.all_in_one_link_lbl.cget("text"), packs.ALL_IN_ONE_BUNDLE_URL)
                            self.assertEqual(fp_dlg.releases_link_lbl.cget("text"), packs.GITHUB_RELEASES_URL)

                            with patch.object(ui_pack_tk.webbrowser, "open", return_value=True) as mock_open:
                                fp_dlg.all_in_one_btn.invoke()
                                fp_dlg.releases_btn.invoke()
                                self.assertEqual(mock_open.call_count, 2)
                                mock_open.assert_any_call(packs.ALL_IN_ONE_BUNDLE_URL)
                                mock_open.assert_any_call(packs.GITHUB_RELEASES_URL)

                            for size in (None, "480x340"):
                                if size:
                                    fp_dlg.geometry(size)
                                fp_dlg.update()
                                bottom = fp_dlg.winfo_rooty() + fp_dlg.winfo_height()
                                self.assertTrue(fp_dlg.close_btn.winfo_ismapped())
                                self.assertLessEqual(
                                    fp_dlg.close_btn.winfo_rooty() + fp_dlg.close_btn.winfo_height(),
                                    bottom,
                                )
                        finally:
                            if fp_dlg.winfo_exists():
                                fp_dlg.destroy()

                        prev_dpi = TkPackImportPreviewDialog(root_tk, insp_partial)
                        try:
                            for size in (None, "540x400"):
                                if size:
                                    prev_dpi.geometry(size)
                                prev_dpi.update()
                                bottom = prev_dpi.winfo_rooty() + prev_dpi.winfo_height()
                                for btn in (prev_dpi.cancel_btn, prev_dpi.import_btn):
                                    self.assertTrue(btn.winfo_ismapped())
                                    self.assertLessEqual(btn.winfo_rooty() + btn.winfo_height(), bottom)
                        finally:
                            if prev_dpi.winfo_exists():
                                prev_dpi.destroy()
        finally:
            root_tk.destroy()


if __name__ == "__main__":
    unittest.main(verbosity=2)
