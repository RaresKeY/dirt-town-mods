"""Checks for direct mod import through the normal ZIP validation path."""

from __future__ import annotations

from io import BytesIO
from pathlib import Path
import stat
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
import zipfile
import zlib

from test_loader import LOADER_DIR, core, make_synthetic_plugin_zip, sha256_bytes
from updates import preview_updates


_OFFICIAL_MEMBERS = {
    "Fixture/mod.toml": b'format = 2\nid = "archive-fixture"\nname = "Archive Fixture"\n',
    "Fixture/notes-\xe9.txt": b"Fictional test fixture.\n" * 20,
}

# Produced locally from _OFFICIAL_MEMBERS using LZMA2 with member timestamps disabled.
_7Z_PAYLOAD = bytes.fromhex(
    "377abcaf271c0004efd71adcc300000000000000210000000000000028e1bf49e0021a00465d00331bcaab88"
    "cc8bbc2b5659dc2a8c040d7dd4898d158a70c0adea55b442ce94e1e47149f214ecb03d58dfe97e341a4b7a73"
    "842f5f8fc9599963eecbdb39f588448d6ebf980000000000813307ae0fd2a7a17d40c090d2ff7d694d8f5309"
    "9241e6c54d4bbf1b1d0d6ba2bc38810d69774c14b4890bf49f669289bc1c662c908f8a3c85f0100c060bc582"
    "4ead3ace2c4a4910b239da88ec166f42bad2fddadd5a3ed43e15da9bad64dc647a99313f8cd57042c22bff03"
    "d056bcec09ec0017064e01097500070b01000123030101055d001000000c809e0a01e765912e0000"
)


def _write_stored_rar4(path: Path, members: dict[str, bytes]) -> None:
    def header(kind: int, flags: int, fields: bytes) -> bytes:
        body = struct.pack("<BHH", kind, flags, 7 + len(fields)) + fields
        return struct.pack("<H", zlib.crc32(body) & 0xFFFF) + body

    with path.open("wb") as archive:
        archive.write(b"Rar!\x1a\x07\x00" + header(0x73, 0, bytes(6)))
        for filename, payload in members.items():
            name = filename.encode("ascii")
            fields = struct.pack(
                "<IIBIIBBHI", len(payload), len(payload), 3, zlib.crc32(payload),
                0, 20, 0x30, len(name), stat.S_IFREG | 0o644,
            )
            archive.write(header(0x74, 0x8000, fields + name))
            archive.write(payload)
        archive.write(header(0x7B, 0, b""))


def _write_stored_rar5(path: Path, members: dict[str, bytes]) -> None:
    def vint(value: int) -> bytes:
        result = bytearray()
        while value >= 0x80:
            result.append((value & 0x7F) | 0x80)
            value >>= 7
        result.append(value)
        return bytes(result)

    def header(kind: int, flags: int, fields: bytes) -> bytes:
        body = vint(kind) + vint(flags) + fields
        sized = vint(len(body)) + body
        return struct.pack("<I", zlib.crc32(sized)) + sized

    with path.open("wb") as archive:
        archive.write(b"Rar!\x1a\x07\x01\x00" + header(1, 0, vint(0)))
        for filename, payload in members.items():
            name = filename.encode("utf-8")
            fields = (
                vint(len(payload)) + vint(0x04) + vint(len(payload)) + vint(stat.S_IFREG | 0o644)
                + struct.pack("<I", zlib.crc32(payload)) + vint(0) + vint(1) + vint(len(name)) + name
            )
            archive.write(header(2, 0x02, fields))
            archive.write(payload)
        archive.write(header(5, 0, vint(0)))


