"""Build drift must not silently change the deployment route or grant a native profile."""

from dataclasses import replace
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

from tests.test_loader import LOADER_DIR, core, make_synthetic_plugin_zip, make_synthetic_win64_dll, sha256_bytes
from tests.test_materials import _make_shader_pack_zip, dxilpatch


class BuildCapabilityTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.data = self.root / "library"
        self.archive = self.root / "plugin.zip"
        self.dll = make_synthetic_plugin_zip(self.archive, "example", "Example", "example.dll", core.STOCK_EXE_SHA256)
        with zipfile.ZipFile(self.archive) as archive:
            self.manifest = archive.read("mod.json")

    def write(self, entries):
        with zipfile.ZipFile(self.archive, "w") as archive:
            for key, value in entries.items():
                archive.writestr("Kit/mods/example/" + key, value)

    def test_case_aliases_verify_before_normalization_and_keep_native_route(self):
        for filename in ("Mod.json", "MOD.JSON", "mod.json"):
            sums = f"{sha256_bytes(self.manifest)}  {filename}\n{sha256_bytes(self.dll)}  example.dll\n"
            payload = {filename: self.manifest, "example.dll": self.dll, "sha256sums": sums}
            self.write(payload)
            mod = core.import_mod_zip(self.archive, self.data)
            self.assertTrue(mod.is_plugin)
            self.assertEqual((mod.root_dir / "mod.json").read_bytes(), self.manifest)
            self.assertEqual(core.read_checksums(mod.root_dir / "SHA256SUMS")["mod.json"], sha256_bytes(self.manifest))
            self.write({**payload, filename: self.manifest + b" "})
            with self.assertRaisesRegex(ValueError, "checksum mismatch"):
                core.import_mod_zip(self.archive, self.data)
        self.write({"Mod.json": self.manifest, "mod.json": self.manifest, "example.dll": self.dll})
        with self.assertRaisesRegex(ValueError, "Conflicting archive paths"):
            core.import_mod_zip(self.archive, self.data)

    def test_receipts_require_exact_names_and_reject_case_duplicates(self):
        digest = sha256_bytes(self.manifest)
        for sums in (f"{digest}  mod.json\n", f"{digest} Mod.json\n",
                     f"{digest}  Mod.json\n{digest}  mod.json\n"):
            with self.subTest(receipt=sums):
                self.write({"Mod.json": self.manifest, "example.dll": self.dll, "SHA256SUMS": sums})
                with self.assertRaisesRegex(ValueError, "checksum"):
                    core.import_mod_zip(self.archive, self.data)

    def test_preview_blocks_disappearing_dll_and_ambiguous_selection(self):
        mod = core.import_mod_zip(self.archive, self.data)
        args = core.STOCK_EXE_SHA256, core.BUILD_ID, "public"
        with self.assertRaisesRegex(ValueError, "Duplicate package"):
            core.mod_build_compatibility([mod, mod], *args)
        mod.plugin_dll.unlink()
        row, = core.mod_build_compatibility([mod], *args)
        self.assertTrue(row.excluded)
        self.assertIn("Reimport", row.detail)

    def test_conversion_cannot_replace_a_native_revision(self):
        mod = core.import_mod_zip(self.archive, self.data)
        self.write({"Mod.toml": 'schema = 2\nid = "example"\n[plugin]\ndll = "example.dll"\n', "example.dll": self.dll})
        with self.assertRaisesRegex(ValueError, "original ZIP"):
            core.import_mod_zip(self.archive, self.data, allow_chainload_override=True)
        self.assertEqual(core.load_mod_manifest(mod.root_dir).plugin_dll.read_bytes(), self.dll)
        self.write({"Mod.toml": 'format = 2\nid = "example-machine"\n'})
        self.assertEqual(core.import_mod_zip(self.archive, self.data).kind, "official")

    def test_invalid_build_fields_do_not_enable_unknown_executables(self):
        for key, value in [("allow_unknown_build", "false"), ("stock_exe_sha256", ""),
                           ("supported_exe_sha256", {}), ("supported_steam_builds", "27700264")]:
            with self.subTest(field=key):
                self.write({"mod.json": json.dumps({**json.loads(self.manifest), key: value}), "example.dll": self.dll})
                with self.assertRaisesRegex(ValueError, key):
                    core.import_mod_zip(self.archive, self.data)

    def test_unverified_shader_selection_checks_local_inputs_but_never_qualifies_a_dll(self):
        game, kit = self.root / "game", self.root / "kit"
        (game / "shaders").mkdir(parents=True)
        (kit / "runtime").mkdir(parents=True)
        (game / "dirttown.exe").write_bytes(b"new release")
        (kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(b"host"))
        source = b"DXBC" + bytes(range(255))
        target = source[:12] + b"xyz" + source[15:]
        shader = game / "shaders/terrain_fs.dxil"
        shader.write_bytes(source)
        native = core.import_mod_zip(self.archive, self.data)
        runtime_zip = self.root / "runtime.zip"
        make_synthetic_plugin_zip(runtime_zip, "material-runtime", "Runtime", "runtime.dll", sha256_bytes(b"new release"))
        runtime = core.import_mod_zip(runtime_zip, self.data)
        _make_shader_pack_zip(self.archive, "delta", "Delta", core.STOCK_EXE_SHA256,
                              {"terrain_fs": dxilpatch.build_dxil_patch(source, target)})
        pack = core.import_mod_zip(self.archive, self.data)
        hybrid = replace(native, shader_pack=pack.shader_pack)
        label, rows = core.inspect_mod_build_compatibility(game, [pack, runtime, hybrid], LOADER_DIR)
        self.assertEqual(rows[0].status, "Unverified build, checks passed")
        self.assertTrue(rows[2].excluded)
        self.assertIn("Partially compatible", core.format_mod_build_compatibility(label, rows))
        args = game, [runtime, pack], kit, self.data, LOADER_DIR
        state = core.deploy_to_steam(*args)
        self.assertTrue(state["survival_mode"])
        deployed = game / "mods/delta/shaders/terrain_fs.dxil"
        self.assertEqual(deployed.read_bytes(), target)
        shader.write_bytes(source + b"change")
        self.assertTrue(core.inspect_mod_build_compatibility(game, [pack, runtime], LOADER_DIR)[1][0].excluded)
        with self.assertRaisesRegex(ValueError, "No matching patch"):
            core.deploy_to_steam(*args)
        self.assertEqual(deployed.read_bytes(), target)
        core.uninstall_from_steam(game, self.data)
        self.assertFalse(deployed.exists())


