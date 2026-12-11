"""Check migration and retry against copied preferences and synthetic DLLs."""

import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from test_loader import core

from provider_paths import PROVIDER_PATHS_FILENAME, load_provider_choices, save_provider_choices


class ProviderPathTests(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.data = self.root / "data"
        self.data.mkdir()
        self.shared = self.data / PROVIDER_PATHS_FILENAME
        self.qt = self.data / "loader.ini"
        self.tk = self.data / "loader-prefs.json"
        self.dll = self.root / "Démo;comma,folder" / "synthetic.dll"
        self.dll.parent.mkdir()
        self.dll.write_bytes(b"synthetic DLL file")

    def choice(self, key: str = "ngx", **kwargs):
        return load_provider_choices(self.data, [key], **kwargs)[key]

    def _write_legacy_qt(self, path: str, *, key: str = "ngx"):
        qt_string = path.replace("\\", "\\\\").replace('"', '\\"')
        self.qt.write_text(f'[provider]\n{key}="{qt_string}"\n', encoding="utf-8")

    def test_consolidates_plain_qt_ini_without_qt_and_keeps_clear(self):
        self._write_legacy_qt(str(self.dll))
        self.tk.write_text(json.dumps({"theme": "preserved", "provider:ngx": str(self.dll)}), encoding="utf-8")
        originals = {path: path.read_bytes() for path in (self.qt, self.tk)}
        selected = self.choice()
        self.assertEqual(selected.value, str(self.dll))
        self.assertTrue(selected.legacy)
        self.assertFalse(self.shared.exists())

        save_provider_choices(self.data, {}, legacy={"ngx": selected.value})
        self.assertEqual(self.choice().value, selected.value)
        self.assertFalse(self.choice().legacy)
        save_provider_choices(self.data, {"ngx": "", "fsr": str(self.dll)})
        save_provider_choices(self.data, {}, legacy={"ngx": selected.value})
        self.assertEqual(self.choice().value, "")
        self.assertEqual(self.choice("fsr").value, str(self.dll))
        self.assertEqual({path: path.read_bytes() for path in originals}, originals)

    def test_disagreement_is_visible_and_intentional_choice_wins(self):
        self.tk.write_text(json.dumps({"provider:ngx": str(self.dll)}), encoding="utf-8")
        alternate = self.root / "alternate.dll"
        alternate.write_bytes(b"another DLL")
        self._write_legacy_qt(str(alternate))
        choice = self.choice(qt_legacy={"ngx": str(alternate)})
        self.assertEqual(choice.value, "")
        self.assertIn("disagree", choice.warning)
        save_provider_choices(self.data, {"ngx": str(self.dll)})
        self.assertEqual(self.choice(qt_legacy={"ngx": str(alternate)}).value, str(self.dll))

    def test_malformed_or_special_qt_values_do_not_override_tk(self):
        self.tk.write_text(json.dumps({"provider:ngx": str(self.dll)}), encoding="utf-8")
        for content in (r"ngx=@Variant(\0)", 'ngx="one", "two"', "ngx=first\nngx=second"):
            with self.subTest(content=content):
                self.qt.write_text(f"[provider]\n{content}\n", encoding="utf-8")
                choice = self.choice()
                self.assertEqual(choice.value, "")
                self.assertIn("could not be read", choice.warning)
        self._write_legacy_qt(str(self.dll), key=r"extra\caf%E9")
        self.assertEqual(self.choice("extra/café").value, str(self.dll))

    def test_stale_legacy_source_preserves_the_verified_deployed_fallback(self):
        self.tk.write_text(json.dumps({"provider:ngx": str(self.root / "missing.dll")}), encoding="utf-8")
        selected = self.choice()
        self.assertEqual(selected.value, "")
        self.assertIn("unavailable", selected.warning)
        game = self.root / "game"
        game.mkdir()
        deployed = game / "vendor.dll"
        deployed.write_bytes(b"vendor sample")
        provider = core.ProviderSpec("ngx", "vendor.dll", "Vendor", hashlib.sha256(deployed.read_bytes()).hexdigest(), True, "")
        result = core._verified_providers(SimpleNamespace(providers=[provider]), game, {"ngx": None})
        self.assertTrue(result["vendor.dll"].skip_write)

    def test_bad_store_is_preserved_and_failed_replace_can_retry(self):
        self.shared.write_bytes(b"incomplete JSON")
        self.assertIn("Could not read", self.choice().warning)
        with self.assertRaises(ValueError):
            save_provider_choices(self.data, {"ngx": str(self.dll)})
        self.assertEqual(self.shared.read_bytes(), b"incomplete JSON")

        self.shared.unlink()
        save_provider_choices(self.data, {"ngx": ""})
        previous = self.shared.read_bytes()
        with patch("provider_paths.os.replace", side_effect=PermissionError("write disabled")):
            with self.assertRaises(PermissionError):
                save_provider_choices(self.data, {"ngx": str(self.dll)})
        self.assertEqual(self.shared.read_bytes(), previous)
        self.assertEqual(list(self.data.glob(".provider-paths-*")), [])
        save_provider_choices(self.data, {"ngx": str(self.dll)})
        self.assertEqual(self.choice().value, str(self.dll))

    def test_missing_explicit_edit_cannot_replace_a_working_selection(self):
        save_provider_choices(self.data, {"ngx": str(self.dll)})
        with self.assertRaisesRegex(ValueError, "Cannot save"):
            save_provider_choices(self.data, {"ngx": str(self.root / "missing.dll")})
        self.assertEqual(self.choice().value, str(self.dll))
        stored = self.shared.read_bytes()
        self.dll.unlink()
        self.assertIn("unavailable", self.choice().warning)
        self.assertEqual(self.shared.read_bytes(), stored)

    def test_linked_store_cannot_read_or_change_a_different_file(self):
        outside = self.root / "unrelated.json"
        outside.write_text('{"schema": 1, "paths": {}}\n', encoding="utf-8")
        original = outside.read_bytes()
        try:
            self.shared.symlink_to(outside)
        except OSError:
            self.skipTest("symlinks unavailable")
        self.assertIn("Could not read", self.choice().warning)
        with self.assertRaises(ValueError):
            save_provider_choices(self.data, {"ngx": str(self.dll)})
        self.assertEqual(outside.read_bytes(), original)
