from __future__ import annotations

from contextlib import redirect_stdout
from io import BytesIO, StringIO, TextIOWrapper
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tests.test_loader import LOADER_DIR, core, make_synthetic_win64_dll, sha256_bytes

import main
from scripts.build_release import write_zip
from updates import preview_updates


def plugin_entries(version: str, exe_hash: str) -> dict[str, tuple[bytes, int]]:
    manifest = {
        "schema": 2,
        "id": "example",
        "name": "Example Mod",
        "version": version,
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": exe_hash,
        "plugin": {"abi_version": 1, "dll": "example.dll"},
    }
    return {
        "mod.json": (json.dumps(manifest).encode(), 0o644),
        "example.dll": (make_synthetic_win64_dll(version.encode()), 0o644),
    }


class TestUpdatePreview(unittest.TestCase):
    def test_bundle_zip_extracted_bundle_and_mods_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data, kit, game = (root / name for name in ("data", "kit", "game"))
            game.mkdir()
            game_exe = b"Test Dirt Town executable"
            digest = sha256_bytes(game_exe)
            (game / "dirttown.exe").write_bytes(game_exe)
            old = root / "old.zip"
            write_zip(old, plugin_entries("1.9.0", digest))
            core.import_mod_zip(old, data)
            core.save_profile(data, "Testing", ["example"])
            saved = (data / "profiles.json").read_bytes()

            contents = {
                "loader/main.py": (b'"""CLI and Desktop GUI entry point (v0.7.0)."""', 0o644),
                "runtime/version.dll": (make_synthetic_win64_dll(b"NEW HOST"), 0o644),
                **{f"mods/example/{name}": item for name, item in plugin_entries("1.11.0", digest).items()},
            }
            bundle = root / "bundle.zip"
            extracted = root / "extracted"
            write_zip(bundle, contents)
            with zipfile.ZipFile(bundle) as archive:
                archive.extractall(extracted)
            with patch.object(core, "STOCK_EXE_SHA256", digest):
                for source in (bundle, extracted, extracted / "mods"):
                    with self.subTest(source=source):
                        report = preview_updates(source, kit, data, LOADER_DIR, game)
                        self.assertIn("1.9.0 → 1.11.0 (newer)", report)
                        self.assertIn("Game build · Public 27184849", report)
                        self.assertIn("Supported", report)
                        if source != extracted / "mods":
                            self.assertIn("Checksums match for 4 files", report)
                            self.assertIn(" → 0.7.0", report)
                            self.assertIn("Runtime host", report)
            self.assertEqual((data / "profiles.json").read_bytes(), saved)
            self.assertEqual(core.discover_mods(kit, data)[0].version, "1.9.0")
            self.assertEqual(sorted(p.name for p in game.iterdir()), ["dirttown.exe"])

    def test_downloads_scan_ignores_partial_files_and_reports_bad_zips(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "unfinished.zip.part").write_bytes(b"download in progress")
            (root / "invalid.zip").write_bytes(b"not a zip")
            write_zip(root / "example.zip", plugin_entries("0.2.0", "a" * 64))
            destination = root / "data"
            output = StringIO()
            with patch("updates.default_downloads_dir", return_value=root), redirect_stdout(output):
                self.assertEqual(main.main(["--data", str(destination), "updates"]), 0)
            report = output.getvalue()
            self.assertIn("Example Mod", report)
            self.assertIn("Provided mod checksums checked", report)
            self.assertIn("Unavailable", report)
            self.assertNotIn("unfinished.zip.part", report)
            self.assertFalse(destination.exists())

    def test_cli_preview_can_write_to_a_cp1252_stream(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            installed, update = root / "installed.zip", root / "update.zip"
            write_zip(installed, plugin_entries("1.0.0", "a" * 64))
            write_zip(update, plugin_entries("1.0.1", "a" * 64))
            core.import_mod_zip(installed, root / "data")
            output = BytesIO()
            with TextIOWrapper(output, encoding="cp1252", write_through=True) as terminal:
                with redirect_stdout(terminal):
                    result = main.main(["--kit", str(root), "--data", str(root / "data"), "updates", str(update)])
                self.assertEqual(result, 0)
                self.assertIn("1.0.0 -> 1.0.1", output.getvalue().decode("cp1252"))

    def test_rejects_tampered_bundle_and_unsafe_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bundle = root / "bundle.zip"
            payload = make_synthetic_win64_dll(b"HOST")
            with zipfile.ZipFile(bundle, "w") as archive:
                archive.writestr("loader/main.py", b"# altered")
                archive.writestr("runtime/version.dll", payload)
                archive.writestr("SHA256SUMS",
                                 f"{'0' * 64}  loader/main.py\n{sha256_bytes(payload)}  runtime/version.dll\n")
            with self.assertRaisesRegex(ValueError, "Checksum mismatch for loader/main.py"):
                preview_updates(bundle, root, root / "data", LOADER_DIR)
            for first, alias in (
                ("mods/example.txt", "Mods/other.txt"),
                ("example.txt", "../outside.txt"),
                ("example.txt", "NUL.txt"),
            ):
                with self.subTest(first=first, alias=alias):
                    with zipfile.ZipFile(bundle, "w") as archive:
                        archive.writestr(first, b"example")
                        archive.writestr(alias, b"example")
                    with self.assertRaisesRegex(ValueError, "Case-colliding paths|Unsafe"):
                        preview_updates(bundle, root, root / "data", LOADER_DIR)
            self.assertFalse((root / "data").exists())
