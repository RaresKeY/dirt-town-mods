"""Cross-platform unit tests for Dirt Town Native Mod Loader (v0.2.0 runtime plugin host)."""

from __future__ import annotations

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import steam  # noqa: E402
from verify import sha256_bytes, sha256_file  # noqa: E402


def make_synthetic_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


def make_synthetic_plugin_zip(
    dest: Path,
    mod_id: str,
    name: str,
    dll_name: str,
    stock_sha: str,
    priority: int = 50,
    provider_bytes: bytes | None = None,
    conflicts: list[str] | None = None,
    requires: list[str] | None = None,
    nested: bool = False,
) -> bytes:
    plugin_bytes = make_synthetic_win64_dll(mod_id.encode("ascii")[:32])
    providers = []
    if provider_bytes is not None:
        providers.append({
            "id": "ngx",
            "filename": "nvngx_dlss.dll",
            "label": "Test NVIDIA DLSS",
            "sha256": sha256_bytes(provider_bytes),
            "required": True,
            "source_url": "https://example.invalid/dlss",
        })
    manifest = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": "0.2.0",
        "summary": f"Synthetic plugin {mod_id}",
        "steam_app_id": "5275590",
        "steam_build_id": "27140130",
        "stock_exe_sha256": stock_sha,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": priority},
        "conflicts": conflicts or [],
        "requires": requires or [],
        "providers": providers,
    }
    files = {
        "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
        dll_name: plugin_bytes,
    }
    if nested:
        files["sneaky.dat"] = b"PK\x03\x04nested_zip_header"
    sums = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
    files["SHA256SUMS"] = sums
    with zipfile.ZipFile(dest, "w") as zf:
        for fname, data in files.items():
            zf.writestr(fname, data)
    return plugin_bytes


