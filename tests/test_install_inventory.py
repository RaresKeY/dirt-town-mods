"""Read-only integration tests for installed mod ownership."""

from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


LOADER_DIR = Path(__file__).resolve().parents[1] / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core
from install_inventory import inspect_install_inventory
from tests.test_loader import make_synthetic_plugin_zip, make_synthetic_win64_dll
from verify import sha256_file


def _write(root: Path, name: str, content: bytes = b"fixture") -> Path:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    return path


def _fingerprint(path: Path, head: list) -> list:
    info = path.stat()
    return [*head, info.st_size, info.st_mtime_ns, info.st_ino, "source"]


class TestInstallInventory(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.game = self.root / "steamapps/common/Dirt Town"
        self.profile = self.root / "account-123456"
        self.profile.mkdir()
        _write(self.game, "dirttown.exe")

    def _receipt(self, **fields) -> Path:
        state = {"schema": 3, "installer": "dirt-town-native-mod-loader", **fields}
        return _write(self.game, core.STATE_FILENAME, json.dumps(state).encode("utf-8"))

    def _scan(self, profile=None, *, verify_dlls=False):
        return inspect_install_inventory(
            self.game, self.profile if profile is None else profile, LOADER_DIR, verify_dlls=verify_dlls,
        )

    def test_apply_receipt_round_trip_reports_native_payload_and_external_file(self):
        data = self.root / "loader-data"
        kit = self.root / "kit"
        _write(kit, "runtime/version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        _write(self.game, "mods/manual/manual.toml")
        archive = self.root / "mod.zip"
        stock = sha256_file(self.game / "dirttown.exe")
        make_synthetic_plugin_zip(archive, "test-mod", "Test", "test.dll", stock)
        package = core.import_mod_zip(archive, data)
        with patch.object(core, "KNOWN_STOCK_BUILDS", {stock: ("27140130", "stock-files-27140130.sha256")}):
            core.deploy_to_steam(
                self.game, [package], kit, data, LOADER_DIR, verify_depot=False,
                profile_dir=self.profile, backup_saves=False,
            )
        rows = {file.path: (file.owner, file.status) for file in self._scan().files}
        self.assertEqual(rows["mods/test-mod/test.dll"], ("loader_receipt", "stat_matches"))
        self.assertEqual(rows["mods/test-mod/mod.json"], ("loader_receipt", "stat_matches"))
        self.assertEqual(rows["mods/manual/manual.toml"], ("unrecorded", "present"))

        dll = self.game / "mods/test-mod/test.dll"
        expected = sha256_file(dll)
        before = dll.stat()
        original = dll.read_bytes()
        changed = original[:-1] + bytes((original[-1] ^ 1,))
        dll.write_bytes(changed)
        os.utime(dll, ns=(before.st_atime_ns, before.st_mtime_ns))

        verification = self._scan(verify_dlls=True)
        stats = {file.path: file.status for file in verification.files}
        self.assertEqual(stats["mods/test-mod/test.dll"], "stat_matches")
        hashes = {item.path: item for item in verification.dlls}
        row = hashes["mods/test-mod/test.dll"]
        self.assertEqual((row.expected_sha256, row.actual_sha256, row.status), (expected, sha256_file(dll), "mismatch"))
        self.assertEqual(hashes["version.dll"].status, "match")
        self.assertEqual(dll.read_bytes(), changed)

    def test_v3_attributes_only_recorded_leaves_in_the_recorded_root(self):
        dll = _write(self.game, "dt_mods/same/mod.dll")
        shader = _write(self.game, "dt_mods/same/shaders/a.dxil")
        gone = _write(self.game, "dt_mods/same/old.json")
        provider = _write(self.game, "graphics_provider.dll")
        _write(self.game, "mods/same/mod.dll")
        _write(self.game, "dt_mods/same/extra.txt")
        _write(self.game, "mods/manual/mod.json", b"{}")
        _write(self.game, "steam_api64.dll")
        _write(self.game, "winmm.dll")
        _write(self.game, "other-manager.exe")
        receipt = self._receipt(
            native_mods_dir="dt_mods",
            managed_native_mods=["same"],
            managed_providers=["graphics_provider.dll"],
            provider_fingerprints={"graphics_provider.dll": _fingerprint(provider, [0] * 5)[:-1]},
            deployed_fingerprints={
                "dt_mods/same/mod.dll": _fingerprint(dll, [0] * 3),
                "dt_mods/same/shaders/a.dxil": _fingerprint(shader, [0] * 8)[:-1],
                "dt_mods/same/old.json": _fingerprint(gone, [0] * 3),
                "mods/same/mod.dll": _fingerprint(dll, [0] * 3),
                "../outside.dll": _fingerprint(dll, [0] * 3),
            },
        )
        saved_receipt = receipt.read_bytes()
        dll.write_bytes(b"edited after Apply")
        gone.unlink()
        report = self._scan()
        rows = {file.path: (file.owner, file.status) for file in report.files if file.location == "game"}
        self.assertEqual(rows["dt_mods/same/mod.dll"], ("loader_receipt", "stat_changed"))
        self.assertEqual(rows["dt_mods/same/shaders/a.dxil"], ("loader_receipt", "stat_matches"))
        self.assertEqual(rows["dt_mods/same/old.json"], ("loader_receipt", "missing"))
        self.assertEqual(rows["graphics_provider.dll"], ("loader_receipt", "stat_matches"))
        for path in ("mods/same/mod.dll", "mods/manual/mod.json", "dt_mods/same/extra.txt", "winmm.dll", "other-manager.exe"):
            self.assertEqual(rows[path], ("unrecorded", "present"))
        self.assertNotIn("steam_api64.dll", rows)
        self.assertNotIn("../outside.dll", rows)
        self.assertEqual(receipt.read_bytes(), saved_receipt)
        self.assertEqual(dll.read_bytes(), b"edited after Apply")

    def test_dll_hashes_depend_on_exact_owned_paths(self):
        host = _write(self.game, "version.dll", b"host")
        provider = _write(self.game, "provider.dll", b"provider")
        proxy = _write(self.game, "dt_chainload_adapter.dll", b"chainload")
        winmm = _write(self.game, "winmm.dll", b"proxy")
        winmm_helper = _write(self.game, "mod_tools/winmm-helper.dll", b"winmm helper")
        adapter_helper = _write(self.game, "mods/adapter/helper.dll", b"adapter helper")
        manual = _write(self.game, "manual.dll", b"manual")
        invalid_owner = _write(self.game, "mods/adapter/unowned.dll", b"unowned")
        missing = "mod_tools/missing.dll"
        receipt = self._receipt(
            host_dll=host.name, host_sha256=sha256_file(host),
            enabled_mods=["adapter"],
            managed_providers=[provider.name],
            provider_fingerprints={
                provider.name: _fingerprint(provider, ["source", 1, 2, 3, sha256_file(provider)])[:-1],
                manual.name: _fingerprint(manual, ["source", 1, 2, 3, sha256_file(manual)])[:-1],
            },
            managed_proxy_version_dlls=[proxy.name],
            proxy_version_alias_sha256={proxy.name: sha256_file(proxy), manual.name: sha256_file(manual)},
            managed_winmm_files=[winmm.name, winmm_helper.relative_to(self.game).as_posix(), missing],
            winmm_sha256=sha256_file(winmm),
            winmm_companion_sha256={
                winmm_helper.relative_to(self.game).as_posix(): sha256_file(winmm_helper),
                missing: "c" * 64,
            },
            managed_chainload_companions={
                adapter_helper.relative_to(self.game).as_posix(): {"owner": "adapter", "sha256": sha256_file(adapter_helper)},
                invalid_owner.relative_to(self.game).as_posix(): {"owner": "other", "sha256": sha256_file(invalid_owner)},
            },
            managed_native_mods=["adapter"],
            native_plugin_sha256={invalid_owner.relative_to(self.game).as_posix(): sha256_file(invalid_owner)},
        )
        before = receipt.read_bytes()
        rows = {row.path: row for row in self._scan(verify_dlls=True).dlls}
        for file in (host, provider, proxy, winmm, winmm_helper, adapter_helper):
            with self.subTest(path=file.name):
                row = rows[file.relative_to(self.game).as_posix()]
                digest = sha256_file(file)
                self.assertEqual((row.actual_sha256, row.expected_sha256, row.status), (digest, digest, "match"))
        for file in (manual, invalid_owner):
            row = rows[file.relative_to(self.game).as_posix()]
            self.assertEqual((row.actual_sha256, row.expected_sha256, row.status), (sha256_file(file), None, "no_recorded_hash"))
        self.assertEqual((rows[missing].actual_sha256, rows[missing].expected_sha256, rows[missing].status),
                         (None, "c" * 64, "missing"))
        self.assertEqual(receipt.read_bytes(), before)

    def test_dll_verification_skips_links_and_candidate_swaps(self):
        outside = _write(self.root, "outside/foreign.dll", b"outside game")
        swap = _write(self.game, "swap.dll", b"original")
        replacement = _write(self.root, "incoming", b"replacement")
        direct_link = self.game / "loose.dll"
        linked_dir = self.game / "mods" / "linked"
        linked_dir.parent.mkdir()
        try:
            direct_link.symlink_to(outside)
            linked_dir.symlink_to(outside.parent, target_is_directory=True)
        except OSError:
            self.skipTest("File and directory links require permission")
        nested = "mods/linked/foreign.dll"
        self._receipt(managed_winmm_files=[nested], winmm_companion_sha256={nested: "a" * 64})
        original_open = os.open
        opened = []

        def replace_on_open(path, flags, *args, **kwargs):
            candidate = Path(path)
            opened.append(candidate)
            if candidate == swap:
                replacement.replace(swap)
            return original_open(path, flags, *args, **kwargs)

        with patch("install_inventory.os.open", side_effect=replace_on_open):
            rows = {row.path: row for row in self._scan(verify_dlls=True).dlls}
        self.assertEqual((rows[swap.name].status, rows[swap.name].actual_sha256), ("unreadable", None))
        for path in (direct_link.name, nested):
            self.assertEqual((rows[path].status, rows[path].actual_sha256), ("linked", None))
            self.assertNotIn(self.game / path, opened)
        self.assertNotIn(outside, opened)

    def test_cli_verify_dlls_is_opt_in_and_game_only(self):
        manual = _write(self.game, "manual.DLL", b"manual DLL")
        _write(self.game, "steam_api64.dll", b"stock DLL")
        _write(self.profile, "mods/profile/official.dll")
        _write(self.root, "steamapps/workshop/content/5275590/101/workshop.dll")
        self._receipt(schema=2, managed_mods=["legacy"])
        legacy = _write(self.game, "mods/legacy/legacy.dll")
        command = [
            sys.executable, str(LOADER_DIR / "main.py"), "--data", str(self.root / "data"), "installed-mods",
            "--game", str(self.game), "--profile-dir", str(self.profile),
        ]

        def run(*args):
            return subprocess.run([*command, *args], capture_output=True, text=True, check=True).stdout

        default = json.loads(run("--json"))
        self.assertNotIn("dlls", default)
        verified = json.loads(run("--json", "--verify-dlls"))
        rows = {row["path"]: row for row in verified.pop("dlls")}
        self.assertEqual(default, verified)
        self.assertEqual(set(rows), {manual.name, "mods/legacy/legacy.dll"})
        self.assertEqual(rows["mods/legacy/legacy.dll"], {
            "location": "game", "path": "mods/legacy/legacy.dll", "actual_sha256": sha256_file(legacy),
            "expected_sha256": None, "status": "no_recorded_hash",
        })
        text = run("--verify-dlls")
        self.assertTrue(text.startswith(run()))
        self.assertIn("Game DLL verification", text)
        self.assertIn(f"actual={sha256_file(manual)}", text)
        self.assertFalse((self.root / "data").exists())

    def test_legacy_and_malformed_receipts_do_not_assign_files_by_folder(self):
        _write(self.game, "mods/example/plugin.dll")
        _write(self.game, "version.dll")
        self._receipt(schema=2, managed_mods=["example", "..", "mods/elsewhere"], host_dll="version.dll")
        report = self._scan()
        self.assertEqual([(folder.location, folder.path) for folder in report.recorded_folders],
                         [("game", "mods/example")])
        rows = {file.path: file.owner for file in report.files}
        self.assertEqual(rows["mods/example/plugin.dll"], "unrecorded")
        self.assertEqual(rows["version.dll"], "loader_receipt")

        (self.game / core.STATE_FILENAME).write_bytes(b"broken")
        report = self._scan()
        self.assertTrue(report.warnings)
        self.assertEqual(report.recorded_folders, [])
        self.assertTrue(all(file.owner == "unrecorded" for file in report.files))

    def test_workshop_and_profile_paths_keep_their_own_evidence(self):
        workshop = self.root / "steamapps/workshop"
        _write(workshop, "appworkshop_5275590.acf", b'''
            "AppWorkshop" { "appid" "5275590" "WorkshopItemsInstalled" {
                "101" { "manifest" "1" } "102" { "manifest" "2" } "103" { "manifest" "3" }
            } }
        ''')
        _write(workshop, "content/5275590/101/site.toml")
        (workshop / "content/5275590/103").mkdir()
        _write(workshop, "content/5275590/104/old.toml")
        active = _write(self.profile, "mods/official/mod.toml")
        _write(self.profile, "sites/copied/site.toml")
        _write(self.profile, "saves/never-enumerate.save")
        other = self.root / "alternate"
        _write(other, "mods/official/mod.toml")
        self._receipt(
            profile_dir=str(self.profile),
            managed_official_mods=["official"],
            deployed_fingerprints={f"profile:{self.profile}/mods/official/mod.toml": _fingerprint(active, [0] * 3)},
        )
        report = self._scan()
        self.assertEqual({item.item_id: item.status for item in report.workshop_items}, {
            "101": "installed", "102": "missing_cache", "103": "no_regular_payload", "104": "unconfirmed",
        })
        files = {(file.location, file.path): file for file in report.files}
        confirmed = files["workshop", "101/site.toml"]
        self.assertEqual((confirmed.owner, confirmed.status), ("unknown", "steam_recorded_cache"))
        orphan = files["workshop", "104/old.toml"]
        self.assertEqual((orphan.owner, orphan.status), ("unknown", "present"))
        owners = {key: file.owner for key, file in files.items()}
        self.assertEqual(owners["profile", "mods/official/mod.toml"], "loader_receipt")
        self.assertEqual(owners["profile", "sites/copied/site.toml"], "unrecorded")
        self.assertNotIn(("profile", "saves/never-enumerate.save"), owners)
        self.assertEqual(next(file.owner for file in self._scan(other).files if file.location == "profile"),
                         "unrecorded")

        data = self.root / "loader-data"
        result = subprocess.run(
            [sys.executable, str(LOADER_DIR / "main.py"), "--data", str(data), "installed-mods",
             "--game", str(self.game), "--profile-dir", str(self.profile), "--json"],
            capture_output=True, text=True, check=True,
        )
        payload = json.loads(result.stdout)
        self.assertEqual(len(payload["workshop_items"]), 4)
        self.assertNotIn("storage", payload)
        self.assertNotIn("account-123456", result.stdout)
        self.assertFalse(data.exists())

    def test_storage_lists_distinct_runtime_state_and_keeps_it_untouched(self):
        data = self.root / "loader-data"
        kit = self.root / "kit"
        settings = self.root / "Roaming Dir/Dirt Town"
        profile = settings / "76561190000000001"
        _write(kit, "mods/bundled/mod.json")
        _write(data, "mods/imported/mod.json")
        _write(data, "mod-revisions/a/readme.txt")
        _write(data, "archived-mods/older/mod.json")
        _write(data, "profiles.json")
        files = {
            "mod_settings_in_game": _write(self.game, "settings.qh400.toml", b"legacy settings"),
            "mod_settings_in_roaming": _write(settings, "settings.qh400.toml", b"runtime settings"),
            "active_save": _write(profile, "saves/private-save-name.save"),
            "cloud_marker": _write(profile, "saves/steam_autocloud.vdf"),
            "bindings": _write(profile, "player/bindings.toml"),
            "game_backup": _write(profile, "backup/old.save"),
            "save_set": _write(profile, "dt_save_backups/save-sets/state.json"),
            "vf_primary": _write(settings, "dt_vf_00123456.vfsave"),
            "vf_recovery": _write(settings, "dt_vf_00123456.vfsave.bak"),
            "qh_primary": _write(settings, "dt_qh400_00123456.qhsave"),
            "qh_recovery": _write(settings, "dt_qh400_00123456.qhsave.bak"),
            "profile_sidecar": _write(profile, "dt_vf_00000050.vfsave"),
        }
        _write(profile, "saves/private-save-name.save.bak")
        local_game_data = self.game / "out" / "home" / "local"
        local_game_data.mkdir(parents=True)
        other = _write(self.root / "Other Prefix/Dirt Town", "settings.vehicle_framework.toml")
        before = {path: (path.read_bytes(), path.stat().st_mtime_ns) for path in files.values()}

        result = subprocess.run(
            [sys.executable, str(LOADER_DIR / "main.py"), "--kit", str(kit), "--data", str(data),
             "installed-mods", "--game", str(self.game), "--profile-dir", str(profile), "--storage", "--json"],
            capture_output=True, text=True, check=True,
        )
        rows = {Path(row["path"]): (row["location"], row["role"], row["status"])
                for row in json.loads(result.stdout)["storage"]}
        self.assertEqual(rows[files["mod_settings_in_game"]], ("game", "runtime_settings", "file"))
        self.assertEqual(rows[local_game_data], ("game", "local_game_data", "directory"))
        self.assertEqual(rows[files["mod_settings_in_roaming"]], ("settings", "runtime_settings", "file"))
        self.assertEqual(rows[profile / "saves"], ("profile", "active_saves", "directory"))
        self.assertEqual(rows[files["cloud_marker"]], ("profile", "steam_cloud_marker", "file"))
        self.assertEqual(rows[profile / "backup"], ("profile", "game_save_backups", "directory"))
        self.assertEqual(rows[files["save_set"].parent], ("profile", "saved_modes", "directory"))
        for name in ("vf_primary", "qh_primary"):
            self.assertEqual(rows[files[name]], ("settings", "vehicle_sidecar", "file"))
        for name in ("vf_recovery", "qh_recovery"):
            self.assertEqual(rows[files[name]], ("settings", "vehicle_sidecar_backup", "file"))
        self.assertEqual(rows[files["profile_sidecar"]], ("profile", "vehicle_sidecar", "file"))
        self.assertEqual(rows[data / "mod-revisions"], ("loader", "retained_revisions", "directory"))
        self.assertEqual(rows[data / "deployment-journals"], ("loader", "deployment_journals", "missing"))
        self.assertEqual(rows[data / "archived-mods"], ("loader", "archived_mods", "directory"))
        self.assertEqual(rows[kit / "mods"], ("kit", "bundled_mods", "directory"))
        self.assertNotIn(other, rows)
        self.assertNotIn("private-save-name", result.stdout)
        self.assertEqual({path: (path.read_bytes(), path.stat().st_mtime_ns) for path in files.values()}, before)

    def test_storage_reports_links_and_keeps_absent_loader_data_absent(self):
        outside = _write(self.root, "elsewhere/save-sets/secret.save")
        try:
            (self.profile / "dt_save_backups").symlink_to(outside.parent.parent, target_is_directory=True)
        except OSError:
            self.skipTest("Directory links require permission")
        data = self.root / "missing-data"
        report = inspect_install_inventory(
            self.game, self.profile, LOADER_DIR, storage_roots=(self.root / "kit", data),
        )
        paths = {Path(row.path): row.status for row in report.storage}
        self.assertEqual(paths[self.profile / "dt_save_backups"], "linked")
        self.assertEqual(paths[self.profile / "dt_save_backups/save-sets"], "linked")
        self.assertEqual(paths[data / "mod-revisions"], "missing")
        self.assertNotIn(outside, paths)
        self.assertFalse(data.exists())

    def test_inventory_never_follows_discovered_links(self):
        outside = _write(self.root, "outside/private.txt")
        (self.game / "mods").mkdir()
        link = self.game / "mods/alias"
        try:
            link.symlink_to(outside.parent, target_is_directory=True)
        except OSError:
            self.skipTest("Directory links require permission")
        self._receipt(
            managed_native_mods=["alias"],
            deployed_fingerprints={"mods/alias/private.txt": _fingerprint(outside, [0] * 3)},
        )
        rows = {file.path: (file.owner, file.status) for file in self._scan().files}
        self.assertEqual(rows["mods/alias"], ("unknown", "linked"))
        self.assertEqual(rows["mods/alias/private.txt"], ("unknown", "linked"))
