"""Contract tests for desktop and Runtime Only archives and public built-in MODS UI docs."""

from __future__ import annotations

import hashlib
import importlib.util
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]

FORBIDDEN_RUNTIME_EXTENSIONS = frozenset({
    ".exe",
    ".cmd",
    ".bat",
    ".sh",
    ".ps1",
    ".py",
    ".pyd",
})
NESTED_ARCHIVE_EXTENSIONS = frozenset({".zip", ".7z", ".rar", ".gz", ".tar", ".xz", ".bz2"})
NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")


def _load_build_release():
    spec = importlib.util.spec_from_file_location("dt_build_release_contract", ROOT / "scripts/build_release.py")
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    sys.modules["dt_build_release_contract"] = mod
    spec.loader.exec_module(mod)
    return mod


def _make_synthetic_win64_dll(tag: bytes = b"DT_RUNTIME_CONTRACT") -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    # Machine=0x8664 (AMD64), OptionalHeaderSize=0xF0, Characteristics=0x2022 (IMAGE_FILE_DLL)
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)  # PE32+
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


class TestRuntimeBundleContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.br = _load_build_release()

    def _build_runtime_zip(self, tmp_root: Path) -> tuple[Path, bytes]:
        host_bytes = _make_synthetic_win64_dll()
        host_dll = tmp_root / "version.dll"
        host_dll.write_bytes(host_bytes)
        out_dir = tmp_root / "out"
        zip_path = self.br.build_runtime_only_zip(out_dir, host_dll, source_revision="main", version="0.6.1")
        return zip_path, host_bytes

    def test_portable_archives_share_lightweight_linux_launcher(self) -> None:
        import build_windows_portable as portable

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            host = root / "version.dll"
            host.write_bytes(_make_synthetic_win64_dll())
            lock = portable.load_lock()
            tarball = root / "runtime.tar.gz"
            with tarfile.open(tarball, "w:gz") as runtime:
                for name in (*lock["native_members"], "python/LICENSE.txt", "python/Lib/tkinter/__init__.py"):
                    member = tarfile.TarInfo(name)
                    member.size = 4
                    runtime.addfile(member, io.BytesIO(b"stub"))

            with zipfile.ZipFile(self.br.build_loader_zip(root, host)) as lightweight:
                launcher = lightweight.read("Start Loader.sh")
                self.assertNotIn("python/python.exe", lightweight.namelist())

            for bundle in (False, True):
                with self.subTest(bundle=bundle):
                    options = {}
                    if bundle:
                        options = dict(
                            dest_name="bundle.zip",
                            extra_entries={"mods/sample/mod.json": (b"{}", 0o644)},
                            readme_bytes=portable.portable_readme(bundled_mods=[("sample", "Sample")]),
                        )
                    path = portable.build_portable_zip(tarball, host, lock, root, **options)
                    folder = root / ("All Mods" if bundle else "Portable Loader")
                    with zipfile.ZipFile(path) as archive:
                        self.assertEqual(archive.read("Start Loader.sh"), launcher)
                        self.assertEqual(archive.getinfo("Start Loader.sh").external_attr >> 16 & 0o777, 0o755)
                        self.assertIn(hashlib.sha256(launcher).hexdigest() + "  Start Loader.sh",
                                      archive.read("SHA256SUMS").decode().splitlines())
                        self.assertEqual(archive.read("Start Loader.cmd"), portable.portable_cmd_launcher())
                        self.assertIn("python/python.exe", archive.namelist())
                        self.assertIn("python/pythonw.exe", archive.namelist())
                        readme = archive.read("README.txt").decode()
                        self.assertIn("bash 'Start Loader.sh'", readme)
                        self.assertIn("system Python", readme)
                        archive.extractall(folder)
                    if sys.platform.startswith("linux"):
                        script = folder / "Start Loader.sh"
                        script.chmod(0o644)
                        result = subprocess.run(
                            ["bash", str(script), "--help"], cwd=root, capture_output=True, text=True,
                            env={"HOME": td, "PATH": os.environ["PATH"]}, timeout=30,
                        )
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertIn("--help", result.stdout)

    def test_runtime_only_zip_is_clean_three_file_dll_only_archive(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            zip_path, host_bytes = self._build_runtime_zip(Path(td))
            self.assertTrue(zip_path.is_file())

            with zipfile.ZipFile(zip_path, "r") as zf:
                infos = [info for info in zf.infolist() if not info.is_dir()]
                names = sorted(info.filename for info in infos)
                self.assertEqual(names, ["README.md", "SHA256SUMS", "runtime/version.dll"])

                for info in infos:
                    suffix = Path(info.filename).suffix.lower()
                    self.assertNotIn(
                        suffix,
                        FORBIDDEN_RUNTIME_EXTENSIONS,
                        f"Forbidden executable/script extension in Runtime Only ZIP: {info.filename}",
                    )
                    self.assertNotIn(
                        suffix,
                        NESTED_ARCHIVE_EXTENSIONS,
                        f"Nested archive extension in Runtime Only ZIP: {info.filename}",
                    )
                    payload = zf.read(info.filename)
                    self.assertFalse(
                        any(payload.startswith(magic) for magic in NESTED_ARCHIVE_MAGICS),
                        f"Nested archive magic detected in Runtime Only ZIP entry: {info.filename}",
                    )

                self.assertEqual(zf.read("runtime/version.dll"), host_bytes)

                sums_text = zf.read("SHA256SUMS").decode("utf-8")
                parsed_sums: dict[str, str] = {}
                for line in sums_text.splitlines():
                    if not line.strip():
                        continue
                    digest, rel = line.split("  ", 1)
                    self.assertEqual(len(digest), 64)
                    parsed_sums[rel] = digest
                self.assertEqual(sorted(parsed_sums), ["README.md", "runtime/version.dll"])
                for rel, expected in parsed_sums.items():
                    actual = hashlib.sha256(zf.read(rel)).hexdigest()
                    self.assertEqual(actual, expected, f"SHA256SUMS mismatch for {rel}")

    def test_runtime_only_readme_documents_builtin_mods_ui_and_config(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            zip_path, _ = self._build_runtime_zip(Path(td))
            with zipfile.ZipFile(zip_path, "r") as zf:
                readme = zf.read("README.md").decode("utf-8")

        # Built-in MODS + MOD SETTINGS UI, F6/F8 hotkeys, [ui] config, and diagnostics.
        for expected in (
            "**MODS**",
            "**MOD SETTINGS**",
            "F6",
            "F8",
            "**UNIVERSAL MODS**",
            "desktop loader for shader packs",
            "[ui]",
            "mods_menu",
            "hotkey",
            "Co-op",
            "Chainload",
            "Fix Deps",
            "Export Diag",
            "dt_diagnostics.txt",
            "dt_chainload_<name>.dll",
            "dt_mods/<id>/",
            "ModLoaderMachineDisplay",
            "[chainload]",
        ):
            self.assertIn(expected, readme, f"Runtime Only README missing expected contract detail: {expected!r}")

        # Must clearly state no separate In-game Mod Control install is required (and never advise installing it).
        lowered = readme.lower()
        self.assertIn("do **not** need to install standalone `in-game mod control`", lowered)
        self.assertIn("automatically skipped", lowered)
        self.assertNotIn("install in-game mod control separately", lowered)

    def test_ingame_control_readme_documents_builtin_supersession(self) -> None:
        readme_path = ROOT / "mods/ingame-control/README.md"
        text = readme_path.read_text(encoding="utf-8")
        head = "\n".join(text.splitlines()[:25])

        self.assertIn("runtime/version.dll", head)
        self.assertIn("Dirt Town Native Mod Loader", head)
        self.assertIn("built directly into", head.lower())
        self.assertIn("do **not** need", head.lower())
        self.assertIn("automatically skipped", head.lower())
        self.assertIn("mods_menu = false", head)
        self.assertIn("Legacy Compatibility", text)

    def test_public_docs_reflect_builtin_mods_ui_and_distribution_split(self) -> None:
        arch = (ROOT / "specs/architecture.md").read_text(encoding="utf-8")
        self.assertIn("built-in in-game **MODS**", arch)
        self.assertIn("MOD SETTINGS", arch)
        self.assertIn("mods/ingame-control/", arch)
        self.assertIn("legacy compatibility", arch.lower())
        self.assertIn("Nexus Mods", arch)
        self.assertIn("GitHub Releases", arch)
        self.assertIn("dt_diagnostics.txt", arch)

        specs_index = (ROOT / "specs/_readme.md").read_text(encoding="utf-8")
        ingame_lines = [line for line in specs_index.splitlines() if "In-game Mod Control" in line]
        self.assertEqual(len(ingame_lines), 1)
        self.assertIn("host/", ingame_lines[0])
        self.assertIn("version.dll", ingame_lines[0])
        self.assertIn("legacy compatibility", ingame_lines[0].lower())

        root_readme = (ROOT / "README.md").read_text(encoding="utf-8")
        for expected in (
            "Nexus Mods",
            "GitHub Releases",
            "Runtime Only",
            "dt_diagnostics.txt",
            "mods_menu",
            "Fix Deps",
            "Chainload",
            "F6",
            "F8",
        ):
            self.assertIn(expected, root_readme, f"Root README.md missing {expected!r}")
        self.assertNotIn("Import the separate **In-game Mod Control** ZIP", root_readme)


if __name__ == "__main__":
    unittest.main(verbosity=2)
