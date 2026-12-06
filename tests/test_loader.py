"""Cross-platform unit tests for Dirt Town Native Mod Loader and standalone DLSS installer."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
from patcher import DLSS_MAGIC, build_payload, sha256_bytes, sha256_file  # noqa: E402
import steam  # noqa: E402


def make_synthetic_mod_zip(dest: Path, stock_bytes: bytes, dll_bytes: bytes, nested: bool = False) -> tuple[bytes, bytes]:
    patched = bytearray(stock_bytes)
    patched[32:37] = b"\xe9\x01\x02\x03\x04"
    patched.extend(b"\x90" * 512)
    patch_bytes = build_payload(stock_bytes, bytes(patched), DLSS_MAGIC)
    manifest = {
        "schema": 1,
        "id": "dlss",
        "name": "Dirt Town DLSS & DLAA",
        "version": "0.1.0",
        "summary": "Synthetic DLSS test package",
        "steam_app_id": "5275590",
        "steam_build_id": "27140130",
        "stock_exe_sha256": sha256_bytes(stock_bytes),
        "patch": {"file": "dlss.patch", "magic": "DTDLS001", "target": "dirttown.exe"},
        "providers": [
            {
                "id": "ngx",
                "filename": "nvngx_dlss.dll",
                "label": "Test NVIDIA DLSS",
                "sha256": sha256_bytes(dll_bytes),
                "required": True,
                "source_url": "https://example.invalid/dlss",
            }
        ],
    }
    manifest_bytes = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    files = {"mod.json": manifest_bytes, "dlss.patch": patch_bytes}
    if nested:
        files["sneaky.dat"] = b"PK\x03\x04nested_zip_header"
    sums = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
    files["SHA256SUMS"] = sums
    with zipfile.ZipFile(dest, "w") as zf:
        for name, data in files.items():
            zf.writestr(name, data)
    return bytes(patched), patch_bytes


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
                f"deadbeef  short\n",
                f"{good}  dup\n{good}  dup\n",
            ):
                p.write_text(bad, encoding="utf-8")
                with self.assertRaises(ValueError):
                    core.read_checksums(p)
            p.write_text(f"{good}  sub/ok.txt\n", encoding="utf-8")
            self.assertEqual(core.read_checksums(p), {"sub/ok.txt": good})

    def test_import_install_restore_and_stage_flow(self):
        stock_bytes = b"SYNTH_STOCK_EXE_" + bytes(range(256)) * 4
        dll_bytes = b"SYNTH_NVNGX_DLL_" + b"\x11" * 64

        old_stock_hash = core.STOCK_EXE_SHA256
        core.STOCK_EXE_SHA256 = sha256_bytes(stock_bytes)
        try:
            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                game_dir = root / "Dirt Town"
                data_dir = root / "loader-data"
                game_dir.mkdir()
                (game_dir / "dirttown.exe").write_bytes(stock_bytes)
                dll_src = root / "nvngx_dlss.dll"
                dll_src.write_bytes(dll_bytes)

                # Reject nested archives on import.
                nested_zip = root / "nested.zip"
                make_synthetic_mod_zip(nested_zip, stock_bytes, dll_bytes, nested=True)
                with self.assertRaises(ValueError):
                    core.import_mod_zip(nested_zip, data_dir)

                # Valid import.
                mod_zip = root / "dlss.zip"
                expected_patched, _ = make_synthetic_mod_zip(mod_zip, stock_bytes, dll_bytes)
                pkg = core.import_mod_zip(mod_zip, data_dir)
                self.assertEqual(pkg.id, "dlss")
                self.assertEqual([m.id for m in core.discover_mods(root / "empty-kit", data_dir)], ["dlss"])

                # Missing required DLL rejected before mutating game dir.
                with self.assertRaises(ValueError):
                    core.install_to_steam(game_dir, pkg, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_bytes)

                # Install with verified DLL.
                state = core.install_to_steam(
                    game_dir, pkg, data_dir, LOADER_DIR,
                    provider_paths={"ngx": dll_src}, verify_depot=False,
                )
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), expected_patched)
                self.assertEqual((game_dir / "nvngx_dlss.dll").read_bytes(), dll_bytes)
                self.assertEqual(state["mod_id"], "dlss")

                # Inspect reports modded + verified backup.
                st = core.inspect_game(game_dir, data_dir, LOADER_DIR)
                self.assertEqual(st.state, "modded")
                self.assertTrue(st.backup_verified)
                self.assertEqual(st.active_mod_id, "dlss")

                # Reinstall idempotently from verified backup (reusing existing game DLL).
                core.install_to_steam(game_dir, pkg, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), expected_patched)

                # Stage separate copy without modifying game dir.
                staged = core.stage_copy(game_dir, root / "staged", pkg, data_dir)
                self.assertEqual((staged / "dirttown.exe").read_bytes(), expected_patched)
                self.assertEqual((staged / "nvngx_dlss.dll").read_bytes(), dll_bytes)

                # One-click restore returns exact stock bytes and cleans managed files.
                core.restore_steam(game_dir, data_dir)
                self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_bytes)
                self.assertFalse((game_dir / "nvngx_dlss.dll").exists())
                self.assertFalse((game_dir / core.STATE_FILENAME).exists())
                st_after = core.inspect_game(game_dir, data_dir, LOADER_DIR)
                self.assertEqual(st_after.state, "stock")
                self.assertTrue(st_after.backup_verified)
        finally:
            core.STOCK_EXE_SHA256 = old_stock_hash

    def test_rejects_unknown_exe_without_backup(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            game_dir = root / "Dirt Town"
            data_dir = root / "loader-data"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"DIFFERENT_STEAM_BUILD")
            stock_bytes = b"SYNTH_STOCK_" + b"\x00" * 256
            mod_zip = root / "dlss.zip"
            make_synthetic_mod_zip(mod_zip, stock_bytes, b"DLL")
            pkg = core.import_mod_zip(mod_zip, data_dir)
            with self.assertRaises(ValueError):
                core.install_to_steam(game_dir, pkg, data_dir, LOADER_DIR, verify_depot=False)

    def test_qt_offscreen_smoke(self):
        try:
            import PySide6  # noqa: F401
        except ImportError:
            self.skipTest("PySide6 not installed in this environment")
        with tempfile.TemporaryDirectory() as td:
            code = (
                f"import sys; from pathlib import Path; sys.path.insert(0, {str(LOADER_DIR)!r}); "
                "from PySide6.QtWidgets import QApplication; from ui import Window; "
                f"app=QApplication([]); w=Window(Path({str(ROOT)!r}), Path({td!r}), Path({str(LOADER_DIR)!r})); "
                "w.close()"
            )
            env = {**os.environ, "QT_QPA_PLATFORM": "offscreen"}
            res = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True, timeout=20)
            self.assertEqual(res.returncode, 0, res.stderr)

    def test_cli_help_and_standalone_dlss_installer_help(self):
        for script in (LOADER_DIR / "main.py", ROOT / "mods/dlss/install.py"):
            res = subprocess.run([sys.executable, str(script), "--help"], capture_output=True, text=True, timeout=15)
            self.assertEqual(res.returncode, 0, res.stderr)

    def test_stock_manifest_well_formed(self):
        entries = core.load_stock_manifest(LOADER_DIR)
        self.assertEqual(len(entries), 136)
        self.assertEqual(entries["dirttown.exe"], core.STOCK_EXE_SHA256)
        self.assertEqual(hashlib.sha256(b"").hexdigest().__len__(), 64)
        self.assertTrue(sha256_file(LOADER_DIR / core.STOCK_MANIFEST))


if __name__ == "__main__":
    unittest.main(verbosity=2)
