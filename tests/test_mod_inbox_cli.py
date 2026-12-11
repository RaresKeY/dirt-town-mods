"""Console entry points for the loader's explicit mod inbox."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile


LOADER = Path(__file__).resolve().parents[1] / "loader"


class ModInboxCliTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.data = self.root / "loader data"
        self.inbox = self.data / "inbox"
        self.default_parent = self.root / "user data"

    def cli(
        self, *args: str, check: bool = True, default_data: bool = False,
    ) -> subprocess.CompletedProcess[str]:
        data_args = [] if default_data else ["--data", str(self.data)]
        return subprocess.run(
            [sys.executable, str(LOADER / "main.py"), "--kit", str(self.root / "kit"), *data_args, *args],
            check=check, capture_output=True, text=True, encoding="utf-8",
            env={
                **os.environ, "PYTHONIOENCODING": "utf-8",
                "XDG_DATA_HOME": str(self.default_parent), "LOCALAPPDATA": str(self.default_parent),
            },
        )

    def test_default_inbox_follows_the_platform_loader_data_root(self) -> None:
        loader_root = "DirtTownNativeModLoader" if sys.platform == "win32" else "dirt-town-native-mod-loader"
        inbox = self.default_parent / loader_root / "inbox"
        self.assertIn(str(inbox), self.cli("import-inbox", default_data=True).stdout)
        self.assertFalse(self.default_parent.exists())
        self.cli("import-inbox", "--create", default_data=True)
        self.assertTrue(inbox.is_dir())
        self.assertFalse(self.data.exists())

    def test_listing_and_storage_show_the_same_inbox_before_creation(self) -> None:
        shown = self.cli("import-inbox").stdout
        self.assertIn(str(self.inbox), shown)
        self.assertFalse(self.data.exists())

        game = self.root / "game"
        game.mkdir()
        (game / "dirttown.exe").write_bytes(b"stock fixture")
        output = self.cli("installed-mods", "--game", str(game), "--storage", "--json").stdout
        rows = json.loads(output)["storage"]
        entry = next(row for row in rows if row["role"] == "mod_inbox")
        self.assertEqual(Path(entry["path"]), self.inbox)
        self.assertEqual(entry["status"], "missing")
        self.assertFalse(self.data.exists())

        self.cli("import-inbox", "--create")
        self.assertTrue(self.inbox.is_dir())

    def test_selected_import_replaces_only_with_approval_and_does_not_duplicate_history(self) -> None:
        self.cli("import-inbox", "--create")
        manifest = 'id = "example-inbox"\nname = "Example Inbox"\nversion = "1.0"\n'
        paths = [self.inbox / name for name in ("old.zip", "changed.zip")]
        for index, path in enumerate(paths, start=1):
            with ZipFile(path, mode="w") as archive:
                archive.writestr("mod.toml", manifest)
                archive.writestr("override/sites/example/config.toml", f"[example]\nvalue = {index}\n")
        originals = {path: path.read_bytes() for path in paths}

        self.assertIn("Imported", self.cli("import-inbox", "old.zip").stdout)
        self.assertIn("already in the library", self.cli("import-inbox", "old.zip").stdout)
        self.cli("profile", "save", "Pinned Fixture", "--mod", "example-inbox")
        digest = self.cli("profile", "retain", "example-inbox").stdout.strip()
        self.assertRegex(digest, r"^[0-9a-f]{64}$")
        self.cli("profile", "pin", "Pinned Fixture", "example-inbox", digest)
        profile_bytes = (self.data / "profiles.json").read_bytes()
        archived = self.data / "archived-mods"
        self.assertFalse(archived.exists())

        needs_review = self.cli("import-inbox", "changed.zip", check=False)
        self.assertNotEqual(needs_review.returncode, 0)
        self.assertIn("--replace", needs_review.stderr)
        self.assertFalse(archived.exists())

        self.assertIn("Imported", self.cli("import-inbox", "changed.zip", "--replace").stdout)
        previous = sorted(archived.iterdir())
        self.assertEqual(len(previous), 1)
        self.assertIn("already in Archived Mods", self.cli("import-inbox", "old.zip").stdout)
        self.assertIn("already in the library", self.cli("import-inbox", "changed.zip").stdout)
        self.assertEqual(sorted(archived.iterdir()), previous)
        self.assertEqual({path: path.read_bytes() for path in paths}, originals)
        self.assertEqual((self.data / "profiles.json").read_bytes(), profile_bytes)
        self.assertIn(digest, self.cli("profile", "revisions", "example-inbox").stdout)
