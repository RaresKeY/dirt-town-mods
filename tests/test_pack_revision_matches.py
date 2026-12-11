"""Offline tests for matching a pack's content to retained package revisions."""

from pathlib import Path
import json
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_packs import LOADER_DIR, _create_native_plugin_dir, core, packs

import revisions


class TestPackRevisionMatches(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.kit = self.root / "kit"
        self.data = self.root / "data"
        self.author = self.root / "author"
        old = _create_native_plugin_dir(
            self.author, "example", version="1.0.0", requires=["required"],
        )
        self.old_config = b"[original]\nvalue = 1\n"
        (old / "settings.ini").write_bytes(self.old_config)
        self.old = core.load_mod_manifest(old)
        self.revision = revisions.retain_revision(self.data, self.old)
        self.active = _create_native_plugin_dir(
            self.data / "mods", "example", version="2.0.0", requires=["unavailable"],
        )
        self.active_config = b"[active]\nvalue = 2\n"
        (self.active / "settings.ini").write_bytes(self.active_config)
        self.required = core.load_mod_manifest(_create_native_plugin_dir(
            self.author, "required", multiplayer="client_only",
        ))

    def _preset(self):
        source = self.root / "example.dtpreset.json"
        packs.export_preset_json(source, "Example", [self.old, self.required], ["example", "required"])
        return source

    def _bundled_pack(self):
        source = self.root / "example.dtpack.zip"
        packs.export_pack_zip(source, "Example", [self.old, self.required], ["example", "required"])
        return source

    def _assert_pin(self):
        profile = core.load_profiles(self.data)["Example"]
        self.assertEqual(profile["revision_pins"], {"example": {"default": self.revision, "builds": {}}})
        chosen, _ = core.resolve_profile_revisions(
            core.discover_mods(self.kit, self.data), profile, self.data, None, LOADER_DIR,
        )
        chosen_example = next(mod for mod in chosen if mod.id == "example")
        self.assertEqual(chosen_example.version, self.old.version)
        self.assertEqual(chosen_example.revision_sha256, self.revision)
        self.assertEqual((chosen_example.root_dir / "settings.ini").read_bytes(), self.old_config)
        self.assertEqual((self.active / "settings.ini").read_bytes(), self.active_config)

    def test_preset_and_share_code_resolve_exact_retained_bytes_without_editing_them(self):
        _create_native_plugin_dir(self.data / "mods", "required", multiplayer="client_only")
        source = self._preset()
        manifest = json.loads(source.read_text(encoding="utf-8"))
        config = "[import]\nvalue = 3\n"
        manifest["configs"] = [{
            "mod_id": "example", "target": "mod", "relpath": "settings.ini",
            "sha256": packs.sha256_bytes(config.encode("utf-8")), "text": config,
        }]
        source.write_text(json.dumps(manifest), encoding="utf-8")

        for pack in (source, packs.encode_share_code(manifest)):
            with self.subTest(pack_type=type(pack).__name__):
                inspection = packs.inspect_pack(pack, self.kit, self.data)
                match = next(mi for mi in inspection.mods if mi.entry.id == "example")
                self.assertEqual((match.status, match.local_version, match.local_revision_sha256),
                                 ("exact_match", "1.0.0", self.revision))
                self.assertEqual(match.local_sha256, packs.compute_mod_content_sha256(self.old.root_dir))
                result = packs.apply_pack_import(
                    pack, self.kit, self.data, overwrite_profile=True, import_configs=True,
                )
                self.assertEqual(set(result.enabled_ids), {"example", "required"})
                self.assertIn("example", result.exact_match_ids)
                self.assertEqual(result.configs_written, ())
                self.assertTrue(any("Skipped mod config" in warning and "retained revision" in warning
                                    for warning in result.warnings))
                self._assert_pin()

    def test_bundled_coop_import_uses_the_retained_package_dependency_before_extracting(self):
        source = self._bundled_pack()
        with ZipFile(source) as pack:
            members = {name: pack.read(name) for name in pack.namelist() if name != "SHA256SUMS"}
        manifest = json.loads(members[packs.PACK_MANIFEST_FILENAME])
        next(entry for entry in manifest["mods"] if entry["id"] == "example")["requires"] = []
        members[packs.PACK_MANIFEST_FILENAME] = json.dumps(manifest).encode("utf-8")
        with ZipFile(source, "w") as pack:
            for name, payload in members.items():
                pack.writestr(name, payload)
            pack.writestr("SHA256SUMS", "".join(
                f"{packs.sha256_bytes(payload)}  {name}\n" for name, payload in members.items()
            ))

        result = packs.apply_pack_import(source, self.kit, self.data, include_client_only=False, overwrite_existing=True)
        self.assertEqual(set(result.enabled_ids), {"example", "required"})
        self.assertEqual(tuple(mod.id for mod in result.imported_mods), ("required",))
        self.assertEqual(core.load_mod_manifest(self.active).version, "2.0.0")
        self._assert_pin()

    def test_retained_match_can_be_pinned_without_an_active_copy(self):
        _create_native_plugin_dir(self.data / "mods", "required", multiplayer="client_only")
        removed = self.root / "removed"
        self.active.rename(removed)
        source = self._preset()
        inspection = packs.inspect_pack(source, self.kit, self.data)
        self.assertFalse(inspection.missing_mods)
        result = packs.apply_pack_import(source, self.kit, self.data, allow_partial=False)
        profile = core.load_profiles(self.data)["Example"]
        self.assertEqual(set(result.enabled_ids), {"example", "required"})
        self.assertEqual(profile["revision_pins"]["example"]["default"], self.revision)
        self.assertFalse(self.active.exists())
        self.assertEqual((removed / "settings.ini").read_bytes(), self.active_config)

    def test_disappearing_exact_match_does_not_substitute_or_import_other_payloads(self):
        source = self._bundled_pack()
        retained = revisions.load_revision(self.data, "example", self.revision)
        load_attempts = [retained, ValueError("Retained revision is missing")]
        with patch.object(revisions, "load_revision", side_effect=load_attempts):
            with self.assertRaisesRegex(ValueError, "Retained revision for mod 'example' .*disappeared"):
                packs.apply_pack_import(source, self.kit, self.data, overwrite_existing=True)
        self.assertEqual(core.load_profiles(self.data), {})
        self.assertFalse((self.data / "mods" / "required").exists())
        self.assertEqual(core.load_mod_manifest(self.active).version, "2.0.0")

    def test_multiple_retained_revisions_with_same_wire_digest_are_ambiguous(self):
        source = self._preset()
        media = self.old.root_dir / "media"
        media.mkdir()
        (media / "alternate.txt").write_text("Different metadata outside the wire digest.", encoding="utf-8")
        self.assertNotEqual(revisions.retain_revision(self.data, self.old), self.revision)

        inspection = packs.inspect_pack(source, self.kit, self.data)
        match = next(mi for mi in inspection.mods if mi.entry.id == "example")
        self.assertEqual(match.status, "version_mismatch")
        self.assertTrue(match.ambiguous_retained_match)
        self.assertEqual(match.local_revision_sha256, "")
        self.assertTrue(any("Multiple retained revisions" in warning for warning in inspection.warnings))

        result = packs.apply_pack_import(source, self.kit, self.data)
        self.assertIn("example", result.skipped_existing_ids)
        self.assertTrue(any("Multiple retained revisions" in warning for warning in result.warnings))
        self.assertNotIn("revision_pins", core.load_profiles(self.data)["Example"])

    def test_explicit_profile_overwrite_clears_a_pin_when_using_an_active_match(self):
        root = _create_native_plugin_dir(self.data / "mods", "other")
        other = core.load_mod_manifest(root)
        source = self.root / "other.dtpreset.json"
        packs.export_preset_json(source, "Example", [other], ["other"])
        core.save_profile(self.data, "Example", ["example"],
                          revision_pins={"example": {"default": self.revision, "builds": {}}})
        result = packs.apply_pack_import(source, self.kit, self.data, overwrite_profile=True)
        self.assertEqual(result.exact_match_ids, ("other",))
        profile = core.load_profiles(self.data)["Example"]
        self.assertEqual(profile["enabled_ids"], ["other"])
        self.assertNotIn("revision_pins", profile)