class CompatibilityReportTests(unittest.TestCase):
    def test_mislabeled_stock_cannot_seed_a_comparison(self):
        from unittest.mock import patch
        from scripts import port_staging_build as port
        with patch.object(port.vpo, "PeImage") as image:
            image.return_value.sha256 = port.vpo.BUILD_SHAS["27700264"]
            for label in ("prev_build", "next_build"):
                with self.assertRaisesRegex(ValueError, "executable is build"):
                    port.run_port_analysis(Path("a"), Path("b"), **{label: "27535554"})

    def test_host_array_requires_every_slot_unchanged(self):
        from unittest.mock import Mock
        from scripts import port_staging_build as port
        result = Mock(prev_rva=1, next_rva=1, status=port.STATUS_UNCHANGED)
        for new, expected in [(1, port.STATUS_UNCHANGED), (2, port.STATUS_NEEDS_MANUAL),
                              (None, port.STATUS_NEEDS_MANUAL)]:
            result.next_rva = new
            table = port.port_host_table(None, {"calls": [1]}, [result])
            self.assertEqual(table["calls"]["status"], expected)

    def test_review_keeps_changed_sites_and_field_layouts_with_their_owner(self):
        from scripts import port_staging_build as port
        digest = port.vpo.BUILD_SHAS["27700264"]
        comparison = {
            "prev_build": "27700264", "prev_sha256": digest, "next_sha256": "0" * 64, "next_build": "incoming",
            "parse_errors": [], "ops": [
                {"mod": "core-optimizations", "file": "shader.cpp", "status": port.STATUS_UNCHANGED,
                 "prev_rva": "0x10", "next_rva": "0x10"},
                {"mod": "core-optimizations", "file": "solver.cpp", "status": port.STATUS_AUTO_MATCHED,
                 "prev_rva": "0x11", "next_rva": "0x12", "prev_disasm": "omit-me"},
            ],
            "struct_contracts": [{"profile_key": "kMpTerrain", "field": "field", "status": "SHIFTED"}],
            "shaders": port.analyze_shader_deltas({"base": "a"}, {"base": "a"}, {"materials": {"base", "absent"}}),
        }
        summary = port.compatibility_report(comparison)
        self.assertFalse(port.compatibility_report(comparison, [])["plugins"])
        self.assertTrue(any("shader" in a for a in summary["plugins"]["visual-overhaul"]["actions"]))
        self.assertIsNone(summary["target"])
        self.assertEqual(len(summary["plugins"]), len(port.vpo.AUDITED_MODS) + 1)
        self.assertNotIn("omit-me", json.dumps(summary))
        features = summary["plugins"]["core-optimizations"]["features"]
        self.assertEqual(features["shader.cpp"]["review"], [])
        self.assertEqual(features["solver.cpp"]["review"], ["0x11"])
        self.assertEqual(summary["plugins"]["multiplayer-optimizations"]["layouts"], {"kMpTerrain.field": "SHIFTED"})
        self.assertNotEqual(summary["plugins"]["materials"]["shaders"]["verdict"], "CARRY_FORWARD_ALL")
        comparison["struct_contracts"].append({"profile_key": "kMpTerrain", "field": "field", "status": "UNCHANGED"})
        readers = comparison["struct_contracts"]
        readers[0]["next_value"] = "0x10"
        for status, value, expected in (("UNCHANGED", "0x10", "NEEDS_MANUAL"),
                                        ("SHIFTED", "0x20", "NEEDS_MANUAL"),
                                        ("SHIFTED", "0x10", "SHIFTED")):
            readers[1].update(status=status, next_value=value)
            for _ in range(2):
                layouts = port.compatibility_report(comparison)["plugins"]["multiplayer-optimizations"]["layouts"]
                self.assertEqual(layouts["kMpTerrain.field"], expected)
                readers.reverse()
        comparison["prev_build"] = "mislabelled"
        self.assertTrue(port.compatibility_report(comparison, ["host"])["issues"])
        with self.assertRaises(ValueError):
            port.compatibility_report(comparison, ["invalid"])
