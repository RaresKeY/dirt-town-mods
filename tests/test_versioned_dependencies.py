import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.test_loader import LOADER_DIR, make_synthetic_win64_dll

import core


class TestVersionedDependencies(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.game = self.root / "game"
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        self.game.mkdir()
        (self.kit / "runtime").mkdir(parents=True)
        (self.kit / "runtime/version.dll").write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        stock = self.game / "dirttown.exe"
        stock.write_bytes(b"synthetic exe")
        self.digest = core.sha256_file(stock)
        stock_profiles = patch.object(core, "KNOWN_STOCK_BUILDS", {self.digest: ("27184849", "unused")})
        stock_profiles.start()
        self.addCleanup(stock_profiles.stop)

    def _manifest(self, mod_id, **entries):
        folder = self.root / "packages" / mod_id
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "native.dll").write_bytes(make_synthetic_win64_dll(mod_id.encode("ascii")))
        manifest = {"schema": 2, "id": mod_id, "name": mod_id, "steam_app_id": "5275590",
                    "steam_build_id": "27184849", "stock_exe_sha256": self.digest,
                    "plugin": {"dll": "native.dll", "abi_version": 1}, **entries}
        path = folder / "mod.json"
        path.write_text(json.dumps(manifest), encoding="utf-8")
        return path

    def _mod(self, mod_id, **entries):
        return core.load_mod_manifest(self._manifest(mod_id, **entries).parent)

    def _apply(self, mods):
        return core.deploy_to_steam(self.game, mods, self.kit, self.data, LOADER_DIR,
                                    verify_depot=False, backup_saves=False)

    def test_minimum_blocks_apply_recovery_and_checkbox_without_enabling_incompatible_provider(self):
        old = self._mod("framework", version="0.8.9")
        child = self._mod("toolkit", requires=["framework"], requires_versions={"framework": "0.9.0"})
        user = self._mod("machine", requires=["toolkit"])
        active = [old, child, user]

        with self.assertRaisesRegex(ValueError, r"framework >= 0\.9\.0 \(found 0\.8\.9\)"):
            self._apply(active)
        self.assertEqual({path.name for path in self.game.iterdir()}, {"dirttown.exe"})
        checked, notes = core.reconcile_mod_selection(active, {"machine"}, "machine", True)
        self.assertFalse(checked)
        self.assertIn("framework >= 0.9.0 (found 0.8.9)", notes[0])
        self.assertEqual(core.reconcile_mod_selection(active, {mod.id for mod in active})[0], {"framework"})

        compatibility = {row.mod_id: row for row in core.mod_build_compatibility(active, self.digest, "27184849", None)}
        self.assertIn("found 0.8.9", compatibility[child.id].detail)
        self.assertTrue(compatibility[child.id].excluded)
        self.assertTrue(compatibility[user.id].excluded)

        exact = self._mod("framework", version="0.9.0")
        core.check_mod_requirements([exact, child, user])
        newer = self._mod("framework", version="0.10.0")
        ready, _ = core.reconcile_mod_selection([newer, child, user], {"machine"}, "machine", True)
        self.assertEqual(ready, {"machine", "toolkit", "framework"})
        self.assertEqual(set(self._apply([newer, child, user])["enabled_mods"]), ready)

    def test_unknown_legacy_version_only_blocks_a_constrained_dependency(self):
        old = self._mod("framework")
        same_id = self._mod("native-addon", requires=["framework"])
        newer = self._mod("new-addon", requires=["framework"], requires_versions={"framework": "0.0.0"})
        self.assertEqual(old.version, "0.0.0")
        self.assertIsNone(old.declared_version)
        core.check_mod_requirements([old, same_id])
        with self.assertRaisesRegex(ValueError, "installed version is unknown"):
            core.check_mod_requirements([old, newer])

    def test_invalid_floors_are_rejected_at_manifest_import(self):
        for floors in (None, [], {"missing": "1.0.0"}, {"framework": "01.0.0"},
                       {"framework": "1.0"}, {"framework": "1.0.0-rc1"}, {"framework": "65536.0.0"}):
            with self.subTest(floors=floors), self.assertRaises(ValueError):
                self._mod("native-addon", requires=["framework"], requires_versions=floors)
        path = self._manifest("native-addon", requires=["framework"], requires_versions={"framework": "1.0.0"})
        raw = path.read_text(encoding="utf-8").replace('"framework": "1.0.0"',
                                                       '"framework": "1.0.0", "framework": "0.0.1"')
        path.write_text(raw, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Duplicate fields"):
            core.load_mod_manifest(path.parent)
        path = self._manifest("native-addon", schema=2.0, requires=["framework"], requires_versions={"framework": "1.0.0"})
        with self.assertRaisesRegex(ValueError, "schema 2"):
            core.load_mod_manifest(path.parent)

    def test_native_versioned_dependency_list_fits_the_host_buffer(self):
        requirements = [f"dep-{index:02d}-" + "a" * 41 for index in range(20)] + ["x"]
        floors = {"x": "1.0.0"}
        self.assertEqual(self._mod("addon", requires=requirements, requires_versions=floors).requires_versions,
                         (("x", "1.0.0"),))
        with self.assertRaisesRegex(ValueError, "1023-byte host limit"):
            self._mod("addon", requires=[*requirements, "y"], requires_versions=floors)

    def test_status_uses_installed_version_for_saved_ingame_choices(self):
        framework = self._mod("framework", version="1.0.0")
        addon = self._mod("native-addon", requires=["framework"], requires_versions={"framework": "1.0.0"})
        self._apply([framework, addon])
        base = self.game / core.CONFIG_FILENAME
        override = self.game / core.INGAME_CONFIG_FILENAME
        override.write_text(f'{core.INGAME_HEADER}{core.sha256_file(base)}\n[enabled]\n'
                            '"native-addon" = true\n"framework" = true\n', encoding="utf-8")
        self.assertIn(addon.id, core.inspect_game(self.game, self.kit, LOADER_DIR, data_dir=self.data).active_mods)

        installed = self.game / "mods/framework/mod.json"
        raw = json.loads(installed.read_text(encoding="utf-8"))
        raw["version"] = "0.9.0"
        installed.write_text(json.dumps(raw), encoding="utf-8")
        self.assertEqual(core.inspect_game(self.game, self.kit, LOADER_DIR, data_dir=self.data).active_mods,
                         (framework.id,))

    def test_service_floor_requires_the_named_provider_advertisement(self):
        consumer = self._mod("consumer", requires=["framework"],
                             requires_versions={"framework": "1.0.0"},
                             requires_services={"framework": {"dt.fixture": 2}})
        alternate = self._mod("alternate", version="9.0.0", provides_services={"dt.fixture": 9})
        provider = self._mod("framework", version="1.0.0", provides_services={"dt.fixture": 1})
        mods = [provider, alternate, consumer]

        with self.assertRaisesRegex(ValueError, r"framework service dt\.fixture >= 2 \(advertises 1\)"):
            self._apply(mods)
        self.assertEqual({path.name for path in self.game.iterdir()}, {"dirttown.exe"})
        selected, notes = core.reconcile_mod_selection(mods, {"alternate"}, "consumer", True)
        self.assertEqual(selected, {"alternate"})
        self.assertIn("framework service dt.fixture >= 2", notes[0])
        compatibility = core.mod_build_compatibility(mods, self.digest, "27184849", None)
        self.assertTrue(compatibility[-1].excluded)
        self.assertIn("advertises 1", compatibility[-1].detail)

        legacy = self._mod("framework", version="9.0.0")
        self.assertIn("no service version advertised", core.mod_requirement_label(consumer, "framework", legacy))
        supported = self._mod("framework", version="1.0.0", provides_services={"dt.fixture": 2})
        ready, _ = core.reconcile_mod_selection([supported, consumer], set(), "consumer", True)
        self.assertEqual(ready, {"framework", "consumer"})
        self.assertEqual(set(self._apply([supported, consumer])["enabled_mods"]), ready)

    def test_versioned_service_manifest_rejects_invalid_maps(self):
        cases = (
            {"provides_services": None}, {"provides_services": {"Dt.Fixture": 1}},
            {"provides_services": {"dt.fixture": True}}, {"provides_services": {"dt.fixture": 0}},
            {"provides_services": {"dt.fixture": 1 << 32}},
            {"requires_services": {"not-required": {"dt.fixture": 2}}},
            {"requires_services": {"framework": {}}},
            {"requires_services": {"framework": {"dt.fixture": 2}, "other": {"dt.fixture": 1}}},
            {"requires_services": {"framework": {f"dt.s{n}": 2 for n in range(16)}, "other": {"dt.extra": 1}}},
        )
        for entries in cases:
            with self.subTest(entries=entries), self.assertRaises(ValueError):
                self._mod("consumer", requires=["framework", "other"], **entries)

        parsed = self._mod("framework", provides_services={"a" * 63: 0xFFFFFFFF})
        self.assertEqual(parsed.provides_services, (("a" * 63, 0xFFFFFFFF),))

    def test_status_uses_installed_service_advertisements_for_saved_choices(self):
        provider = self._mod("framework", provides_services={"dt.fixture": 2})
        consumer = self._mod("consumer", requires=["framework"], requires_services={"framework": {"dt.fixture": 2}})
        self._apply([provider, consumer])
        base = self.game / core.CONFIG_FILENAME
        override = self.game / core.INGAME_CONFIG_FILENAME
        override.write_text(f'{core.INGAME_HEADER}{core.sha256_file(base)}\n[enabled]\n'
                            '"consumer" = true\n"framework" = true\n', encoding="utf-8")
        before = core.inspect_game(self.game, self.kit, LOADER_DIR, data_dir=self.data)
        self.assertIn(consumer.id, before.active_mods)

        installed = self.game / "mods/framework/mod.json"
        manifest = json.loads(installed.read_text(encoding="utf-8"))
        manifest["provides_services"]["dt.fixture"] = 1
        installed.write_text(json.dumps(manifest), encoding="utf-8")
        after = core.inspect_game(self.game, self.kit, LOADER_DIR, data_dir=self.data)
        self.assertEqual(after.active_mods, (provider.id,))