class TestLoader(unittest.TestCase):
    def test_vdf_parser_and_steam_discovery(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            steam_root = root / "Steam"
            lib2 = root / "Library2"
            game = lib2 / "steamapps/common/Dirt Town"
            game.mkdir(parents=True)
            (game / "dirttown.exe").write_bytes(b"exe")
            (steam_root / "steamapps").mkdir(parents=True)
            (steam_root / "steamapps/libraryfolders.vdf").write_text(
                f'"libraryfolders"\n{{\n  "0" {{ "path" "{lib2.as_posix()}" }}\n}}\n',
                encoding="utf-8",
            )
            (lib2 / "steamapps/appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "installdir" "Dirt Town"\n}\n',
                encoding="utf-8",
            )
            found = steam.discover(roots=[steam_root])
            self.assertEqual(found, [game.resolve()])

    def test_checksum_reader_rejects_traversal(self):
        good = "a" * 64
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "test.sha256"
            for bad in (
                f"{good}  ../escape\n",
                f"{good}  /abs/path\n",
                f"{good}  win\\path\n",
                f"{good}  C:drive\n",
                "deadbeef  short\n",
                f"{good}  dup\n{good}  dup\n",
            ):
                p.write_text(bad, encoding="utf-8")
                with self.assertRaises(ValueError):
                    core.read_checksums(p)
            p.write_text(f"{good}  sub/ok.txt\n", encoding="utf-8")
            self.assertEqual(core.read_checksums(p), {"sub/ok.txt": good})

    def test_multi_mod_import_deploy_toggle_and_uninstall(self):
        stock_bytes = b"SYNTH_STOCK_EXE_" + bytes(range(256)) * 4
        stock_sha = sha256_bytes(stock_bytes)
        provider_bytes = b"SYNTH_NVNGX_DLL_" + b"\x11" * 64
        host_bytes = make_synthetic_win64_dll(b"VERSION_HOST_V2")

        old_stock_hash = core.STOCK_EXE_SHA256
        core.STOCK_EXE_SHA256 = stock_sha
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                kit_dir = root / "kit"
                (kit_dir / "runtime").mkdir(parents=True)
                (kit_dir / "runtime/version.dll").write_bytes(host_bytes)

                game_dir = root / "Dirt Town"
                data_dir = root / "loader-data"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(stock_bytes)
                # Manual third-party plugin folder that loader must preserve across deploy & uninstall.
                manual_mod = game_dir / "mods/third-party-mod"
                manual_mod.mkdir(parents=True)
                (manual_mod / "custom.txt").write_text("keep me", encoding="utf-8")

                dll_src = root / "nvngx_dlss.dll"
                dll_src.write_bytes(provider_bytes)

                # Reject nested archives on import.
                nested_zip = root / "nested.zip"
                make_synthetic_plugin_zip(nested_zip, "bad", "Bad", "bad.dll", stock_sha, nested=True)
                with self.assertRaises(ValueError):
                    core.import_mod_zip(nested_zip, data_dir)

                # Import two independent plugin ZIPs.
                zip_a = root / "dlss.zip"
                zip_b = root / "outlines.zip"
                dll_a = make_synthetic_plugin_zip(
                    zip_a, "dlss", "Dirt Town DLSS", "dlss.dll", stock_sha, priority=60, provider_bytes=provider_bytes
                )
                dll_b = make_synthetic_plugin_zip(
                    zip_b, "extra-ui", "Extra UI Mod", "extra_ui.dll", stock_sha, priority=40
                )
                pkg_a = core.import_mod_zip(zip_a, data_dir)
                pkg_b = core.import_mod_zip(zip_b, data_dir)
                discovered = core.discover_mods(kit_dir, data_dir)
                self.assertEqual([m.id for m in discovered], ["dlss", "extra-ui"])

                # Missing required provider fails BEFORE touching game dir.
                with self.assertRaises(ValueError):
                    core.deploy_to_steam(game_dir, [pkg_a, pkg_b], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertFalse((game_dir / "version.dll").exists())
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_bytes)

                # Deploy BOTH mods simultaneously.
                state = core.deploy_to_steam(
                    game_dir,
                    [pkg_a, pkg_b],
                    kit_dir,
                    data_dir,
                    LOADER_DIR,
                    provider_paths={"ngx": dll_src},
                    verify_depot=False,
                )
                self.assertEqual(state["enabled_mods"], ["dlss", "extra-ui"])
                # Stock dirttown.exe MUST remain 100% untouched on disk.
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_bytes)
                self.assertEqual((game_dir / "version.dll").read_bytes(), host_bytes)
                self.assertEqual((game_dir / "mods/dlss/dlss.dll").read_bytes(), dll_a)
                self.assertEqual((game_dir / "mods/extra-ui/extra_ui.dll").read_bytes(), dll_b)
                self.assertEqual((game_dir / "nvngx_dlss.dll").read_bytes(), provider_bytes)
                toml_text = (game_dir / "dt_mods.toml").read_text(encoding="utf-8")
                self.assertIn('"dlss" = true', toml_text)
                self.assertIn('"extra-ui" = true', toml_text)
                self.assertTrue((manual_mod / "custom.txt").is_file())

                st = core.inspect_game(game_dir, kit_dir, LOADER_DIR)
                self.assertTrue(st.exe_is_stock)
                self.assertTrue(st.host_installed)
                self.assertTrue(st.host_up_to_date)
                self.assertEqual(st.active_mods, ("dlss", "extra-ui"))

                # Uncheck dlss and keep only extra-ui: dlss + stale provider removed cleanly.
                core.deploy_to_steam(game_dir, [pkg_b], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertFalse((game_dir / "mods/dlss").exists())
                self.assertFalse((game_dir / "nvngx_dlss.dll").exists())
                self.assertTrue((game_dir / "mods/extra-ui/extra_ui.dll").is_file())
                self.assertTrue((manual_mod / "custom.txt").is_file())

                # Uninstall removes host + managed mods while preserving stock exe & manual third-party mod.
                core.uninstall_from_steam(game_dir, data_dir)
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_bytes)
                self.assertFalse((game_dir / "version.dll").exists())
                self.assertFalse((game_dir / "dt_mods.toml").exists())
                self.assertFalse((game_dir / "mods/extra-ui").exists())
                self.assertTrue((manual_mod / "custom.txt").is_file())
        finally:
            core.STOCK_EXE_SHA256 = old_stock_hash

    def test_ingame_choices_stage_disabled_mods_and_expire_on_desktop_apply(self):
        stock_bytes = b"synthetic stock game"
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit = root / "kit"
            (kit / "runtime").mkdir(parents=True)
            (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game = root / "Dirt Town"
            game.mkdir()
            (game / "dirttown.exe").write_bytes(stock_bytes)
            data = root / "data"

            for mod_id, vendor in (("ingame-control", None), ("outlines", None), ("dlss", b"vendor")):
                archive = root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", stock_sha,
                                          provider_bytes=vendor)
                core.import_mod_zip(archive, data)
            packages = {mod.id: mod for mod in core.discover_mods(kit, data)}
            menu = packages["ingame-control"]

            state = core.deploy_to_steam(game, [menu], kit, data, LOADER_DIR, verify_depot=False)
            self.assertEqual(state["managed_mods"], ["ingame-control", "outlines"])
            self.assertEqual(state["enabled_mods"], ["ingame-control"])
            self.assertTrue((game / "mods/outlines/outlines.dll").is_file())
            self.assertFalse((game / "mods/dlss").exists())
            base_config = game / core.CONFIG_FILENAME
            self.assertIn('"outlines" = false', base_config.read_text(encoding="utf-8"))

            overlay = game / core.INGAME_CONFIG_FILENAME
            overlay.write_text(f'{core.INGAME_HEADER}{sha256_file(base_config)}\n[enabled]\n'
                               '"ingame-control" = false\n"outlines" = true\n', encoding="utf-8")
            self.assertEqual(core.inspect_game(game, kit, LOADER_DIR).active_mods, ("outlines",))

            core.deploy_to_steam(game, [menu], kit, data, LOADER_DIR, verify_depot=False)
            self.assertEqual(core.saved_ingame_choices(game), {})
            self.assertEqual(core.inspect_game(game, kit, LOADER_DIR).active_mods, ("ingame-control",))

            core.uninstall_from_steam(game, data)
            self.assertFalse(overlay.exists())
            self.assertFalse((game / "mods/outlines").exists())
            self.assertEqual((game / "dirttown.exe").read_bytes(), stock_bytes)

    def test_game_update_rejects_reapply_without_touching_existing_deployment(self):
        stock_bytes = b"synthetic public executable"
        stock_sha = sha256_bytes(stock_bytes)
        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game_dir = root / "Dirt Town"
            data_dir = root / "loader-data"
            game_dir.mkdir()
            exe = game_dir / "dirttown.exe"
            exe.write_bytes(stock_bytes)
            (kit_dir / core.STOCK_MANIFEST).write_text(f"{stock_sha}  dirttown.exe\n", encoding="utf-8")
            archive = root / "outlines.zip"
            make_synthetic_plugin_zip(archive, "outlines", "Outlines", "outlines.dll", stock_sha)
            mod = core.import_mod_zip(archive, data_dir)
            core.deploy_to_steam(game_dir, [mod], kit_dir, data_dir, kit_dir)

            exe.write_bytes(b"synthetic updated executable")
            self.assertFalse(core.inspect_game(game_dir, kit_dir, kit_dir).exe_is_stock)
            before = {path.relative_to(game_dir): path.read_bytes()
                      for path in game_dir.rglob("*") if path.is_file()}
            checks = ((True, "verification failed.*dirttown.exe"),
                      (False, "Expected untouched stock.*dirttown.exe"))
            for verify_depot, message in checks:
                with self.subTest(verify_depot=verify_depot):
                    with self.assertRaisesRegex(ValueError, message):
                        core.deploy_to_steam(game_dir, [], kit_dir, data_dir, kit_dir, verify_depot=verify_depot)
                    self.assertEqual(
                        {path.relative_to(game_dir): path.read_bytes()
                         for path in game_dir.rglob("*") if path.is_file()},
                        before,
                    )

            exe.write_bytes(stock_bytes)
            state = core.deploy_to_steam(game_dir, [mod], kit_dir, data_dir, kit_dir)
            self.assertEqual(state["enabled_mods"], ["outlines"])

    def test_full_depot_verification_rejects_mixed_build_shaders(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game_dir = root / "Dirt Town"
            (game_dir / "shaders").mkdir(parents=True)
            stock = {
                "dirttown.exe": b"synthetic public executable",
                "shaders/terrain_culvert_fs.dxil": b"synthetic public shader",
            }
            for name, contents in stock.items():
                (game_dir / name).write_bytes(contents)
            (kit_dir / core.STOCK_MANIFEST).write_text(
                "".join(f"{sha256_bytes(contents)}  {name}\n" for name, contents in stock.items()),
                encoding="utf-8",
            )
            shader = "shaders/terrain_culvert_fs.dxil"
            (game_dir / shader).write_bytes(b"synthetic updated shader")
            data_dir = root / "loader-data"

            with self.assertRaisesRegex(ValueError, "verification failed.*terrain_culvert_fs"):
                core.deploy_to_steam(game_dir, [], kit_dir, data_dir, kit_dir)
            self.assertFalse((game_dir / core.HOST_DLL_NAME).exists())
            self.assertFalse((game_dir / core.STATE_FILENAME).exists())
            self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock["dirttown.exe"])

    def test_qt_offscreen_smoke(self):
        try:
            import PySide6  # noqa: F401
        except ImportError:
            self.skipTest("PySide6 not installed in this environment")
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for mod_id, vendor in (("ingame-control", None), ("dlss", b"vendor")):
                archive = root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll",
                                          core.STOCK_EXE_SHA256, provider_bytes=vendor)
                core.import_mod_zip(archive, root)
            code = (
                f"import sys; from pathlib import Path; sys.path.insert(0, {str(LOADER_DIR)!r}); "
                "from PySide6.QtCore import Qt; from PySide6.QtWidgets import QApplication; from ui import Window; "
                f"app=QApplication([]); w=Window(Path({str(ROOT)!r}), Path({td!r}), Path({str(LOADER_DIR)!r})); "
                "assert w.mod_list.count() == 2 and 'ngx' in w.provider_inputs; "
                "idx = next(i for i, mod in enumerate(w.mods) if mod.id == 'ingame-control'); "
                "assert w.mod_list.item(idx).checkState() == Qt.CheckState.Unchecked; "
                "w.mod_list.item(idx).setCheckState(Qt.CheckState.Checked); "
                "assert {mod.id for mod in w.enabled_mods()} == {'dlss', 'ingame-control'}; "
                "w.show(); badge = w.game_badge\n"
                "for width, height in ((880, 580), (660, 510), (880, 580)):\n"
                "    w.resize(width, height)\n"
                "    for status in (\n"
                "        'Stock build 27140130 · Vanilla (host not installed)',\n"
                "        'Stock build 27140130 · Host active (ingame-control, resolution-picker, outlines, tow-optimization)',\n"
                "    ):\n"
                "        badge.setText(status)\n"
                "        app.processEvents()\n"
                "        assert badge.height() >= badge.heightForWidth(badge.width()), status\n"
                "        assert badge.geometry().bottom() < w.provider_box.geometry().top(), status\n"
                "w.close()"
            )
            env = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}
            res = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True, timeout=20)
            self.assertEqual(res.returncode, 0, res.stderr)

    def test_conflict_guard_rejects_mutually_exclusive_mods(self):
        stock_bytes = b"SYNTH_STOCK_EXE_" + bytes(range(256)) * 4
        stock_sha = sha256_bytes(stock_bytes)
        host_bytes = make_synthetic_win64_dll(b"VERSION_HOST_V3")

        old_stock_hash = core.STOCK_EXE_SHA256
        core.STOCK_EXE_SHA256 = stock_sha
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                kit_dir = root / "kit"
                (kit_dir / "runtime").mkdir(parents=True)
                (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
                game_dir = root / "Dirt Town"
                data_dir = root / "loader-data"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(stock_bytes)

                z_dlss = root / "dlss.zip"
                z_fsr = root / "fsr.zip"
                make_synthetic_plugin_zip(z_dlss, "dlss", "DLSS", "dlss.dll", stock_sha, conflicts=["fsr"])
                make_synthetic_plugin_zip(z_fsr, "fsr", "FSR", "fsr.dll", stock_sha, conflicts=["dlss"])
                p_dlss = core.import_mod_zip(z_dlss, data_dir)
                p_fsr = core.import_mod_zip(z_fsr, data_dir)

                with self.assertRaises(ValueError) as ctx:
                    core.deploy_to_steam(game_dir, [p_dlss, p_fsr], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertIn("cannot be enabled at the same time", str(ctx.exception))
                self.assertFalse((game_dir / "version.dll").exists())
        finally:
            core.STOCK_EXE_SHA256 = old_stock_hash

    def test_requires_guard_enforces_required_mod(self):
        stock_bytes = b"SYNTH_STOCK_EXE_REQ_" + bytes(range(256)) * 4
        stock_sha = sha256_bytes(stock_bytes)
        host_bytes = make_synthetic_win64_dll(b"VERSION_HOST_V3")

        old_stock_hash = core.STOCK_EXE_SHA256
        core.STOCK_EXE_SHA256 = stock_sha
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                kit_dir = root / "kit"
                (kit_dir / "runtime").mkdir(parents=True)
                (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
                game_dir = root / "Dirt Town"
                data_dir = root / "loader-data"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(stock_bytes)

                z_opt = root / "core-mp-optimizations.zip"
                z_16p = root / "sixteen-player-coop.zip"
                make_synthetic_plugin_zip(
                    z_opt, "core-mp-optimizations", "Core & MP Opt",
                    "core_mp_optimizations.dll", stock_sha, priority=60,
                )
                make_synthetic_plugin_zip(
                    z_16p, "sixteen-player-coop", "16-Player Co-op",
                    "sixteen_player_coop.dll", stock_sha, priority=55,
                    requires=["core-mp-optimizations"],
                )
                p_opt = core.import_mod_zip(z_opt, data_dir)
                p_16p = core.import_mod_zip(z_16p, data_dir)
                self.assertEqual(p_16p.requires, ("core-mp-optimizations",))

                with self.assertRaises(ValueError) as ctx:
                    core.deploy_to_steam(game_dir, [p_16p], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertIn("requires core-mp-optimizations", str(ctx.exception))
                self.assertFalse((game_dir / "version.dll").exists())

                state = core.deploy_to_steam(game_dir, [p_opt, p_16p], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual(state["enabled_mods"], ["core-mp-optimizations", "sixteen-player-coop"])
        finally:
            core.STOCK_EXE_SHA256 = old_stock_hash

    def test_declared_runtime_assets_import_deploy_and_uninstall(self):
        stock_bytes = b"SYNTH_STOCK_EXE_ASSETS_" + bytes(range(256)) * 4
        stock_sha = sha256_bytes(stock_bytes)
        host_bytes = make_synthetic_win64_dll(b"VERSION_HOST_ASSETS")
        dll_bytes = make_synthetic_win64_dll(b"QH400_PLUGIN")
        mesh_bytes = b"QH4M" + b"\x01\x00\x00\x00" + b"\x00" * 32
        wav_bytes = b"RIFF\x24\x00\x00\x00WAVEfmt " + b"\x00" * 28

        old_stock_hash = core.STOCK_EXE_SHA256
        core.STOCK_EXE_SHA256 = stock_sha
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                kit_dir = root / "kit"
                (kit_dir / "runtime").mkdir(parents=True)
                (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
                game_dir = root / "Dirt Town"
                data_dir = root / "loader-data"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(stock_bytes)

                manifest = {
                    "schema": 2,
                    "id": "qh400-helicopter",
                    "name": "QH-400 Helicopter",
                    "version": "0.1.0",
                    "summary": "Synthetic helicopter asset deploy test",
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": stock_sha,
                    "plugin": {"dll": "qh400_heli.dll", "abi_version": 1, "priority": 20},
                    "assets": ["assets/qh400_mesh.qh4m", "assets/audio/rotor.wav"],
                    "conflicts": [],
                    "providers": [],
                }
                zpath = root / "qh400.zip"
                manifest_raw = json.dumps(manifest).encode("utf-8")
                files = {
                    "mod.json": manifest_raw,
                    "qh400_heli.dll": dll_bytes,
                    "assets/qh400_mesh.qh4m": mesh_bytes,
                    "assets/audio/rotor.wav": wav_bytes,
                }
                sums = "".join(f"{sha256_bytes(b)}  {k}\n" for k, b in sorted(files.items())).encode("utf-8")
                with zipfile.ZipFile(zpath, "w") as zf:
                    for k, b in files.items():
                        zf.writestr(k, b)
                    zf.writestr("SHA256SUMS", sums)

                pkg = core.import_mod_zip(zpath, data_dir)
                self.assertEqual(pkg.assets, ("assets/qh400_mesh.qh4m", "assets/audio/rotor.wav"))

                core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual((game_dir / "mods/qh400-helicopter/qh400_heli.dll").read_bytes(), dll_bytes)
                self.assertEqual((game_dir / "mods/qh400-helicopter/assets/qh400_mesh.qh4m").read_bytes(), mesh_bytes)
                self.assertEqual((game_dir / "mods/qh400-helicopter/assets/audio/rotor.wav").read_bytes(), wav_bytes)

                core.uninstall_from_steam(game_dir, data_dir)
                self.assertFalse((game_dir / "mods/qh400-helicopter").exists())
        finally:
            core.STOCK_EXE_SHA256 = old_stock_hash

    def test_cli_help_and_standalone_plugin_installers_help(self):
        scripts = [LOADER_DIR / "main.py", *sorted((ROOT / "mods").glob("*/install.py"))]
        self.assertGreaterEqual(len(scripts), 6)
        for script in scripts:
            res = subprocess.run([sys.executable, str(script), "--help"], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, f"{script}: {res.stderr}")

    def test_stock_manifest_well_formed(self):
        entries = core.load_stock_manifest(LOADER_DIR)
        self.assertEqual(len(entries), 136)
        self.assertEqual(entries["dirttown.exe"], core.STOCK_EXE_SHA256)
        self.assertTrue(sha256_file(LOADER_DIR / core.STOCK_MANIFEST))


if __name__ == "__main__":
    unittest.main(verbosity=2)
