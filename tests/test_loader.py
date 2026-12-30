"""Cross-platform unit tests for Dirt Town Native Mod Loader (v0.2.0 runtime plugin host)."""

from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
from dataclasses import replace
import io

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
from verify import STOCK_EXE_27140130_SHA256, STOCK_EXE_27290801_SHA256, sha256_bytes, sha256_file  # noqa: E402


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
    def test_explicit_unknown_host_trial(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game, kit, data, profile = root / "common/Dirt Town", root / "kit", root / "data", root / "profile"
            for folder in (game, kit / "runtime", profile):
                folder.mkdir(parents=True)
            host = make_synthetic_win64_dll(b"HOST")
            (kit / "runtime/version.dll").write_bytes(host)
            (game / "dirttown.exe").write_bytes(b"UNVERIFIED")
            make_synthetic_plugin_zip(root / "mod.zip", "pinned", "Pinned", "test.dll", core.STOCK_EXE_SHA256)
            pinned = core.import_mod_zip(root / "mod.zip", data)
            acf = root / "appmanifest_5275590.acf"
            for build in ("99999998", "99999999", "27366926", "27397682", "27427751", "27489676"):
                acf.write_text(f'"AppState" {{ "appid" "5275590" "buildid" "{build}" "UserConfig" {{ "BetaKey" "staging3" }} }}')
                args = game, [pinned], kit, data, LOADER_DIR
                with self.assertRaises(ValueError):
                    core.deploy_to_steam(*args, profile_dir=profile)
                if build in ("27366926", "27397682", "27427751", "27489676"):
                    label, report = core.inspect_mod_build_compatibility(game, [pinned], LOADER_DIR)
                    self.assertFalse(core.offer_host_trial(label, report, []))
                    with self.assertRaisesRegex(ValueError, "Verify the game files"):
                        core.deploy_to_steam(*args, profile_dir=profile, try_unknown_host=True)
                    continue
                label, report = core.inspect_mod_build_compatibility(game, [pinned], LOADER_DIR)
                self.assertIn(f"Staging3 {build}", label)
                self.assertTrue(core.offer_host_trial(label, report, []))
                self.assertFalse(core.offer_host_trial(label, report, ["external.dll"]))
                for selected in ([pinned], []):
                    state = core.deploy_to_steam(game, selected, kit, data, LOADER_DIR, profile_dir=profile, try_unknown_host=True)
                    self.assertTrue(state["survival_mode"] and state["unknown_host_trial"])
                    self.assertFalse(state["enabled_mods"])
                    self.assertEqual((game / "version.dll").read_bytes(), host)
                    self.assertFalse((game / "mods/pinned/test.dll").exists())
                core.uninstall_from_steam(game, data, profile_dir=profile)
                self.assertFalse((game / "version.dll").exists())
                self.assertEqual((game / "dirttown.exe").read_bytes(), b"UNVERIFIED")

    def test_staging_preview_uses_steam_format_without_granting_native_support(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            mods = []
            for fmt in (1, 2):
                path = root / f"machine{fmt}.zip"
                with zipfile.ZipFile(path, "w") as archive:
                    archive.writestr("mod.toml", f'format = {fmt}\nid = "machine{fmt}"\nname = "Machine {fmt}"\n')
                mods.append(core.import_mod_zip(path, root / "data"))
            rows = core.mod_build_compatibility(mods, "a" * 64, None, "staging3", steam_build="27397682")
            self.assertEqual([row.status for row in rows], ["Incompatible format", "Supported"])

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
            for mod_id, dependency in (("truck", "framework"), ("tow", "truck"), ("addon", "dlss")):
                archive = root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", stock_sha, requires=[dependency])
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

            with patch.object(core, "STOCK_EXE_SHA256", sha256_bytes(stock["dirttown.exe"])):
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
            kit_dir = root / "kit"
            kit_dir.mkdir()
            for mod_id, vendor in (("ingame-control", None), ("dlss", b"vendor")):
                archive = root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll",
                                          core.STOCK_EXE_SHA256, provider_bytes=vendor)
                core.import_mod_zip(archive, root)
            code = (
                f"import sys; from pathlib import Path; sys.path.insert(0, {str(LOADER_DIR)!r}); "
                "from PySide6.QtCore import Qt; from PySide6.QtWidgets import QApplication; from ui import Window; "
                f"app=QApplication([]); w=Window(Path({str(kit_dir)!r}), Path({td!r}), Path({str(LOADER_DIR)!r})); "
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

                z_opt = root / "core-optimizations.zip"
                z_mp = root / "multiplayer-optimizations.zip"
                make_synthetic_plugin_zip(
                    z_opt, "core-optimizations", "Core Optimizations",
                    "core_optimizations.dll", stock_sha, priority=60,
                )
                make_synthetic_plugin_zip(
                    z_mp, "multiplayer-optimizations", "Multiplayer Optimizations & 16-Player Co-op",
                    "multiplayer_optimizations.dll", stock_sha, priority=55,
                    requires=["core-optimizations"],
                )
                p_opt = core.import_mod_zip(z_opt, data_dir)
                p_mp = core.import_mod_zip(z_mp, data_dir)
                self.assertEqual(p_mp.requires, ("core-optimizations",))

                with self.assertRaises(ValueError) as ctx:
                    core.deploy_to_steam(game_dir, [p_mp], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertIn("requires core-optimizations", str(ctx.exception))
                self.assertFalse((game_dir / "version.dll").exists())

                state = core.deploy_to_steam(game_dir, [p_opt, p_mp], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual(state["enabled_mods"], ["core-optimizations", "multiplayer-optimizations"])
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

    def test_proton_user_reg_override_lifecycle(self):
        stock_bytes = b"SYNTH_STOCK_EXE_PROTON_" + bytes(range(256)) * 4
        stock_sha = sha256_bytes(stock_bytes)
        host_bytes = make_synthetic_win64_dll(b"VERSION_HOST_PROTON")
        initial_reg = (
            "WINE REGISTRY Version 2\n"
            "#arch=win64\n\n"
            "[Software\\\\Wine\\\\DllOverrides] 1795610932\n"
            "#time=1dd7cdb531059f2\n"
            '"vcruntime140"="native,builtin"\n\n'
            "[Software\\\\Wine\\\\Drivers] 1796410791\n"
            '"Audio"="pulse"\n'
        )

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            game_dir = root / "steamapps/common/Dirt Town"
            game_dir.mkdir(parents=True)
            (game_dir / "dirttown.exe").write_bytes(stock_bytes)
            data_dir = root / "loader-data"

            user_reg = root / f"steamapps/compatdata/{steam.APP_ID}/pfx/user.reg"
            user_reg.parent.mkdir(parents=True)
            user_reg.write_text(initial_reg, encoding="utf-8")

            # Non-steamapps directory must never touch host Steam prefixes.
            non_steam = root / "standalone/Dirt Town"
            non_steam.mkdir(parents=True)
            self.assertIsNone(core.find_proton_user_reg(non_steam))
            self.assertEqual(core.find_proton_user_reg(game_dir), user_reg.resolve())

            with patch.object(core.sys, "platform", "linux"):
                state = core.deploy_to_steam(game_dir, [], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertTrue(state["proton_override"])
                after_apply = user_reg.read_text(encoding="utf-8")
                self.assertIn('"vcruntime140"="native,builtin"\n"version"="native,builtin"\n\n[Software\\\\Wine\\\\Drivers]', after_apply)
                # Idempotent re-apply makes no duplicate lines.
                self.assertFalse(core.set_proton_version_override(user_reg, enabled=True))

                # Updating a conflicting override replaces it cleanly.
                user_reg.write_text(after_apply.replace('"version"="native,builtin"', '"version"="builtin"'), encoding="utf-8")
                self.assertTrue(core.set_proton_version_override(user_reg, enabled=True))
                self.assertIn('"version"="native,builtin"', user_reg.read_text(encoding="utf-8"))

                # Uninstall removes only the loader's version=native,builtin line.
                core.uninstall_from_steam(game_dir, data_dir)
                self.assertEqual(user_reg.read_text(encoding="utf-8"), initial_reg)

                # Missing DllOverrides section is appended cleanly when enabled.
                minimal_reg = "WINE REGISTRY Version 2\n#arch=win64\n"
                user_reg.write_text(minimal_reg, encoding="utf-8")
                self.assertFalse(core.set_proton_version_override(user_reg, enabled=False))
                self.assertTrue(core.set_proton_version_override(user_reg, enabled=True))
                self.assertEqual(
                    user_reg.read_text(encoding="utf-8"),
                    'WINE REGISTRY Version 2\n#arch=win64\n\n[Software\\\\Wine\\\\DllOverrides]\n"version"="native,builtin"\n',
                )

                # Symlinked user.reg is ignored safely without failing deployment.
                target_file = root / "outside.reg"
                target_file.write_text(initial_reg, encoding="utf-8")
                user_reg.unlink()
                user_reg.symlink_to(target_file)
                self.assertIsNone(core.find_proton_user_reg(game_dir, search_steam_roots=False))
                with self.assertRaises(ValueError):
                    core.set_proton_version_override(user_reg, enabled=True)
                self.assertEqual(target_file.read_text(encoding="utf-8"), initial_reg)

    def test_cli_help_and_standalone_plugin_installers_help(self):
        scripts = [LOADER_DIR / "main.py", *sorted((ROOT / "mods").glob("*/install.py"))]
        self.assertGreaterEqual(len(scripts), 6)
        for script in scripts:
            res = subprocess.run([sys.executable, str(script), "--help"], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, f"{script}: {res.stderr}")

    def test_stock_manifest_well_formed(self):
        entries = core.load_stock_manifest(LOADER_DIR)
        self.assertEqual(len(entries), 138)
        self.assertEqual(entries["dirttown.exe"], core.STOCK_EXE_SHA256)
        self.assertTrue(sha256_file(LOADER_DIR / core.STOCK_MANIFEST))

        legacy_entries = core.load_stock_manifest(LOADER_DIR, "stock-files-27140130.sha256")
        self.assertEqual(len(legacy_entries), 136)
        self.assertEqual(
            core.KNOWN_STOCK_BUILDS[legacy_entries["dirttown.exe"]],
            ("27140130", "stock-files-27140130.sha256"),
        )
        self.assertIn(
            ("27290801", "stock-files-27290801.sha256"),
            core.KNOWN_STOCK_BUILDS.values(),
        )
        self.assertEqual(core.KNOWN_STOCK_BUILDS[core.STOCK_EXE_27489676_SHA256],
                         ("27489676", "stock-files-27489676.sha256"))
        self.assertEqual(core._GAME_COMMITS[core.STOCK_EXE_27489676_SHA256], "6b14b4017d86")
        self.assertIn(core.STOCK_EXE_27489676_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core.KNOWN_STOCK_BUILDS[core.STOCK_EXE_27427751_SHA256],
                         ("27427751", "stock-files-27427751.sha256"))
        self.assertEqual(core._GAME_COMMITS[core.STOCK_EXE_27427751_SHA256], "a6b08be93651")
        self.assertIn(core.STOCK_EXE_27427751_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core.KNOWN_STOCK_BUILDS[core.STOCK_EXE_27397682_SHA256],
                         ("27397682", "stock-files-27397682.sha256"))
        self.assertEqual(core._GAME_COMMITS[core.STOCK_EXE_27397682_SHA256], "2d4db417ddf2")
        self.assertIn(core.STOCK_EXE_27397682_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core.KNOWN_STOCK_BUILDS[core.STOCK_EXE_27366926_SHA256],
                         ("27366926", "stock-files-27366926.sha256"))
        self.assertEqual(core._GAME_COMMITS[core.STOCK_EXE_27366926_SHA256], "25c710534b58")
        self.assertIn(core.STOCK_EXE_27366926_SHA256, core._EXPANDED_AVATAR_EXES)
        self.assertEqual(core.KNOWN_STOCK_BUILDS[core.STOCK_EXE_27314317_SHA256],
                         ("27314317", "stock-files-27314317.sha256"))
        self.assertEqual(core._GAME_COMMITS[core.STOCK_EXE_27314317_SHA256], "4b79ec0bbdee")
        self.assertIn(core.STOCK_EXE_27314317_SHA256, core._EXPANDED_AVATAR_EXES)
        for exe_sha, (build_id, manifest_name) in core.KNOWN_STOCK_BUILDS.items():
            with self.subTest(build_id=build_id):
                manifest = core.load_stock_manifest(LOADER_DIR, manifest_name)
                self.assertEqual(manifest["dirttown.exe"], exe_sha)
                self.assertEqual(core.detect_stock_build(exe_sha, LOADER_DIR), (build_id, manifest_name))

    def test_workshop_stock_manifests(self):
        for build, branch, exe, pack in (
            ("27601761", "staging4", core.STOCK_EXE_27601761_SHA256,
             "4e3f0d8235b2edabff4428042efad3ddb6e0b2b81a841d96b35f87382fa3458c"),
            ("27535554", "public", core.STOCK_EXE_27535554_SHA256,
             "3827dc4bd9906fdae0b8ac4317e82b9d4ef337016a0ad54e84db0d22aead9cb4"),
            ("27489676", "staging3", core.STOCK_EXE_27489676_SHA256,
             "63175137156f9b8da5f981251d6ab10bf6a5104baec3d94c67a52550e20d2704"),
            ("27427751", "staging3", core.STOCK_EXE_27427751_SHA256,
             "6d9c05540d34d9bba3d0c088329add2ef46ff1cf2b46156cf885aabac5c58a8c"),
            ("27397682", "staging3", core.STOCK_EXE_27397682_SHA256,
             "33a5d5340f536eb57015924880b116720e0b58479eee9be055ba4ead196287b3"),
            ("27366926", "public", core.STOCK_EXE_27366926_SHA256,
             "fe1d13fd40eba34f324d5a571d3856a35e6f75bfa8083e9235ca8c1be89ce6aa"),
        ):
            with self.subTest(build=build):
                stock = core.load_stock_manifest(LOADER_DIR, f"stock-files-{build}.sha256")
                self.assertEqual(len(stock), 139)
                self.assertEqual(stock["dirttown.exe"], exe)
                self.assertEqual(stock["data.pack"], pack)
                self.assertEqual(core.expected_official_format_for_build(build, branch), 2)

    def test_first_party_profile_pairs_cover_every_known_build(self):
        expected = {build: sha for sha, (build, _) in core.KNOWN_STOCK_BUILDS.items()}
        for path in (ROOT / "mods").glob("*/mod.json"):
            manifest = json.loads(path.read_text(encoding="utf-8"))
            with self.subTest(mod=manifest["id"]):
                builds = manifest["supported_steam_builds"]
                hashes = manifest["supported_exe_sha256"]
                from scripts.release_policy import PARTIAL_SUPPORT_BUILDS
                supported = {bid: sha for bid, sha in expected.items()
                             if bid not in PARTIAL_SUPPORT_BUILDS or manifest["id"] in PARTIAL_SUPPORT_BUILDS[bid]}
                self.assertEqual(len(builds), len(supported))
                self.assertEqual(dict(zip(builds, hashes, strict=True)), supported)

    def test_multi_build_and_allow_unknown_build_support(self):
        exe_new = b"SYNTH_NEW_BUILD_EXE_" + bytes(range(64))
        exe_old = b"SYNTH_OLD_BUILD_EXE_" + bytes(range(64))
        exe_future = b"SYNTH_FUTURE_BUILD_EXE_" + bytes(range(64))
        sha_new = sha256_bytes(exe_new)
        sha_old = sha256_bytes(exe_old)
        sha_future = sha256_bytes(exe_future)
        host_bytes = make_synthetic_win64_dll(b"HOST_MULTI")
        dll_bytes = make_synthetic_win64_dll(b"PLUGIN_MULTI")

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", sha_new), patch.dict(
            core.KNOWN_STOCK_BUILDS,
            {
                sha_new: ("27184849", "stock-files.sha256"),
                sha_old: ("27140130", "stock-files-27140130.sha256"),
            },
            clear=True,
        ):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            data_dir = root / "data"

            manifest = {
                "schema": 2,
                "id": "dual-mod",
                "name": "Dual Build Mod",
                "version": "0.4.0",
                "summary": "Supports both builds",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": sha_new,
                "supported_steam_builds": ["27184849", "27140130"],
                "supported_exe_sha256": [sha_new, sha_old],
                "plugin": {"dll": "dual_mod.dll", "abi_version": 1, "priority": 50},
                "conflicts": [],
                "providers": [],
            }
            zpath = root / "dual.zip"
            with zipfile.ZipFile(zpath, "w") as zf:
                zf.writestr("mod.json", json.dumps(manifest))
                zf.writestr("dual_mod.dll", dll_bytes)
            pkg = core.import_mod_zip(zpath, data_dir)
            self.assertEqual(pkg.supported_exe_sha256, (sha_new, sha_old))
            self.assertTrue(pkg.supports_exe(sha_new))
            self.assertTrue(pkg.supports_exe(sha_old))
            self.assertFalse(pkg.supports_exe(sha_future))

            fwd_manifest = dict(manifest, id="fwd-mod", name="Forward Compat Mod", allow_unknown_build=True)
            fwd_zpath = root / "fwd.zip"
            with zipfile.ZipFile(fwd_zpath, "w") as zf:
                zf.writestr("mod.json", json.dumps(fwd_manifest))
                zf.writestr("dual_mod.dll", dll_bytes)
            pkg_fwd = core.import_mod_zip(fwd_zpath, data_dir)
            self.assertTrue(pkg_fwd.allow_unknown_build)
            self.assertTrue(pkg_fwd.supports_exe(sha_future))

            for label, exe_bytes, exe_sha, expected_build, expected_manifest in (
                ("new", exe_new, sha_new, "27184849", "stock-files.sha256"),
                ("old", exe_old, sha_old, "27140130", "stock-files-27140130.sha256"),
            ):
                gdir = root / f"game_{label}"
                gdir.mkdir()
                (gdir / "dirttown.exe").write_bytes(exe_bytes)
                self.assertEqual(core.detect_stock_build(exe_sha, LOADER_DIR), (expected_build, expected_manifest))
                state = core.deploy_to_steam(gdir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual(state["build_id"], expected_build)
                self.assertEqual((gdir / "mods/dual-mod/dual_mod.dll").read_bytes(), dll_bytes)

    def test_release_auto_discovery_and_all_mods_bundle(self):
        import importlib.util

        spec = importlib.util.spec_from_file_location("dt_build_release", ROOT / "scripts/build_release.py")
        assert spec and spec.loader
        br = importlib.util.module_from_spec(spec)
        sys.modules["dt_build_release"] = br
        spec.loader.exec_module(br)

        plugins, shader_packs = br.discover_release_specs(ROOT)
        plugin_slugs = {p.slug for p in plugins}
        clean_dirs = {s.slug: s.clean_subdir for s in shader_packs}
        self.assertTrue({"core-optimizations", "multiplayer-optimizations", "dlss", "fsr"} <= plugin_slugs)
        self.assertNotIn("tow-optimization", plugin_slugs)
        self.assertEqual(clean_dirs["materials"], "shaders_clean")

        host_bytes = make_synthetic_win64_dll(b"HOST_BUNDLE")
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # Auto-discovery picks up a newly added mod under mods/<slug>/ without editing scripts.
            syn_root = root / "syn-repo"
            (syn_root / "mods/new-cool-mod").mkdir(parents=True)
            (syn_root / "mods/new-cool-mod/mod.json").write_text(
                json.dumps({"schema": 2, "id": "new-cool-mod", "plugin": {"dll": "new_cool.dll", "abi_version": 1}}),
                encoding="utf-8",
            )
            (syn_root / "mods/new-cool-mod/build.py").write_text("def build_plugin_dll(out): pass\n", encoding="utf-8")
            syn_plugins, syn_packs = br.discover_release_specs(syn_root)
            self.assertEqual([p.slug for p in syn_plugins], ["new-cool-mod"])
            self.assertEqual(syn_plugins[0].zip_stem, "dirt-town-new-cool-mod")
            self.assertFalse(syn_plugins[0].needs_dxc)
            self.assertEqual(syn_packs, ())

            # Build synthetic standalone mod ZIPs (ordinary mod + mutually exclusive vendor-DLL dlss & fsr).
            def make_mod_zip(mid: str, dll_name: str, conflicts: list[str], providers: list[dict]) -> Path:
                m = {
                    "schema": 2,
                    "id": mid,
                    "name": mid.upper(),
                    "version": "0.4.2",
                    "summary": f"Synthetic {mid}",
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": core.STOCK_EXE_SHA256,
                    "plugin": {"dll": dll_name, "abi_version": 1, "priority": 50},
                    "conflicts": conflicts,
                    "providers": providers,
                }
                zpath = root / f"{mid}.zip"
                images = {}
                if mid == "core-opt":
                    m["media"] = {
                        "cover": "media/cover.png",
                        "gallery": [{"path": "media/shot.png", "caption": "Original capture"}],
                        "comparisons": [
                            {"before": "media/before.png", "after": "media/copy.png"},
                            {"before": "media/before.png", "after": "media/different.png"},
                            {"before": "media/before.png", "after": "media/cover.png"},
                        ],
                    }
                    for image, value in (("before", 0), ("shot", 1), ("copy", 1), ("cover", 1), ("different", 2)):
                        images[f"media/{image}.png"] = (b"\x89PNG\r\n\x1a\n" + bytes([value]) * 20, 0o644)
                br.write_zip(zpath, {
                    **images,
                    "mod.json": (json.dumps(m).encode("utf-8"), 0o644),
                    dll_name: (make_synthetic_win64_dll(mid.encode("ascii")), 0o644),
                })
                return zpath

            z_core = make_mod_zip("core-opt", "core_opt.dll", [], [])
            z_dlss = make_mod_zip(
                "dlss",
                "dlss.dll",
                ["fsr"],
                [{"id": "ngx", "filename": "nvngx_dlss.dll", "label": "DLSS", "sha256": "a" * 64, "required": True}],
            )
            z_fsr = make_mod_zip(
                "fsr",
                "fsr.dll",
                ["dlss"],
                [{"id": "fsr", "filename": "amd_fidelityfx_upscaler_dx12.dll", "label": "FSR", "sha256": "b" * 64, "required": True}],
            )

            host_dll = root / "version.dll"
            host_dll.write_bytes(host_bytes)
            out_dir = root / "out"
            bundle_zip, _, _, bundled_mods = br.build_all_mods_bundle_zip(
                out_dir, host_dll, [z_core, z_dlss, z_fsr], root / "work", version="0.4.2"
            )
            self.assertEqual(len(bundled_mods), 3)

            # Verify extracted bundle discovers all 3 mods from kit_dir/mods and keeps dlss & fsr unchecked/selectable.
            extracted = root / "extracted-bundle"
            with zipfile.ZipFile(bundle_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("runtime/version.dll", names)
                self.assertIn("mods/core-opt/core_opt.dll", names)
                self.assertIn("mods/dlss/dlss.dll", names)
                self.assertIn("mods/fsr/fsr.dll", names)
                self.assertFalse(any(n.lower().endswith(("nvngx_dlss.dll", "amd_fidelityfx_upscaler_dx12.dll", "dirttown.exe")) for n in names))
                zf.extractall(extracted)

            discovered = core.discover_mods(extracted, root / "empty-data")
            self.assertEqual({m.id for m in discovered}, {"core-opt", "dlss", "fsr"})
            media = next(m for m in discovered if m.id == "core-opt").media
            self.assertEqual(len(media.comparisons), 3)
            self.assertIn("mods/core-opt/media/cover.png", names)
            self.assertEqual(media.comparisons[0].after_path, media.gallery[0].path)
            self.assertEqual(media.comparisons[1].after_rel, "media/different.png")
            self.assertNotIn("mods/core-opt/media/copy.png", names)
            with zipfile.ZipFile(z_core) as standalone:
                self.assertIn("media/copy.png", standalone.namelist())
                self.assertEqual(media.gallery[0].path.read_bytes(), standalone.read("media/copy.png"))
            defaults = {m.id: core.default_enabled_for_mod(m, extracted) for m in discovered}
            self.assertEqual(defaults, {"core-opt": True, "dlss": False, "fsr": False})

            # Forbidden vendor DLL inside a candidate mod ZIP is rejected by bundle staging.
            bad_zip = root / "bad.zip"
            br.write_zip(bad_zip, {
                "mod.json": (json.dumps({"id": "bad"}).encode("utf-8"), 0o644),
                "nvngx_dlss.dll": (b"MZfake", 0o644),
            })
            with self.assertRaises(ValueError):
                br.stage_mod_zips_for_bundle([bad_zip], root / "bad-stage")

    def test_reconcile_mod_selection_inductive_closure_and_cross_domain_inspect(self):
        def pkg(mid: str, *, requires: tuple[str, ...] = (), conflicts: tuple[str, ...] = (), shader: bool = False):
            root_dir = Path("/tmp") / mid
            sp = core.ShaderPackSpec(
                patches_dir="patches",
                mod_toml="mod.toml",
                atlas=None,
                patch_files=("terrain_fs.dxilpatch",),
                priority=50,
            ) if shader else None
            return core.ModPackage(
                id=mid,
                name=mid,
                version="1.0.0",
                summary=mid,
                steam_app_id="5275590",
                steam_build_id=core.BUILD_ID,
                stock_exe_sha256=core.STOCK_EXE_SHA256,
                plugin_dll=None if shader else (root_dir / f"{mid}.dll"),
                plugin_dll_name="" if shader else f"{mid}.dll",
                abi_version=0 if shader else 1,
                default_priority=50,
                conflicts=conflicts,
                providers=(),
                root_dir=root_dir,
                requires=requires,
                recommended=(),
                assets=(),
                shader_pack=sp,
                supported_exe_sha256=(core.STOCK_EXE_SHA256,),
                supported_builds=(core.BUILD_ID,),
                allow_unknown_build=False,
            )

        mods = [
            pkg("core-optimizations"),
            pkg("multiplayer-optimizations", requires=("core-optimizations",)),
            pkg("material-runtime"),
            pkg("materials-combined", requires=("material-runtime",), shader=True),
            pkg("textures-atlas", requires=("material-runtime",), shader=True),
            pkg("dlss", conflicts=("fsr",)),
            pkg("fsr", conflicts=("dlss",)),
            pkg("orphan-addon", requires=("missing-dep",)),
        ]

        # 1. Checking multiplayer-optimizations automatically pulls in core-optimizations.
        sel, notes = core.reconcile_mod_selection(mods, {"multiplayer-optimizations"}, toggled_id="multiplayer-optimizations", toggled_state=True)
        self.assertEqual(sel, {"core-optimizations", "multiplayer-optimizations"})
        self.assertTrue(any("core-optimizations" in n for n in notes))

        # 2. Unchecking core-optimizations transitively unchecks multiplayer-optimizations.
        sel2, notes2 = core.reconcile_mod_selection(mods, sel - {"core-optimizations"}, toggled_id="core-optimizations", toggled_state=False)
        self.assertEqual(sel2, set())
        self.assertTrue(any("multiplayer-optimizations" in n for n in notes2))

        # 3. Unchecking material-runtime unchecks dependent shader packs.
        mat_sel = {"material-runtime", "materials-combined", "textures-atlas"}
        sel3, notes3 = core.reconcile_mod_selection(mods, mat_sel - {"material-runtime"}, toggled_id="material-runtime", toggled_state=False)
        self.assertEqual(sel3, set())
        self.assertEqual(len(notes3), 2)

        # 4. Checking fsr automatically unchecks mutually exclusive dlss (symmetric conflict).
        sel4, notes4 = core.reconcile_mod_selection(mods, {"dlss", "fsr"}, toggled_id="fsr", toggled_state=True)
        self.assertEqual(sel4, {"fsr"})
        self.assertTrue(any("dlss" in n for n in notes4))

        # 5. Mod whose requirement is missing cannot be enabled.
        sel5, notes5 = core.reconcile_mod_selection(mods, {"orphan-addon"}, toggled_id="orphan-addon", toggled_state=True)
        self.assertEqual(sel5, set())
        self.assertTrue(any("missing-dep" in n for n in notes5))

        # 6. Startup reconciliation (no toggled_id) drops conflicting/unsatisfied entries deterministically.
        sel6, _ = core.reconcile_mod_selection(mods, {"dlss", "fsr", "materials-combined"})
        self.assertIn("dlss", sel6)
        self.assertNotIn("fsr", sel6)
        self.assertNotIn("materials-combined", sel6)

        # 7. format_mod_summary exposes requires & conflicts metadata clearly.
        self.assertIn("Requires: core-optimizations", core.format_mod_summary(mods[1]))
        self.assertIn("Conflicts with: fsr", core.format_mod_summary(mods[5]))
        summary_with_active = core.format_mod_summary(mods[5], mods=mods, enabled_ids={"fsr"})
        self.assertIn("Conflicts with: fsr (fsr) [active", summary_with_active)
        self.assertEqual([m.id for m in core.active_conflicts_for("dlss", mods, {"fsr"})], ["fsr"])

        # 8. inspect_game prunes dependent shader packs when F6 ingame choices disable material-runtime.
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game_dir = root / "game"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"FAKE_EXE")
            (game_dir / "version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            kit_dir = root / "kit"
            kit_dir.mkdir()
            desktop_mods = ["material-runtime", "materials-combined", "textures-atlas", "core-optimizations"]
            for m in mods:
                if m.id in desktop_mods:
                    mdir = game_dir / "mods" / m.id
                    mdir.mkdir(parents=True)
                    (mdir / "mod.json").write_text(
                        json.dumps({"id": m.id, "requires": list(m.requires)}),
                        encoding="utf-8",
                    )
            (game_dir / core.STATE_FILENAME).write_text(
                json.dumps({"enabled_mods": desktop_mods, "managed_mods": desktop_mods}),
                encoding="utf-8",
            )
            # Simulate desktop dt_mods.toml + F6 dt_mods_choices.toml disabling material-runtime.
            # Write exact UTF-8 LF bytes so Windows CRLF translation never mismatches cfg_sha.
            cfg_bytes = b'[enabled]\n"core-optimizations" = true\n"material-runtime" = true\n'
            (game_dir / core.CONFIG_FILENAME).write_bytes(cfg_bytes)
            cfg_sha = core.sha256_bytes(cfg_bytes)
            (game_dir / core.INGAME_CONFIG_FILENAME).write_text(
                f"{core.INGAME_HEADER}{cfg_sha}\n[enabled]\n"
                '"core-optimizations" = true\n'
                '"material-runtime" = false\n',
                encoding="utf-8",
                newline="\n",
            )
            status = core.inspect_game(game_dir, kit_dir, LOADER_DIR)
            self.assertEqual(status.active_mods, ("core-optimizations",))

    def test_modified_data_pack_foreign_host_chainload_and_third_party_coexistence(self) -> None:
        """Verify non-fatal modified data.pack, foreign version.dll auto-chainload + restore, and mods/ coexistence."""
        stock_exe = b"FAKE_STOCK_EXE_COMPAT"
        stock_exe_sha = core.sha256_bytes(stock_exe)
        stock_pack = b"DIGP_STOCK_PACK"
        stock_pack_sha = core.sha256_bytes(stock_pack)
        stock_shader = b"DXBC_STOCK_SHADER"
        stock_shader_sha = core.sha256_bytes(stock_shader)

        host_bytes = make_synthetic_win64_dll(b"OUR_HOST_V043")
        foreign_bytes = make_synthetic_win64_dll(b"THIRD_PARTY_VEILEDNET")
        extra_chain_bytes = make_synthetic_win64_dll(b"EXTRA_TRAINER_DLL")
        winmm_bytes = make_synthetic_win64_dll(b"ENHANCED_CTRL_WINMM")
        plugin_bytes = make_synthetic_win64_dll(b"PLUGIN_COMPAT")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            loader_dir = root / "loader_cfg"
            data_dir = root / "loader_data"
            game_dir = root / "Dirt Town"
            for d in (kit_dir / "runtime", loader_dir, data_dir, game_dir / "shaders", game_dir / "mods/kenworth"):
                d.mkdir(parents=True)

            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            (loader_dir / core.STOCK_MANIFEST).write_text(
                f"{stock_exe_sha}  dirttown.exe\n"
                f"{stock_pack_sha}  data.pack\n"
                f"{stock_shader_sha}  shaders/world.dxil\n",
                encoding="utf-8",
            )

            # Game dir has stock exe + stock shader, MODIFIED data.pack, foreign version.dll, winmm.dll, and third-party mods.
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "data.pack").write_bytes(b"DIGP_MODIFIED_BY_OTHER_MANAGER")
            (game_dir / "shaders/world.dxil").write_bytes(stock_shader)
            (game_dir / "version.dll").write_bytes(foreign_bytes)
            (game_dir / "extra_trainer.dll").write_bytes(extra_chain_bytes)
            (game_dir / "winmm.dll").write_bytes(winmm_bytes)
            (game_dir / "mods/kenworth/mod.toml").write_text('name = "Kenworth"\n', encoding="utf-8")
            (game_dir / "mods/hud.zip").write_bytes(b"PK\x05\x06" + b"\0" * 18)

            # Stage one managed plugin.
            mod_src = kit_dir / "mods/sample-mod"
            mod_src.mkdir(parents=True)
            (mod_src / "sample.dll").write_bytes(plugin_bytes)
            (mod_src / "mod.json").write_text(
                json.dumps({
                    "schema": 2,
                    "id": "sample-mod",
                    "name": "Sample Mod",
                    "version": "0.1.0",
                    "steam_app_id": "5275590",
                    "steam_build_id": "27184849",
                    "stock_exe_sha256": stock_exe_sha,
                    "plugin": {"dll": "sample.dll", "abi_version": 1, "priority": 50},
                }),
                encoding="utf-8",
            )
            pkg = core.load_mod_manifest(mod_src)

            from unittest import mock
            with mock.patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha), \
                 mock.patch.object(core, "KNOWN_STOCK_BUILDS", {stock_exe_sha: ("27184849", core.STOCK_MANIFEST)}):
                # 1. Pre-deploy inspection detects foreign version.dll, modified data.pack, and third-party items.
                st_pre = core.inspect_game(game_dir, kit_dir, loader_dir)
                self.assertTrue(st_pre.exe_is_stock)
                self.assertFalse(st_pre.host_installed)
                self.assertTrue(st_pre.foreign_host_dll)
                self.assertTrue(st_pre.data_pack_modified)
                self.assertIn("winmm.dll", st_pre.third_party_items)
                self.assertIn("mods/kenworth (mod.toml)", st_pre.third_party_items)
                self.assertIn("mods/hud.zip", st_pre.third_party_items)
                self.assertIn("Third-party version.dll", core.format_game_status(st_pre))
                self.assertIn("Modified data.pack", core.format_game_status(st_pre))

                # 2. Invalid chainload names are rejected before touching game_dir.
                for bad_name in ("version.dll", "VERSION.DLL", "../escape.dll", "sub/a.dll", "tool.exe"):
                    with self.assertRaises(ValueError):
                        core.deploy_to_steam(
                            game_dir, [pkg], kit_dir, data_dir, loader_dir,
                            chainload_dlls=[bad_name], verify_depot=True,
                        )
                self.assertEqual((game_dir / "version.dll").read_bytes(), foreign_bytes)

                # 3. Deploy succeeds despite modified data.pack, preserves foreign version.dll, and writes [chainload].
                state = core.deploy_to_steam(
                    game_dir, [pkg], kit_dir, data_dir, loader_dir,
                    chainload_dlls=["extra_trainer.dll"], verify_depot=True,
                )
                self.assertTrue(state["data_pack_modified"])
                self.assertEqual(state["chainload_dlls"], [core.PRESERVED_FOREIGN_HOST_NAME, "extra_trainer.dll"])
                self.assertEqual(state["preserved_foreign_host"], core.PRESERVED_FOREIGN_HOST_NAME)
                self.assertEqual((game_dir / "version.dll").read_bytes(), host_bytes)
                self.assertEqual((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).read_bytes(), foreign_bytes)
                toml_text = (game_dir / core.CONFIG_FILENAME).read_text(encoding="utf-8")
                self.assertIn("[chainload]", toml_text)
                self.assertIn(f'"{core.PRESERVED_FOREIGN_HOST_NAME}" = true', toml_text)
                self.assertIn('"extra_trainer.dll" = true', toml_text)
                self.assertTrue(any("data.pack" in w for w in state["warnings"]))
                self.assertTrue(any("Preserved existing third-party version.dll" in w for w in state["warnings"]))

                # 4. Post-deploy inspection shows our host active + chainload list + preserved third-party items.
                st_post = core.inspect_game(game_dir, kit_dir, loader_dir)
                self.assertTrue(st_post.host_installed)
                self.assertFalse(st_post.foreign_host_dll)
                self.assertEqual(st_post.chainload_dlls, (core.PRESERVED_FOREIGN_HOST_NAME, "extra_trainer.dll"))
                self.assertEqual(st_post.preserved_foreign_host, core.PRESERVED_FOREIGN_HOST_NAME)

                # 5. Modifying a HARD stock file (shader) STILL fails depot verification cleanly!
                (game_dir / "shaders/world.dxil").write_bytes(b"TAMPERED_SHADER")
                with self.assertRaisesRegex(ValueError, "shaders/world.dxil"):
                    core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=True)
                (game_dir / "shaders/world.dxil").write_bytes(stock_shader)

                # 6. Uninstall removes our host & managed mod, restores foreign version.dll, and keeps all third-party items!
                res = core.uninstall_from_steam(game_dir, data_dir)
                self.assertTrue(res["restored_foreign_host"])
                self.assertEqual((game_dir / "version.dll").read_bytes(), foreign_bytes)
                self.assertFalse((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).exists())
                self.assertFalse((game_dir / "mods/sample-mod").exists())
                self.assertFalse((game_dir / "dt_mods/sample-mod").exists())
                self.assertEqual((game_dir / "winmm.dll").read_bytes(), winmm_bytes)
                self.assertTrue((game_dir / "mods/kenworth/mod.toml").is_file())
                self.assertTrue((game_dir / "mods/hud.zip").is_file())

    def test_steam_branch_and_profile_dir_discovery(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            steamapps = root / "steamapps"
            game_dir = steamapps / "common" / "Dirt Town"
            game_dir.mkdir(parents=True)

            # Missing appmanifest returns (None, None).
            self.assertEqual(steam.detect_steam_branch(game_dir), (None, None))

            # Default public branch when BetaKey is absent.
            acf = steamapps / "appmanifest_5275590.acf"
            acf.write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27184849"\n  "installdir" "Dirt Town"\n}\n',
                encoding="utf-8",
            )
            self.assertEqual(steam.detect_steam_branch(game_dir), ("public", "27184849"))

            # Staging branch from UserConfig.BetaKey.
            acf.write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27236198"\n'
                '  "UserConfig"\n  {\n    "BetaKey" "staging"\n  }\n}\n',
                encoding="utf-8",
            )
            self.assertEqual(steam.detect_steam_branch(game_dir), ("staging", "27236198"))

            # Linux/Proton profile discovery finds numeric account folders and ignores non-numeric dirs.
            proton_dt = (
                steamapps / "compatdata" / "5275590" / "pfx" / "drive_c" / "users"
                / "steamuser" / "AppData" / "Roaming" / "Dirt Town"
            )
            (proton_dt / "222333444").mkdir(parents=True)
            (proton_dt / "111222333").mkdir(parents=True)
            (proton_dt / "not_numeric").mkdir(parents=True)
            with patch.object(steam.sys, "platform", "linux"):
                profs = steam.discover_profile_dirs(game_dir)
                self.assertEqual(
                    profs,
                    sorted([(proton_dt / "111222333").resolve(), (proton_dt / "222333444").resolve()]),
                )

            # Windows profile discovery reads %APPDATA%\Dirt Town\<account_id>.
            win_appdata = root / "WinAppData"
            (win_appdata / "Dirt Town" / "555666777").mkdir(parents=True)
            with patch.object(steam.sys, "platform", "win32"), patch.dict(os.environ, {"APPDATA": str(win_appdata)}):
                self.assertEqual(
                    steam.discover_profile_dirs(game_dir),
                    [(win_appdata / "Dirt Town" / "555666777").resolve()],
                )

            # Missing dirs never crash.
            with patch.object(steam.sys, "platform", "linux"):
                self.assertEqual(steam.discover_profile_dirs(root / "nonexistent/common/Dirt Town"), [])

    def test_check_package_resolves_dependencies_without_using_the_installed_library(self):
        import main as cli

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data = root / "data"
            (data / "mods").mkdir(parents=True)
            (data / "mods/marker").write_bytes(b"existing library")
            check_zip = root / "main.zip"
            required_zip = root / "required.zip"
            folder = root / "Unpacked Main"
            primary_sha = STOCK_EXE_27140130_SHA256
            make_synthetic_plugin_zip(check_zip, "main-mod", "Main", "main.dll", primary_sha, requires=["required"])
            make_synthetic_plugin_zip(required_zip, "required", "Required", "required.dll", primary_sha)
            with zipfile.ZipFile(check_zip) as archive:
                archive.extractall(folder)

            def run(*args):
                with redirect_stdout(io.StringIO()) as output:
                    status = cli.main(["--data", str(data), "check-package", "--json", str(folder), *args])
                return status, json.loads(output.getvalue())

            status, result = run()
            self.assertEqual(status, 1)
            self.assertTrue(any("requires required" in message for message in result["errors"]))
            status, result = run("--dependency", str(required_zip), "--build", "27140130")
            self.assertEqual(status, 0)
            self.assertTrue(result["valid"])
            self.assertEqual(result["mod_id"], "main-mod")
            self.assertEqual(len(result["untrusted_dlls"]), 2)
            self.assertEqual([entry["build_id"] for entry in result["builds"]],
                             sorted(build for build, _ in core.KNOWN_STOCK_BUILDS.values()))
            self.assertEqual(list(data.iterdir()), [data / "mods"])
            self.assertEqual(list((data / "mods").iterdir()), [data / "mods/marker"])
            self.assertEqual((data / "mods/marker").read_bytes(), b"existing library")
            self.assertFalse((folder / ".dt-pkg.json").exists())
            status, result = run("--dependency", str(required_zip), "--build", "27290801")
            self.assertEqual(status, 1)
            self.assertIn("the manifest excludes", " ".join(result["errors"]).lower())

            make_synthetic_plugin_zip(required_zip, "required", "Required", "required.dll", primary_sha,
                                      requires=["main-mod"])
            status, result = run("--dependency", str(required_zip))
            self.assertEqual(status, 1)
            self.assertTrue(any("Dependency cycle" in message for message in result["errors"]))
            (folder / "main.dll").write_bytes(b"tampered")
            status, result = run()
            self.assertEqual(status, 1)
            self.assertIn("checksum mismatch", result["errors"][0])

    def test_check_package_reports_missing_assets_and_official_format_compatibility(self):
        from package_check import check_package

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            source = root / "broken.zip"
            make_synthetic_plugin_zip(source, "bad-assets", "Broken", "mod.dll", STOCK_EXE_27140130_SHA256)
            with zipfile.ZipFile(source) as archive:
                manifest = json.loads(archive.read("mod.json"))
                manifest["assets"] = ["assets/missing.bin"]
                dll = archive.read("mod.dll")
            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("mod.json", json.dumps(manifest))
                archive.writestr("mod.dll", dll)
            report = check_package(source, (), (), LOADER_DIR)
            self.assertFalse(report.valid)
            self.assertIn("Missing or invalid declared asset", report.errors[0])

            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("assets/one.bin", b"one")
                archive.writestr("Assets/two.bin", b"two")
            report = check_package(source, (), (), LOADER_DIR)
            self.assertFalse(report.valid)
            self.assertIn("Conflicting archive paths", report.errors[0])

            official = root / "Official"
            official.mkdir()
            (official / "mod.toml").write_text('format = 2\nid = "stock-mod"\nversion = 1\n')
            self.assertTrue(check_package(official, (), ("27290801",), LOADER_DIR).valid)
            report = check_package(official, (), ("27184849",), LOADER_DIR)
            self.assertFalse(report.valid)
            self.assertIn("does not load official machine packages", report.errors[0])

    def test_check_package_requires_shader_deltas_for_claimed_builds(self):
        from package_check import check_package

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            source = root / "sample"
            (source / "patches").mkdir(parents=True)
            manifest = {
                "schema": 2, "id": "shader-test", "name": "Shader Test",
                "steam_build_id": "27184849", "stock_exe_sha256": core.STOCK_EXE_SHA256,
                "supported_steam_builds": ["27290801"],
                "supported_exe_sha256": [STOCK_EXE_27290801_SHA256],
                "shader_pack": {"patches_dir": "patches", "mod_toml": "mod.toml"},
            }
            (source / "mod.json").write_text(json.dumps(manifest))
            (source / "mod.toml").write_text("name = 'Shader Test'\n")
            public_shader, staging_shader = b"stock public code", b"stock staging code"
            (source / "patches/test_fs.dxilpatch").write_bytes(
                core.dxilpatch.build_dxil_patch(public_shader, b"changed code"),
            )
            for _, (build, name) in core.KNOWN_STOCK_BUILDS.items():
                digest = sha256_bytes(staging_shader if build == "27290801" else public_shader)
                (root / name).write_text(f"{digest}  shaders/test_fs.dxil\n")
            report = check_package(source, (), (), root)
            self.assertFalse(report.valid)
            self.assertIn("no patches/test_fs patch for Steam build 27290801", report.errors[0])
            (source / "patches/test_fs.27290801.dxilpatch").write_bytes(
                core.dxilpatch.build_dxil_patch(staging_shader, b"changed code"),
            )
            self.assertTrue(check_package(source, (), (), root).valid)

    def test_local_folder_import_checks_payload_before_replacing_the_installed_mod(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            archive = root / "sample.zip"
            source = root / "Extracted Mod.zip"
            data = root / "data"
            dll = make_synthetic_plugin_zip(archive, "sample", "Sample", "sample.dll", "a" * 64)
            with zipfile.ZipFile(archive) as zf:
                zf.extractall(source / "mods/sample")
            approve = unittest.mock.Mock(return_value=False)
            with self.assertRaises(core.ModImportCancelled):
                core.import_mod_source(source, data, confirm_dlls=approve)
            approve.assert_called_once_with(
                [core.UntrustedDllEntry("mods/sample/sample.dll", "Native mod DLL", source.name, sha256_bytes(dll))],
                False,
            )
            self.assertFalse((data / "mods/sample").exists())
            pkg = core.import_mod_source(source, data, confirm_dlls=lambda *_: True)
            self.assertEqual(pkg.id, "sample")
            self.assertEqual((pkg.root_dir / "sample.dll").read_bytes(), dll)
            (source / "mods/sample/sample.dll").write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "checksum mismatch"):
                core.import_mod_source(source, data, confirm_dlls=approve)
            self.assertEqual((pkg.root_dir / "sample.dll").read_bytes(), dll)
            self.assertEqual(approve.call_count, 1)

    def test_local_import_rejects_links_collisions_and_oversize(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data = root / "data"
            source = root / "Extracted"
            source.mkdir()
            payload = source / "asset.bin"
            payload.write_bytes(b"0123456789")
            with patch.object(core, "MAX_IMPORT_BYTES", 9), self.assertRaisesRegex(ValueError, "size limit"):
                core.import_mod_source(source, data)

            collision = source / "ASSET.BIN"
            if not collision.exists():
                collision.mkdir()
                with self.assertRaisesRegex(ValueError, "case-insensitive import paths"):
                    core.import_mod_source(source, data)
                collision.rmdir()

            link = source / "other.bin"
            try:
                link.symlink_to(payload)
            except OSError as error:
                self.skipTest(f"Cannot create a symlink: {error}")
            with self.assertRaisesRegex(ValueError, "Links and junctions"):
                core.import_mod_source(source, data)
            alias = root / "alias"
            alias.symlink_to(source, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, "Links and junctions"):
                core.import_mod_source(alias, data)
            self.assertFalse(data.exists())

    def test_loose_dll_requires_explicit_consent_from_core_and_cli(self):
        import main as cli

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data = root / "data"
            source = root / "Custom HUD.DLL"
            payload = make_synthetic_win64_dll(b"CUSTOM_HUD")
            source.write_bytes(payload)
            with self.assertRaisesRegex(ValueError, "explicit approval"):
                core.import_mod_source(source, data)
            decline = unittest.mock.Mock(return_value=False)
            with self.assertRaises(core.ModImportCancelled):
                core.import_mod_source(source, data, confirm_dlls=decline)
            decline.assert_called_once_with(
                [core.UntrustedDllEntry(source.name, "Chainload DLL", source.name, sha256_bytes(payload))],
                True,
            )
            args = ["--data", str(data), "import", str(source)]
            with redirect_stdout(io.StringIO()) as output, redirect_stderr(io.StringIO()) as error:
                self.assertEqual(cli.main(args), 1)
                self.assertIn(sha256_bytes(payload)[:12], output.getvalue())
                self.assertIn("--load-dll-anyway", error.getvalue())
            self.assertEqual(list((data / "mods").iterdir()), [])
            with redirect_stdout(io.StringIO()):
                self.assertEqual(cli.main([*args, "--load-dll-anyway"]), 0)
            pkg = core.load_pkg_metadata(data / "mods/dll-custom-hud")
            self.assertEqual(pkg.kind, "proxy_version")
            self.assertEqual(pkg.source_format, "chainload_dll_override")
            self.assertEqual((pkg.root_dir / source.name).read_bytes(), payload)

            own_host = root / "version.dll"
            own_host.write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
            with self.assertRaisesRegex(ValueError, "own runtime host"):
                core.import_mod_source(own_host, data, allow_chainload_override=True)
            self.assertFalse((data / "mods/dll-version").exists())

    def test_standalone_dll_override_requires_consent_and_deploys_only_the_dll(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir, game_dir, data_dir = (root / name for name in ("kit", "game", "data"))
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"synthetic game executable")
            archive = root / "Custom HUD.zip"
            dll_bytes = make_synthetic_win64_dll(b"CUSTOM_HUD")
            with zipfile.ZipFile(archive, "w") as zf:
                zf.writestr("Controller Add-on/CustomHud.dll", dll_bytes)
                zf.writestr("Controller Add-on/Install instructions.txt", "Standalone HUD")

            with self.assertRaisesRegex(ValueError, "Unrecognized archive"):
                core.import_mod_zip(archive, data_dir)
            decline = unittest.mock.Mock(return_value=False)
            with self.assertRaises(core.ModImportCancelled):
                core.import_mod_zip(archive, data_dir, confirm_dlls=decline)
            decline.assert_called_once_with(
                [core.UntrustedDllEntry("CustomHud.dll", "Chainload DLL", archive.name, sha256_bytes(dll_bytes))],
                True,
            )
            self.assertEqual(core.discover_mods(kit_dir, data_dir), [])
            self.assertEqual(list((data_dir / "mods").iterdir()), [])

            pkg = core.import_mod_zip(archive, data_dir, confirm_dlls=lambda entries, override: override)
            self.assertEqual(pkg.kind, "proxy_version")
            self.assertEqual(pkg.source_format, "chainload_dll_override")
            self.assertEqual(pkg.id, "dll-custom-hud")
            self.assertEqual(pkg.name, "Controller Add-on")
            self.assertFalse((game_dir / "dt_chainload_dll-custom-hud.dll").exists())

            target = game_dir / "dt_chainload_dll-custom-hud.dll"
            target.write_bytes(b"manually installed")
            with self.assertRaisesRegex(ValueError, "unmanaged file"):
                core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            self.assertEqual(target.read_bytes(), b"manually installed")
            target.unlink()

            extra = [f"extra_{i}.dll" for i in range(16)]
            for name in extra:
                (game_dir / name).write_bytes(dll_bytes)
            with self.assertRaisesRegex(ValueError, "16 active chainload DLLs"):
                core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR,
                                     verify_depot=False, chainload_dlls=extra)
            self.assertFalse((game_dir / core.CONFIG_FILENAME).exists())
            state = core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            dll_name = state["chainload_dlls"][0]
            self.assertEqual((game_dir / dll_name).read_bytes(), dll_bytes)
            self.assertIn(f'"{dll_name}" = true', (game_dir / core.CONFIG_FILENAME).read_text())
            self.assertFalse((game_dir / "Install instructions.txt").exists())

            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((game_dir / dll_name).exists())

    def test_standalone_dll_override_does_not_offer_invalid_or_ambiguous_packages(self):
        dll = make_synthetic_win64_dll(b"EXAMPLE")
        x86 = bytearray(dll)
        struct.pack_into("<H", x86, 0x84, 0x014C)
        cases = (
            ({"example.dll": x86}, "Expected x86-64 DLL"),
            ({"truncated.dll": dll[:0x100]}, "Truncated PE32\\+ header"),
            ({"large.dll": dll.ljust((16 << 20) - 4, b"\0") + core.OWN_HOST_SIGNATURE}, "own runtime host"),
            ({"example.dll": make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE)}, "own runtime host"),
            ({"example.dll": dll, "helper.dll": dll}, "Unrecognized archive"),
            ({"steam_api64.dll": dll}, "Unrecognized archive"),
            ({"example.dll": dll, "example.ini": b"[cfg]\nx=1\n"}, "Unrecognized archive"),
            ({"example.dll": dll, "config.json": b'{"a":1}\n'}, "Unrecognized archive"),
            ({"example.dll": dll, "override/data/a.toml": b"[a]\nx=1\n"}, "Unrecognized archive"),
            ({"example.dll": dll, "sites/foo/foo.toml": b'[site]\nname = "foo"\n'}, "Unrecognized archive"),
            ({"example.dll": dll, "official/foo/mod.toml": b'format = 2\nid = "foo"\n'}, "Unrecognized archive"),
            ({"a.dll": dll, "b.dll": dll, "a.ini": b"x=1\n"}, "Unrecognized archive"),
            ({"bad.dll": x86, "bad.ini": b"x=1\n"}, "Unrecognized archive"),
            ({"steam_api64.dll": dll, "cfg.ini": b"x=1\n"}, "Unrecognized archive"),
            ({"example.dll": dll, "mod.json": "{}"}, "Unsupported mod.json schema"),
            ({"../example.dll": dll}, "Unsafe relative path"),
            ({"example.dll": dll, "SHA256SUMS": f'{"0" * 64}  example.dll\n'}, "Archive checksum mismatch"),
        )
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for index, (members, error) in enumerate(cases):
                with self.subTest(error=error):
                    archive = root / f"example-{index}.zip"
                    with zipfile.ZipFile(archive, "w") as zf:
                        for name, content in members.items():
                            zf.writestr(name, content)
                    confirm = unittest.mock.Mock()
                    with self.assertRaisesRegex(ValueError, error):
                        core.import_mod_zip(archive, root / "data", confirm_dlls=confirm)
                    confirm.assert_not_called()

    def test_universal_classifier_all_kinds_wrappers_and_rejections(self) -> None:
        stock_sha = core.STOCK_EXE_SHA256

        def write_zip(path: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(path, "w") as zf:
                for k, v in entries.items():
                    zf.writestr(k, v)
            return path

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data_dir = root / "data"
            kit_dir = root / "kit"
            kit_dir.mkdir()

            # 1. Native plugin wrapped inside mods/<slug>/...
            nat_zip = write_zip(root / "wrapped_native.zip", {
                "OuterWrap/mods/asset-overlay/mod.json": json.dumps({
                    "schema": 2,
                    "id": "asset-overlay",
                    "name": "Asset Overlay",
                    "version": "0.2.0",
                    "summary": "Non-destructive VFS overlay",
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": stock_sha,
                    "allow_unknown_build": True,
                    "plugin": {"dll": "asset_overlay.dll", "abi_version": 1, "priority": 75},
                }).encode("utf-8"),
                "OuterWrap/mods/asset-overlay/asset_overlay.dll": make_synthetic_win64_dll(b"ASSET_OV"),
            })
            pkg_nat = core.import_mod_zip(nat_zip, data_dir)
            self.assertEqual(pkg_nat.id, "asset-overlay")
            self.assertEqual(pkg_nat.kind, "plugin")
            self.assertEqual(pkg_nat.source_format, "native_v2")

            # 2. Official 0.2.0+ mod (`mod.toml` with `format = 1`).
            off_zip = write_zip(root / "cat_loader.zip", {
                "cat_loader/mod.toml": b'format = 1\nid = "cat-loader"\nname = "Cat Loader"\nversion = "1.2.0"\nauthor = "Builder"\n',
                "cat_loader/script.luau": b"-- luau script\n",
            })
            pkg_off = core.import_mod_zip(off_zip, data_dir)
            self.assertEqual(pkg_off.kind, "official")
            self.assertEqual(pkg_off.id, "cat-loader")
            self.assertEqual(pkg_off.author, "Builder")
            self.assertEqual(pkg_off.deploy_meta["official_id"], "cat-loader")

            # 3a. Custom Site Map (`sites/<name>/<name>.toml`).
            map1_zip = write_zip(root / "quartz_quarry.zip", {
                "QuartzPack/sites/quartz_quarry/quartz_quarry.toml": b'[site]\nname = "Quartz Quarry"\n',
                "QuartzPack/sites/quartz_quarry/terrain.bin": b"\x00\x01\x02\x03",
            })
            pkg_map1 = core.import_mod_zip(map1_zip, data_dir)
            self.assertEqual(pkg_map1.kind, "map")
            self.assertEqual(pkg_map1.deploy_meta["site_names"], ["quartz_quarry"])

            # 3b. Custom Site Map (root `<name>.toml` + `.dig`/`.bin` without `sites/`).
            map2_zip = write_zip(root / "ejecta.zip", {
                "Ejecta/ejecta.toml": b'name = "Ejecta"\n',
                "Ejecta/terrain.dig": b"DIG0",
            })
            pkg_map2 = core.import_mod_zip(map2_zip, data_dir)
            self.assertEqual(pkg_map2.kind, "map")
            self.assertEqual(pkg_map2.deploy_meta["site_names"], ["ejecta"])

            # 4a. Overlay mod (`override/` + `[[site_edit]]`).
            ov1_zip = write_zip(root / "rock_drill.zip", {
                "mods/faster_drill/mod.toml": (
                    b'id = "faster-drill"\nname = "Faster Drill"\nversion = "1.0.1"\n'
                    b'[[site_edit]]\nfile = "sites/default/site.toml"\nfind = "speed = 1.0"\nreplace = "speed = 2.0"\n'
                ),
                "mods/faster_drill/override/machines/drill.toml": b"[drill]\nspeed = 2.0\n",
            })
            pkg_ov1 = core.import_mod_zip(ov1_zip, data_dir)
            self.assertEqual(pkg_ov1.kind, "overlay")
            self.assertEqual(pkg_ov1.requires, ("asset-overlay",))
            self.assertTrue(pkg_ov1.deploy_meta["merge_toml"])
            self.assertEqual(pkg_ov1.deploy_meta["overlay_files"], ["machines/drill.toml"])
            self.assertEqual(len(pkg_ov1.deploy_meta["site_edits"]), 1)

            # 4b. Overlay mod (#54-style mirrored `data.pack` loose TOML).
            ov2_zip = write_zip(root / "shop_unlock.zip", {
                "shop.toml": b"[shop]\nunlock_all = true\n",
                "machines/drill.toml": b"[drill]\ntorque = 500\n",
            })
            pkg_ov2 = core.import_mod_zip(ov2_zip, data_dir)
            self.assertEqual(pkg_ov2.kind, "overlay")
            self.assertEqual(pkg_ov2.requires, ("asset-overlay",))
            self.assertEqual(pkg_ov2.deploy_meta["overlay_files"], ["machines/drill.toml", "shop.toml"])

            # 5. Community `mod.toml` (`[[catalog]]`, code DLL, hybrid `official/<id>/`).
            comm_zip = write_zip(root / "dump_truck.zip", {
                "mods/dump_truck/mod.toml": (
                    b'id = "dump-truck"\nname = "Dump Truck"\nversion = "2.4.0"\n'
                    b'[[catalog]]\nid = "dump_truck"\n'
                ),
                "mods/dump_truck/dump_truck.dll": make_synthetic_win64_dll(b"DUMP_TRUCK_DLL"),
                "mods/dump_truck/official/dump_truck/mod.toml": b'format = 1\nname = "Dump Truck 0.2.0"\n',
                "mods/dump_truck/official/dump_truck/truck.luau": b"-- truck\n",
            })
            pkg_comm = core.import_mod_zip(comm_zip, data_dir)
            self.assertEqual(pkg_comm.kind, "community")
            self.assertTrue(pkg_comm.deploy_meta["has_official_subdir"])
            self.assertTrue(pkg_comm.deploy_meta["has_code_dll"])
            self.assertTrue(pkg_comm.deploy_meta["has_catalog"])
            self.assertEqual(pkg_comm.deploy_meta["official_subdirs"], ["dump_truck"])

            # 6. Foreign `version.dll` proxy with ModLoaderApi + DT-MOD-LOADER-VERSION markers.
            proxy_v_bytes = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.3.0\x00")
            pv_zip = write_zip(root / "community_runtime.zip", {
                "DirtTownLoader/version.dll": proxy_v_bytes,
            })
            pkg_pv = core.import_mod_zip(pv_zip, data_dir)
            self.assertEqual(pkg_pv.kind, "proxy_version")
            self.assertEqual(pkg_pv.version, "2.3.0")
            self.assertEqual(pkg_pv.deploy_meta["foreign_kind"], "modloader-api")
            self.assertTrue(pkg_pv.deploy_meta["has_modloader_api"])

            # 7. Foreign `winmm.dll` proxy with `data/*.toml` & `mod_tools/*` companions.
            pw_zip = write_zip(root / "enhanced_controller.zip", {
                "winmm.dll": make_synthetic_win64_dll(b"ENH_CTRL_WINMM"),
                "data/controller.toml": b"[controller]\ndeadzone = 0.08\n",
                "mod_tools/bindings.ini": b"[sticks]\nleft = steer\n",
            })
            pkg_pw = core.import_mod_zip(pw_zip, data_dir)
            self.assertEqual(pkg_pw.kind, "proxy_winmm")
            self.assertEqual(pkg_pw.deploy_meta["companion_files"], ["data/controller.toml", "mod_tools/bindings.ini"])

            # discover_mods loads ALL 7 kinds cleanly & reconcile auto-enables asset-overlay for overlays!
            all_mods = core.discover_mods(kit_dir, data_dir)
            self.assertEqual(
                {m.kind for m in all_mods},
                {"plugin", "official", "map", "overlay", "community", "proxy_version", "proxy_winmm"},
            )
            sel, notes = core.reconcile_mod_selection(all_mods, {"faster-drill"}, toggled_id="faster-drill", toggled_state=True)
            self.assertEqual(sel, {"faster-drill", "asset-overlay"})
            self.assertTrue(any("Asset Overlay" in n for n in notes))

            # Rejection guards: .dtenc, Demo-only installers, standalone tools, symlink entry.
            dtenc_zip = write_zip(root / "locked.zip", {"bundle.dtenc": b"ENC01234"})
            with self.assertRaisesRegex(ValueError, r"Encrypted \.dtenc packs"):
                core.import_mod_zip(dtenc_zip, data_dir)

            demo1_zip = write_zip(root / "fps_demo.zip", {"install_fps_mod.py": b"print('demo')"})
            with self.assertRaisesRegex(ValueError, r"legacy Dirt Town Demo"):
                core.import_mod_zip(demo1_zip, data_dir)

            demo2_zip = write_zip(root / "mac_demo.zip", {"Install.command": b"#!/bin/sh\necho demo"})
            with self.assertRaisesRegex(ValueError, r"legacy Dirt Town Demo"):
                core.import_mod_zip(demo2_zip, data_dir)

            demo3_zip = write_zip(root / "demo_patcher.zip", {"patcher.py": b"# Patches Dirt Town Demo binary\n"})
            with self.assertRaisesRegex(ValueError, r"legacy Dirt Town Demo"):
                core.import_mod_zip(demo3_zip, data_dir)

            # Additional community (`events` / `[[byte_patch]]`) and standalone `official/<id>/` variants.
            ev_zip = write_zip(root / "ev_mod.zip", {
                "mod.toml": b'id = "ev-mod"\nname = "Event Mod"\n[events]\non_tick = "run"\n',
            })
            self.assertEqual(core.import_mod_zip(ev_zip, data_dir).kind, "community")
            bp_zip = write_zip(root / "bp_mod.zip", {
                "mod.toml": b'id = "bp-mod"\nname = "Patch Mod"\n[[byte_patch]]\noffset = "0x10"\n',
            })
            self.assertEqual(core.import_mod_zip(bp_zip, data_dir).kind, "community")
            off_sub_zip = write_zip(root / "off_sub.zip", {
                "official/mini_skid/mod.toml": b'format = 1\nname = "Mini Skid"\n',
                "official/mini_skid/skid.luau": b"-- skid\n",
            })
            pkg_off_sub = core.import_mod_zip(off_sub_zip, data_dir)
            self.assertEqual(pkg_off_sub.kind, "official")
            self.assertEqual(pkg_off_sub.deploy_meta["official_id"], "mini_skid")

            tool_zip = write_zip(root / "money_editor.zip", {
                "MoneyEditor.exe": b"MZ" + b"\x00" * 64,
                "README.txt": b"Run externally",
            })
            with self.assertRaisesRegex(ValueError, r"Standalone external tool"):
                core.import_mod_zip(tool_zip, data_dir)

            pyw_zip = write_zip(root / "helper_tool.zip", {"save_editor.pyw": b"import tkinter"})
            with self.assertRaisesRegex(ValueError, r"Standalone external tool"):
                core.import_mod_zip(pyw_zip, data_dir)

            sym_zip = root / "symlink.zip"
            with zipfile.ZipFile(sym_zip, "w") as zf:
                zi = zipfile.ZipInfo("shop.toml")
                zi.external_attr = (0o120777 << 16)
                zf.writestr(zi, b"/etc/passwd")
            with self.assertRaisesRegex(ValueError, r"Symlink entry rejected"):
                core.import_mod_zip(sym_zip, data_dir)

    def test_namespace_isolation_multikind_deploy_winmm_conflict_and_clean_uninstall(self) -> None:
        stock_exe = b"SYNTH_STOCK_EXE_MULTI_" + bytes(range(64))
        stock_sha = sha256_bytes(stock_exe)
        host_bytes = make_synthetic_win64_dll(b"OUR_HOST_UNIFIED")
        proxy_v_bytes = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.3.1\x00")
        winmm_a_bytes = make_synthetic_win64_dll(b"WINMM_A")
        winmm_b_bytes = make_synthetic_win64_dll(b"WINMM_B")

        def write_zip(path: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(path, "w") as zf:
                for k, v in entries.items():
                    zf.writestr(k, v)
            return path

        with tempfile.TemporaryDirectory() as td, \
             patch.object(core, "STOCK_EXE_SHA256", stock_sha), \
             patch.dict(core.KNOWN_STOCK_BUILDS, {stock_sha: ("27184849", core.STOCK_MANIFEST)}, clear=True):
            root = Path(td)
            kit_dir = root / "kit"
            loader_dir = root / "loader_cfg"
            data_dir = root / "data"
            game_dir = root / "steamapps" / "common" / "Dirt Town"
            profile_dir = root / "profiles" / "445566778"
            for d in (kit_dir / "runtime", loader_dir, game_dir, profile_dir / "saves"):
                d.mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (loader_dir / core.STOCK_MANIFEST).write_text(f"{stock_sha}  dirttown.exe\n", encoding="utf-8")
            (profile_dir / "saves/slot1.sav").write_bytes(b"PLAYER_SAVE")

            # Import all kinds.
            z_ov_plug = write_zip(root / "asset_overlay.zip", {
                "mod.json": json.dumps({
                    "schema": 2, "id": "asset-overlay", "name": "Asset Overlay", "version": "0.2.0",
                    "steam_app_id": "5275590", "steam_build_id": "27184849", "stock_exe_sha256": stock_sha,
                    "allow_unknown_build": True,
                    "plugin": {"dll": "asset_overlay.dll", "abi_version": 1, "priority": 75},
                }).encode("utf-8"),
                "asset_overlay.dll": make_synthetic_win64_dll(b"ASSET_OV_DLL"),
            })
            z_ov1 = write_zip(root / "ov1.zip", {
                "mod.toml": (
                    b'id = "ov-base"\nname = "Base Tweak"\n'
                    b'[[site_edit]]\nfile = "sites/s1/s1.toml"\nfind = "a=1"\nreplace = "a=2"\n'
                ),
                "override/shop.toml": b"[shop]\nprice_mult = 0.5\n",
            })
            z_ov2 = write_zip(root / "ov2.zip", {
                "shop.toml": b"[shop]\nunlock_all = true\n",
            })
            z_off = write_zip(root / "off.zip", {
                "mod.toml": b'format = 1\nid = "off-truck"\nname = "Official Truck"\n',
                "truck.luau": b"-- hi\n",
            })
            z_map = write_zip(root / "map.zip", {
                "sites/canso/canso.toml": b'[site]\nname = "Canso"\n',
                "sites/canso/terrain.bin": b"BIN",
            })
            z_comm = write_zip(root / "comm.zip", {
                "mod.toml": b'id = "comm-pack"\nname = "Comm Pack"\n[[catalog]]\nid = "x"\n',
                "comm.dll": make_synthetic_win64_dll(b"COMM_DLL"),
            })
            z_pv = write_zip(root / "pv.zip", {"version.dll": proxy_v_bytes})
            z_w1 = write_zip(root / "w1.zip", {
                "winmm.dll": winmm_a_bytes,
                "data/ctrl.toml": b"[ctrl]\nmode = 1\n",
                "mod_tools/tool.ini": b"enabled=1\n",
            })
            z_w2 = write_zip(root / "w2.zip", {"winmm.dll": winmm_b_bytes})

            p_ao = core.import_mod_zip(z_ov_plug, data_dir)
            p_ov1 = core.import_mod_zip(z_ov1, data_dir)
            p_ov2 = core.import_mod_zip(z_ov2, data_dir)
            p_off = core.import_mod_zip(z_off, data_dir)
            p_map = core.import_mod_zip(z_map, data_dir)
            p_comm = core.import_mod_zip(z_comm, data_dir)
            p_pv = core.import_mod_zip(z_pv, data_dir)
            p_w1 = core.import_mod_zip(z_w1, data_dir)
            p_w2 = core.import_mod_zip(z_w2, data_dir)

            # Symmetric proxy_winmm conflict rejected cleanly!
            self.assertEqual(core.symmetric_conflict_ids(p_w1.id, [p_w1, p_w2]), [p_w2.id])
            with self.assertRaisesRegex(ValueError, "cannot be enabled at the same time"):
                core.deploy_to_steam(game_dir, [p_w1, p_w2], kit_dir, data_dir, loader_dir)

            # Official/map require profile_dir when none is discoverable.
            with self.assertRaisesRegex(ValueError, "user profile directory was not found"):
                core.deploy_to_steam(game_dir, [p_off], kit_dir, data_dir, loader_dir)

            # Step 1: Deploy native plugin WITHOUT chainload -> lives in <game_dir>/mods/asset-overlay/.
            st1 = core.deploy_to_steam(game_dir, [p_ao], kit_dir, data_dir, loader_dir)
            self.assertEqual(st1["native_mods_dir"], "mods")
            self.assertTrue((game_dir / "mods/asset-overlay/asset_overlay.dll").is_file())
            self.assertFalse((game_dir / "dt_mods").exists())

            # Step 2: Deploy ALL kinds WITH proxy_version -> native plugin isolates to dt_mods/ (old mods/ cleaned!),
            # community goes to mods/, overlays to dt_overlays/ + order.toml + site_edits.toml,
            # official & map go to profile_dir/{mods,sites}/, proxy_winmm to winmm.dll + companions!
            st2 = core.deploy_to_steam(
                game_dir,
                [p_ao, p_ov1, p_ov2, p_off, p_map, p_comm, p_pv, p_w1],
                kit_dir, data_dir, loader_dir,
                overlay_order=[p_ov2.id, p_ov1.id],
                profile_dir=profile_dir,
            )
            self.assertEqual(st2["native_mods_dir"], "dt_mods")
            self.assertTrue((game_dir / "dt_mods/asset-overlay/asset_overlay.dll").is_file())
            self.assertFalse((game_dir / "mods/asset-overlay").exists())
            self.assertTrue((game_dir / "mods/comm-pack/comm.dll").is_file())
            self.assertEqual((game_dir / f"dt_chainload_{p_pv.id}.dll").read_bytes(), proxy_v_bytes)
            self.assertIn(f'"{f"dt_chainload_{p_pv.id}.dll"}" = true', (game_dir / "dt_mods.toml").read_text(encoding="utf-8"))
            self.assertEqual((game_dir / "winmm.dll").read_bytes(), winmm_a_bytes)
            self.assertTrue((game_dir / "data/ctrl.toml").is_file())
            self.assertTrue((game_dir / "mod_tools/tool.ini").is_file())
            self.assertTrue((game_dir / f"dt_overlays/{p_ov1.id}/shop.toml").is_file())
            self.assertTrue((game_dir / f"dt_overlays/{p_ov2.id}/shop.toml").is_file())
            order_txt = (game_dir / "dt_overlays/order.toml").read_text(encoding="utf-8")
            self.assertLess(order_txt.index(f'id = "{p_ov2.id}"'), order_txt.index(f'id = "{p_ov1.id}"'))
            self.assertIn("priority = 10", order_txt)
            self.assertIn("priority = 20", order_txt)
            self.assertIn("merge_toml = true", order_txt)
            se_txt = (game_dir / "dt_overlays/site_edits.toml").read_text(encoding="utf-8")
            self.assertIn('file = "sites/s1/s1.toml"', se_txt)
            self.assertIn('replace = "a=2"', se_txt)
            self.assertTrue((profile_dir / "mods/off-truck/mod.toml").is_file())
            self.assertTrue((profile_dir / "sites/canso/canso.toml").is_file())

            # Inspect reports managed winmm as NOT unmanaged third-party and tracks active_non_native.
            gs = core.inspect_game(game_dir, kit_dir, loader_dir, profile_dir=profile_dir)
            self.assertNotIn("winmm.dll", gs.third_party_items)
            self.assertIn(p_off.id, gs.active_non_native)
            self.assertIn(p_map.id, gs.active_non_native)

            # Step 3: Switching back to non-chainload moves native plugins cleanly from dt_mods/ back to mods/.
            st3 = core.deploy_to_steam(game_dir, [p_ao], kit_dir, data_dir, loader_dir, profile_dir=profile_dir)
            self.assertEqual(st3["native_mods_dir"], "mods")
            self.assertTrue((game_dir / "mods/asset-overlay/asset_overlay.dll").is_file())
            self.assertFalse((game_dir / "dt_mods").exists())
            self.assertFalse((game_dir / f"dt_chainload_{p_pv.id}.dll").exists())
            self.assertFalse((game_dir / "winmm.dll").exists())
            self.assertFalse((game_dir / "dt_overlays").exists())
            self.assertFalse((profile_dir / "mods/off-truck").exists())
            self.assertFalse((profile_dir / "sites/canso").exists())

            # Step 4: Re-deploy full multi-kind set, then verify clean vanilla uninstall removes everything across game_dir & profile_dir!
            core.deploy_to_steam(
                game_dir,
                [p_ao, p_ov1, p_ov2, p_off, p_map, p_comm, p_pv, p_w1],
                kit_dir, data_dir, loader_dir,
                overlay_order=[p_ov2.id, p_ov1.id],
                profile_dir=profile_dir,
            )
            core.uninstall_from_steam(game_dir, data_dir)
            for gone in (
                game_dir / "version.dll",
                game_dir / "dt_mods",
                game_dir / "mods",
                game_dir / "dt_overlays",
                game_dir / f"dt_chainload_{p_pv.id}.dll",
                game_dir / "winmm.dll",
                game_dir / "data/ctrl.toml",
                game_dir / "mod_tools/tool.ini",
                profile_dir / "mods/off-truck",
                profile_dir / "sites/canso",
            ):
                self.assertFalse(gone.exists(), f"Stale managed artifact remained after uninstall: {gone}")
            self.assertEqual((profile_dir / "saves/slot1.sav").read_bytes(), b"PLAYER_SAVE")

    def test_known_avatar_crash_requires_exact_plugin_and_game(self):
        import re

        header = (ROOT / "host/host_core.h").read_text()
        entries = re.findall(r'\{(\d+)u, "([0-9a-f]{64})"\}', header.split("kAvatarCrashDlls[] = {")[1].split("};")[0])
        self.assertEqual(len(entries), len(core._AVATAR_CRASH_DLLS))
        self.assertEqual({int(size): digest for size, digest in entries}, core._AVATAR_CRASH_DLLS)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, data, game = root / "kit", root / "data", root / "game"
            (kit / "runtime").mkdir(parents=True)
            (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game.mkdir()
            (game / "dirttown.exe").write_bytes(b"new layout")
            exe = sha256_file(game / "dirttown.exe")
            source = root / "vehicle.zip"
            dll = make_synthetic_plugin_zip(source, "vehicle", "Vehicle", "renamed.dll", exe)
            vehicle = core.import_mod_zip(source, data)
            child = replace(vehicle, id="child", requires=("vehicle",), plugin_dll=None)
            with patch.dict(core.KNOWN_STOCK_BUILDS, {exe: ("27290801", core.STOCK_MANIFEST)}), \
                 patch.object(core, "_EXPANDED_AVATAR_EXES", {exe}), \
                 patch.dict(core._AVATAR_CRASH_DLLS, {len(dll): sha256_bytes(dll)}):
                report = core.mod_build_compatibility([vehicle, child], exe, "27290801", "public")
                self.assertEqual([r.status for r in report], ["Plugin update required", "Blocked by dependency"])
                self.assertTrue(all(r.excluded for r in report))
                self.assertFalse(replace(vehicle, allow_unknown_build=True).supports_exe(exe))
                self.assertTrue(replace(vehicle, stock_exe_sha256=core.STOCK_EXE_SHA256).supports_exe(core.STOCK_EXE_SHA256))
                with self.assertRaisesRegex(ValueError, "Update this plugin"):
                    core.deploy_to_steam(game, [vehicle], kit, data, LOADER_DIR, verify_depot=False)
                self.assertEqual(list(game.iterdir()), [game / "dirttown.exe"])
                vehicle.plugin_dll.write_bytes(dll[:-1] + bytes([dll[-1] ^ 1]))
                self.assertTrue(vehicle.supports_exe(exe))

    def test_staging_build_compatibility_preview_and_subset_apply(self) -> None:
        import main as cli

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit, data, game, profile = (root / name for name in ("kit", "data", "game", "profile"))
            (kit / "runtime").mkdir(parents=True)
            (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game.mkdir()
            profile.mkdir()
            exe = game / "dirttown.exe"
            exe.write_bytes(b"STAGING_EXE")
            digest = sha256_file(exe)
            for mod_id, stock_sha, requires in (
                ("old-base", "1" * 64, []),
                ("child", digest, ["old-base"]),
                ("grandchild", digest, ["child"]),
                ("current", digest, []),
                ("ingame-control", digest, []),
                ("alternate", digest, []),
            ):
                source = root / f"{mod_id}.zip"
                make_synthetic_plugin_zip(source, mod_id, mod_id, f"{mod_id}.dll", stock_sha, requires=requires)
                core.import_mod_zip(source, data)
            source = root / "old-official.zip"
            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("mod.toml", 'format = 1\nid = "official-old"\nname = "Old official machine"\n')
            official = core.import_mod_zip(source, data)
            mods = ["--mod", "old-base", "--mod", "child", "--mod", "grandchild", "--mod", "current",
                    "--mod", "ingame-control", "--mod", official.id]
            opts = ["--game", str(game), "--profile-dir", str(profile), *mods]
            common = ["--kit", str(kit), "--data", str(data)]
            core.save_profile(data, "original", mods[1::2])
            saved = core.load_profiles(data)

            with patch.dict(core.KNOWN_STOCK_BUILDS, {digest: ("27267753", core.STOCK_MANIFEST)}):
                for command in (["health"], ["apply", "--preview"]):
                    output = io.StringIO()
                    with redirect_stdout(output):
                        self.assertEqual(cli.main([*common, *command, *opts]), 0)
                    self.assertIn("[Author port required] old-base", output.getvalue())
                    self.assertIn("[Blocked by dependency] grandchild (grandchild) — Unavailable requirements include child.", output.getvalue())
                    self.assertIn("[Incompatible format] Old official machine", output.getvalue())
                    self.assertIn("[Supported] current", output.getvalue())
                    self.assertEqual(sorted(file.name for file in game.iterdir()), ["dirttown.exe"])

                with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                    self.assertEqual(cli.main([*common, "apply", *opts, "--skip-depot-verify"]), 1)
                self.assertFalse((game / core.STATE_FILENAME).exists())
                warnings = io.StringIO()
                with redirect_stdout(warnings), redirect_stderr(io.StringIO()):
                    self.assertEqual(cli.main([*common, "apply", *opts, "--skip-depot-verify", "--compatible-only"]), 0)
                state = json.loads((game / core.STATE_FILENAME).read_text())
                self.assertEqual(state["enabled_mods"], ["current", "ingame-control"])
                self.assertTrue((game / "mods/alternate/alternate.dll").is_file())
                self.assertFalse((game / "mods/child").exists())
                self.assertFalse((game / "mods/grandchild").exists())
                self.assertNotIn("child.dll", warnings.getvalue())
                self.assertIn("alternate.dll", warnings.getvalue())

                (game / "example.dll").write_bytes(make_synthetic_win64_dll(b"CHAINLOAD"))
                with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                    self.assertEqual(cli.main([
                        *common, "apply", "--game", str(game), "--mod", "old-base",
                        "--skip-depot-verify", "--compatible-only", "--chainload", "example.dll",
                    ]), 0)
                state = json.loads((game / core.STATE_FILENAME).read_text())
                self.assertEqual(state["enabled_mods"], [])
                self.assertEqual(state["chainload_dlls"], ["example.dll"])

            # A pending Steam branch switch cannot change the format of an already identified executable.
            pending = core.mod_build_compatibility([official], core.STOCK_EXE_SHA256, core.BUILD_ID, "staging")
            self.assertEqual(pending[0].status, "Incompatible format")
            self.assertEqual(core.load_profiles(data), saved)
            self.assertEqual(exe.read_bytes(), b"STAGING_EXE")

    def test_unknown_build_survival_mode_health_report_and_foreign_dll_one_click_import(self) -> None:
        host_bytes = make_synthetic_win64_dll(b"HOST_SURVIVAL")
        foreign_api_bytes = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.3.0\x00")
        winmm_bytes = make_synthetic_win64_dll(b"WINMM_EXISTING")

        def write_zip(path: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(path, "w") as zf:
                for k, v in entries.items():
                    zf.writestr(k, v)
            return path

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            loader_dir = root / "loader_cfg"
            data_dir = root / "data"
            steamapps = root / "steamapps"
            game_dir = steamapps / "common" / "Dirt Town"
            profile_dir = root / "profiles" / "778899001"
            for d in (kit_dir / "runtime", loader_dir, game_dir / "mod_tools", profile_dir):
                d.mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            (loader_dir / core.STOCK_MANIFEST).write_text(f"{'0' * 64}  dirttown.exe\n", encoding="utf-8")

            # Case A: Known build in appmanifest (27184849), but dirttown.exe was patched on disk -> error modified_exe!
            (game_dir / "dirttown.exe").write_bytes(b"PATCHED_EXE_BYTES")
            (steamapps / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27184849"\n}\n', encoding="utf-8"
            )
            (game_dir / "version.dll").write_bytes(foreign_api_bytes)
            (game_dir / "winmm.dll").write_bytes(winmm_bytes)
            (game_dir / "mod_tools/ctrl.ini").write_text("deadzone=0.1\n", encoding="utf-8")
            (game_dir / "modloader_dt.exe").write_bytes(b"MZ" + b"\x00" * 64)

            st_patched = core.inspect_game(game_dir, kit_dir, loader_dir, profile_dir=profile_dir)
            self.assertEqual(st_patched.foreign_host_kind, "modloader-api")
            codes_patched = {i.code: i for i in st_patched.health_issues}
            self.assertIn("modified_exe", codes_patched)
            self.assertEqual(codes_patched["modified_exe"].severity, "error")
            self.assertEqual(codes_patched["modified_exe"].action, "verify_steam_files")
            self.assertIn("foreign_version_dll", codes_patched)
            self.assertEqual(codes_patched["foreign_version_dll"].action, "import_foreign_version_dll")
            self.assertIn("coexisting_winmm", codes_patched)
            self.assertIn("coexisting_modloader_dt", codes_patched)

            # 1-click import of foreign version.dll & winmm.dll from game_dir.
            imp_ver = core.import_foreign_dll_from_game(game_dir, data_dir, "version.dll")
            self.assertEqual(imp_ver.kind, "proxy_version")
            self.assertEqual(imp_ver.id, "community-modloader")
            self.assertEqual(imp_ver.version, "2.3.0")
            imp_winmm = core.import_foreign_dll_from_game(game_dir, data_dir, "winmm.dll")
            self.assertEqual(imp_winmm.kind, "proxy_winmm")
            self.assertEqual(imp_winmm.deploy_meta["companion_files"], ["mod_tools/ctrl.ini"])

            # Case B: Staging 0.2.0 build (27236198) -> warn unknown_build + update-safe survival deploy!
            (steamapps / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27236198"\n'
                '  "UserConfig"\n  {\n    "BetaKey" "staging"\n  }\n}\n',
                encoding="utf-8",
            )
            st_stage = core.inspect_game(game_dir, kit_dir, loader_dir, profile_dir=profile_dir)
            self.assertEqual(st_stage.steam_branch, "staging")
            self.assertEqual(st_stage.steam_manifest_build, "27236198")
            codes_stage = {i.code: i for i in st_stage.health_issues}
            self.assertIn("unknown_build", codes_stage)
            self.assertEqual(codes_stage["unknown_build"].severity, "warn")

            # Prepare pinned native plugin + forward-compatible asset-overlay + overlay + hybrid community + official + map.
            p_pinned = core.import_mod_zip(write_zip(root / "pinned.zip", {
                "mod.json": json.dumps({
                    "schema": 2, "id": "pinned-mod", "name": "Pinned Mod", "version": "0.1.0",
                    "steam_app_id": "5275590", "steam_build_id": "27184849",
                    "stock_exe_sha256": core.STOCK_EXE_SHA256,
                    "allow_unknown_build": False,
                    "plugin": {"dll": "pinned.dll", "abi_version": 1, "priority": 50},
                }).encode("utf-8"),
                "pinned.dll": make_synthetic_win64_dll(b"PINNED"),
            }), data_dir)
            p_ao = core.import_mod_zip(write_zip(root / "ao.zip", {
                "mod.json": json.dumps({
                    "schema": 2, "id": "asset-overlay", "name": "Asset Overlay", "version": "0.2.0",
                    "steam_app_id": "5275590", "steam_build_id": "27184849",
                    "stock_exe_sha256": core.STOCK_EXE_SHA256,
                    "allow_unknown_build": True,
                    "plugin": {"dll": "asset_overlay.dll", "abi_version": 1, "priority": 75},
                }).encode("utf-8"),
                "asset_overlay.dll": make_synthetic_win64_dll(b"AO_FWD"),
            }), data_dir)
            p_ov = core.import_mod_zip(write_zip(root / "ov.zip", {
                "economy.toml": b"[economy]\nmult = 2.0\n",
            }), data_dir)
            p_hybrid = core.import_mod_zip(write_zip(root / "hybrid.zip", {
                "mod.toml": b'id = "hybrid-truck"\nname = "Hybrid Truck"\n[[catalog]]\nid = "ht"\n',
                "official/hybrid_truck/mod.toml": b'format = 1\nname = "Hybrid Truck 0.2.0"\n',
            }), data_dir)
            p_off = core.import_mod_zip(write_zip(root / "off2.zip", {
                "mod.toml": b'format = 1\nid = "staging-tool"\nname = "Staging Tool"\n',
            }), data_dir)
            p_map = core.import_mod_zip(write_zip(root / "map2.zip", {
                "sites/north_pit/north_pit.toml": b'[site]\nname = "North Pit"\n',
            }), data_dir)
            child = replace(p_ov, id="child", requires=(p_pinned.id,))
            grandchild = replace(p_ov, id="grandchild", requires=(child.id,))
            p_pinned = replace(p_pinned, conflicts=(p_ao.id,))
            with self.assertRaisesRegex(ValueError, "No selected mods can run in survival mode"):
                core.deploy_to_steam(
                    game_dir, [p_pinned, grandchild, child], kit_dir, data_dir, loader_dir,
                    profile_dir=profile_dir,
                )
            self.assertFalse((game_dir / core.STATE_FILENAME).exists())

            state = core.deploy_to_steam(
                game_dir,
                [p_pinned, p_ao, p_ov, p_hybrid, p_off, p_map, imp_ver, imp_winmm, grandchild, child],
                kit_dir, data_dir, loader_dir,
                profile_dir=profile_dir,
                allow_unknown_build_survival=True,
            )
            self.assertTrue(state["survival_mode"])
            self.assertEqual(state["skipped_mods"], ["pinned-mod", "grandchild", "child"])
            self.assertNotIn("pinned-mod", state["enabled_mods"])
            self.assertNotIn("grandchild", state["enabled_mods"])
            self.assertNotIn("child", state["enabled_mods"])
            self.assertIn("asset-overlay", state["enabled_mods"])
            self.assertTrue((game_dir / "version.dll").is_file())
            self.assertTrue((game_dir / "dt_mods/asset-overlay/asset_overlay.dll").is_file())
            self.assertFalse((game_dir / "dt_mods/pinned-mod").exists())
            # The original has a restore copy outside the auto-discovered alias namespace.
            self.assertEqual(state["chainload_dlls"], ["dt_chainload_community-modloader.dll"])
            self.assertFalse((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).exists())
            self.assertEqual((game_dir / core.RESTORE_ONLY_FOREIGN_HOST_NAME).read_bytes(), foreign_api_bytes)
            # Hybrid community mod synced official/hybrid_truck into profile_dir/mods/ on unknown 0.2.0 build!
            self.assertTrue((profile_dir / "mods/hybrid_truck/mod.toml").is_file())
            self.assertTrue((profile_dir / "mods/staging-tool/mod.toml").is_file())
            self.assertTrue((profile_dir / "sites/north_pit/north_pit.toml").is_file())
            self.assertTrue((game_dir / f"dt_overlays/{p_ov.id}/economy.toml").is_file())

            # Pure official+map survival deploy without native/chainload skips version.dll cleanly.
            st_no_host = core.deploy_to_steam(
                game_dir, [p_off, p_map], kit_dir, data_dir, loader_dir,
                profile_dir=profile_dir, allow_unknown_build_survival=True,
            )
            self.assertIsNone(st_no_host["host_dll"])
            self.assertEqual((game_dir / "version.dll").read_bytes(), foreign_api_bytes)
            self.assertTrue((profile_dir / "mods/staging-tool/mod.toml").is_file())
            self.assertTrue((profile_dir / "sites/north_pit/north_pit.toml").is_file())

            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((profile_dir / "mods/staging-tool").exists())
            self.assertFalse((profile_dir / "sites/north_pit").exists())

    def test_overlay_conflicts_config_editor_profiles_and_cli(self) -> None:
        def write_zip(path: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(path, "w") as zf:
                for k, v in entries.items():
                    zf.writestr(k, v)
            return path

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data_dir = root / "data"
            game_dir = root / "game"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"UNKNOWN_EXE")
            (game_dir / "dt_dlss.toml").write_text("quality = 2\n", encoding="utf-8")
            (game_dir / "mod_configs").mkdir()
            (game_dir / "mod_configs/dlss.ini").write_text("[dlss]\nsharpness = 0.5\n", encoding="utf-8")

            p1 = core.import_mod_zip(write_zip(root / "tweak_a.zip", {
                "shop.toml": b"[shop]\nunlock_all = true\nprice_mult = 0.8\n",
                "textures/sign.dds": b"DDS_A",
            }), data_dir)
            p2 = core.import_mod_zip(write_zip(root / "tweak_b.zip", {
                "shop.toml": b"[shop]\nfree_repairs = true\n",
                "textures/sign.dds": b"DDS_B",
            }), data_dir)
            p3 = core.import_mod_zip(write_zip(root / "tweak_c.zip", {
                "shop.toml": b"[shop]\nprice_mult = 0.25\n",
            }), data_dir)

            # Disjoint keys -> key-merged; same key -> same-key override; binary -> file-override.
            c_disjoint = core.detect_overlay_conflicts([p1, p2], {p1.id, p2.id}, overlay_order=[p1.id, p2.id])
            by_path_d = {c["path"]: c for c in c_disjoint}
            self.assertEqual(by_path_d["shop.toml"]["resolution"], "key-merged")
            self.assertEqual(by_path_d["shop.toml"]["severity"], "info")
            self.assertEqual(by_path_d["textures/sign.dds"]["resolution"], "file-override")
            self.assertEqual(by_path_d["textures/sign.dds"]["winner"], p2.id)

            c_collide = core.detect_overlay_conflicts([p1, p3], {p1.id, p3.id}, overlay_order=[p1.id, p3.id])
            self.assertEqual(c_collide[0]["resolution"], "same-key override")
            self.assertEqual(c_collide[0]["severity"], "warn")
            self.assertEqual(c_collide[0]["colliding_keys"], ["[shop].price_mult"])
            self.assertEqual(c_collide[0]["winner"], p3.id)

            # Config discovery & safe atomic editor.
            dlss_stub = core.ModPackage(
                id="dlss", name="DLSS", version="0.1", summary="DLSS",
                steam_app_id="5275590", steam_build_id=core.BUILD_ID,
                stock_exe_sha256=core.STOCK_EXE_SHA256,
                plugin_dll=None, plugin_dll_name="", abi_version=1,
                default_priority=50, conflicts=(), providers=(), root_dir=root / "dlss_src",
            )
            cfgs = core.discover_mod_config_files(dlss_stub, game_dir)
            self.assertEqual({p.name for p in cfgs}, {"dt_dlss.toml", "dlss.ini"})
            ov_cfgs = core.discover_mod_config_files(p1, game_dir)
            self.assertEqual([p.name for p in ov_cfgs], ["shop.toml"])

            cfg_file = game_dir / "dt_dlss.toml"
            self.assertIn("quality = 2", core.read_config_text(cfg_file))
            core.write_config_text(cfg_file, "quality = 3\n")
            self.assertEqual(core.read_config_text(cfg_file), "quality = 3\n")

            # Reject traversal, binary, forbidden extension, oversized, and symlinks.
            with self.assertRaises(ValueError):
                core.read_config_text(Path(str(game_dir) + "/../dt_dlss.toml"))
            bin_toml = game_dir / "bad.toml"
            bin_toml.write_bytes(b"abc\x00def")
            with self.assertRaisesRegex(ValueError, "binary"):
                core.read_config_text(bin_toml)
            with self.assertRaisesRegex(ValueError, "Unsupported config"):
                core.write_config_text(game_dir / "evil.dll", "nope")
            with self.assertRaisesRegex(ValueError, "safety limit"):
                core.write_config_text(cfg_file, "x" * (core.MAX_CONFIG_BYTES + 1))
            sym_cfg = game_dir / "link.toml"
            sym_cfg.symlink_to(cfg_file)
            with self.assertRaisesRegex(ValueError, "symlink"):
                core.read_config_text(sym_cfg)

            # Named profiles persistence.
            self.assertEqual(core.load_profiles(data_dir), {})
            core.save_profile(data_dir, "Heavy Haul", [p1.id, p2.id], overlay_order=[p2.id, p1.id], chainload_dlls=["extra.dll"])
            profs = core.load_profiles(data_dir)
            self.assertIn("Heavy Haul", profs)
            self.assertEqual(profs["Heavy Haul"]["overlay_order"], [p2.id, p1.id])
            self.assertEqual(profs["Heavy Haul"]["chainload_dlls"], ["extra.dll"])
            self.assertTrue(core.delete_profile(data_dir, "Heavy Haul"))
            self.assertFalse(core.delete_profile(data_dir, "Heavy Haul"))

            # CLI integration: import, list, health, profile save|list|load|delete, order.
            def run_cli(*argv: str) -> subprocess.CompletedProcess[str]:
                return subprocess.run(
                    [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(root / "empty_kit"), "--data", str(data_dir), *argv],
                    capture_output=True, text=True, timeout=15,
                )

            r_list = run_cli("list")
            self.assertEqual(r_list.returncode, 0, r_list.stderr)
            self.assertIn("[Overlay / TOML]", r_list.stdout)

            r_imp = run_cli("import", str(root / "tweak_a.zip"))
            self.assertEqual(r_imp.returncode, 0, r_imp.stderr)
            self.assertIn("[Overlay / TOML]", r_imp.stdout)
            self.assertIn("Requires: asset-overlay", r_imp.stdout)

            r_health = run_cli("health", "--game", str(game_dir))
            self.assertEqual(r_health.returncode, 0, r_health.stderr)
            self.assertIn("unknown_build", r_health.stdout)

            r_psave = run_cli("profile", "save", "Daily", "--mod", p1.id, "--order", p1.id)
            self.assertEqual(r_psave.returncode, 0, r_psave.stderr)
            r_plist = run_cli("profile", "list")
            self.assertEqual(r_plist.returncode, 0, r_plist.stderr)
            self.assertIn("Daily", r_plist.stdout)
            r_pload = run_cli("profile", "load", "Daily")
            self.assertEqual(r_pload.returncode, 0, r_pload.stderr)
            self.assertIn(p1.id, r_pload.stdout)

            r_ord = run_cli("order", p1.id, p3.id)
            self.assertEqual(r_ord.returncode, 0, r_ord.stderr)
            self.assertIn("same-key override", r_ord.stdout)

            # CLI --profile-dir on apply/status/profile load/uninstall for official & map mods.
            prof_dir = root / "cli_profile" / "998877665"
            prof_dir.mkdir(parents=True)
            off_cli = core.import_mod_zip(write_zip(root / "cli_off.zip", {
                "mod.toml": b'format = 1\nid = "cli-truck"\nname = "CLI Truck"\n',
            }), data_dir)
            r_apply = run_cli("apply", "--game", str(game_dir), "--profile-dir", str(prof_dir), "--mod", off_cli.id)
            self.assertEqual(r_apply.returncode, 0, r_apply.stderr)
            self.assertTrue((prof_dir / "mods/cli-truck/mod.toml").is_file())
            r_stat = run_cli("status", "--game", str(game_dir), "--profile-dir", str(prof_dir))
            self.assertEqual(r_stat.returncode, 0, r_stat.stderr)
            self.assertIn("cli-truck", r_stat.stdout)
            r_un = run_cli("uninstall", "--game", str(game_dir), "--profile-dir", str(prof_dir))
            self.assertEqual(r_un.returncode, 0, r_un.stderr)
            self.assertFalse((prof_dir / "mods/cli-truck").exists())

            r_pdel = run_cli("profile", "delete", "Daily")
            self.assertEqual(r_pdel.returncode, 0, r_pdel.stderr)

    def test_uninstall_cleans_extra_configs_and_desktop_apply_unlinks_stale_ingame(self) -> None:
        stock_bytes = b"SYNTH_STOCK_UNINSTALL_CLEAN" + b"\x11" * 256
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

            z = root / "outlines.zip"
            make_synthetic_plugin_zip(z, "outlines", "Outlines", "outlines.dll", stock_sha)
            mod = core.import_mod_zip(z, data)

            core.deploy_to_steam(game, [mod], kit, data, LOADER_DIR, verify_depot=False)
            stale_ingame = game / core.INGAME_CONFIG_FILENAME
            stale_ingame_tmp = game / (core.INGAME_CONFIG_FILENAME + ".tmp")
            stale_ingame.write_text("# stale\n", encoding="utf-8")
            stale_ingame_tmp.write_text("# stale tmp\n", encoding="utf-8")

            # Re-deploying from desktop MUST unlink stale dt_mods.ingame.toml and its .tmp.
            core.deploy_to_steam(game, [mod], kit, data, LOADER_DIR, verify_depot=False)
            self.assertFalse(stale_ingame.exists())
            self.assertFalse(stale_ingame_tmp.exists())

            # Plant heavy-shaders and vehicle-opt configs + .tmp files and verify uninstall removes all.
            extra_cfgs = [
                game / core.HEAVY_SHADERS_CONFIG_FILENAME,
                game / (core.HEAVY_SHADERS_CONFIG_FILENAME + ".tmp"),
                game / core.VEHICLE_OPT_CONFIG_FILENAME,
                game / (core.VEHICLE_OPT_CONFIG_FILENAME + ".tmp"),
            ]
            for path in extra_cfgs:
                path.write_text("[cfg]\nval = 1\n", encoding="utf-8")

            core.uninstall_from_steam(game, data)
            for path in extra_cfgs:
                self.assertFalse(path.exists(), f"uninstall_from_steam left {path.name} behind")

    def test_assets_streamed_pruned_and_copied_for_shader_packs(self) -> None:
        import dxilpatch

        stock_bytes = b"SYNTH_STOCK_ASSETS_PRUNE" + b"\x22" * 256
        stock_sha = sha256_bytes(stock_bytes)
        stock_dxil = b"DXBC" + b"\x00" * 64 + b"STOCK_SHADER_BODY"
        mod_dxil = b"DXBC" + b"\x00" * 64 + b"MODED_SHADER_BODY"
        patch_bytes = dxilpatch.build_dxil_patch(stock_dxil, mod_dxil)

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit = root / "kit"
            (kit / "runtime").mkdir(parents=True)
            (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game = root / "Dirt Town"
            (game / "shaders").mkdir(parents=True)
            (game / "dirttown.exe").write_bytes(stock_bytes)
            (game / "shaders/terrain_fs.dxil").write_bytes(stock_dxil)
            data = root / "data"

            # 1) Plugin with 2 assets -> re-deploy after removing 1 asset prunes stale file + empty subdir.
            def import_asset_plugin(assets_map: dict[str, bytes]) -> core.ModPackage:
                m = {
                    "schema": 2,
                    "id": "asset-mod",
                    "name": "Asset Mod",
                    "version": "1.0.0",
                    "summary": "Asset streaming + prune test",
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": stock_sha,
                    "plugin": {"dll": "asset_mod.dll", "abi_version": 1, "priority": 50},
                    "assets": sorted(assets_map.keys()),
                    "conflicts": [],
                    "providers": [],
                }
                zpath = root / f"asset_{len(assets_map)}.zip"
                with zipfile.ZipFile(zpath, "w") as zf:
                    zf.writestr("mod.json", json.dumps(m))
                    zf.writestr("asset_mod.dll", make_synthetic_win64_dll(b"ASSET_MOD"))
                    for rel, payload in assets_map.items():
                        zf.writestr(rel, payload)
                return core.import_mod_zip(zpath, data)

            pkg_v1 = import_asset_plugin({
                "assets/keep.wav": b"RIFF_KEEP",
                "assets/old_dir/remove_me.wav": b"RIFF_OLD",
            })
            core.deploy_to_steam(game, [pkg_v1], kit, data, LOADER_DIR, verify_depot=False)
            self.assertEqual((game / "mods/asset-mod/assets/keep.wav").read_bytes(), b"RIFF_KEEP")
            self.assertTrue((game / "mods/asset-mod/assets/old_dir/remove_me.wav").is_file())

            pkg_v2 = import_asset_plugin({"assets/keep.wav": b"RIFF_KEEP_V2"})
            core.deploy_to_steam(game, [pkg_v2], kit, data, LOADER_DIR, verify_depot=False)
            self.assertEqual((game / "mods/asset-mod/assets/keep.wav").read_bytes(), b"RIFF_KEEP_V2")
            self.assertFalse((game / "mods/asset-mod/assets/old_dir/remove_me.wav").exists())
            self.assertFalse((game / "mods/asset-mod/assets/old_dir").exists())

            # 2) Pure shader pack with declared assets -> assets copied cleanly too.
            sp_manifest = {
                "schema": 2,
                "id": "pure-pack",
                "name": "Pure Shader Pack",
                "version": "1.0.0",
                "summary": "Pure pack with assets",
                "steam_app_id": "5275590",
                "steam_build_id": core.BUILD_ID,
                "stock_exe_sha256": stock_sha,
                "shader_pack": {"patches_dir": "patches", "mod_toml": "mod.toml", "priority": 80},
                "assets": ["assets/palette.txt"],
                "conflicts": [],
                "providers": [],
            }
            sp_zip = root / "pure_pack.zip"
            with zipfile.ZipFile(sp_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(sp_manifest))
                zf.writestr("mod.toml", 'id = "pure-pack"\n')
                zf.writestr("patches/terrain_fs.dxilpatch", patch_bytes)
                zf.writestr("assets/palette.txt", b"PALETTE_DATA")
            sp_pkg = core.import_mod_zip(sp_zip, data)
            core.deploy_to_steam(game, [sp_pkg], kit, data, LOADER_DIR, verify_depot=False)
            self.assertEqual((game / "mods/pure-pack/assets/palette.txt").read_bytes(), b"PALETTE_DATA")

    def test_saved_ingame_choices_host_alignment_and_conflict_validation(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            game = Path(td) / "Dirt Town"
            (game / "mods/dlss").mkdir(parents=True)
            (game / "mods/fsr").mkdir(parents=True)
            cfg = game / core.CONFIG_FILENAME
            cfg.write_text("[enabled]\n", encoding="utf-8")
            digest = sha256_file(cfg)
            overlay = game / core.INGAME_CONFIG_FILENAME

            # 1) Safe uppercase, dots, 63-char IDs and >8191 B (< 16384 B) accepted.
            long_id = "A" + "b_1.2-" * 10 + "xy"  # 63 chars
            self.assertEqual(len(long_id), 63)
            lines = [f"{core.INGAME_HEADER}{digest}", "[enabled]", f'"{long_id}" = true', '"MyMod.v2" = false']
            for idx in range(420):
                lines.append(f'"ExtraMod_{idx:03d}.v1" = true')
            body = "\n".join(lines) + "\n"
            self.assertGreater(len(body.encode("utf-8")), 8191)
            self.assertLess(len(body.encode("utf-8")), core.INGAME_CONFIG_MAX_BYTES)
            overlay.write_text(body, encoding="utf-8")
            parsed = core.saved_ingame_choices(game)
            self.assertTrue(parsed.get(long_id))
            self.assertIs(parsed.get("MyMod.v2"), False)

            # 2) Rejects >= 16384 B, ".." traversal, and 64-char IDs.
            overlay.write_text(body + ('"PadMod" = true\n' * 600), encoding="utf-8")
            self.assertGreaterEqual(overlay.stat().st_size, core.INGAME_CONFIG_MAX_BYTES)
            self.assertEqual(core.saved_ingame_choices(game), {})

            overlay.write_text(f'{core.INGAME_HEADER}{digest}\n[enabled]\n"Bad..Id" = true\n', encoding="utf-8")
            self.assertEqual(core.saved_ingame_choices(game), {})

            overlay.write_text(f'{core.INGAME_HEADER}{digest}\n[enabled]\n"{"x" * 64}" = true\n', encoding="utf-8")
            self.assertEqual(core.saved_ingame_choices(game), {})

            # 3) Rejects conflicting enabled mods based on installed mod.json.
            (game / "mods/dlss/mod.json").write_text(json.dumps({"id": "dlss", "conflicts": ["fsr"]}), encoding="utf-8")
            (game / "mods/fsr/mod.json").write_text(json.dumps({"id": "fsr", "conflicts": ["dlss"]}), encoding="utf-8")
            overlay.write_text(
                f'{core.INGAME_HEADER}{digest}\n[enabled]\n"dlss" = true\n"fsr" = true\n',
                encoding="utf-8",
            )
            self.assertEqual(core.saved_ingame_choices(game), {})

            # Non-conflicting selection succeeds cleanly.
            overlay.write_text(
                f'{core.INGAME_HEADER}{digest}\n[enabled]\n"dlss" = true\n"fsr" = false\n',
                encoding="utf-8",
            )
            self.assertEqual(core.saved_ingame_choices(game), {"dlss": True, "fsr": False})

    def test_hybrid_shader_pack_ingame_staging_and_materials_suppression(self) -> None:
        import dxilpatch

        stock_bytes = b"SYNTH_STOCK_HYBRID_STAGE" + b"\x33" * 256
        stock_sha = sha256_bytes(stock_bytes)
        stock_dxil = b"DXBC" + b"\x00" * 64 + b"STOCK_TERRAIN"
        mat_dxil = b"DXBC" + b"\x00" * 64 + b"MAT___TERRAIN"
        hvy_dxil = b"DXBC" + b"\x00" * 64 + b"HEAVY_TERRAIN"
        mat_patch = dxilpatch.build_dxil_patch(stock_dxil, mat_dxil)
        hvy_patch = dxilpatch.build_dxil_patch(stock_dxil, hvy_dxil)

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha):
            root = Path(td)
            kit = root / "kit"
            (kit / "runtime").mkdir(parents=True)
            (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"HOST"))
            game = root / "Dirt Town"
            (game / "shaders").mkdir(parents=True)
            (game / "dirttown.exe").write_bytes(stock_bytes)
            (game / "shaders/terrain_fs.dxil").write_bytes(stock_dxil)
            data = root / "data"

            # Import ingame-control + hybrid materials + hybrid heavy-shaders.
            z_menu = root / "ingame-control.zip"
            make_synthetic_plugin_zip(z_menu, "ingame-control", "In-game Control", "ingame_control.dll", stock_sha)
            menu_pkg = core.import_mod_zip(z_menu, data)

            def import_hybrid(mid: str, dll_name: str, patch_b: bytes, conflicts: list[str]) -> core.ModPackage:
                m = {
                    "schema": 2,
                    "id": mid,
                    "name": mid,
                    "version": "1.0.0",
                    "summary": mid,
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": stock_sha,
                    "plugin": {"dll": dll_name, "abi_version": 1, "priority": 50},
                    "shader_pack": {"patches_dir": "patches", "priority": 100},
                    "conflicts": conflicts,
                    "providers": [],
                }
                zp = root / f"{mid}.zip"
                with zipfile.ZipFile(zp, "w") as zf:
                    zf.writestr("mod.json", json.dumps(m))
                    zf.writestr(dll_name, make_synthetic_win64_dll(mid.encode("ascii")))
                    zf.writestr("patches/terrain_fs.dxilpatch", patch_b)
                return core.import_mod_zip(zp, data)

            mat_pkg = import_hybrid("materials", "materials.dll", mat_patch, [])
            import_hybrid("heavy-shaders", "heavy_shaders.dll", hvy_patch, ["materials"])

            # Existing user [toggles] in dt_materials.toml MUST be preserved.
            (game / core.MATERIALS_CONFIG_FILENAME).write_text(
                '[toggles]\nterrain = "procedural"\nvehicles = "pbr"\n',
                encoding="utf-8",
            )

            state = core.deploy_to_steam(game, [menu_pkg, mat_pkg], kit, data, LOADER_DIR, verify_depot=False)
            self.assertIn("heavy-shaders", state["managed_mods"])
            self.assertNotIn("heavy-shaders", state["enabled_mods"])
            self.assertTrue((game / "mods/heavy-shaders/heavy_shaders.dll").is_file())
            self.assertIn('"heavy-shaders" = false', (game / core.CONFIG_FILENAME).read_text(encoding="utf-8"))
            mat_toml = (game / core.MATERIALS_CONFIG_FILENAME).read_text(encoding="utf-8")
            self.assertIn('terrain = "procedural"', mat_toml)
            self.assertIn('"heavy-shaders" = false', mat_toml)

    def test_format_mod_summary_recommended_and_pure_shader_stem_dedup(self) -> None:
        sp = core.ShaderPackSpec(
            patches_dir="patches",
            mod_toml="mod.toml",
            atlas=None,
            patch_files=(
                "patches/terrain_fs.dxilpatch",
                "patches/terrain_fs.27140130.dxilpatch",
                "patches/mesh_fs.dxilpatch",
            ),
            priority=90,
        )
        pkg = core.ModPackage(
            id="demo-pack",
            name="Demo Pack",
            version="1.0.0",
            summary="Summary text",
            steam_app_id="5275590",
            steam_build_id=core.BUILD_ID,
            stock_exe_sha256=core.STOCK_EXE_SHA256,
            plugin_dll=None,
            plugin_dll_name="",
            abi_version=0,
            default_priority=90,
            conflicts=(),
            providers=(),
            root_dir=Path("/tmp/demo-pack"),
            requires=(),
            recommended=("engine-sounds",),
            shader_pack=sp,
            supported_builds=(core.BUILD_ID, "27140130"),
            kind="shader_pack",
        )
        summary = core.format_mod_summary(pkg)
        self.assertIn("2 shaders", summary)
        self.assertNotIn("3 shaders", summary)
        self.assertIn("Recommended: engine-sounds", summary)

    def test_build_release_sdk_headers_fsr_separate_shaders_and_heavy_shaders_dxc(self) -> None:
        import importlib.util

        def load_script(mod_name: str, rel: str):
            spec = importlib.util.spec_from_file_location(mod_name, ROOT / rel)
            assert spec and spec.loader
            mod = importlib.util.module_from_spec(spec)
            sys.modules[mod_name] = mod
            spec.loader.exec_module(mod)
            return mod

        br = load_script("dt_build_release_check", "scripts/build_release.py")
        bwp = load_script("dt_build_win_portable_check", "scripts/build_windows_portable.py")

        self.assertEqual(br.VERSION, core.LOADER_VERSION)
        self.assertEqual(bwp.VERSION, core.LOADER_VERSION)
        self.assertEqual(br.KNOWN_SHADER_SUBDIRS.get("heavy-shaders"), "heavy-shaders")

        plugins, packs = br.discover_release_specs(ROOT)
        by_plugin = {p.slug: p for p in plugins}
        by_pack = {p.slug: p for p in packs}
        self.assertIn("heavy-shaders", by_pack)
        self.assertTrue(by_pack["heavy-shaders"].has_plugin)
        self.assertTrue(by_pack["heavy-shaders"].needs_dxc)
        self.assertTrue(by_plugin["vehicle-framework"].needs_dxc)
        self.assertTrue(by_plugin["outlines"].needs_dxc)
        self.assertTrue(by_plugin["qh400-helicopter"].needs_dxc)

        expected_sdk = {f"sdk/{p.name}" for p in (ROOT / "sdk").glob("*.h")}
        self.assertGreaterEqual(len(expected_sdk), 6)
        self.assertIn("sdk/dt_temporal_mv_api.h", expected_sdk)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            out_dir = root / "out"
            work_dir = root / "work"
            work_dir.mkdir()
            host_dll = root / "version.dll"
            host_dll.write_bytes(make_synthetic_win64_dll(b"HOST"))

            # 1) Loader ZIP bundles ALL sdk/*.h headers.
            loader_zip = br.build_loader_zip(out_dir, host_dll)
            with zipfile.ZipFile(loader_zip, "r") as zf:
                self.assertTrue(expected_sdk <= set(zf.namelist()))

            # 2) FSR compiles mods/fsr/src into work_dir/fsr_shaders separately (never reuses dlss shaders!).
            fsr_calls: list[tuple[Path, Path, Path]] = []
            fsr_built_shaders: list[dict[str, Path]] = []

            class FakeFsrBuilder:
                @staticmethod
                def compile_motion_shaders(dxc_p: Path, out_d: Path, src_d: Path) -> dict[str, Path]:
                    fsr_calls.append((dxc_p, out_d, src_d))
                    return {"camera": out_d / "camera-motion.dxil"}

                @staticmethod
                def build_fsr_dll(out_dll: Path, sh: dict[str, Path]) -> Path:
                    fsr_built_shaders.append(sh)
                    out_dll.parent.mkdir(parents=True, exist_ok=True)
                    out_dll.write_bytes(make_synthetic_win64_dll(b"FAKE_FSR"))
                    return out_dll

            fake_dxc = root / "dxc"
            fake_dxc.write_bytes(b"")
            dlss_dummy_shaders = {"camera": root / "dlss_only.dxil"}
            with patch.object(br, "_load_module", return_value=FakeFsrBuilder):
                fsr_zip = br.build_plugin_zip(by_plugin["fsr"], out_dir, work_dir, dlss_dummy_shaders, fake_dxc)

            self.assertEqual(len(fsr_calls), 1)
            self.assertEqual(fsr_calls[0][1], work_dir / "fsr_shaders")
            self.assertEqual(fsr_calls[0][2], ROOT / "mods/fsr/src")
            self.assertEqual(fsr_built_shaders[0]["camera"].parent, work_dir / "fsr_shaders")
            with zipfile.ZipFile(fsr_zip, "r") as zf:
                self.assertTrue(expected_sdk <= set(zf.namelist()))

            # 3) Core Optimizations links to the tow solver benchmark in its packaged README.
            class FakeCoreBuilder:
                @staticmethod
                def build_plugin_dll(out_dll: Path) -> Path:
                    out_dll.parent.mkdir(parents=True, exist_ok=True)
                    out_dll.write_bytes(make_synthetic_win64_dll(b"FAKE_CORE"))
                    return out_dll

            with patch.object(br, "_load_module", return_value=FakeCoreBuilder):
                core_zip = br.build_plugin_zip(by_plugin["core-optimizations"], out_dir, work_dir, None, None)
            with zipfile.ZipFile(core_zip, "r") as zf:
                readme = zf.read("README.md").decode("utf-8")
                self.assertIn(
                    "https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/mods/core-optimizations/tow-chain-benchmarks-v3.png",
                    readme,
                )
                self.assertTrue(expected_sdk <= set(zf.namelist()))

            # 4) build_shader_pack_zip forwards dxc=dxc_path for heavy-shaders, bundles ALL sdk/*.h,
            #    recursively collects src/shaders, and copies manifest assets.
            received_dxc: list[Path | None] = []

            class FakeHeavyBuilder:
                @staticmethod
                def build_shader_pack(_stock: Path, _pack: Path, stage: Path):
                    pfile = stage / "mesh_fs.dxilpatch"
                    pfile.write_bytes(b"PATCH_DATA")
                    atlas = stage / "materials.dtmat"
                    atlas.write_bytes(b"DTMT_FAKE")
                    return [pfile], atlas

                @staticmethod
                def build_plugin_dll(out_dll: Path, dxc: Path | None = None) -> Path:
                    received_dxc.append(dxc)
                    out_dll.parent.mkdir(parents=True, exist_ok=True)
                    out_dll.write_bytes(make_synthetic_win64_dll(b"FAKE_HEAVY"))
                    return out_dll

            with patch.object(br, "_load_module", return_value=FakeHeavyBuilder):
                heavy_zip = br.build_shader_pack_zip(
                    by_pack["heavy-shaders"],
                    root / "stock_sh",
                    root / "mat_build",
                    out_dir,
                    work_dir,
                    allow_single_build_dev=True,
                    dxc_path=fake_dxc,
                )
            self.assertEqual(received_dxc, [fake_dxc])
            with zipfile.ZipFile(heavy_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertTrue(expected_sdk <= names)
                self.assertIn("shaders/gtao_main.hlsl", names)

            # 5) CLI guards missing --dxc for vehicle-framework, outlines, heavy-shaders, and dlss+fsr.
            for cli_args in (
                ["--only", "vehicle-framework", "--shader-dir", str(root), "--out", str(out_dir)],
                ["--only", "outlines", "--shader-dir", str(root), "--out", str(out_dir)],
                ["--only", "heavy-shaders", "--stock-shaders", str(root), "--materials-build", str(root), "--out", str(out_dir)],
                ["--only", "dlss", "--only", "fsr", "--shader-dir", str(root), "--out", str(out_dir)],
            ):
                proc = subprocess.run(
                    [sys.executable, str(ROOT / "scripts/build_release.py"), *cli_args],
                    capture_output=True, text=True, timeout=15,
                )
                self.assertNotEqual(proc.returncode, 0, f"Expected --dxc guard error for {cli_args}")
                self.assertIn("--dxc", proc.stderr)

    def test_mod_media_parsing_security_import_and_deploy_isolation(self):
        import struct
        import zlib

        def _make_tiny_png(r: int, g: int, b: int, width: int = 8, height: int = 4) -> bytes:
            def chunk(ctype: bytes, payload: bytes) -> bytes:
                return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", zlib.crc32(ctype + payload) & 0xFFFFFFFF)
            ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
            row = b"\x00" + bytes([r, g, b]) * width
            idat = zlib.compress(row * height)
            return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")

        # 1. Committed loader/media and all 17 mods/*/mod.json media declarations parse cleanly.
        loader_media = core.load_loader_media(LOADER_DIR)
        self.assertIsNotNone(loader_media)
        assert loader_media is not None
        self.assertIsNotNone(loader_media.banner)
        self.assertIsNotNone(loader_media.cover)
        self.assertGreaterEqual(len(loader_media.gallery), 3)

        mods_root = ROOT / "mods"
        checked_mods = 0
        for mod_dir in sorted(mods_root.iterdir()):
            mp = mod_dir / "mod.json"
            if not mp.is_file():
                continue
            raw = json.loads(mp.read_text(encoding="utf-8"))
            parsed = core._parse_mod_media(raw.get("media"), mod_dir, mod_dir.resolve(), str(mp))
            self.assertIsNotNone(parsed, f"{mod_dir.name} should declare valid offline media")
            assert parsed is not None
            self.assertIsNotNone(parsed.banner, f"{mod_dir.name} missing banner")
            self.assertIsNotNone(parsed.cover, f"{mod_dir.name} missing cover")
            self.assertGreaterEqual(len(parsed.gallery), 3, f"{mod_dir.name} gallery too small")
            checked_mods += 1
        self.assertGreaterEqual(checked_mods, 17)

        # 2. Import ZIP with media preserves media/, validates SHA256SUMS, and deploy_to_steam does not copy media/ to game_dir.
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data_dir = root / "data"
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"DT_HOST"))
            game_dir = root / "game"
            game_dir.mkdir()
            stock_exe = b"SYNTH_STOCK_MEDIA_DEPLOY" + b"\x11" * 256
            stock_sha = sha256_bytes(stock_exe)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)

            dll_bytes = make_synthetic_win64_dll(b"MEDIA_MOD")
            png_banner = _make_tiny_png(200, 140, 30, 16, 4)
            png_cover = _make_tiny_png(40, 120, 210, 16, 9)
            png_shot = _make_tiny_png(90, 180, 90, 16, 9)
            png_before = _make_tiny_png(120, 120, 120, 16, 9)
            png_after = _make_tiny_png(220, 190, 40, 16, 9)

            manifest = {
                "schema": 2,
                "id": "media-mod",
                "name": "Media Mod",
                "version": "1.0.0",
                "summary": "Mod with banner, cover, gallery, and comparison slider",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_sha,
                "plugin": {"dll": "media_mod.dll", "abi_version": 1, "priority": 50},
                "conflicts": [],
                "providers": [],
                "media": {
                    "banner": "media/banner.png",
                    "cover": "media/cover.png",
                    "gallery": [{"path": "media/shot-01.png", "caption": "In-Game Shot"}],
                    "comparisons": [{
                        "title": "Stock vs Modded",
                        "before": "media/cmp-01-before.png",
                        "after": "media/cmp-01-after.png",
                        "before_label": "Stock",
                        "after_label": "Modded",
                    }],
                },
            }
            files = {
                "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
                "media_mod.dll": dll_bytes,
                "media/banner.png": png_banner,
                "media/cover.png": png_cover,
                "media/shot-01.png": png_shot,
                "media/cmp-01-before.png": png_before,
                "media/cmp-01-after.png": png_after,
            }
            files["SHA256SUMS"] = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
            zpath = root / "media-mod.zip"
            with zipfile.ZipFile(zpath, "w") as zf:
                for fname, data in files.items():
                    zf.writestr(fname, data)

            pkg = core.import_mod_zip(zpath, data_dir)
            self.assertIsNotNone(pkg.media)
            assert pkg.media is not None
            self.assertEqual(pkg.media.banner, (data_dir / "mods/media-mod/media/banner.png").resolve())
            self.assertEqual(pkg.media.cover, (data_dir / "mods/media-mod/media/cover.png").resolve())
            self.assertEqual(len(pkg.media.gallery), 1)
            self.assertEqual(pkg.media.gallery[0].caption, "In-Game Shot")
            self.assertEqual(len(pkg.media.comparisons), 1)
            self.assertEqual(pkg.media.comparisons[0].before_label, "Stock")
            self.assertEqual(pkg.media.comparisons[0].after_label, "Modded")

            with patch.object(core, "STOCK_EXE_SHA256", stock_sha):
                core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            self.assertTrue((game_dir / "mods/media-mod/media_mod.dll").is_file())
            self.assertFalse((game_dir / "mods/media-mod/media").exists())

            # 3. Security validation: reject traversal, absolute path, bad extension, symlink, fake PNG header.
            bad_dir = root / "bad_mod"
            bad_dir.mkdir()
            (bad_dir / "media").mkdir()
            (bad_dir / "media/ok.png").write_bytes(png_cover)

            with self.assertRaises(ValueError):
                core._parse_mod_media({"cover": "../escape.png"}, bad_dir, bad_dir.resolve(), "test")
            with self.assertRaises(ValueError):
                core._parse_mod_media({"cover": "/tmp/abs.png"}, bad_dir, bad_dir.resolve(), "test")
            with self.assertRaises(ValueError):
                core._parse_mod_media({"cover": "media/evil.exe"}, bad_dir, bad_dir.resolve(), "test")

            fake_png = bad_dir / "media/fake.png"
            fake_png.write_bytes(b"MZ_NOT_A_PNG_HEADER")
            with self.assertRaisesRegex(ValueError, "Invalid image header"):
                core._parse_mod_media({"cover": "media/fake.png"}, bad_dir, bad_dir.resolve(), "test")

            sym_png = bad_dir / "media/link.png"
            sym_png.symlink_to(bad_dir / "media/ok.png")
            with self.assertRaisesRegex(ValueError, "symlink"):
                core._parse_mod_media({"cover": "media/link.png"}, bad_dir, bad_dir.resolve(), "test")

    def test_incremental_deploy_skips_unchanged_and_invalidates_on_change(self) -> None:
        import time
        import dxilpatch

        stock_exe = b"SYNTH_STOCK_EXE_INCR_" + bytes(range(256)) * 4
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_pack = b"DIGP_STOCK_PACK_INCR_" + b"\x42" * 512
        stock_terrain = b"DXBC" + bytes((i * 23 + 3) & 0xFF for i in range(512))
        stock_mesh = b"DXBC" + bytes((i * 41 + 11) & 0xFF for i in range(512))
        target_terrain = b"DXBC" + b"MOD_TERRAIN_V1___" + stock_terrain[21:]
        target_mesh_v1 = b"DXBC" + b"MOD_MESH_V1______" + stock_mesh[21:]
        target_mesh_v2 = b"DXBC" + b"MOD_MESH_V2_NEW__" + stock_mesh[21:]
        terrain_patch = dxilpatch.build_dxil_patch(stock_terrain, target_terrain)
        mesh_patch_v1 = dxilpatch.build_dxil_patch(stock_mesh, target_mesh_v1)
        mesh_patch_v2 = dxilpatch.build_dxil_patch(stock_mesh, target_mesh_v2)

        # Synthetic valid DTMT v2 (BC7) 16x16x16 atlas.
        mips = 5
        one_layer = sum(((max(1, 16 >> m) + 3) // 4) ** 2 * 16 for m in range(mips))
        atlas_payload_sz = one_layer * 16 * 2
        atlas_bytes = struct.pack("<4s7I", b"DTMT", 2, 16, 16, 16, mips, 2, atlas_payload_sz) + (b"\x5A" * atlas_payload_sz)

        host_bytes = make_synthetic_win64_dll(b"HOST_INCR_V1")
        provider_bytes = b"SYNTH_NVNGX_INCR_" + (b"\x3C" * 4096)

        def age_back(path: Path, seconds: int = 60) -> None:
            t_ns = time.time_ns() - seconds * 1_000_000_000
            os.utime(path, ns=(t_ns, t_ns))

        with tempfile.TemporaryDirectory() as td, \
             patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha), \
             patch.dict(core.KNOWN_STOCK_BUILDS, {stock_exe_sha: ("27184849", core.STOCK_MANIFEST)}, clear=True):
            root = Path(td)
            kit_dir = root / "kit"
            loader_dir = root / "loader_cfg"
            data_dir = root / "data"
            game_dir = root / "Dirt Town"
            for d in (kit_dir / "runtime", loader_dir, data_dir, game_dir / "shaders"):
                d.mkdir(parents=True)

            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            stock_files = {
                "dirttown.exe": stock_exe,
                "data.pack": stock_pack,
                "shaders/terrain_fs.dxil": stock_terrain,
                "shaders/mesh_fs.dxil": stock_mesh,
            }
            for rel_name, payload in stock_files.items():
                (game_dir / rel_name).write_bytes(payload)
            (loader_dir / core.STOCK_MANIFEST).write_text(
                "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(stock_files.items())),
                encoding="utf-8",
            )

            prov_src = root / "nvngx_dlss.dll"
            prov_src.write_bytes(provider_bytes)

            # Import DLSS plugin (with provider) + hybrid Materials plugin/shader pack (with atlas + 2 patches + 2 assets).
            dlss_zip = root / "dlss.zip"
            make_synthetic_plugin_zip(
                dlss_zip, "dlss", "Dirt Town DLSS", "dlss.dll", stock_exe_sha, priority=65, provider_bytes=provider_bytes
            )
            pkg_dlss = core.import_mod_zip(dlss_zip, data_dir)

            mat_manifest = {
                "schema": 2,
                "id": "materials",
                "name": "Materials",
                "version": "1.0.0",
                "summary": "Hybrid shader pack + assets",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "materials.dll", "abi_version": 1, "priority": 60},
                "shader_pack": {"patches_dir": "patches", "atlas": "materials.dtmat", "priority": 100},
                "assets": ["assets/bank_01.wav", "assets/bank_02.wav"],
                "conflicts": [],
                "providers": [],
            }
            mat_zip = root / "materials.zip"
            with zipfile.ZipFile(mat_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(mat_manifest))
                zf.writestr("materials.dll", make_synthetic_win64_dll(b"MAT_INCR"))
                zf.writestr("patches/terrain_fs.dxilpatch", terrain_patch)
                zf.writestr("patches/mesh_fs.dxilpatch", mesh_patch_v1)
                zf.writestr("materials.dtmat", atlas_bytes)
                zf.writestr("assets/bank_01.wav", b"RIFF_BANK_01_V1")
                zf.writestr("assets/bank_02.wav", b"RIFF_BANK_02_V1")
            pkg_mat = core.import_mod_zip(mat_zip, data_dir)

            # 1. Racily-clean stock guard: freshly created stock files (<2s old) are NOT stat-cached,
            #    so even a same-length in-place overwrite with an identical mtime_ns is caught immediately.
            st1 = core.deploy_to_steam(
                game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                provider_paths={"ngx": prov_src}, verify_depot=True,
            )
            self.assertEqual(st1["stock_fingerprints"], {})

            mesh_stock_path = game_dir / "shaders/mesh_fs.dxil"
            orig_st = mesh_stock_path.stat()
            tampered_same_len = bytes([stock_mesh[0] ^ 0xFF]) + stock_mesh[1:]
            mesh_stock_path.write_bytes(tampered_same_len)
            os.utime(mesh_stock_path, ns=(orig_st.st_atime_ns, orig_st.st_mtime_ns))
            with self.assertRaisesRegex(ValueError, "verification failed.*mesh_fs"):
                core.deploy_to_steam(
                    game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                    provider_paths={"ngx": prov_src}, verify_depot=True,
                )
            mesh_stock_path.write_bytes(stock_mesh)

            # 2. Age stock files past the 2s racily-clean window (simulating a real Steam install),
            #    run one deploy to populate stock_fingerprints, then verify repeated Apply skips EVERYTHING.
            for rel_name in stock_files:
                age_back(game_dir / rel_name, seconds=60)
            st2 = core.deploy_to_steam(
                game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                provider_paths={"ngx": prov_src}, verify_depot=True,
            )
            self.assertEqual(set(st2["stock_fingerprints"].keys()), set(stock_files.keys()))
            self.assertIn("nvngx_dlss.dll", st2["provider_fingerprints"])
            self.assertIn("mods/materials/materials.dtmat", st2["deployed_fingerprints"])
            self.assertIn("mods/materials/shaders/terrain_fs.dxil", st2["deployed_fingerprints"])
            self.assertIn("mods/materials/assets/bank_01.wav", st2["deployed_fingerprints"])
            self.assertIn("version.dll", st2["deployed_fingerprints"])

            tracked_outputs = [
                game_dir / "version.dll",
                game_dir / "nvngx_dlss.dll",
                game_dir / "mods/dlss/dlss.dll",
                game_dir / "mods/materials/materials.dll",
                game_dir / "mods/materials/materials.dtmat",
                game_dir / "mods/materials/shaders/terrain_fs.dxil",
                game_dir / "mods/materials/shaders/mesh_fs.dxil",
                game_dir / "mods/materials/assets/bank_01.wav",
                game_dir / "mods/materials/assets/bank_02.wav",
            ]
            snap_before = {p: (p.stat().st_ino, p.stat().st_mtime_ns) for p in tracked_outputs}

            def count_calls(prov_arg: dict[str, Path | None], *, full_verify: bool = False) -> dict[str, int]:
                counts = {"sha256": 0, "provider_read": 0, "copy": 0, "dxil": 0}
                orig_sha = core.sha256_file
                orig_prov = core.read_verified_provider
                orig_copy = core.atomic_copy_file
                orig_dxil = core.dxilpatch.apply_dxil_patch

                def w_sha(p: Path) -> str:
                    counts["sha256"] += 1
                    return orig_sha(p)

                def w_prov(*a, **kw):
                    counts["provider_read"] += 1
                    return orig_prov(*a, **kw)

                def w_copy(*a, **kw):
                    counts["copy"] += 1
                    return orig_copy(*a, **kw)

                def w_dxil(*a, **kw):
                    counts["dxil"] += 1
                    return orig_dxil(*a, **kw)

                with patch.object(core, "sha256_file", side_effect=w_sha), \
                     patch.object(core, "read_verified_provider", side_effect=w_prov), \
                     patch.object(core, "atomic_copy_file", side_effect=w_copy), \
                     patch.object(core.dxilpatch, "apply_dxil_patch", side_effect=w_dxil):
                    core.deploy_to_steam(
                        game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                        provider_paths=prov_arg, verify_depot=True, full_verify=full_verify,
                    )
                return counts

            # Repeated Apply validates content, but avoids copying or reconstructing unchanged output.
            c_noop = count_calls({"ngx": prov_src})
            self.assertEqual(c_noop, {"sha256": 0, "provider_read": 0, "copy": 0, "dxil": 0})
            self.assertEqual({p: (p.stat().st_ino, p.stat().st_mtime_ns) for p in tracked_outputs}, snap_before)

            # Reusing the already-deployed provider also leaves unchanged output untouched.
            c_noop_reuse = count_calls({})
            self.assertEqual(c_noop_reuse, {"sha256": 0, "provider_read": 0, "copy": 0, "dxil": 0})
            self.assertEqual({p: (p.stat().st_ino, p.stat().st_mtime_ns) for p in tracked_outputs}, snap_before)

            # 3a. Corrupt a single deployed .dxil -> ONLY that shader reconstructs; everything else stays untouched!
            terrain_dst = game_dir / "mods/materials/shaders/terrain_fs.dxil"
            terrain_dst.write_bytes(b"CORRUPTED_SHADER")
            c_dxil = count_calls({"ngx": prov_src})
            self.assertEqual(c_dxil, {"sha256": 0, "provider_read": 0, "copy": 0, "dxil": 1})
            self.assertEqual(terrain_dst.read_bytes(), target_terrain)
            self.assertEqual(
                (game_dir / "mods/materials/shaders/mesh_fs.dxil").stat().st_ino,
                snap_before[game_dir / "mods/materials/shaders/mesh_fs.dxil"][0],
            )

            # 3b. Modify a single source asset -> ONLY that asset copies!
            bank1_src = pkg_mat.root_dir / "assets/bank_01.wav"
            bank1_src.write_bytes(b"RIFF_BANK_01_V2_UPDATED")
            c_asset = count_calls({"ngx": prov_src})
            self.assertEqual(c_asset, {"sha256": 0, "provider_read": 0, "copy": 1, "dxil": 0})
            self.assertEqual((game_dir / "mods/materials/assets/bank_01.wav").read_bytes(), b"RIFF_BANK_01_V2_UPDATED")
            self.assertEqual(
                (game_dir / "mods/materials/assets/bank_02.wav").stat().st_ino,
                snap_before[game_dir / "mods/materials/assets/bank_02.wav"][0],
            )

            # 3c. Update a source .dxilpatch -> ONLY that shader reconstructs with new target bytes!
            (pkg_mat.root_dir / "patches/mesh_fs.dxilpatch").write_bytes(mesh_patch_v2)
            c_patch = count_calls({"ngx": prov_src})
            self.assertEqual(c_patch, {"sha256": 0, "provider_read": 0, "copy": 0, "dxil": 1})
            self.assertEqual((game_dir / "mods/materials/shaders/mesh_fs.dxil").read_bytes(), target_mesh_v2)

            # 3d. Delete deployed provider -> re-verifies and restores provider cleanly.
            (game_dir / "nvngx_dlss.dll").unlink()
            c_prov_restore = count_calls({"ngx": prov_src})
            self.assertEqual(c_prov_restore, {"sha256": 0, "provider_read": 1, "copy": 0, "dxil": 0})
            self.assertEqual((game_dir / "nvngx_dlss.dll").read_bytes(), provider_bytes)

            # 3e. Tamper provider source -> detected and rejected BEFORE touching game_dir.
            prov_src.write_bytes(b"TAMPERED_PROVIDER_BYTES")
            with self.assertRaisesRegex(ValueError, "Expected Test NVIDIA DLSS"):
                core.deploy_to_steam(
                    game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                    provider_paths={"ngx": prov_src}, verify_depot=True,
                )
            self.assertEqual((game_dir / "nvngx_dlss.dll").read_bytes(), provider_bytes)
            prov_src.write_bytes(provider_bytes)

            # 3f. Tamper settled stock file -> mtime/size change invalidates stock cache immediately!
            mesh_stock_path.write_bytes(b"TAMPERED_SETTLED_SHADER")
            with self.assertRaisesRegex(ValueError, "verification failed.*mesh_fs"):
                core.deploy_to_steam(
                    game_dir, [pkg_dlss, pkg_mat], kit_dir, data_dir, loader_dir,
                    provider_paths={"ngx": prov_src}, verify_depot=True,
                )
            mesh_stock_path.write_bytes(stock_mesh)
            age_back(mesh_stock_path, seconds=60)

            # 4. full_verify=True bypasses ALL stat caches and re-verifies/re-deploys everything!
            c_full = count_calls({"ngx": prov_src}, full_verify=True)
            self.assertGreaterEqual(c_full["sha256"], len(stock_files))
            self.assertEqual(c_full["provider_read"], 1)
            self.assertEqual(c_full["dxil"], 2)
            self.assertGreaterEqual(c_full["copy"], 6)  # atlas + 2 assets + 2 plugin DLLs + manifests

            # 5. uninstall_from_steam removes host's .dt_exe_hash.cache (+ .tmp) cleanly!
            exe_cache = game_dir / core.EXE_HASH_CACHE_FILENAME
            exe_cache_tmp = game_dir / (core.EXE_HASH_CACHE_FILENAME + ".tmp")
            exe_cache.write_bytes(b"DTEH_CACHE_DATA")
            exe_cache_tmp.write_bytes(b"DTEH_CACHE_TMP")
            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse(exe_cache.exists())
            self.assertFalse(exe_cache_tmp.exists())
            self.assertFalse((game_dir / core.STATE_FILENAME).exists())
            self.assertFalse((game_dir / "nvngx_dlss.dll").exists())
            self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_exe)

    def test_release_bundle_at_top_rule_and_defaults(self):
        import importlib.util

        spec = importlib.util.spec_from_file_location("dt_build_release_top", ROOT / "scripts/build_release.py")
        assert spec and spec.loader
        br = importlib.util.module_from_spec(spec)
        sys.modules["dt_build_release_top"] = br
        spec.loader.exec_module(br)

        # Full release/pre-release builds default to building All-in-One Bundles; --no-bundle opts out for dev only.
        self.assertTrue(br.should_build_bundle(only=None, bundle=False, no_bundle=False))
        self.assertFalse(br.should_build_bundle(only=None, bundle=False, no_bundle=True))
        self.assertFalse(br.should_build_bundle(only=["outlines"], bundle=False, no_bundle=False))
        self.assertTrue(br.should_build_bundle(only=["outlines"], bundle=True, no_bundle=False))

        # Mutually exclusive CLI flags fail closed.
        proc = subprocess.run(
            [sys.executable, str(ROOT / "scripts/build_release.py"), "--bundle", "--no-bundle", "--out", "/tmp/unused"],
            capture_output=True, text=True, timeout=15,
        )
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("--no-bundle", proc.stderr)

        def write_release_dir(dist_dir: Path, names: list[str], *, omit_from_sums: set[str] | None = None) -> None:
            dist_dir.mkdir(parents=True, exist_ok=True)
            sums = []
            for name in sorted(names):
                zp = dist_dir / name
                br.write_zip(zp, {"README.md": (f"dummy {name}\n".encode("utf-8"), 0o644)})
                if not omit_from_sums or name not in omit_from_sums:
                    sums.append(f"{br.sha256_file_stream(zp)}  {name}\n")
            (dist_dir / "SHA256SUMS").write_text("".join(sums), encoding="utf-8")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # 1) Valid stable and pre-release sets place Windows x64 bundle #1 and cross-platform bundle #2.
            for ver in ("0.5.1", "0.5.1-rc2"):
                d = root / f"ok-{ver}"
                write_release_dir(d, [
                    f"dirt-town-all-mods-bundle-{ver}-b{core.BUILD_ID}-windows-x64.zip",
                    f"dirt-town-all-mods-bundle-{ver}-b{core.BUILD_ID}.zip",
                    f"dirt-town-asset-overlay-0.2.0-b{core.BUILD_ID}.zip",
                    f"dirt-town-native-mod-loader-{ver}-b{core.BUILD_ID}-windows-x64.zip",
                ])
                br.verify_release_bundle_at_top(d, require_windows_bundle=True)

            # 2) Missing bundles (e.g. only individual mods + loader) fails closed.
            d_missing = root / "missing-bundles"
            write_release_dir(d_missing, [
                f"dirt-town-asset-overlay-0.2.0-b{core.BUILD_ID}.zip",
                f"dirt-town-native-mod-loader-0.5.1-b{core.BUILD_ID}-windows-x64.zip",
            ])
            with self.assertRaisesRegex(ValueError, "All-in-One Bundle"):
                br.verify_release_bundle_at_top(d_missing, require_windows_bundle=True)

            # 3) Missing Windows x64 bundle fails closed when require_windows_bundle=True, passes when False.
            d_linux_only = root / "linux-only"
            write_release_dir(d_linux_only, [
                f"dirt-town-all-mods-bundle-0.5.1-b{core.BUILD_ID}.zip",
                f"dirt-town-asset-overlay-0.2.0-b{core.BUILD_ID}.zip",
            ])
            with self.assertRaisesRegex(ValueError, "Windows x64 All-in-One Bundle"):
                br.verify_release_bundle_at_top(d_linux_only, require_windows_bundle=True)
            br.verify_release_bundle_at_top(d_linux_only, require_windows_bundle=False)

            # 4) Any release asset sorting ahead of dirt-town-all-mods-bundle-* fails closed.
            d_hijacked = root / "hijacked-top"
            write_release_dir(d_hijacked, [
                f"dirt-town-aa-first-0.1.0-b{core.BUILD_ID}.zip",
                f"dirt-town-all-mods-bundle-0.5.1-b{core.BUILD_ID}-windows-x64.zip",
                f"dirt-town-all-mods-bundle-0.5.1-b{core.BUILD_ID}.zip",
            ])
            with self.assertRaisesRegex(ValueError, "must sort at the very top"):
                br.verify_release_bundle_at_top(d_hijacked, require_windows_bundle=True)

            # 5) SHA256SUMS omitting a bundle fails closed.
            d_bad_sums = root / "bad-sums"
            win_name = f"dirt-town-all-mods-bundle-0.5.1-b{core.BUILD_ID}-windows-x64.zip"
            write_release_dir(
                d_bad_sums,
                [win_name, f"dirt-town-all-mods-bundle-0.5.1-b{core.BUILD_ID}.zip"],
                omit_from_sums={win_name},
            )
            with self.assertRaisesRegex(ValueError, "SHA256SUMS missing"):
                br.verify_release_bundle_at_top(d_bad_sums, require_windows_bundle=True)

    def test_multiplayer_compat_schema_manifests_inference_and_summary(self):
        # 1. Every committed mods/*/mod.json declares valid simplified multiplayer metadata.
        mods_root = ROOT / "mods"
        expected_scopes = {
            "asset-overlay": "client_only",
            "baja-buggy": "all_players",
            "core-optimizations": "all_players",
            "dlss": "client_only",
            "engine-sounds": "client_only",
            "flowing-water": "client_only",
            "fsr": "client_only",
            "heavy-shaders": "client_only",
            "ingame-control": "client_only",
            "materials": "client_only",
            "multiplayer-optimizations": "all_players",
            "outlines": "client_only",
            "qh400-helicopter": "all_players",
            "resolution-picker": "client_only",
            "ridge10-glider": "all_players",
            "s70-skidsteer": "all_players",
            "tx240-trencher": "all_players",
            "vehicle-framework": "all_players",
            "vehicle-optimization": "client_only",
            "visual-overhaul": "client_only",
        }
        seen_slugs: set[str] = set()
        for mod_dir in sorted(mods_root.iterdir()):
            mjson = mod_dir / "mod.json"
            if not mjson.is_file():
                continue
            seen_slugs.add(mod_dir.name)
            raw = json.loads(mjson.read_text(encoding="utf-8"))
            parsed = core._parse_multiplayer_compat(
                raw.get("multiplayer"), kind="plugin", deploy_meta={}, context=str(mjson), mod_id=mod_dir.name
            )
            self.assertTrue(parsed.declared, f"{mod_dir.name} must explicitly declare multiplayer metadata")
            self.assertIn(parsed.scope, core.MULTIPLAYER_SCOPES)
            self.assertEqual(raw["multiplayer"]["scope"], parsed.scope, f"{mod_dir.name} should use canonical scope")
            self.assertTrue(parsed.note, f"{mod_dir.name} should provide a clear multiplayer note")
            if mod_dir.name in expected_scopes:
                self.assertEqual(parsed.scope, expected_scopes[mod_dir.name], f"Unexpected scope for {mod_dir.name}")
        self.assertTrue(set(expected_scopes).issubset(seen_slugs))

        # 2. Validation accepts canonical + legacy shorthand/objects, normalizes legacy scopes, and rejects invalid scopes / bad notes.
        shorthand = core._parse_multiplayer_compat("host_only", kind="plugin", deploy_meta={}, context="test")
        self.assertEqual(shorthand.scope, "all_players")
        self.assertTrue(shorthand.declared)
        self.assertIn("install", shorthand.effective_note.lower())

        legacy_unsynced = core._parse_multiplayer_compat(
            {"scope": "unsynced", "note": "Local-only flight."}, kind="plugin", deploy_meta={}, context="test", mod_id="ridge10-glider"
        )
        self.assertEqual(legacy_unsynced.scope, "solo_only")
        self.assertEqual(legacy_unsynced.note, "Local-only flight.")

        legacy_ao = core._parse_multiplayer_compat(
            {"scope": "depends", "note": "Depends on overlays."}, kind="plugin", deploy_meta={}, context="test", mod_id="asset-overlay"
        )
        self.assertEqual(legacy_ao.scope, "client_only")

        legacy_may = core._parse_multiplayer_compat(
            {"scope": "may_desync", "note": "Best when matched."}, kind="plugin", deploy_meta={}, context="test", mod_id="tow-optimization"
        )
        self.assertEqual(legacy_may.scope, "all_players")
        self.assertEqual(legacy_may.note, "Best when matched.")

        with self.assertRaisesRegex(ValueError, "Invalid multiplayer"):
            core._parse_multiplayer_compat({"scope": "bogus_scope"}, kind="plugin", deploy_meta={}, context="test")
        with self.assertRaisesRegex(ValueError, "Invalid multiplayer.note"):
            core._parse_multiplayer_compat({"scope": "client_only", "note": 123}, kind="plugin", deploy_meta={}, context="test")
        with self.assertRaisesRegex(ValueError, "exceeds"):
            core._parse_multiplayer_compat(
                {"scope": "client_only", "note": "x" * (core.MAX_MP_NOTE_CHARS + 5)},
                kind="plugin", deploy_meta={}, context="test",
            )

        # 3. Conservative fallback inference across all package kinds maps cleanly into client_only / all_players.
        self.assertEqual(core.infer_multiplayer_compat("shader_pack").scope, "client_only")
        self.assertEqual(core.infer_multiplayer_compat("official").scope, "all_players")
        self.assertEqual(core.infer_multiplayer_compat("map").scope, "all_players")
        self.assertEqual(
            core.infer_multiplayer_compat("overlay", {"site_edits": [{"file": "sites/a.toml"}]}).scope,
            "all_players",
        )
        self.assertEqual(
            core.infer_multiplayer_compat("overlay", {"overlay_files": ["textures/cab.png", "sounds/horn.wav"]}).scope,
            "client_only",
        )
        self.assertEqual(
            core.infer_multiplayer_compat("overlay", {"overlay_files": ["data/shop.toml"]}).scope,
            "all_players",
        )
        self.assertEqual(
            core.infer_multiplayer_compat("community", {"has_catalog": True}).scope,
            "all_players",
        )
        self.assertEqual(core.infer_multiplayer_compat("community", {"has_code_dll": True}).scope, "all_players")
        self.assertEqual(core.infer_multiplayer_compat("proxy_version").scope, "all_players")
        self.assertEqual(core.infer_multiplayer_compat("proxy_winmm").scope, "all_players")
        self.assertEqual(core.infer_multiplayer_compat("plugin").scope, "all_players")

        # 3b. Known first-party mod IDs fall back gracefully for older cached mod.json files, while
        #     explicit manifest declarations always take precedence and undeclared third-party IDs default safely to all_players.
        legacy_tow = core._parse_multiplayer_compat(
            None, kind="plugin", deploy_meta={}, context="legacy", mod_id="tow-optimization",
        )
        self.assertEqual(legacy_tow.scope, "all_players")
        self.assertFalse(legacy_tow.declared)
        override_tow = core._parse_multiplayer_compat(
            {"scope": "client_only", "note": "Custom override"},
            kind="plugin", deploy_meta={}, context="override", mod_id="tow-optimization",
        )
        self.assertEqual(override_tow.scope, "client_only")
        self.assertTrue(override_tow.declared)
        unknown_third = core._parse_multiplayer_compat(
            None, kind="plugin", deploy_meta={}, context="thirdparty", mod_id="random-third-party-mod",
        )
        self.assertEqual(unknown_third.scope, "all_players")

        # 4. Filter matching, choice generation, and loadout summary logic.
        def fake_mod(mid: str, name: str, scope: str) -> core.ModPackage:
            return core.ModPackage(
                id=mid, name=name, version="1.0.0", summary="", steam_app_id="5275590",
                steam_build_id="27184849", stock_exe_sha256="", plugin_dll=None,
                plugin_dll_name="", abi_version=1, default_priority=50,
                conflicts=(), providers=(), root_dir=ROOT,
                multiplayer=core.MultiplayerCompat(scope=scope, note=f"{scope} note", declared=True),
            )

        m_client = fake_mod("dlss", "DLSS", "client_only")
        m_glider = fake_mod("ridge10-glider", "RIDGE 10", "solo_only")
        m_all = fake_mod("vehicle-framework", "Vehicle Framework", "all_players")
        m_heli = fake_mod("qh400-helicopter", "QH-400 Helicopter", "all_players")
        m_tow = fake_mod("tow-optimization", "Tow Opt", "all_players")
        sample = [m_client, m_glider, m_all, m_heli, m_tow]

        self.assertTrue(core.mod_matches_mp_filter(m_client, "all"))
        self.assertTrue(core.mod_matches_mp_filter(m_client, "client_only"))
        self.assertFalse(core.mod_matches_mp_filter(m_client, "all_players"))
        self.assertTrue(core.mod_matches_mp_filter(m_tow, "all_players"))
        self.assertTrue(core.mod_matches_mp_filter(m_glider, "solo_only"))

        choices = core.build_mp_filter_choices(sample)
        self.assertEqual([k for k, _ in choices], ["all", "client_only", "all_players", "solo_only"])
        self.assertEqual(dict(choices)["client_only"], "Client Only (1)")
        self.assertEqual(dict(choices)["all_players"], "All Players (3)")
        self.assertEqual(dict(choices)["solo_only"], "Solo Only (1)")

        self.assertEqual(core.summarize_selection_multiplayer([])["level"], "vanilla")
        s_client = core.summarize_selection_multiplayer([m_client])
        self.assertEqual(s_client["level"], "client_only")
        self.assertIn("Client-only safe", s_client["headline"])

        s_solo = core.summarize_selection_multiplayer([m_client, m_glider])
        self.assertEqual(s_solo["level"], "solo_only")
        self.assertEqual(s_solo["headline"], "Co-op: 1 solo-only")
        self.assertIn("RIDGE 10", s_solo["tooltip"])

        s_all = core.summarize_selection_multiplayer([m_client, m_all, m_tow, m_glider])
        self.assertEqual(s_all["level"], "all_players")
        self.assertEqual(s_all["headline"], "Co-op: 2 all-players · 1 solo-only")
        self.assertIn("Tow Opt", s_all["tooltip"])
        self.assertIn("RIDGE 10", s_all["tooltip"])
        self.assertIn("DLSS", s_all["tooltip"])

        s_heli_solo = core.summarize_selection_multiplayer([m_heli])
        self.assertEqual(s_heli_solo["level"], "warn")
        self.assertTrue(any("without Vehicle Framework" in n for n in s_heli_solo["notes"]))

    def test_own_runtime_host_never_preserved_or_self_chainloaded_and_self_heals(self) -> None:
        """Another build of our own version.dll (even with ModLoaderApi export string) must never
        be preserved as dt_chainload_version.dll, imported as proxy_version, restored on uninstall,
        or retained across re-apply; previously self-chainloaded installs must self-heal cleanly."""
        stock_exe = b"FAKE_STOCK_EXE_SELF_HOST_GUARD"
        stock_exe_sha = sha256_bytes(stock_exe)

        own_host_old = make_synthetic_win64_dll(
            b"ModLoaderApi\x00" + core.OWN_HOST_SIGNATURE + b" v0.5.1 (ABI v1) old-build"
        )
        own_host_new = make_synthetic_win64_dll(
            b"ModLoaderApi\x00" + core.OWN_HOST_SIGNATURE + b" v0.5.1 (ABI v1) new-build"
        )
        self.assertNotEqual(sha256_bytes(own_host_old), sha256_bytes(own_host_new))

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game_dir = root / "Dirt Town"
            kit_dir = root / "kit"
            data_dir = root / "data"
            loader_dir = root / "loader"
            (game_dir / "shaders").mkdir(parents=True)
            (kit_dir / "runtime").mkdir(parents=True)
            loader_dir.mkdir(parents=True)

            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (kit_dir / "runtime/version.dll").write_bytes(own_host_new)

            pkg_zip = root / "sample.zip"
            make_synthetic_plugin_zip(pkg_zip, "sample-mod", "Sample Mod", "sample.dll", stock_exe_sha)
            pkg = core.import_mod_zip(pkg_zip, data_dir)

            # 1. Pre-existing different build of our own version.dll without .dt-mod-state.json:
            #    inspect_game must recognize it as our own outdated host, NOT foreign_host_dll.
            (game_dir / "version.dll").write_bytes(own_host_old)
            with patch.object(core, "KNOWN_STOCK_BUILDS", {stock_exe_sha: ("27184849", core.STOCK_MANIFEST)}):
                st_pre = core.inspect_game(game_dir, kit_dir, loader_dir)
                self.assertTrue(st_pre.host_installed)
                self.assertFalse(st_pre.host_up_to_date)
                self.assertFalse(st_pre.foreign_host_dll)
                self.assertIsNone(st_pre.foreign_host_kind)
                self.assertFalse(any(i.code == "foreign_version_dll" for i in st_pre.health_issues))

                # 2. Importing our own version.dll (via ZIP or from game_dir) must be rejected cleanly.
                with self.assertRaisesRegex(ValueError, "own runtime host"):
                    core.import_foreign_dll_from_game(game_dir, data_dir, "version.dll")
                own_zip = root / "own_host.zip"
                with zipfile.ZipFile(own_zip, "w") as zf:
                    zf.writestr("version.dll", own_host_old)
                with self.assertRaisesRegex(ValueError, "own runtime host"):
                    core.import_mod_zip(own_zip, data_dir)

                # 3. deploy_to_steam replaces our older build cleanly without creating dt_chainload_version.dll.
                state = core.deploy_to_steam(
                    game_dir, [pkg], kit_dir, data_dir, loader_dir, verify_depot=False,
                )
                self.assertEqual((game_dir / "version.dll").read_bytes(), own_host_new)
                self.assertFalse((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).exists())
                self.assertEqual(state["chainload_dlls"], [])
                self.assertNotIn("preserved_foreign_host", state)
                self.assertEqual(state["native_mods_dir"], "mods")
                self.assertTrue((game_dir / "mods/sample-mod/mod.json").is_file())

                # 4. Simulate an already-broken install (previous loader preserved our own host as
                #    dt_chainload_version.dll, isolated mods in dt_mods/, and GUI saved chainload pref).
                (game_dir / core.PRESERVED_FOREIGN_HOST_NAME).write_bytes(own_host_old)
                (game_dir / "mods").rename(game_dir / "dt_mods")
                broken_state = dict(state)
                broken_state["native_mods_dir"] = "dt_mods"
                broken_state["chainload_dlls"] = [core.PRESERVED_FOREIGN_HOST_NAME]
                broken_state["preserved_foreign_host"] = core.PRESERVED_FOREIGN_HOST_NAME
                broken_state["preserved_foreign_host_sha256"] = sha256_bytes(own_host_old)
                (game_dir / core.STATE_FILENAME).write_text(json.dumps(broken_state, indent=2), encoding="utf-8")

                # inspect_game reports the self_chainload_host health warning.
                st_broken = core.inspect_game(game_dir, kit_dir, loader_dir)
                self.assertTrue(any(i.code == "self_chainload_host" for i in st_broken.health_issues))

                # Re-applying (even with stale chainload_dlls=[dt_chainload_version.dll] from loader.ini)
                # removes dt_chainload_version.dll, drops [chainload], and migrates dt_mods/ -> mods/.
                healed = core.deploy_to_steam(
                    game_dir, [pkg], kit_dir, data_dir, loader_dir,
                    chainload_dlls=[core.PRESERVED_FOREIGN_HOST_NAME],
                    verify_depot=False,
                )
                self.assertFalse((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).exists())
                self.assertEqual(healed["chainload_dlls"], [])
                self.assertNotIn("preserved_foreign_host", healed)
                self.assertEqual(healed["native_mods_dir"], "mods")
                self.assertFalse((game_dir / "dt_mods").exists())
                self.assertTrue((game_dir / "mods/sample-mod/mod.json").is_file())
                self.assertTrue(any("Removed duplicate self-host chainload backup" in w for w in healed["warnings"]))
                self.assertNotIn("[chainload]", (game_dir / core.CONFIG_FILENAME).read_text(encoding="utf-8"))

                # 5. Explicitly chainloading some other filename containing our own host must fail closed.
                (game_dir / "other_copy.dll").write_bytes(own_host_old)
                with self.assertRaisesRegex(ValueError, "own runtime host"):
                    core.deploy_to_steam(
                        game_dir, [pkg], kit_dir, data_dir, loader_dir,
                        chainload_dlls=["other_copy.dll"],
                        verify_depot=False,
                    )
                (game_dir / "other_copy.dll").unlink()

                # 6. uninstall_from_steam on a previously-broken install removes the self-host backup
                #    rather than restoring it back onto version.dll.
                (game_dir / core.PRESERVED_FOREIGN_HOST_NAME).write_bytes(own_host_old)
                broken_state2 = json.loads((game_dir / core.STATE_FILENAME).read_text(encoding="utf-8"))
                broken_state2["preserved_foreign_host"] = core.PRESERVED_FOREIGN_HOST_NAME
                (game_dir / core.STATE_FILENAME).write_text(json.dumps(broken_state2, indent=2), encoding="utf-8")
                unres = core.uninstall_from_steam(game_dir, data_dir)
                self.assertFalse(unres["restored_foreign_host"])
                self.assertTrue(unres["removed_self_chainload_host"])
                self.assertFalse((game_dir / "version.dll").exists())
                self.assertFalse((game_dir / core.PRESERVED_FOREIGN_HOST_NAME).exists())

    def test_v060_visual_overhaul_bundle_consolidation_and_default_enabled(self) -> None:
        import importlib.util

        def load_script(mod_name: str, rel: str):
            spec = importlib.util.spec_from_file_location(mod_name, ROOT / rel)
            assert spec and spec.loader
            mod = importlib.util.module_from_spec(spec)
            sys.modules[mod_name] = mod
            spec.loader.exec_module(mod)
            return mod

        br = load_script("dt_build_release_v060", "scripts/build_release.py")
        bwp = load_script("dt_build_win_portable_v060", "scripts/build_windows_portable.py")

        self.assertEqual(br.BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL, frozenset({"materials", "heavy-shaders"}))

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)

            def make_zip(mid: str, name: str, conflicts: list[str], providers: list[dict]) -> Path:
                dll_name = f"{mid.replace('-', '_')}.dll"
                manifest = {
                    "schema": 2,
                    "id": mid,
                    "name": name,
                    "version": "1.0.0",
                    "summary": f"Synthetic {mid}",
                    "steam_app_id": "5275590",
                    "steam_build_id": core.BUILD_ID,
                    "stock_exe_sha256": core.STOCK_EXE_SHA256,
                    "plugin": {"dll": dll_name, "abi_version": 1, "priority": 50},
                    "conflicts": conflicts,
                    "providers": providers,
                }
                zpath = root / f"{mid}.zip"
                br.write_zip(zpath, {
                    "mod.json": (json.dumps(manifest).encode("utf-8"), 0o644),
                    dll_name: (make_synthetic_win64_dll(mid.encode("ascii")), 0o644),
                })
                return zpath

            z_materials = make_zip("materials", "Dirt Town Materials", ["heavy-shaders", "visual-overhaul"], [])
            z_heavy = make_zip("heavy-shaders", "Dirt Town Heavy Shaders", ["materials", "visual-overhaul"], [])
            z_vo = make_zip("visual-overhaul", "Dirt Town Visual Overhaul", ["materials", "heavy-shaders"], [])
            z_water = make_zip("flowing-water", "Dirt Town Flowing Water", [], [])
            z_dlss = make_zip(
                "dlss", "Dirt Town DLSS", ["fsr"],
                [{"id": "ngx", "filename": "nvngx_dlss.dll", "label": "DLSS", "sha256": "a" * 64, "required": True}],
            )
            z_fsr = make_zip(
                "fsr", "Dirt Town FSR", ["dlss"],
                [{"id": "fsr", "filename": "amd_fidelityfx_upscaler_dx12.dll", "label": "FSR", "sha256": "b" * 64, "required": True}],
            )
            z_ingame = make_zip("ingame-control", "In-game Mod Control", [], [])
            z_picker = make_zip("resolution-picker", "Resolution Picker", [], [])
            self.assertEqual(br.stage_mod_zips_for_bundle(
                [z_picker], root / "stage-held", exclude_mod_ids=(),
            ), ({}, {}, []))

            # 1) When visual-overhaul IS present, materials and heavy-shaders are excluded while flowing-water stays.
            mem_full, files_full, bundled_full = br.stage_mod_zips_for_bundle(
                [z_materials, z_heavy, z_vo, z_water, z_dlss, z_fsr, z_ingame, z_picker],
                root / "stage-full",
            )
            bundled_ids = {mid for mid, _ in bundled_full}
            self.assertEqual(bundled_ids, {"visual-overhaul", "flowing-water", "dlss", "fsr", "ingame-control"})
            all_staged = set(mem_full) | set(files_full)
            self.assertIn("mods/visual-overhaul/visual_overhaul.dll", all_staged)
            self.assertIn("mods/flowing-water/flowing_water.dll", all_staged)
            self.assertFalse(any(p.startswith(("mods/materials/", "mods/heavy-shaders/")) for p in all_staged))

            # 2) When visual-overhaul is ABSENT, materials and heavy-shaders remain staged.
            _, _, bundled_legacy = br.stage_mod_zips_for_bundle(
                [z_materials, z_heavy, z_water],
                root / "stage-no-vo",
            )
            self.assertEqual({mid for mid, _ in bundled_legacy}, {"materials", "heavy-shaders", "flowing-water"})

            # 3) Explicit exclude_mod_ids=frozenset() disables auto-exclusion when requested.
            _, _, bundled_override = br.stage_mod_zips_for_bundle(
                [z_materials, z_heavy, z_vo],
                root / "stage-override",
                exclude_mod_ids=frozenset(),
            )
            self.assertEqual({mid for mid, _ in bundled_override}, {"materials", "heavy-shaders", "visual-overhaul"})

            # 4) In an extracted v0.6.0 bundle, default_enabled_for_mod(..., available_mods=discovered)
            #    enables visual-overhaul and flowing-water while keeping dlss, fsr, and ingame-control unchecked.
            host_dll = root / "version.dll"
            host_dll.write_bytes(make_synthetic_win64_dll(b"HOST_V060"))
            bundle_zip, _, _, bundled_mods = br.build_all_mods_bundle_zip(
                root / "out",
                host_dll,
                [z_materials, z_heavy, z_vo, z_water, z_dlss, z_fsr, z_ingame, z_picker],
                root / "work",
                version="0.6.0",
            )
            extracted = root / "extracted-v060"
            with zipfile.ZipFile(bundle_zip, "r") as zf:
                zf.extractall(extracted)

            discovered = core.discover_mods(extracted, root / "empty-data")
            self.assertEqual({m.id for m in discovered}, {"visual-overhaul", "flowing-water", "dlss", "fsr", "ingame-control"})
            enabled_so_far: list[core.ModPackage] = []
            defaults: dict[str, bool] = {}
            for m in discovered:
                en = core.default_enabled_for_mod(m, extracted, enabled_so_far, available_mods=discovered)
                defaults[m.id] = en
                if en:
                    enabled_so_far.append(m)
            self.assertEqual(
                defaults,
                {
                    "visual-overhaul": True,
                    "flowing-water": True,
                    "dlss": False,
                    "fsr": False,
                    "ingame-control": False,
                },
            )

            # 5) When a conflicting mod (materials or heavy-shaders) IS present in available_mods,
            #    bundled visual-overhaul starts unchecked; omitting available_mods preserves legacy fallback.
            vo_mod = next(m for m in discovered if m.id == "visual-overhaul")
            mat_mod = core.import_mod_zip(z_materials, root / "data-mat")
            heavy_mod = core.import_mod_zip(z_heavy, root / "data-heavy")
            self.assertFalse(core.default_enabled_for_mod(vo_mod, extracted, available_mods=[*discovered, mat_mod]))
            self.assertFalse(core.default_enabled_for_mod(vo_mod, extracted, available_mods=[*discovered, heavy_mod]))
            self.assertFalse(core.default_enabled_for_mod(vo_mod, extracted))

            # 6) Portable bundle README documents Visual Overhaul default-on & standalone lighter ZIPs.
            readme_text = bwp.portable_readme("0.6.0", bundled_mods=bundled_mods).decode("utf-8")
            self.assertIn("v0.6.0", readme_text)
            self.assertIn("Visual", readme_text)
            self.assertIn("Full Heavy", readme_text)
            self.assertIn("MOD SETTINGS ->", readme_text)
            self.assertIn("VISUAL OVERHAUL", readme_text)
            self.assertIn("materials", readme_text)
            self.assertIn("heavy-shaders", readme_text)

    def test_tow_consolidation_preserves_saved_selection_and_bundle_defaults(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit = root / "kit"
            for slug in ("core-optimizations", "multiplayer-optimizations"):
                target = kit / "mods" / slug
                target.mkdir(parents=True)
                manifest = json.loads((ROOT / "mods" / slug / "mod.json").read_text(encoding="utf-8"))
                manifest.pop("media", None)
                (target / "mod.json").write_text(json.dumps(manifest), encoding="utf-8")
                dll = manifest["plugin"]["dll"]
                (target / dll).write_bytes(make_synthetic_win64_dll(slug.encode()))
            core_mod, mp_mod = core.discover_mods(kit, root / "data")
            legacy = replace(
                core_mod, id="tow-optimization", default_priority=30, conflicts=(),
                name="Tow-Chain Optimization", root_dir=root / "data/mods/tow-optimization",
            )
            mods = [core_mod, mp_mod, legacy]
            import main as cli

            for library in ([core_mod, mp_mod], mods):
                self.assertEqual([m.id for m in cli._default_enabled_mods(library, kit)], [core_mod.id, mp_mod.id])
            self.assertTrue(core.default_enabled_for_mod(core_mod, kit))

            original = [core_mod.id, legacy.id, mp_mod.id]
            core.save_profile(root / "data", "Existing", original)
            saved = core.load_profiles(root / "data")["Existing"]["enabled_ids"]
            for library in ([core_mod, mp_mod], mods):
                enabled, note = core.migrate_tow_profile_selection(library, saved)
                self.assertEqual(enabled, [core_mod.id, mp_mod.id])
                self.assertIn("uses the tow-chain solver", note or "")
            stderr = io.StringIO()
            with (
                redirect_stderr(stderr), redirect_stdout(io.StringIO()),
                patch.object(cli, "collect_untrusted_dll_entries", return_value=[]),
                patch.object(cli, "deploy_to_steam", return_value={"enabled_mods": [core_mod.id, mp_mod.id]}) as deploy,
            ):
                self.assertEqual(cli.main([
                    "--kit", str(kit), "--data", str(root / "data"), "profile", "load", "Existing",
                    "--game", str(root / "game"),
                ]), 0)
            self.assertEqual([m.id for m in deploy.call_args.args[1]], [core_mod.id, mp_mod.id])
            self.assertIn("uses the tow-chain solver", stderr.getvalue())
            self.assertEqual(core.load_profiles(root / "data")["Existing"]["enabled_ids"], original)

            enabled, note = core.migrate_tow_profile_selection(mods, [legacy.id])
            self.assertEqual(enabled, [legacy.id])
            self.assertIsNone(note)
            enabled, note = core.migrate_tow_profile_selection([core_mod], [legacy.id])
            self.assertEqual(enabled, [])
            self.assertIn("skipped standalone", note or "")

            older_core = replace(core_mod, conflicts=())
            self.assertEqual(core.migrate_tow_profile_selection([older_core, legacy], original), (original, None))
            self.assertTrue(core.default_enabled_for_mod(legacy, kit, available_mods=[older_core, legacy]))

    def test_multi_loader_chainload_classification_isolation_and_runtime_only_readme(self) -> None:
        import importlib.util

        stock_exe = b"FAKE_STOCK_EXE_MULTI_CHAINLOAD"
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_pack = b"STOCK_DATA_PACK_BYTES"
        modified_pack = b"MODIFIED_DATA_PACK_BYTES"
        own_host = make_synthetic_win64_dll(
            b"ModLoaderApi\x00ModLoaderMachineDisplay\x00" + core.OWN_HOST_SIGNATURE + b" v0.6.0"
        )
        veilednet_dll = make_synthetic_win64_dll(
            b"ModLoaderApi\x00ModLoaderMachineDisplay\x00DT-MOD-LOADER-VERSION=2.3.1;\x00"
        )
        cp_dll = make_synthetic_win64_dll(b"DT_PROTECTED_PACKS\x00sideloader\x00")
        jewaldt_dll = make_synthetic_win64_dll(b"Mod Menu Files\\mod-menu-settings.ini\x00")
        generic_dll = make_synthetic_win64_dll(b"SOME_OTHER_PROXY\x00")

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game_dir = root / "Dirt Town"
            kit_dir = root / "kit"
            data_dir = root / "data"
            loader_dir = root / "loader"
            profile_dir = root / "profile"
            for d in (game_dir, kit_dir / "runtime", data_dir, loader_dir, profile_dir / "mods"):
                d.mkdir(parents=True)

            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "data.pack").write_bytes(modified_pack)
            (kit_dir / "runtime/version.dll").write_bytes(own_host)
            (loader_dir / core.STOCK_MANIFEST).write_text(
                f"{stock_exe_sha}  dirttown.exe\n{sha256_bytes(stock_pack)}  data.pack\n",
                encoding="utf-8",
            )

            # 1. Foreign version.dll classification across all 5 categories.
            p_own = root / "own.dll"
            p_vl = root / "vl.dll"
            p_cp = root / "cp.dll"
            p_jw = root / "jw.dll"
            p_gen = root / "gen.dll"
            p_own.write_bytes(own_host)
            p_vl.write_bytes(veilednet_dll)
            p_cp.write_bytes(cp_dll)
            p_jw.write_bytes(jewaldt_dll)
            p_gen.write_bytes(generic_dll)
            self.assertEqual(core._inspect_foreign_host_dll(p_own), ("own-runtime-host", None))
            self.assertEqual(core._inspect_foreign_host_dll(p_vl), ("modloader-api", "2.3.1"))
            self.assertEqual(core._inspect_foreign_host_dll(p_cp), ("componentopierce-sideloader", None))
            self.assertEqual(core._inspect_foreign_host_dll(p_jw), ("jewaldt-mod-menu", None))
            self.assertEqual(core._inspect_foreign_host_dll(p_gen), ("foreign-version-dll", None))

            # 2. Standalone Runtime-Only dt_chainload_*.dll auto-discovery + explicit `= false` veto +
            #    third-party launcher / dxgi.dll / vrprobe.dll / Componentopierce stock data.pack health checks.
            (game_dir / "dt_chainload_cp.dll").write_bytes(cp_dll)
            (game_dir / "dt_chainload_blocked.dll").write_bytes(jewaldt_dll)
            (game_dir / "dt_mods.toml").write_text(
                '[chainload]\n"dt_chainload_blocked.dll" = false\n', encoding="utf-8"
            )
            (game_dir / "DirtTownLauncher.exe").write_bytes(b"MZ")
            (game_dir / "modloader_dt.exe").write_bytes(b"MZ")
            (game_dir / "dxgi.dll").write_bytes(b"MZ")
            (game_dir / "vrprobe.dll").write_bytes(b"MZ")

            with patch.object(core, "KNOWN_STOCK_BUILDS", {stock_exe_sha: ("27184849", core.STOCK_MANIFEST)}):
                st = core.inspect_game(game_dir, kit_dir, loader_dir, profile_dir=profile_dir)
                self.assertEqual(st.chainload_dlls, ("dt_chainload_cp.dll",))
                codes = {issue.code for issue in st.health_issues}
                self.assertIn("coexisting_dirttown_launcher", codes)
                self.assertIn("coexisting_modloader_dt", codes)
                self.assertIn("coexisting_dxgi", codes)
                self.assertIn("coexisting_vr_shim", codes)
                self.assertIn("componentopierce_requires_stock_datapack", codes)

                # 3. deploy_to_steam isolates native plugins in dt_mods/ when modloader_dt.exe / DirtTownLauncher.exe
                #    is present (even with no chainload selected) AND vetoes unmanaged dt_chainload_*.dll files.
                pkg_zip = root / "sample.zip"
                make_synthetic_plugin_zip(pkg_zip, "sample-mod", "Sample Mod", "sample.dll", stock_exe_sha)
                pkg = core.import_mod_zip(pkg_zip, data_dir)

                # Also deploy an official mod whose profile dir later gets a `.modloader` marker (veilednet-owned).
                off_zip = root / "official_mod.zip"
                with zipfile.ZipFile(off_zip, "w") as zf:
                    zf.writestr("mod.toml", 'format = 1\nname = "Sample Official"\n')
                pkg_off = core.import_mod_zip(off_zip, data_dir)

                dep = core.deploy_to_steam(
                    game_dir,
                    [pkg, pkg_off],
                    kit_dir,
                    data_dir,
                    loader_dir,
                    verify_depot=True,
                    profile_dir=profile_dir,
                )
                self.assertEqual(dep["native_mods_dir"], "dt_mods")
                self.assertTrue((game_dir / "dt_mods/sample-mod/mod.json").is_file())
                cfg_text = (game_dir / core.CONFIG_FILENAME).read_text(encoding="utf-8")
                self.assertIn('"dt_chainload_cp.dll" = false', cfg_text)
                self.assertIn('"dt_chainload_blocked.dll" = false', cfg_text)

                # Mark profile official folder with veilednet `.modloader` sentinel -> uninstall must NOT delete it!
                off_id = dep["managed_official_mods"][0]
                off_dir = profile_dir / "mods" / off_id
                self.assertTrue(off_dir.is_dir())
                (off_dir / ".modloader").write_text("veilednet\n", encoding="utf-8")

                core.uninstall_from_steam(game_dir, data_dir, profile_dir=profile_dir)
                self.assertTrue(off_dir.is_dir(), "Uninstall must preserve %APPDATA% folders carrying .modloader")

            # 4. Runtime Only ZIP README documents standalone rename-to-dt_chainload_*.dll + dt_mods/ + 4 exports.
            spec = importlib.util.spec_from_file_location("dt_build_release_rt", ROOT / "scripts/build_release.py")
            assert spec and spec.loader
            br = importlib.util.module_from_spec(spec)
            sys.modules["dt_build_release_rt"] = br
            spec.loader.exec_module(br)
            rt_zip = br.build_runtime_only_zip(root / "rt-out", kit_dir / "runtime/version.dll", version="0.6.0")
            with zipfile.ZipFile(rt_zip, "r") as zf:
                rt_readme = zf.read("README.md").decode("utf-8")
            self.assertIn("dt_chainload_<name>.dll", rt_readme)
            self.assertIn("dt_mods/<id>/", rt_readme)
            self.assertIn("ModLoaderMachineDisplay", rt_readme)
            self.assertIn("[chainload]", rt_readme)

    def test_official_format2_classification_hybrid_filtering_legacy_compat_and_guidance(self) -> None:
        import verify

        # Keep the branch labels for old and current supported game builds.
        self.assertEqual(verify.format_build_label("27184849"), "Public 27184849")
        self.assertEqual(verify.format_build_label("27140130"), "Legacy 27140130")
        self.assertEqual(verify.format_build_label("27267753"), "Staging 27267753")
        self.assertEqual(verify.format_build_label("27267753", "staging"), "Staging 27267753")
        self.assertEqual(verify.format_build_label("27290801"), "Staging 27290801")
        self.assertEqual(verify.format_build_label("27290801", "staging"), "Staging 27290801")

        stock_bytes = b"SYNTH_PUBLIC_010_EXE_" + b"\x41" * 256
        stock_sha = sha256_bytes(stock_bytes)
        staging_bytes = b"SYNTH_STAGING_27267753_EXE_" + b"\x42" * 256
        staging_early_bytes = b"SYNTH_STAGING_27236198_EXE_" + b"\x43" * 256
        host_bytes = make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE + b"\0HOST_FMT2")

        def write_zip(dest: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(dest, "w") as zf:
                for name, data in entries.items():
                    zf.writestr(name, data)
            return dest

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha), patch.dict(
            core.KNOWN_STOCK_BUILDS, {stock_sha: ("27184849", core.STOCK_MANIFEST)}, clear=True
        ):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(host_bytes)
            data_dir = root / "data"

            # 1. Root mod.toml with format = 1 and format = 2.
            pkg_v1 = core.import_mod_zip(
                write_zip(root / "off-v1.zip", {
                    "mod.toml": b'format = 1\nid = "off-v1"\nname = "Official V1"\nversion = "1.0.0"\n',
                    "init.luau": b"-- v1\n",
                }),
                data_dir,
            )
            pkg_v2 = core.import_mod_zip(
                write_zip(root / "off-v2.zip", {
                    "mod.toml": b'format = 2\nid = "off-v2"\nname = "Official V2"\nversion = 4\n',
                    "init.luau": b"-- v2\n",
                }),
                data_dir,
            )
            # Standalone official/<subid>/mod.toml with format = 2.
            pkg_sub_v2 = core.import_mod_zip(
                write_zip(root / "sub-v2.zip", {
                    "official/grader_v2/mod.toml": b'format = 2\nname = "Grader V2"\nversion = "2.1.0"\n',
                    "official/grader_v2/grader.luau": b"-- grader v2\n",
                }),
                data_dir,
            )

            self.assertEqual(pkg_v1.kind, "official")
            self.assertEqual(pkg_v1.version, "1.0.0")
            self.assertEqual(pkg_v1.source_format, "official_v1")
            self.assertEqual(pkg_v1.deploy_meta["format"], 1)
            self.assertIn("format = 1", core.format_mod_summary(pkg_v1))

            self.assertEqual(pkg_v2.kind, "official")
            self.assertEqual(core.load_pkg_metadata(pkg_v2.root_dir).version, "4")
            self.assertEqual(pkg_v2.source_format, "official_v2")
            self.assertEqual(pkg_v2.deploy_meta["format"], 2)
            self.assertIn("format = 2", core.format_mod_summary(pkg_v2))

            self.assertEqual(pkg_sub_v2.kind, "official")
            self.assertEqual(pkg_sub_v2.source_format, "official_v2")
            self.assertEqual(pkg_sub_v2.deploy_meta["format"], 2)
            self.assertEqual(pkg_sub_v2.deploy_meta["official_id"], "grader_v2")
            self.assertIn("format = 2", core.format_mod_summary(pkg_sub_v2))

            # 2. Legacy .dt-pkg.json omitting `format` defaults cleanly to format = 1.
            legacy_dir = data_dir / "mods" / "legacy-off"
            legacy_dir.mkdir(parents=True)
            (legacy_dir / "mod.toml").write_text('format = 1\nid = "legacy-off"\nname = "Legacy Off"\n', encoding="utf-8")
            (legacy_dir / core.PKG_META_FILENAME).write_text(
                json.dumps({
                    "schema": 1,
                    "id": "legacy-off",
                    "name": "Legacy Off",
                    "version": "1.0.0",
                    "kind": "official",
                    "source_format": "official_v1",
                    "deploy_meta": {"official_id": "legacy-off"},
                }),
                encoding="utf-8",
            )
            legacy_pkg = core.load_pkg_metadata(legacy_dir)
            self.assertEqual(legacy_pkg.deploy_meta["format"], 1)
            self.assertEqual(core.official_mod_format(legacy_pkg), 1)
            self.assertIn("format = 1", core.format_mod_summary(legacy_pkg))

            # 3. Hybrid community mod bundling BOTH format = 1 and format = 2 official subdirs.
            pkg_hybrid = core.import_mod_zip(
                write_zip(root / "hybrid-dual.zip", {
                    "mod.toml": b'id = "hybrid-dual"\nname = "Hybrid Dual"\n[[catalog]]\nid = "h1"\n',
                    "official/truck_v1/mod.toml": b'format = 1\nname = "Truck V1"\n',
                    "official/truck_v1/v1.luau": b"-- v1\n",
                    "official/truck_v2/mod.toml": b'format = 2\nname = "Truck V2"\n',
                    "official/truck_v2/v2.luau": b"-- v2\n",
                }),
                data_dir,
            )
            self.assertEqual(pkg_hybrid.kind, "community")
            self.assertEqual(pkg_hybrid.deploy_meta["official_subdirs"], ["truck_v1", "truck_v2"])
            self.assertEqual(pkg_hybrid.deploy_meta["official_subdir_formats"], {"truck_v1": 1, "truck_v2": 2})
            self.assertIn("format = 1/2", core.format_mod_summary(pkg_hybrid))

            # 4. Deploy to Staging 0.2.0 Dec 9 (build 27267753): prefers truck_v2, warns on format = 1!
            st_sa = root / "staging_27267753" / "steamapps"
            st_game = st_sa / "common" / "Dirt Town"
            st_game.mkdir(parents=True)
            (st_game / "dirttown.exe").write_bytes(staging_bytes)
            (st_sa / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27267753"\n'
                '  "UserConfig"\n  {\n    "BetaKey" "staging"\n  }\n}\n',
                encoding="utf-8",
            )
            st_prof = root / "prof_27267753"
            st_prof.mkdir()

            dep_st = core.deploy_to_steam(
                st_game, [pkg_v1, pkg_v2, pkg_hybrid], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False, profile_dir=st_prof,
            )
            self.assertTrue((st_prof / "mods/truck_v2/v2.luau").is_file())
            self.assertFalse((st_prof / "mods/truck_v1").exists())
            self.assertTrue((st_prof / "mods/off-v2/init.luau").is_file())
            self.assertTrue((st_prof / "mods/off-v1/init.luau").is_file())
            self.assertTrue(any("format = 1" in w and "format = 2" in w for w in dep_st["warnings"]))

            st_info = core.inspect_game(st_game, kit_dir, LOADER_DIR, profile_dir=st_prof)
            self.assertIn("Staging 27267753", core.format_game_status(st_info))
            issue_codes = {i.code for i in st_info.health_issues}
            self.assertIn("unknown_build", issue_codes)
            self.assertIn("official_format_guidance", issue_codes)
            guid = next(i for i in st_info.health_issues if i.code == "official_format_guidance")
            self.assertIn("format = 2", guid.detail)
            self.assertIn("rejects format = 1", guid.detail)

            # 5. Deploy to earlier Staging (27236198): prefers truck_v1 and warns on format = 2!
            early_sa = root / "staging_27236198" / "steamapps"
            early_game = early_sa / "common" / "Dirt Town"
            early_game.mkdir(parents=True)
            (early_game / "dirttown.exe").write_bytes(staging_early_bytes)
            (early_sa / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27236198"\n'
                '  "UserConfig"\n  {\n    "BetaKey" "staging"\n  }\n}\n',
                encoding="utf-8",
            )
            early_prof = root / "prof_27236198"
            early_prof.mkdir()
            dep_early = core.deploy_to_steam(
                early_game, [pkg_v2, pkg_hybrid], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False, profile_dir=early_prof,
            )
            self.assertTrue((early_prof / "mods/truck_v1/v1.luau").is_file())
            self.assertFalse((early_prof / "mods/truck_v2").exists())
            self.assertTrue(any("27267753" in w for w in dep_early["warnings"]))

            # 6. Deploy official format = 2 pack to Public 0.1.0 (27184849): non-blocking warning + guidance!
            pub_sa = root / "public_27184849" / "steamapps"
            pub_game = pub_sa / "common" / "Dirt Town"
            pub_game.mkdir(parents=True)
            (pub_game / "dirttown.exe").write_bytes(stock_bytes)
            (pub_sa / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27184849"\n}\n',
                encoding="utf-8",
            )
            pub_prof = root / "prof_public"
            pub_prof.mkdir()
            dep_pub = core.deploy_to_steam(
                pub_game, [pkg_v2], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False, profile_dir=pub_prof,
            )
            self.assertTrue(any("does not load official format = 1/2" in w for w in dep_pub["warnings"]))
            pub_info = core.inspect_game(pub_game, kit_dir, LOADER_DIR, profile_dir=pub_prof)
            self.assertIn("Public 27184849", core.format_game_status(pub_info))
            self.assertTrue(any(i.code == "official_format_guidance" for i in pub_info.health_issues))

    def test_native_dll_digest_shared_by_import_apply_and_pack_preview(self):
        import packs
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            library = root / "data"
            path = root / "ours.zip"
            make_synthetic_plugin_zip(path, "ours", "Ours", "ours.dll", "0" * 64)
            mod = core.import_mod_zip(path, library)
            dll = mod.plugin_dll
            digest = sha256_bytes(dll.read_bytes())
            pack = root / "share.dtpack.zip"
            with patch.object(core, "FIRST_PARTY_DLL_DIGESTS", {digest}):
                self.assertEqual(core.collect_untrusted_dll_entries(archive_paths=[path], enabled_mods=[mod]), [])
                packs.export_pack_zip(pack, "Test pack", [mod], [mod.id])
                inspected = packs.inspect_pack(pack, root / "kit", library)
                self.assertEqual(inspected.dll_mod_ids, ("ours",))
                self.assertEqual(inspected.untrusted_dll_mod_ids, ())
                self.assertFalse(any("executable DLL" in warning for warning in inspected.warnings))
                self.assertEqual(core.collect_untrusted_dll_entries(archive_paths=[pack]), [])
                dll.write_bytes(dll.read_bytes() + b"changed")
                changed = sha256_bytes(dll.read_bytes())
                self.assertEqual([e.sha256 for e in core.collect_untrusted_dll_entries(enabled_mods=[mod])], [changed])
                packs.export_pack_zip(pack, "Test pack", [mod], [mod.id])
                self.assertEqual(packs.inspect_pack(pack, root / "kit", library).untrusted_dll_mod_ids, ("ours",))
                self.assertEqual([e.sha256 for e in core.collect_untrusted_dll_entries(archive_paths=[pack])], [changed])

    def test_trust_prefs_persistence_untrusted_dll_collection_and_cli_non_interactive(self) -> None:
        stock_bytes = b"SYNTH_STOCK_TRUST_CLI_" + b"\x55" * 256
        stock_sha = sha256_bytes(stock_bytes)
        own_host_bytes = make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE + b"\0OWN_HOST_TRUST")
        foreign_ver_bytes = make_synthetic_win64_dll(b"ModLoaderApi\0DT-MOD-LOADER-VERSION=2.4.0\0")
        foreign_winmm_bytes = make_synthetic_win64_dll(b"THIRD_PARTY_WINMM")
        comm_dll_bytes = make_synthetic_win64_dll(b"COMM_CODE_DLL")
        pack_dll_bytes = make_synthetic_win64_dll(b"PACK_BUNDLED_DLL")

        def write_zip(dest: Path, entries: dict[str, bytes]) -> Path:
            with zipfile.ZipFile(dest, "w") as zf:
                for name, data in entries.items():
                    zf.writestr(name, data)
            return dest

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha), patch.dict(
            core.KNOWN_STOCK_BUILDS, {stock_sha: ("27184849", core.STOCK_MANIFEST)}, clear=True
        ):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(own_host_bytes)
            data_dir = root / "data"
            game_dir = root / "Dirt Town"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(stock_bytes)

            # 1. Default trust prefs and persistence round-trip.
            p0 = core.load_trust_prefs(data_dir)
            self.assertFalse(p0["suppress_unknown_dll_warning"])
            self.assertEqual(p0["acknowledged_dll_hashes"], [])

            h1 = sha256_bytes(foreign_ver_bytes)
            h2 = sha256_bytes(foreign_winmm_bytes)
            saved = core.save_trust_prefs(data_dir, {
                "suppress_unknown_dll_warning": False,
                "acknowledged_dll_hashes": [h1.upper(), "not-a-hash", h1],
            })
            self.assertEqual(saved["acknowledged_dll_hashes"], [h1])
            self.assertEqual(core.load_trust_prefs(data_dir), saved)
            self.assertTrue((data_dir / core.TRUST_PREFS_FILENAME).is_file())

            # 2. Archive inspection covers Chainload DLL, Proxy DLL, Community DLL, .dtpack.zip, and ignores native/own-host.
            z_native = root / "native.zip"
            make_synthetic_plugin_zip(z_native, "native-ok", "Native OK", "native_ok.dll", stock_sha)
            z_own = write_zip(root / "own-host.zip", {"version.dll": own_host_bytes})
            z_proxy_v = write_zip(root / "foreign-loader.zip", {"version.dll": foreign_ver_bytes})
            z_proxy_w = write_zip(root / "winmm-mod.zip", {
                "winmm.dll": foreign_winmm_bytes,
                "mod_tools/helper.dll": comm_dll_bytes,
            })
            z_comm = write_zip(root / "comm-dll.zip", {
                "mod.toml": b'id = "comm-dll"\nname = "Community DLL"\n',
                "plugin_code.dll": comm_dll_bytes,
            })
            z_pack = write_zip(root / "friends.dtpack.zip", {
                "dt-pack.json": b'{"format":"dirt-town-modpack","schema":1}',
                "mods/extra/extra_mod.dll": pack_dll_bytes,
            })

            with zipfile.ZipFile(z_native) as zf:
                native_bytes = zf.read("native_ok.dll")
            with patch.object(core, "FIRST_PARTY_DLL_DIGESTS", {sha256_bytes(native_bytes), sha256_bytes(own_host_bytes)}):
                self.assertEqual(core.collect_untrusted_dll_entries(archive_paths=[z_native, z_own]), [])
                altered = write_zip(root / "altered.zip", {
                    "mods/native-ok/mod.json": b"{}",
                    "mods/native-ok/native_ok.dll": native_bytes + b"changed",
                    "mods/native-ok/companion.dll": native_bytes,
                })
                reported = core.collect_untrusted_dll_entries(archive_paths=[altered])
                self.assertEqual([item.sha256 for item in reported], [sha256_bytes(native_bytes + b"changed")])
            self.assertEqual(len(core.collect_untrusted_dll_entries(archive_paths=[z_native, z_own])), 2)

            e_ver = core.collect_untrusted_dll_entries(archive_paths=[z_proxy_v])
            self.assertEqual(len(e_ver), 1)
            self.assertEqual(e_ver[0].filename, "version.dll")
            self.assertIn("modloader-api", e_ver[0].classification)
            self.assertEqual(e_ver[0].sha256, h1)
            self.assertEqual(e_ver[0].short_sha256, h1[:12])

            e_winmm = core.collect_untrusted_dll_entries(archive_paths=[z_proxy_w])
            self.assertEqual([e.filename for e in e_winmm], ["winmm.dll", "mod_tools/helper.dll"])

            e_comm = core.collect_untrusted_dll_entries(archive_paths=[z_comm])
            self.assertEqual(len(e_comm), 1)
            self.assertEqual(e_comm[0].classification, "Community mod DLL")

            e_pack = core.collect_untrusted_dll_entries(archive_paths=[z_pack])
            self.assertEqual(len(e_pack), 1)
            self.assertEqual(e_pack[0].classification, "Mod Pack DLL")
            self.assertEqual(e_pack[0].sha256, sha256_bytes(pack_dll_bytes))

            # 3. Hash acknowledgement skips repeat prompts for same DLL, still prompts for new DLL,
            #    suppression skips all, and reset restores prompting cleanly.
            self.assertEqual(core.filter_unacknowledged_dll_entries(e_ver, saved), [])
            pending_w = core.filter_unacknowledged_dll_entries(e_winmm, saved)
            self.assertEqual(len(pending_w), 2)

            suppressed = core.record_acknowledged_dlls(data_dir, pending_w, suppress=True)
            self.assertTrue(suppressed["suppress_unknown_dll_warning"])
            self.assertIn(h2, suppressed["acknowledged_dll_hashes"])
            self.assertEqual(core.filter_unacknowledged_dll_entries(e_pack, suppressed), [])

            reset = core.reset_trust_prefs(data_dir)
            self.assertFalse(reset["suppress_unknown_dll_warning"])
            self.assertEqual(reset["acknowledged_dll_hashes"], [])
            self.assertEqual(len(core.filter_unacknowledged_dll_entries(e_ver, reset)), 1)

            # 4. Auto-preservation detection flags foreign version.dll/winmm.dll, never our own deployed host.
            (game_dir / "version.dll").write_bytes(own_host_bytes)
            self.assertEqual(
                core.collect_untrusted_dll_entries(
                    game_dir=game_dir, preserve_foreign_host=True, kit_dir=kit_dir, loader_dir=LOADER_DIR
                ),
                [],
            )
            (game_dir / "version.dll").write_bytes(foreign_ver_bytes)
            (game_dir / "winmm.dll").write_bytes(foreign_winmm_bytes)
            auto_entries = core.collect_untrusted_dll_entries(
                game_dir=game_dir, preserve_foreign_host=True, kit_dir=kit_dir, loader_dir=LOADER_DIR
            )
            self.assertEqual({e.filename for e in auto_entries}, {"version.dll", "winmm.dll"})

            # 5. CLI import & apply print clear trust warnings and never block on stdin.
            proc_imp = subprocess.run(
                [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(kit_dir), "--data", str(data_dir),
                 "import", str(z_proxy_v)],
                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=15,
            )
            self.assertEqual(proc_imp.returncode, 0, proc_imp.stderr)
            self.assertIn("trusted sources", proc_imp.stdout.lower())
            self.assertIn(h1[:12], proc_imp.stdout)

            proc_apply = subprocess.run(
                [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(kit_dir), "--data", str(data_dir),
                 "apply", "--game", str(game_dir), "--mod", "foreign-loader", "--skip-depot-verify"],
                stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=15,
            )
            self.assertEqual(proc_apply.returncode, 0, proc_apply.stderr)
            self.assertIn("trusted sources", proc_apply.stdout.lower())
            self.assertIn(h1[:12], proc_apply.stdout)

    def test_select_shader_patches_skips_optional_newer_build_shaders_on_27140130(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            mod_dir = root / "vo"
            (mod_dir / "patches").mkdir(parents=True)
            for name in (
                "mesh_fs.dxilpatch",
                "mesh_glass_paint_fs.dxilpatch",
                "mesh_glass_paint_over_fs.dxilpatch",
                "water_pipe_fs.dxilpatch",
            ):
                (mod_dir / "patches" / name).write_bytes(b"PATCH")

            game_27140130 = root / "game_27140130"
            (game_27140130 / "shaders").mkdir(parents=True)
            (game_27140130 / "shaders" / "mesh_fs.dxil").write_bytes(b"STOCK_MESH")

            from types import SimpleNamespace
            mod = SimpleNamespace(name="Dirt Town Visual Overhaul", root_dir=mod_dir)
            rel_patches = (
                "patches/mesh_fs.dxilpatch",
                "patches/mesh_glass_paint_fs.dxilpatch",
                "patches/mesh_glass_paint_over_fs.dxilpatch",
                "patches/water_pipe_fs.dxilpatch",
            )

            # Build 27140130 cleanly skips newer-build-only shaders absent from its depot.
            sel = core._select_shader_patches_from_list(mod, rel_patches, game_27140130, "27140130")
            self.assertEqual(list(sel.keys()), ["mesh_fs"])

            # Build 27184849 still fails closed when mesh_glass_paint_fs.dxil is missing.
            with self.assertRaisesRegex(ValueError, "mesh_glass_paint_fs.dxil"):
                core._select_shader_patches_from_list(mod, rel_patches, game_27140130, "27184849")

            # Build 27140130 still fails closed when a required stock shader (mesh_fs.dxil) is missing.
            (game_27140130 / "shaders" / "mesh_fs.dxil").unlink()
            with self.assertRaisesRegex(ValueError, "mesh_fs.dxil"):
                core._select_shader_patches_from_list(mod, rel_patches, game_27140130, "27140130")

    def test_opt_in_iat_mods_virtualization_and_multi_loader_isolation(self) -> None:
        # 1. Pure path normalization, shorthand derivation, and rejection guards.
        self.assertEqual(
            core.normalize_chainload_mods_dir(r"dt_loader_mods\componentopierce"),
            "dt_loader_mods/componentopierce",
        )
        self.assertEqual(
            core.default_isolated_mods_dir("dt_chainload_componentopierce.dll"),
            "dt_loader_mods/componentopierce",
        )
        self.assertEqual(
            core.parse_chainload_mods_dir_csv("dt_chainload_cp.dll=dt_loader_mods/cp; other.dll"),
            {"dt_chainload_cp.dll": "dt_loader_mods/cp", "other.dll": "dt_loader_mods/other"},
        )
        self.assertEqual(
            core.format_chainload_mods_dir_csv({"dt_chainload_cp.dll": "dt_loader_mods/cp"}),
            "dt_chainload_cp.dll=dt_loader_mods/cp",
        )
        for bad in (
            "",
            "mods",
            "MODS/sub",
            "dt_mods",
            "dt_overlays/a",
            "/dt_loader_mods/a",
            "dt_loader_mods/a/",
            "dt_loader_mods/../escape",
            "C:/dt_loader_mods/a",
            "dt_loader_mods/CON",
            "dt_loader_mods/76561198000000001",
            "a/b/c/d/e",
        ):
            with self.assertRaises(ValueError, msg=f"Expected rejection for {bad!r}"):
                core.normalize_chainload_mods_dir(bad)

        # 2. End-to-end multi-loader deployment, health detection, diagnostics, profiles, and safe uninstall.
        stock_bytes = b"SYNTH_STOCK_IAT_ISO_" + b"\x33" * 256
        stock_sha = sha256_bytes(stock_bytes)
        own_host = make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE + b"\0HOST_IAT")
        veiled_dll = make_synthetic_win64_dll(b"ModLoaderApi\0DT-MOD-LOADER-VERSION=2.3.1\0")
        comp_dll = make_synthetic_win64_dll(b"DT_PROTECTED_PACKS\0dirttown_loader.log\0")

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_sha), patch.dict(
            core.KNOWN_STOCK_BUILDS, {stock_sha: ("27184849", core.STOCK_MANIFEST)}, clear=True
        ):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(own_host)
            data_dir = root / "data"
            game_dir = root / "Dirt Town"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(stock_bytes)
            (game_dir / "dt_chainload_veilednet.dll").write_bytes(veiled_dll)
            (game_dir / "dt_chainload_comp.dll").write_bytes(comp_dll)

            # Default (opt-in OFF): zero [chainload_mods_dir] emitted; health flags 2 unisolated mods/ scanners.
            st0 = core.deploy_to_steam(
                game_dir, [], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False,
                chainload_dlls=["dt_chainload_veilednet.dll", "dt_chainload_comp.dll"],
                backup_saves=False,
            )
            self.assertEqual(st0["chainload_mods_dirs"], {})
            toml0 = (game_dir / core.CONFIG_FILENAME).read_text(encoding="utf-8")
            self.assertNotIn("[chainload_mods_dir]", toml0)
            insp0 = core.inspect_game(game_dir, kit_dir, LOADER_DIR)
            self.assertEqual(insp0.chainload_mods_dirs, ())
            self.assertTrue(any(h.code == "multi_loader_mods_collision" for h in insp0.health_issues))

            # Opt-in ON for EP-hooking loader (Componentopierce) while keeping veilednet on default mods/.
            st1 = core.deploy_to_steam(
                game_dir, [], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False,
                chainload_dlls=["dt_chainload_veilednet.dll", "dt_chainload_comp.dll"],
                chainload_mods_dirs={"dt_chainload_comp.dll": "dt_loader_mods/componentopierce"},
                backup_saves=False,
            )
            self.assertEqual(
                st1["chainload_mods_dirs"],
                {"dt_chainload_comp.dll": "dt_loader_mods/componentopierce"},
            )
            toml1 = (game_dir / core.CONFIG_FILENAME).read_text(encoding="utf-8")
            self.assertIn("[chainload_mods_dir]", toml1)
            self.assertIn('"dt_chainload_comp.dll" = "dt_loader_mods/componentopierce"', toml1)
            self.assertEqual(
                core.parse_chainload_mods_dir_toml(toml1),
                {"dt_chainload_comp.dll": "dt_loader_mods/componentopierce"},
            )
            iso_dir = game_dir / "dt_loader_mods" / "componentopierce"
            self.assertTrue(iso_dir.is_dir())

            # Health collision clears once only 1 unisolated mods/ scanner remains.
            insp1 = core.inspect_game(game_dir, kit_dir, LOADER_DIR)
            self.assertEqual(
                insp1.chainload_mods_dirs,
                (("dt_chainload_comp.dll", "dt_loader_mods/componentopierce"),),
            )
            self.assertFalse(any(h.code == "multi_loader_mods_collision" for h in insp1.health_issues))
            self.assertFalse(any(h.code == "iat_isolation_dllmain_sync" for h in insp1.health_issues))
            self.assertIn("IAT mods/ isolation", core.format_game_status(insp1))

            # Explicitly targeting a ModLoaderApi (DllMain-sync) loader emits clear timing warning.
            st_warn = core.deploy_to_steam(
                game_dir, [], kit_dir, data_dir, LOADER_DIR,
                verify_depot=False,
                chainload_dlls=["dt_chainload_veilednet.dll", "dt_chainload_comp.dll"],
                chainload_mods_dirs={
                    "dt_chainload_veilednet.dll": "dt_loader_mods/veilednet",
                    "dt_chainload_comp.dll": "dt_loader_mods/componentopierce",
                },
                backup_saves=False,
            )
            self.assertTrue(any("DllMain" in w for w in st_warn["warnings"]))
            insp_warn = core.inspect_game(game_dir, kit_dir, LOADER_DIR)
            self.assertTrue(any(h.code == "iat_isolation_dllmain_sync" for h in insp_warn.health_issues))

            # Place a user mod file inside dt_loader_mods/componentopierce; leave veilednet dir empty.
            user_file = iso_dir / "user_pack.txt"
            user_file.write_text("keep-me\n", encoding="utf-8")
            empty_veiled_dir = game_dir / "dt_loader_mods" / "veilednet"
            self.assertTrue(empty_veiled_dir.is_dir())

            # Profiles round-trip chainload_mods_dirs cleanly.
            core.save_profile(
                data_dir,
                "multi-loader",
                [],
                chainload_dlls=["dt_chainload_veilednet.dll", "dt_chainload_comp.dll"],
                chainload_mods_dirs=["dt_chainload_comp.dll=dt_loader_mods/componentopierce"],
            )
            profs = core.load_profiles(data_dir)
            self.assertEqual(
                profs["multi-loader"]["chainload_mods_dirs"],
                {"dt_chainload_comp.dll": "dt_loader_mods/componentopierce"},
            )

            # Uninstall removes empty managed isolated dir but NEVER deletes user-placed files.
            core.uninstall_from_steam(game_dir, data_dir, backup_saves=False)
            self.assertFalse(empty_veiled_dir.exists())
            self.assertTrue(user_file.is_file())

            # Symlinked isolated mods target fails closed before touching game_dir.
            outside = root / "outside_dir"
            outside.mkdir()
            sym_iso = game_dir / "dt_loader_mods" / "evil_sym"
            sym_iso.symlink_to(outside, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, "symlink"):
                core.deploy_to_steam(
                    game_dir, [], kit_dir, data_dir, LOADER_DIR,
                    verify_depot=False,
                    chainload_dlls=["dt_chainload_comp.dll"],
                    chainload_mods_dirs={"dt_chainload_comp.dll": "dt_loader_mods/evil_sym"},
                    backup_saves=False,
                )

    def test_persistent_sha256_disk_cache_racily_clean_and_full_verify(self) -> None:
        import time

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data_dir = root / "data"
            data_dir.mkdir()
            target = root / "data.pack"
            payload_v1 = b"STOCK_DATA_PACK_V1" + b"\x11" * 1024
            target.write_bytes(payload_v1)

            # Set mtime 10s in the past so the file is strictly outside the 2s racily-clean window.
            settled_t = time.time() - 10.0
            os.utime(target, (settled_t, settled_t))

            with core._HASH_CACHE_LOCK:
                core._HASH_CACHE.clear()
                core._HASH_CACHE_FILE_SIGS.clear()
                core._HASH_CACHE_DIRTY = False

            # 1. Cold hash reads disk once and saves to sha256-cache.json.
            with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                d1 = core.cached_sha256_file(target)
                self.assertEqual(d1, sha256_bytes(payload_v1))
                self.assertEqual(spy_sha.call_count, 1)
                self.assertTrue(core.save_persistent_hash_cache(data_dir))
                self.assertTrue((data_dir / core.HASH_CACHE_FILENAME).is_file())
                # Second save without changes is a no-op unless force=True.
                self.assertFalse(core.save_persistent_hash_cache(data_dir))

            # 2. Simulate a fresh process: wipe in-memory cache, reload from disk, verify zero file reads.
            with core._HASH_CACHE_LOCK:
                core._HASH_CACHE.clear()
                core._HASH_CACHE_FILE_SIGS.clear()
                core._HASH_CACHE_DIRTY = False
            loaded = core.load_persistent_hash_cache(data_dir)
            self.assertGreaterEqual(loaded, 1)

            with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                d2 = core.cached_sha256_file(target)
                self.assertEqual(d2, d1)
                self.assertEqual(spy_sha.call_count, 0)

                # 3. full_verify=True bypasses both in-memory and disk cache unconditionally.
                d_full = core.cached_sha256_file(target, full_verify=True)
                self.assertEqual(d_full, d1)
                self.assertEqual(spy_sha.call_count, 1)

            # 4. Racily-clean guard: file modified within 2s of now MUST re-hash and never trust cache.
            fresh_t = time.time()
            os.utime(target, (fresh_t, fresh_t))
            with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                d_racy = core.cached_sha256_file(target, now_ns=int(fresh_t * 1e9) + 500_000_000)
                self.assertEqual(d_racy, d1)
                self.assertEqual(spy_sha.call_count, 1)
                # Calling again within 2s still re-hashes (never populated cache while unsettled).
                d_racy2 = core.cached_sha256_file(target, now_ns=int(fresh_t * 1e9) + 1_000_000_000)
                self.assertEqual(d_racy2, d1)
                self.assertEqual(spy_sha.call_count, 2)

            # 5. Modifying content/size invalidates immediately even when settled.
            payload_v2 = b"MODIFIED_DATA_PACK_V2" + b"\x22" * 2048
            target.write_bytes(payload_v2)
            settled_t2 = time.time() - 20.0
            os.utime(target, (settled_t2, settled_t2))
            with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                d3 = core.cached_sha256_file(target)
                self.assertEqual(d3, sha256_bytes(payload_v2))
                self.assertNotEqual(d3, d1)
                self.assertEqual(spy_sha.call_count, 1)

            # 6. inspect_game(..., data_dir=data_dir) persists and reuses stock hashes across process restarts,
            #    while full_verify=True forces re-hashing.
            game_dir = root / "game"
            kit_dir = root / "kit"
            game_dir.mkdir()
            (kit_dir / "runtime").mkdir(parents=True)
            exe_bytes = b"SYNTH_STOCK_EXE_DISK_CACHE" + b"\x33" * 512
            exe_sha = sha256_bytes(exe_bytes)
            dp_bytes = b"SYNTH_DATA_PACK_DISK_CACHE" + b"\x44" * 1024
            dp_sha = sha256_bytes(dp_bytes)
            (game_dir / "dirttown.exe").write_bytes(exe_bytes)
            (game_dir / "data.pack").write_bytes(dp_bytes)
            os.utime(game_dir / "dirttown.exe", (settled_t, settled_t))
            os.utime(game_dir / "data.pack", (settled_t, settled_t))

            custom_manifest = root / "loader_dir"
            custom_manifest.mkdir()
            (custom_manifest / "stock-files.sha256").write_text(
                f"{exe_sha}  dirttown.exe\n{dp_sha}  data.pack\n",
                encoding="utf-8",
            )
            with patch.dict(core.KNOWN_STOCK_BUILDS, {exe_sha: ("27184849", "stock-files.sha256")}):
                with core._HASH_CACHE_LOCK:
                    core._HASH_CACHE.clear()
                    core._HASH_CACHE_FILE_SIGS.clear()
                    core._HASH_CACHE_DIRTY = False
                data_dir2 = root / "data2"
                with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                    st1 = core.inspect_game(game_dir, kit_dir, custom_manifest, data_dir=data_dir2)
                    self.assertTrue(st1.exe_is_stock)
                    self.assertFalse(st1.data_pack_modified)
                    self.assertEqual(spy_sha.call_count, 2)  # dirttown.exe + data.pack

                # Wipe in-memory cache and re-inspect with data_dir2 -> 0 disk hashes!
                with core._HASH_CACHE_LOCK:
                    core._HASH_CACHE.clear()
                    core._HASH_CACHE_FILE_SIGS.clear()
                    core._HASH_CACHE_DIRTY = False
                with patch.object(core, "sha256_file", wraps=core.sha256_file) as spy_sha:
                    st2 = core.inspect_game(game_dir, kit_dir, custom_manifest, data_dir=data_dir2)
                    self.assertTrue(st2.exe_is_stock)
                    self.assertFalse(st2.data_pack_modified)
                    self.assertEqual(spy_sha.call_count, 0)

                    # full_verify=True bypasses disk + memory cache unconditionally!
                    st3 = core.inspect_game(
                        game_dir, kit_dir, custom_manifest, data_dir=data_dir2, full_verify=True,
                    )
                    self.assertTrue(st3.exe_is_stock)
                    self.assertEqual(spy_sha.call_count, 2)

            # 7. Corrupt cache JSON is ignored safely; symlink cache path fails closed on save.
            bad_dir = root / "bad_cache"
            bad_dir.mkdir()
            (bad_dir / core.HASH_CACHE_FILENAME).write_text("{not-json", encoding="utf-8")
            self.assertEqual(core.load_persistent_hash_cache(bad_dir), 0)

            sym_dir = root / "sym_cache"
            sym_dir.mkdir()
            outside_file = root / "outside.json"
            outside_file.write_text("{}", encoding="utf-8")
            (sym_dir / core.HASH_CACHE_FILENAME).symlink_to(outside_file)
            self.assertEqual(core.load_persistent_hash_cache(sym_dir), 0)
            with self.assertRaisesRegex(ValueError, "symlink"):
                core.save_persistent_hash_cache(sym_dir, force=True)

    def test_mod_matches_search_query_and_sidebar_filters(self) -> None:
        def fake_mod(mid: str, name: str, author: str, summary: str, scope: str) -> core.ModPackage:
            return core.ModPackage(
                id=mid, name=name, version="1.0.0", summary=summary, steam_app_id="5275590",
                steam_build_id="27184849", stock_exe_sha256="", plugin_dll=None,
                plugin_dll_name="", abi_version=1, default_priority=50,
                conflicts=(), providers=(), root_dir=ROOT, author=author,
                multiplayer=core.MultiplayerCompat(scope=scope, note="", declared=True),
            )

        m_skid = fake_mod("s70-skidsteer", "S70 Compact Skid-Steer", "RaresKeY", "Tracked loader for tight sites", "all_players")
        m_water = fake_mod("flowing-water", "Flowing Water Shaders", "AquaDev", "Procedural wave normals and refraction", "client_only")
        m_glider = fake_mod("ridge10-glider", "RIDGE 10 Hang Glider", "SkyWorks", "Mid-air jump deploy soaring wing", "solo_only")

        # Empty / whitespace query matches everything.
        for mod in (m_skid, m_water, m_glider):
            self.assertTrue(core.mod_matches_search_query(mod, ""))
            self.assertTrue(core.mod_matches_search_query(mod, "   "))

        # Matches name, id, author, summary case-insensitively.
        self.assertTrue(core.mod_matches_search_query(m_skid, "SKID"))
        self.assertTrue(core.mod_matches_search_query(m_skid, "s70-skidsteer"))
        self.assertTrue(core.mod_matches_search_query(m_skid, "rareskey"))
        self.assertTrue(core.mod_matches_search_query(m_skid, "tight sites"))
        self.assertFalse(core.mod_matches_search_query(m_water, "skid"))

        # Multi-word queries require ALL terms across any combination of fields.
        self.assertTrue(core.mod_matches_search_query(m_skid, "  s70   rareskey  tracked "))
        self.assertFalse(core.mod_matches_search_query(m_skid, "s70 wave"))
        self.assertTrue(core.mod_matches_search_query(m_water, "aquadev refraction"))

        # Composition with multiplayer scope filter.
        self.assertTrue(core.mod_matches_sidebar_filters(m_water, "client_only", "water"))
        self.assertFalse(core.mod_matches_sidebar_filters(m_water, "all_players", "water"))
        self.assertTrue(core.mod_matches_sidebar_filters(m_glider, "solo_only", "soaring"))
        self.assertFalse(core.mod_matches_sidebar_filters(m_glider, "solo_only", "skid"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