class TestArchiveCompatibility(unittest.TestCase):
    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux archive reader")
    def test_reader_accepts_empty_progress_blocks_and_checks_nonempty_offsets(self):
        import ctypes
        from archive_reader import _copy_member

        content = ctypes.create_string_buffer(b"abcd")
        address = ctypes.addressof(content)

        def read_blocks(first_offset):
            events = iter([
                (0, None, 0, 0),
                (0, address, 2, first_offset),
                (0, None, 0, 2),
                (0, address + 2, 2, 2),
                (1, None, 0, 4),
            ])

            def block_reader(handle, block, length, offset):
                status, block._obj.value, length._obj.value, offset._obj.value = next(events)
                return status

            return Mock(archive_read_data_block=block_reader)

        output = BytesIO()
        _copy_member(read_blocks(0), 1, output, 4)
        self.assertEqual(output.getvalue(), b"abcd")
        with self.assertRaisesRegex(ValueError, "noncontiguous"):
            _copy_member(read_blocks(1), 1, BytesIO(), 4)

    def test_existing_zip_uses_original_file_with_reader_unavailable(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "existing.zip"
            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("mod.toml", _OFFICIAL_MEMBERS["Fixture/mod.toml"])
            with patch.object(core, "can_import_direct_archives", return_value=False):
                with core.open_mod_archive_as_zip(source) as archive_path:
                    self.assertTrue(archive_path.samefile(source))
            self.assertTrue(source.is_file())

    def test_unsupported_formats_explain_folder_import_without_library_changes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            data = root / "library"
            for name in ("fixture.7Z", "fixture.RAR"):
                with self.subTest(name=name):
                    source = root / name
                    source.touch()
                    with (
                        patch.object(core, "can_import_direct_archives", return_value=False),
                        self.assertRaisesRegex(ValueError, "(?i)extract.*folder"),
                    ):
                        core.import_mod_source(source, data)
                    self.assertFalse(data.exists())


class TestDirectArchiveImport(unittest.TestCase):
    def setUp(self):
        if not core.can_import_direct_archives():
            self.skipTest("Isolated libarchive reader is unavailable")
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.data = self.root / "library"

    def test_7z_rar4_and_rar5_use_normal_mod_classification(self):
        archive_7z = self.root / "fixture.7Z"
        archive_7z.write_bytes(_7Z_PAYLOAD)
        archive_rar4 = self.root / "fixture-v4.rar"
        rar4_members = {
            "Fixture/mod.toml": _OFFICIAL_MEMBERS["Fixture/mod.toml"],
            "Fixture/notes.txt": _OFFICIAL_MEMBERS["Fixture/notes-\xe9.txt"],
        }
        _write_stored_rar4(archive_rar4, rar4_members)
        archive_rar5 = self.root / "fixture-v5.rar"
        _write_stored_rar5(archive_rar5, _OFFICIAL_MEMBERS)

        for source, members in (
            (archive_7z, _OFFICIAL_MEMBERS),
            (archive_rar4, rar4_members),
            (archive_rar5, _OFFICIAL_MEMBERS),
        ):
            with self.subTest(source=source.name):
                data = self.data / source.stem
                with core.open_mod_archive_as_zip(source) as archive_path:
                    with zipfile.ZipFile(archive_path) as archive:
                        self.assertEqual({
                            info.filename: archive.read(info)
                            for info in archive.infolist() if not info.is_dir()
                        }, members)
                    self.assertFalse(data.exists())
                self.assertFalse(archive_path.exists())
                mod = core.import_mod_source(source, data)
                self.assertEqual((mod.id, mod.kind, mod.source_format),
                                 ("archive-fixture", "official", "official_v2"))
                for name, payload in members.items():
                    self.assertEqual((mod.root_dir / Path(name).name).read_bytes(), payload)

    def test_rar_uses_original_name_for_dll_consent_and_checks_before_replacement(self):
        zip_source = self.root / "native.zip"
        dll = make_synthetic_plugin_zip(zip_source, "sample", "Sample", "sample.dll", "a" * 64)
        with zipfile.ZipFile(zip_source) as archive:
            files = {"Fixture/" + name: archive.read(name) for name in archive.namelist()}
        source = self.root / "Sample Mod.RAR"
        _write_stored_rar4(source, files)

        deny = Mock(return_value=False)
        with self.assertRaises(core.ModImportCancelled):
            core.import_mod_source(source, self.data, confirm_dlls=deny)
        expected = core.UntrustedDllEntry("Fixture/sample.dll", "Native mod DLL", source.name, sha256_bytes(dll))
        deny.assert_called_once_with([expected], False)
        self.assertFalse((self.data / "mods" / "sample").exists())

        approve = Mock(return_value=True)
        mod = core.import_mod_source(source, self.data, confirm_dlls=approve)
        approve.assert_called_once_with([expected], False)
        dll_path = mod.root_dir / "sample.dll"
        self.assertEqual(dll_path.read_bytes(), dll)

        files["Fixture/sample.dll"] = dll + b"Locally changed bytes."
        _write_stored_rar4(source, files)
        with self.assertRaisesRegex(ValueError, "checksum mismatch"):
            core.import_mod_source(source, self.data, confirm_dlls=deny)
        self.assertEqual(dll_path.read_bytes(), dll)
        self.assertEqual(deny.call_count, 1)

    def test_rar_enforces_import_limits_before_library_changes(self):
        source = self.root / "fixture.rar"
        _write_stored_rar5(source, _OFFICIAL_MEMBERS)
        for limit, message in (
            ("MAX_IMPORT_BYTES", "(?i)(size|byte)"),
            ("MAX_IMPORT_FILES", "(?i)(count|files|entr)"),
        ):
            with self.subTest(limit=limit):
                with patch.object(core, limit, 1), self.assertRaisesRegex(ValueError, message):
                    core.import_mod_source(source, self.data)
                self.assertFalse(self.data.exists())

    def test_rejects_wrong_extension_before_library_changes(self):
        source = self.root / "fixture.7z"
        _write_stored_rar5(source, _OFFICIAL_MEMBERS)
        with self.assertRaises(ValueError):
            core.import_mod_source(source, self.data)
        self.assertFalse(self.data.exists())

    def test_rejects_case_collisions_before_library_changes(self):
        source = self.root / "fixture.rar"
        _write_stored_rar5(source, {
            **_OFFICIAL_MEMBERS,
            "Fixture/Notes-\xe9.txt": b"Distinct test file.",
        })
        with self.assertRaisesRegex(ValueError, "(?i)(conflict|collisi|duplicate)"):
            core.import_mod_source(source, self.data)
        self.assertFalse(self.data.exists())

    def test_import_and_preview_distinguish_mods_from_zip_only_containers(self):
        source = self.root / "package.rar"
        _write_stored_rar5(source, {**_OFFICIAL_MEMBERS, "Fixture/dt-pack.json": b"{}"})
        preview = preview_updates(source, self.root, self.data, LOADER_DIR)
        self.assertIn("Archive Fixture (archive-fixture)", preview)
        self.assertFalse(self.data.exists())
        mod = core.import_mod_source(source, self.data)
        self.assertEqual((mod.root_dir / "dt-pack.json").read_bytes(), b"{}")

        other_data = self.root / "other-library"
        for members, error in (
            (
                {
                    "Fixture/dt-pack.json": b'{"format":"dirt-town-modpack","schema":1,"mode":"bundle"}',
                    "Fixture/README.md": b"Modpack",
                },
                "Modpacks require their original ZIP",
            ),
            (
                {"loader/main.py": b"# Loader", "runtime/version.dll": b"Test runtime", **_OFFICIAL_MEMBERS},
                "Bundles require their original ZIP",
            ),
        ):
            with self.subTest(error=error):
                _write_stored_rar5(source, members)
                with self.assertRaisesRegex(ValueError, error):
                    core.import_mod_source(source, other_data)
                with self.assertRaisesRegex(ValueError, error):
                    preview_updates(source, self.root, other_data, LOADER_DIR)
                self.assertFalse(other_data.exists())
