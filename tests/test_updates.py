from __future__ import annotations

from contextlib import nullcontext, redirect_stdout
from io import BytesIO, StringIO, TextIOWrapper
import json
from pathlib import Path, PurePosixPath
import tempfile
import unittest
from unittest.mock import call, patch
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

    def test_extracted_standalone_mod_folder_previews_through_cli_without_writes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data, source = root / "data", root / "extracted"
            previous, candidate = root / "previous.zip", root / "update.zip"
            write_zip(previous, plugin_entries("1.0.0", "a" * 64))
            core.import_mod_zip(previous, data)
            write_zip(candidate, plugin_entries("1.0.1", "a" * 64))
            with zipfile.ZipFile(candidate) as archive:
                archive.extractall(source)
            source_bytes = {path.name: path.read_bytes() for path in source.iterdir()}
            output = StringIO()
            with (patch.object(core, "can_import_direct_archives", return_value=False),
                  patch.object(core, "open_mod_archive_as_zip") as open_archive,
                  redirect_stdout(output)):
                result = main.main(["--kit", str(root), "--data", str(data), "updates", str(source)])
            self.assertEqual(result, 0)
            open_archive.assert_not_called()
            self.assertIn("Provided mod checksums checked", output.getvalue())
            self.assertIn("1.0.0 → 1.0.1 (newer)", output.getvalue())
            self.assertEqual({path.name: path.read_bytes() for path in source.iterdir()}, source_bytes)
            self.assertEqual(core.discover_mods(root, data)[0].version, "1.0.0")

    def test_extracted_dtml_folder_uses_standalone_validation_before_mod_collection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, data = root / "dtml-update", root / "data"
            updater = PurePosixPath("mods/mod_loader/loader/version.dll")
            (source / updater).parent.mkdir(parents=True)
            dll = make_synthetic_win64_dll(b"DTML fixture")
            (source / "version.dll").write_bytes(dll)
            (source / updater).write_bytes(dll)
            digest = sha256_bytes(dll)
            with (patch.object(core, "_DTML_240_DLL_SHA256", digest),
                  patch.object(core, "_DTML_240_COMPANIONS", {updater: digest})):
                report = preview_updates(source, root, data, LOADER_DIR)
                self.assertIn("Dirt Town Mod Loader (DTML) (dtml-update) · Not in library → 2.4.0", report)
                self.assertEqual((source / updater).read_bytes(), dll)
                (source / updater).write_bytes(b"damaged copy")
                with self.assertRaisesRegex(ValueError, "DTML 2.4.0 companion .* is missing, unsafe, or changed"):
                    preview_updates(source, root, data, LOADER_DIR)
            self.assertFalse(data.exists())

    def test_single_wrapper_previews_an_extracted_official_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            downloads, data = root / "Downloads", root / "data"
            wrapper = downloads / "Tracked S70"
            source = wrapper / "s70_tracked"
            source.mkdir(parents=True)
            manifest = b'format = 2\nid = "s70_tracked"\nname = "Tracked S70"\nversion = 2\n'
            (source / "mod.toml").write_bytes(manifest)
            receipt = f"{sha256_bytes(manifest)}  mod.toml\n"
            (source / "SHA256SUMS").write_text(receipt, encoding="utf-8")

            inner = preview_updates(source, root, data, LOADER_DIR)
            outer = preview_updates(wrapper, root, data, LOADER_DIR)
            self.assertEqual(outer.splitlines()[1:], inner.splitlines()[1:])
            self.assertIn("Tracked S70 (s70_tracked) · Not in library → 2", outer)
            self.assertIn("Provided mod checksums checked", outer)
            self.assertEqual((source / "mod.toml").read_bytes(), manifest)

            with self.assertRaisesRegex(ValueError, "No completed supported archives"):
                preview_updates(downloads, root, data, LOADER_DIR)
            (wrapper / "notes.txt").write_text("Another entry", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "No completed supported archives"):
                preview_updates(wrapper, root, data, LOADER_DIR)
            write_zip(wrapper / "example.zip", plugin_entries("0.2.0", "a" * 64))
            archive_scan = preview_updates(wrapper, root, data, LOADER_DIR)
            self.assertIn("Example Mod (example)", archive_scan)
            self.assertNotIn("Tracked S70 (s70_tracked)", archive_scan)
            self.assertFalse(data.exists())

    def test_single_game_format_package_previews_from_mods_collection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            extraction, data = root / "extracted", root / "data"
            collection = extraction / "mods"
            child = collection / "baja_straight_line"
            child.mkdir(parents=True)
            manifest = b'format = 2\nid = "baja_straight_line"\nname = "Baja Straight-Line Fixture"\nversion = 1\n'
            (child / "mod.toml").write_bytes(manifest)
            (child / "SHA256SUMS").write_text(f"{sha256_bytes(manifest)}  mod.toml\n", encoding="utf-8")

            standalone = preview_updates(child, root, data, LOADER_DIR)
            for selection in (collection, extraction):
                with self.subTest(selection=selection):
                    report = preview_updates(selection, root, data, LOADER_DIR)
                    self.assertEqual(report.splitlines()[1:], standalone.splitlines()[1:])
                    self.assertIn("Baja Straight-Line Fixture (baja_straight_line) · Not in library → 1", report)
                    self.assertIn("Provided mod checksums checked", report)
            self.assertEqual((child / "mod.toml").read_bytes(), manifest)
            self.assertFalse(data.exists())

            (child / "mod.toml").write_bytes(manifest.replace(b"version = 1", b"version = 2"))
            with self.assertRaisesRegex(ValueError, "Archive checksum mismatch for mod.toml"):
                preview_updates(collection, root, data, LOADER_DIR)

    def test_mods_collection_fallback_leaves_mixed_and_ambiguous_sources_alone(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            collection, data = root / "mods", root / "data"
            first, second = collection / "baja", collection / "other"
            for child in (first, second):
                child.mkdir(parents=True)
                (child / "mod.toml").write_text(f'format = 2\nname = "{child.name}"\n', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "No mod packages found in the selected mods folder"):
                preview_updates(collection, root, data, LOADER_DIR)

            for name, (content, _) in plugin_entries("1.0.0", "a" * 64).items():
                (second / name).write_bytes(content)
            report = preview_updates(collection, root, data, LOADER_DIR)
            self.assertIn("Example Mod (example)", report)
            self.assertNotIn("baja (baja)", report)

            (first / "mod.toml").unlink()
            first.rmdir()
            (second / "mod.json").unlink()
            (second / "example.dll").unlink()
            (second / "version.dll").write_bytes(make_synthetic_win64_dll(b"unmanaged Win64 fixture"))
            with self.assertRaisesRegex(ValueError, "does not contain a standalone official mod"):
                preview_updates(collection, root, data, LOADER_DIR)
            self.assertFalse(data.exists())

    def test_extracted_folder_reports_malformed_root_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, data = root / "extracted", root / "data"
            (source / "mods").mkdir(parents=True)
            manifest = source / "mod.json"
            manifest.write_text('{"schema": 1}', encoding="utf-8")
            for selected in (source, root):
                with self.subTest(selected=selected):
                    with self.assertRaisesRegex(ValueError, "Unsupported mod.json schema 1"):
                        preview_updates(selected, root, data, LOADER_DIR)
            manifest.unlink()
            manifest.mkdir()
            for selected in (source, root):
                with self.subTest(selected=selected):
                    with self.assertRaisesRegex(ValueError, "Missing or non-regular file.*mod.json"):
                        preview_updates(selected, root, data, LOADER_DIR)
            self.assertFalse(data.exists())

    def test_downloads_scan_ignores_partial_files_and_reports_bad_zips(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "unfinished.zip.part").write_bytes(b"download in progress")
            (root / "invalid.zip").write_bytes(b"not a zip")
            (root / "version.dll").write_bytes(b"unrelated download")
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

    def test_direct_mod_archives_in_downloads_and_explicit_cli_preview(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            downloads, data = root / "Downloads", root / "data"
            downloads.mkdir()
            seven_zip = downloads / "example.7z"
            rar = downloads / "release.RAR"
            for path in (seven_zip, rar, downloads / "partial.rar.part"):
                path.write_bytes(b"archive input")
            converted = root / "example.zip"
            write_zip(converted, plugin_entries("0.2.0", "a" * 64))

            with patch.object(core, "can_import_direct_archives", return_value=True), \
                 patch.object(core, "open_mod_archive_as_zip", side_effect=lambda path: nullcontext(converted)) as opened:
                report = preview_updates(downloads, root, data, LOADER_DIR)
                self.assertEqual(opened.call_args_list, [call(seven_zip), call(rar)])
                self.assertEqual(report.count("Example Mod (example) · Not in library → 0.2.0"), 2)
                self.assertEqual(report.count("Provided mod checksums checked"), 2)
                self.assertNotIn("partial.rar.part", report)
                output = StringIO()
                with redirect_stdout(output):
                    self.assertEqual(main.main(["--kit", str(root), "--data", str(data), "updates", str(rar)]), 0)
                self.assertIn("Update preview · release.RAR", output.getvalue())
                self.assertIn("Example Mod", output.getvalue())
                self.assertNotIn("example.zip", output.getvalue())
            self.assertFalse(data.exists())

    def test_direct_archive_preview_propagates_unavailable_decoder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root / "download.rar"
            archive.write_bytes(b"archive input")
            with patch.object(core, "can_import_direct_archives", return_value=False), \
                 patch.object(core, "open_mod_archive_as_zip", side_effect=ValueError("Extract this archive first")) as opened:
                with self.assertRaisesRegex(ValueError, "No completed supported archives"):
                    preview_updates(root, root, root / "data", LOADER_DIR)
                opened.assert_not_called()
                with self.assertRaisesRegex(ValueError, "Extract this archive first"):
                    preview_updates(archive, root, root / "data", LOADER_DIR)

    def test_direct_archive_preview_checks_mod_checksums(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, converted = root / "download.rar", root / "converted.zip"
            source.write_bytes(b"archive input")
            payload = {name: data for name, (data, _) in plugin_entries("1.0.0", "a" * 64).items()}
            with zipfile.ZipFile(converted, "w") as archive:
                for name, content in payload.items():
                    archive.writestr(name, content)
                archive.writestr("SHA256SUMS", f"{'0' * 64}  example.dll\n")
            with patch.object(core, "open_mod_archive_as_zip", side_effect=lambda path: nullcontext(converted)):
                with self.assertRaisesRegex(ValueError, "Archive checksum mismatch for example.dll"):
                    preview_updates(source, root, root / "data", LOADER_DIR)
            self.assertFalse((root / "data").exists())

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
