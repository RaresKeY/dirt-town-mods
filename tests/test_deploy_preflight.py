"""Check that destination conflicts stop Apply before changing an installation."""

from contextlib import redirect_stdout
from dataclasses import replace
from io import StringIO
import json
import os
from pathlib import Path, PurePosixPath
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import save_sets
from deployment_journal import pending_deployment
from verify import sha256_bytes, sha256_file


def _write(root: Path, path: str, data: bytes) -> Path:
    target = root / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    return target


def _image(root: Path) -> dict[str, tuple[bytes, int]]:
    return {
        path.relative_to(root).as_posix(): (path.read_bytes(), path.stat().st_mtime_ns)
        for path in root.rglob("*") if not path.is_symlink() and path.is_file()
    }


class TestDeployPreflight(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.profile = self.root / "profile"
        self.data = self.root / "data"
        self.kit = self.root / "kit"
        self.profile.mkdir()
        exe = _write(self.game, "dirttown.exe", b"stock executable fixture")
        self.stock_sha = sha256_file(exe)
        _write(self.kit, "runtime/version.dll", make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        stock_builds = {self.stock_sha: ("27290801", "stock-files-27290801.sha256")}
        self.stock = patch.object(core, "KNOWN_STOCK_BUILDS", stock_builds)
        self.stock.start()
        self.addCleanup(self.stock.stop)
        self.descriptors: dict[Path, tuple[str, dict[PurePosixPath, PurePosixPath]]] = {}
        read_manifest = core.read_chainload_companions

        def read_companions(root: Path):
            if root in self.descriptors:
                return self.descriptors[root]
            return read_manifest(root)

        reader = patch.object(core, "read_chainload_companions", side_effect=read_companions)
        reader.start()
        self.addCleanup(reader.stop)

    def _native(self, mod_id: str) -> core.ModPackage:
        archive = self.root / f"{mod_id}.zip"
        make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", self.stock_sha)
        return core.import_mod_zip(archive, self.data)

    def _package(self, name: str, entries: dict[str, str | bytes]) -> core.ModPackage:
        archive = self.root / f"{name}.zip"
        with ZipFile(archive, "w") as zipped:
            for path, text in entries.items():
                zipped.writestr(path, text)
        return core.import_mod_zip(archive, self.data)

    def _hybrid(self, name: str) -> core.ModPackage:
        package = self._package(name, {
            "mod.toml": f'name = "{name}"\n[[catalog]]\n',
            "official/shared/mod.toml": 'format = 2\nname = "Shared"\n',
            "official/shared/asset.txt": "selected",
        })
        self.assertEqual(package.kind, "community")
        self.assertEqual(package.deploy_meta["official_subdirs"], ["shared"])
        return package

    def _official(self, name: str) -> core.ModPackage:
        return self._package(name, {
            "mod.toml": f'format = 2\nid = "{name}"\nname = "{name}"\n',
            "asset.txt": name,
        })

    def _winmm(self, entries: dict[str, str]) -> core.ModPackage:
        return self._package("winmm-plugin", {
            "winmm.dll": make_synthetic_win64_dll(b"test WinMM proxy"),
            **entries,
        })

    def _version_proxy(self, name: str = "example-proxy", marker: bytes = b"version proxy") -> core.ModPackage:
        return self._package(name, {"version.dll": make_synthetic_win64_dll(marker)})

    def _adapter(self, name: str, destinations: dict[str, bytes]) -> core.ModPackage:
        entries = {"version.dll": make_synthetic_win64_dll(b"test chainload adapter")}
        mapping = {}
        for index, (destination, data) in enumerate(destinations.items()):
            source = f"payload/{index}{PurePosixPath(destination).suffix}"
            entries[source] = data
            mapping[PurePosixPath(source)] = PurePosixPath(destination)
        package = self._package(name, entries)
        self.descriptors[package.root_dir] = package.id, mapping
        return replace(package, source_format=core.CHAINLOAD_ADAPTER_SOURCE_FORMAT)

    def _dtml_files(self) -> tuple[bytes, dict[PurePosixPath, bytes]]:
        primary = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.4.0\x00")
        self.assertEqual(core._DTML_UPDATE_DLL, PurePosixPath("mods/mod_loader/loader/version.dll"))
        companions = {
            core._DTML_UPDATE_DLL: primary,
            PurePosixPath("mods/mod_loader/README.md"): b"Reviewed package documentation",
        }
        self.enterContext(patch.object(core, "_DTML_240_DLL_SHA256", sha256_bytes(primary)))
        self.enterContext(patch.object(core, "_DTML_240_COMPANIONS", {
            name: sha256_bytes(data) for name, data in companions.items()
        }))
        return primary, companions

    def _dtml_archive(self, primary: bytes, companions: dict[PurePosixPath, bytes]) -> core.ModPackage:
        return self._package("dtml-2.4.0", {
            "version.dll": primary,
            **{name.as_posix(): data for name, data in companions.items()},
        })

    def _apply(self, *mods: core.ModPackage, **options):
        return core.deploy_to_steam(
            self.game, list(mods), self.kit, self.data, LOADER_DIR,
            profile_dir=self.profile, verify_depot=False, backup_saves=False, **options,
        )

    def test_new_steam_build_does_not_compare_against_an_unrelated_depot(self):
        mod = self._native("station")
        library = self.root / "steamapps"
        (library / "common").mkdir(parents=True)
        self.game = self.game.rename(library / "common/Dirt Town")
        _write(self.game, "dirttown.exe", b"new staging executable")
        _write(library, "appmanifest_5275590.acf", b'"AppState" { "appid" "5275590" '
               b'"buildid" "29999999" "UserConfig" { "BetaKey" "staging2" } }')
        before = _image(self.game), _image(self.profile)
        for verify in (True, False):
            with self.subTest(verify=verify), patch.object(core, "load_stock_manifest") as stock:
                with self.assertRaisesRegex(ValueError, r"Steam reports build 29999999") as caught:
                    core.deploy_to_steam(self.game, [mod], self.kit, self.data, LOADER_DIR,
                                         profile_dir=self.profile, verify_depot=verify)
                stock.assert_not_called()
                self.assertNotIn("27184849", str(caught.exception))
                self.assertEqual((_image(self.game), _image(self.profile)), before)

    def _inspect_game(self) -> core.GameStatus:
        return core.inspect_game(
            self.game, self.kit, LOADER_DIR, profile_dir=self.profile, data_dir=self.data, full_verify=True,
        )

    def _dtml_health(self) -> set[str]:
        return {issue.code for issue in self._inspect_game().health_issues if issue.code.startswith("dtml_")}

    def _expect_no_writes(self, message: str, *mods: core.ModPackage, **options) -> None:
        game_before = _image(self.game)
        profile_before = _image(self.profile)
        with self.assertRaisesRegex(ValueError, message):
            self._apply(*mods, **options)
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)

    def test_unmanaged_native_destination_remains_intact(self) -> None:
        existing = self._native("existing")
        incoming = self._native("incoming")
        self._apply(existing)
        conflict = _write(self.game, "mods/incoming/keep.txt", b"manual mod")
        self._expect_no_writes("unmanaged mod directory", incoming)
        self.assertEqual(conflict.read_bytes(), b"manual mod")
        self.assertTrue((self.game / "mods/existing/existing.dll").is_file())

    def test_previous_ownership_in_mods_does_not_cover_dt_mods(self) -> None:
        package = self._native("test-mod")
        self._apply(package)
        _write(self.game, "external.dll", make_synthetic_win64_dll(b"foreign"))
        _write(self.game, "dt_mods/test-mod/other.txt", b"separate manual install")
        self._expect_no_writes("unmanaged mod directory", package, chainload_dlls=["external.dll"])

    def test_moving_out_of_isolated_namespace_preserves_same_id_manual_mod(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        _write(self.game, "external.dll", make_synthetic_win64_dll(b"foreign"))
        self._apply(previous, chainload_dlls=["external.dll"])
        side_copy = _write(self.game, "mods/previous/keep.txt", b"manual mod")
        self._apply(incoming)
        self.assertEqual(side_copy.read_bytes(), b"manual mod")
        self.assertFalse((self.game / "dt_mods/previous").exists())
        self.assertTrue((self.game / "mods/incoming/incoming.dll").is_file())

    def test_unmanaged_overlay_and_one_time_order_file_stay_intact(self) -> None:
        asset_overlay = self._native("asset-overlay")
        overlay = self._package("tweaks", {"override/data/shop.toml": "[shop]\nvalue = 10\n"})
        self.assertEqual(overlay.kind, "overlay")
        existing = _write(self.game, f"dt_overlays/{overlay.id}/other.txt", b"user's overlay")
        self._expect_no_writes("unmanaged mod directory", asset_overlay, overlay)
        existing.unlink()
        existing.parent.rmdir()
        order = _write(self.game, "dt_overlays/order.toml", b"# user's existing order")
        self._apply(asset_overlay)
        self.assertEqual(order.read_bytes(), b"# user's existing order")
        self._expect_no_writes("unmanaged overlay control file", asset_overlay, overlay)

    def test_hybrid_preflight_preserves_profile_and_prior_game_loadout(self) -> None:
        existing = self._native("existing")
        incoming = self._hybrid("hybrid")
        self._apply(existing)
        conflict = _write(self.profile, "mods/shared/original.txt", b"manual profile content")
        self._expect_no_writes("unmanaged profile directory", incoming)
        conflict.unlink()
        conflict.parent.rmdir()
        result = self._apply(incoming)
        self.assertEqual(result["managed_official_mods"], ["shared"])
        self.assertEqual((self.profile / "mods/shared/asset.txt").read_text(), "selected")
        self._apply(incoming)

    def test_duplicate_hybrid_profile_destinations_fail_before_deployment(self) -> None:
        left = self._hybrid("left")
        right = self._hybrid("right")
        self.assertNotEqual(left.id, right.id)
        self._expect_no_writes("Multiple selected mods target the same profile directory", left, right)

    def test_community_build_and_provider_are_checked_from_bytes(self) -> None:
        package = self._package("luau-machine", {
            "mod.toml": 'loader = "2.4"\ngame = ["48a7794", "5C25DB8"]\n',
            "scripts/main.luau": "-- fixture",
        })
        self.assertEqual(package.kind, "community")
        primary, companions = self._dtml_files()
        proxy = self._dtml_archive(primary, companions)
        def preview(sha):
            return core.mod_build_compatibility([package, proxy], sha, "27290801", None)[0].detail
        self.assertIn("DTML 2.4.0 selected for Luau", preview(core.STOCK_EXE_27290801_SHA256))
        self.assertIn("DTML 2.4.0 selected for Luau", preview(core.STOCK_EXE_27267753_SHA256))
        self.assertIn("outside the mod.toml game list", preview(core.STOCK_EXE_SHA256))
        self.assertIn("unknown executable", preview("0" * 64))
        (proxy.root_dir / proxy.deploy_meta["dll_rel"]).write_bytes(b"changed")
        self.assertIn("Verify that the configured loader", preview(core.STOCK_EXE_27290801_SHA256))
        with patch.dict(core._GAME_COMMITS, {self.stock_sha: "9b728dc85f75"}):
            result = self._apply(package)
            self.assertIn("outside the mod.toml game list", " ".join(result["warnings"]))
            self.assertIn("community_game", {i.code for i in self._inspect_game().health_issues})

    def test_held_plugin_is_blocked_by_content_across_builds(self):
        mod = self._native("renamed")
        data = mod.plugin_dll.read_bytes()
        installed = _write(self.game, "dt_mods/resolution-picker/resolution_picker.dll", data)
        header = (LOADER_DIR.parent / "host/host_core.h").read_text()
        for size, digest in core._HELD_DLLS.items():
            self.assertIn(f'kHeldPickerSize = {size}u', header)
            self.assertIn(f'kHeldPickerSha[] = "{digest}"', header)
        with patch.dict(core._HELD_DLLS, {len(data): sha256_bytes(data)}):
            self.assertFalse(core.default_enabled_for_mod(mod, self.kit))
            for exe in (self.stock_sha, "0" * 64):
                self.assertFalse(mod.supports_exe(exe))
                row, = core.mod_build_compatibility([mod], exe, None, None)
                self.assertTrue(row.excluded)
                self.assertIn("quarantine", row.detail)
                issue, = core._installed_plugin_advice(self.game, exe)
                self.assertEqual(issue.code, "installed_plugin_held")
            before = _image(self.game)
            with self.assertRaisesRegex(ValueError, "quarantine"):
                self._apply(mod)
            self.assertEqual(_image(self.game), before)
            other = data[:-1] + bytes([data[-1] ^ 1])
            installed.write_bytes(other)
            mod.plugin_dll.write_bytes(other)
            self.assertEqual(core._installed_plugin_advice(self.game, self.stock_sha), [])
            self.assertTrue(mod.supports_exe(self.stock_sha))

    def test_graphics_profile_advice_reaches_older_builds(self):
        mod = self._native("visual-overhaul")
        data = mod.plugin_dll.read_bytes()
        _write(self.game, "mods/visual-overhaul/visual_overhaul.dll", data)
        with patch.dict(core._PROFILE_DLLS, {len(data): sha256_bytes(data)}):
            issue, = core._installed_plugin_advice(self.game, core.STOCK_EXE_SHA256)
            self.assertEqual(issue.code, "installed_profile_update")
            row, = core.mod_build_compatibility([mod], self.stock_sha, "27290801", None)
            self.assertFalse(row.excluded)
            self.assertIn("restart through Steam", row.detail)

    def test_installed_advice_covers_unmanaged_and_isolated_dlls_by_hash(self) -> None:
        old = self._native("multiplayer-optimizations")
        data = old.plugin_dll.read_bytes()
        regular = _write(self.game, "mods/qh400-helicopter/qh400_heli.dll", b"unsafe")
        other = _write(self.game, "dt_mods/multiplayer-optimizations/multiplayer_optimizations.dll", data)
        with patch.dict(core._RELEASE_ADVICE, {len(data): (sha256_bytes(data), "Update all peers")}), \
             patch.dict(core._AVATAR_CRASH_DLLS, {6: sha256_bytes(b"unsafe")}):
            self.assertEqual(core._installed_plugin_advice(self.game, core.STOCK_EXE_SHA256), [])
            with patch.object(core, "_EXPANDED_AVATAR_EXES", {self.stock_sha}):
                issues = {i.code for i in self._inspect_game().health_issues}
                self.assertTrue({"installed_avatar_crash", "installed_plugin_update"} <= issues)
                row = core.mod_build_compatibility([old], self.stock_sha, "27290801", None)[0]
                self.assertEqual(row.status, "Supported")
                self.assertIn("Update all peers", row.detail)
                self.assertFalse(row.excluded)
                regular.write_bytes(b"newdll")
                other.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
                self.assertEqual(core._installed_plugin_advice(self.game, self.stock_sha), [])

    def test_chainload_dependency_priority_and_selection_order(self):
        def proxy(key, after, priority):
            return self._package(key, {
                "version.dll": make_synthetic_win64_dll(key.encode()),
                core.CHAINLOAD_MANIFEST_FILENAME: json.dumps({
                    "schema": 2, "id": key, "companions": {}, "priority": priority, "load_after": after,
                }),
            })
        base = proxy("base", [], 5)
        child = proxy("child", ["base"], 99)
        peer = proxy("peer", [], 10)
        self._expect_no_writes("requires selected chainload", child, peer)
        self._expect_no_writes("cycle", proxy("left", ["right"], 1), proxy("right", ["left"], 1))
        result = self._apply(child, base, peer)
        self.assertEqual(result["chainload_dlls"], [core._proxy_version_target_name(m.id) for m in (peer, base, child)])
        result = self._apply(child, base, peer, priorities={"base": 10})
        self.assertEqual(result["chainload_dlls"], [core._proxy_version_target_name(m.id) for m in (base, child, peer)])
        self.assertEqual(tuple(result["chainload_dlls"]), core.parse_chainload_toml((self.game / core.CONFIG_FILENAME).read_text()))
        for index, (after, priority) in enumerate([(["bad/path"], 5), ([], True), (["a", "a"], 0), ([], 101)]):
            with self.assertRaises(ValueError):
                proxy(f"invalid{index}", after, priority)

    def test_official_only_switch_removes_parent_and_checks_profile(self):
        mod = self._package("hybrid-script", {
            "mod.toml": 'id = "hauler"\nloader = "2.3"\n',
            "scripts/main.luau": "-- script fixture",
            "official/new/mod.toml": "format = 2\n",
            "official/new/truck.luau": "-- game-format script fixture",
            "official/old/mod.toml": "format = 1\n",
        })
        self.assertIn("content only", core.mod_build_compatibility([mod], self.stock_sha, "27290801", None)[0].detail)
        self._apply(mod)
        issues = {i.code for i in self._inspect_game().health_issues}
        self.assertTrue({"community_partial", "community_loader_missing"} <= issues)
        self.assertTrue((self.game / "mods" / mod.id / "scripts/main.luau").is_file())
        result = self._apply(mod, official_only=[mod.id])
        self.assertFalse((self.game / "mods" / mod.id).exists())
        self.assertEqual(result["managed_community_mods"], [])
        self.assertEqual(result["official_only"], [mod.id])
        self.assertEqual(result["managed_official_mods"], ["new"])
        self.assertTrue((self.profile / "mods/new/truck.luau").is_file())
        self.assertNotIn("community_official_missing", {i.code for i in self._inspect_game().health_issues})
        (self.profile / "mods/new/mod.toml").unlink()
        self.assertIn("community_official_missing", {i.code for i in self._inspect_game().health_issues})

    def test_official_only_rejects_changed_or_missing_payload_before_writes(self):
        package = self._hybrid("machine")
        self._expect_no_writes("enabled hybrid", package, official_only=["missing"])
        script = _write(package.root_dir, "official/shared/extra.ZIP", b"-- inert")
        self._expect_no_writes("No matching", package, official_only=[package.id])
        script.unlink()
        for content in ("format = 1", "format = 2\nenabled = false", 'format = 2\nloader = "2"'):
            (package.root_dir / "official/shared/mod.toml").write_text(content)
            self._expect_no_writes("No matching", package, official_only=[package.id])

    def test_redirected_provider_does_not_claim_shared_discovery(self):
        primary, companions = self._dtml_files()
        proxy = self._dtml_archive(primary, companions)
        mod = self._package("lua", {"mod.toml": 'name = "Script"\n', "main.luau": "-- inert"})
        alias = core._proxy_version_target_name(proxy.id)
        result = self._apply(proxy, mod, chainload_mods_dirs={alias.upper(): "isolated/one"})
        self.assertIn("No community loader configured", " ".join(result["warnings"]))
        self.assertIn("community_loader_missing", {i.code for i in self._inspect_game().health_issues})
        self._apply(proxy, mod)
        self.assertNotIn("community_loader_missing", {i.code for i in self._inspect_game().health_issues})

    def test_launcher_contract_is_not_a_community_or_official_package(self):
        with self.assertRaisesRegex(ValueError, "external launcher"):
            self._package("other-loader", {
                "mod.toml": 'format = 2\n[compatibility]\nmin_loader_version = "0.9"\nrequired_capabilities = ["input"]',
                "override/test.txt": "fixture",
            })

    def test_hybrid_rechecks_disabled_and_changed_payloads(self) -> None:
        package = self._hybrid("machine")
        def preview():
            return core.mod_build_compatibility([package], self.stock_sha, "27290801", None)[0]
        self.assertEqual(preview().status, "Official payload")
        self.assertEqual(self._apply(package)["managed_official_mods"], ["shared"])
        manifest = package.root_dir / "mod.toml"
        original = manifest.read_text()
        manifest.write_text("enabled = false\n" + original)
        self.assertIn("enabled = false", preview().detail)
        self.assertEqual(self._apply(package)["managed_official_mods"], [])
        self.assertFalse((self.profile / "mods/shared").exists())
        manifest.write_text(original)
        sub = package.root_dir / "official/shared/mod.toml"
        sub.write_text("format = 1\n")
        self.assertEqual(preview().status, "Unverified")
        self.assertEqual(self._apply(package)["managed_official_mods"], [])
        sub.write_text("format = 3\n")
        self.assertIn("unsupported format", " ".join(self._apply(package)["warnings"]))
        sub.unlink()
        self._expect_no_writes("Cannot verify hybrid", package)

    def test_loader_floor_and_required_files_follow_actual_provider(self) -> None:
        package = self._package("community", {
            "mod.toml": 'id = "machine"\nloader = "2.5"\nneeds = ["tuning.ini"]\n[[catalog]]\nid = "item"\n',
            "override/tuning.ini": "enabled = true",
        })
        self.assertIn("community loader >= 2.5", core.format_mod_summary(package))
        result = self._apply(package)
        self.assertIn("No community loader configured", " ".join(result["warnings"]))
        self.assertIn("community_loader_missing", {i.code for i in self._inspect_game().health_issues})
        primary, companions = self._dtml_files()
        proxy = self._dtml_archive(primary, companions)
        result = self._apply(package, proxy)
        self.assertIn("requires loader 2.5", " ".join(result["warnings"]))
        codes = {i.code for i in self._inspect_game().health_issues}
        self.assertIn("community_loader_old", codes)
        self.assertNotIn("community_file_missing", codes)
        (self.game / "mods" / package.id / "override/tuning.ini").unlink()
        self.assertIn("community_file_missing", {i.code for i in self._inspect_game().health_issues})

    def test_community_loader_disabled_and_external_launcher(self) -> None:
        package = self._package("catalog", {
            "mod.toml": 'loader = "2.4"\n[[catalog]]\nid = "item"\n',
        })
        (self.game / "DirtTownLauncher.exe").write_bytes(b"fixture")
        self._apply(package)
        self.assertIn("community_loader_unverified", {i.code for i in self._inspect_game().health_issues})
        manifest = self.game / "mods" / package.id / "mod.toml"
        manifest.write_text('enabled = false\n' + manifest.read_text())
        codes = {i.code for i in self._inspect_game().health_issues}
        self.assertIn("community_disabled", codes)
        self.assertNotIn("community_loader_unverified", codes)

    def test_community_loader_advice_keeps_official_lane_and_distinguishes_unknown_proxy(self) -> None:
        mod = self._package("hybrid-loader", {
            "mod.toml": 'loader = "2.0.5"\n[[catalog]]\nid = "legacy"\n',
            "official/current/mod.toml": 'format = 2\nname = "Current"\n',
        })
        result = self._apply(mod)
        self.assertEqual(result["managed_official_mods"], ["current"])
        self.assertNotIn("community_loader_missing", {i.code for i in self._inspect_game().health_issues})
        pure = self._package("catalog", {
            "mod.toml": 'loader = "2.0.5"\nneeds = ["../escape"]\n[[catalog]]\nid = "other"\n',
        })
        proxy = self._package("foreign", {"version.dll": make_synthetic_win64_dll(b"OTHER")})
        result = self._apply(pure, proxy)
        self.assertIn("Verify that the configured loader supports 2.0.5", " ".join(result["warnings"]))
        codes = {i.code for i in self._inspect_game().health_issues}
        self.assertIn("community_loader_unverified", codes)
        self.assertIn("community_needs_invalid", codes)

    def test_hybrid_only_copies_matching_official_format_and_warns_about_skips(self) -> None:
        package = self._package("hybrid", {
            "mod.toml": 'name = "Hybrid"\n[[catalog]]\n',
            "official/older/mod.toml": 'format = 1\nname = "Older"\n',
            "official/current/mod.toml": 'format = 2\nname = "Current"\n',
            "official/current/data.txt": "matching payload",
        })
        # A skipped destination should not participate in deployment conflicts.
        manual = _write(self.profile, "mods/older/user.txt", b"manual install")
        result = self._apply(package)
        self.assertEqual(result["managed_official_mods"], ["current"])
        self.assertEqual((self.profile / "mods/current/data.txt").read_text(), "matching payload")
        self.assertEqual(manual.read_bytes(), b"manual install")
        self.assertFalse((self.profile / "mods/older/mod.toml").exists())
        self.assertIn("Skipped hybrid official pack 'older'", "\n".join(result["warnings"]))
        self.assertTrue((self.game / "mods" / package.id / "official/older/mod.toml").exists())

    def test_hybrid_without_matching_format_retires_owned_copy_and_keeps_community_mod(self) -> None:
        package = self._package("older-community", {
            "mod.toml": 'name = "Older Community"\n[[catalog]]\n',
            "official/older/mod.toml": 'format = 1\nname = "Older"\n',
        })
        player = _write(self.profile, "mods/player-content/player.txt", b"player mod")
        cloud = _write(self.profile, "saves/steam_autocloud.vdf", b"Cloud marker")
        exe = self.game / "dirttown.exe"
        known_exe = exe.read_bytes()
        exe.write_bytes(b"an unrecognized game executable")
        with patch.object(core.steam, "detect_steam_branch", return_value=("staging", "27290801")):
            previous = self._apply(package)
        self.assertEqual(previous["managed_official_mods"], ["older"])
        self.assertTrue((self.profile / "mods/older/mod.toml").is_file())

        exe.write_bytes(known_exe)
        current = self._apply(package)
        self.assertEqual(current["managed_official_mods"], [])
        self.assertFalse((self.profile / "mods/older").exists())
        self.assertEqual(current["managed_community_mods"], [package.id])
        self.assertTrue((self.game / "mods" / package.id / "mod.toml").is_file())
        self.assertIn("It uses format = 1, and this game build reads format = 2.", "\n".join(current["warnings"]))
        self.assertEqual(player.read_bytes(), b"player mod")
        self.assertEqual(cloud.read_bytes(), b"Cloud marker")
        self._apply(package)
        self.assertFalse((self.profile / "mods/older").exists())

    def test_linked_destination_root_remains_untouched(self) -> None:
        package = self._native("incoming")
        other = _write(self.root, "outside/marker.txt", b"keep")
        try:
            (self.game / "mods").symlink_to(other.parent, target_is_directory=True)
        except OSError:
            self.skipTest("Directory links require permission")
        external_before = _image(other.parent)
        self._expect_no_writes("Expected a regular installation directory", package)
        self.assertEqual(_image(other.parent), external_before)

    def test_unmanaged_version_proxy_alias_stops_apply_before_writes(self) -> None:
        package = self._version_proxy()
        name = core._proxy_version_target_name(package.id)
        user_file = (package.root_dir / "version.dll").read_bytes()
        existing = _write(self.game, name, user_file)
        self._expect_no_writes("An unmanaged file", package)
        state = self._apply(chainload_dlls=[name])
        self.assertEqual(state["managed_proxy_version_dlls"], [])
        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(existing.read_bytes(), user_file)

    def test_version_proxy_rejects_case_alias_and_duplicate_generated_target(self) -> None:
        package = self._version_proxy("version")
        other = self._version_proxy("mod_version")
        name = core._proxy_version_target_name(package.id)
        duplicate = _write(self.game, name.upper(), b"unmanaged file")
        self._expect_no_writes("different casing", package)
        duplicate.unlink()
        self.assertEqual(name, core._proxy_version_target_name(other.id))
        self._expect_no_writes("Multiple selected version proxies target", package, other)

    def test_version_proxy_can_update_owned_legacy_alias_then_remove_it(self) -> None:
        package = self._version_proxy()
        name = core._proxy_version_target_name(package.id)
        state = self._apply(package)
        self.assertIn(name, state.pop("proxy_version_alias_sha256"))
        (self.game / core.STATE_FILENAME).write_text(json.dumps(state), encoding="utf-8")

        updated = self._version_proxy(marker=b"replacement version proxy")
        updated_state = self._apply(updated)
        alias = self.game / name
        self.assertEqual(alias.read_bytes(), (updated.root_dir / "version.dll").read_bytes())
        self.assertEqual(updated_state["proxy_version_alias_sha256"][name], sha256_file(alias))
        self._apply()
        self.assertFalse(alias.exists())

    def test_edited_version_proxy_alias_is_preserved_even_with_same_fingerprint(self) -> None:
        import main as cli

        package = self._version_proxy()
        name = core._proxy_version_target_name(package.id)
        for cleanup in ("Apply", "Uninstall"):
            with self.subTest(cleanup=cleanup):
                self._apply(package)
                alias = self.game / name
                before = alias.stat()
                edited = alias.read_bytes()[:-1] + b"!"
                alias.write_bytes(edited)
                os.utime(alias, ns=(before.st_atime_ns, before.st_mtime_ns))
                after = alias.stat()
                self.assertEqual((after.st_size, after.st_mtime_ns, after.st_ino),
                                 (before.st_size, before.st_mtime_ns, before.st_ino))
                self._expect_no_writes("changed version proxy", package)
                warning = f"Preserved version proxy alias {name!r} because its ownership could not be verified."
                if cleanup == "Apply":
                    state = self._apply()
                    self.assertIn(warning, state["warnings"])
                    self.assertEqual(state["managed_proxy_version_dlls"], [])
                    self.assertIn(f'"{name}" = false', (self.game / core.CONFIG_FILENAME).read_text(encoding="utf-8"))
                else:
                    output = StringIO()
                    with redirect_stdout(output):
                        exit_code = cli.main(["--data", str(self.data), "uninstall", "--game", str(self.game),
                                              "--profile-dir", str(self.profile), "--no-save-backup"])
                    self.assertEqual(exit_code, 0)
                    self.assertIn(warning, output.getvalue())
                self.assertEqual(alias.read_bytes(), edited)
                alias.unlink()

    def test_version_proxy_preserves_unverifiable_legacy_and_reserved_aliases(self) -> None:
        package = self._version_proxy()
        name = core._proxy_version_target_name(package.id)
        state = self._apply(package)
        state.pop("proxy_version_alias_sha256")
        state.pop("deployed_fingerprints")
        preserved = core.PRESERVED_FOREIGN_HOST_NAME
        state["managed_proxy_version_dlls"].extend([preserved, "manual.dll"])
        _write(self.game, preserved, b"unrelated primary backup")
        _write(self.game, "manual.dll", b"unrelated manual file")
        (self.game / core.STATE_FILENAME).write_text(json.dumps(state), encoding="utf-8")
        self._expect_no_writes("unmanaged file", package)
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(set(result["preserved_proxy_version_aliases"]), {name, preserved, "manual.dll"})
        self.assertEqual((self.game / name).read_bytes(), (package.root_dir / "version.dll").read_bytes())
        self.assertEqual((self.game / preserved).read_bytes(), b"unrelated primary backup")
        self.assertEqual((self.game / "manual.dll").read_bytes(), b"unrelated manual file")

    def test_version_proxy_rechecks_destination_before_copy(self) -> None:
        package = self._version_proxy()
        name = core._proxy_version_target_name(package.id)
        write = core.atomic_write

        def put_user_file_during_apply(path, payload):
            write(path, payload)
            if path == self.game / "version.dll":
                _write(self.game, name, b"manually added alias during Apply")

        with patch.object(core, "atomic_write", side_effect=put_user_file_during_apply):
            with self.assertRaisesRegex(ValueError, "An unmanaged file"):
                self._apply(package)
        self.assertEqual((self.game / name).read_bytes(), b"manually added alias during Apply")
        self.assertFalse((self.game / "version.dll").exists())
        self.assertFalse((self.game / core.STATE_FILENAME).exists())

    def test_version_proxy_receipt_keeps_ownership_after_apply_rollback(self) -> None:
        original = self._version_proxy()
        name = core._proxy_version_target_name(original.id)
        alias = self.game / name
        self._apply(original)
        original_bytes = alias.read_bytes()
        updated = self._version_proxy(marker=b"replacement")
        write = core.atomic_write

        def fail_at_receipt(path, payload):
            write(path, payload)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated version proxy receipt failure")

        with patch.object(core, "atomic_write", side_effect=fail_at_receipt):
            with self.assertRaisesRegex(OSError, "simulated version proxy receipt failure"):
                self._apply(updated)
        self.assertEqual(alias.read_bytes(), original_bytes)
        self._apply(updated)
        self.assertEqual(alias.read_bytes(), (updated.root_dir / "version.dll").read_bytes())

    def test_unmanaged_winmm_companion_conflict_stops_apply_before_writes(self) -> None:
        package = self._winmm({"mod_tools/settings.ini": "package settings"})
        existing = _write(self.game, "mod_tools/settings.ini", b"user settings")
        self._expect_no_writes("An unmanaged or changed WinMM companion already exists", package)
        self.assertEqual(existing.read_bytes(), b"user settings")
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_apply_refuses_an_occupied_foreign_version_backup(self) -> None:
        payload = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.3.0\x00")
        _write(self.game, core.HOST_DLL_NAME, payload)
        _write(self.game, core.PRESERVED_FOREIGN_HOST_NAME, b"Existing user backup")
        self._expect_no_writes("foreign DLL backup already exists", self._native("example"))

    def test_apply_refuses_an_occupied_foreign_winmm_backup(self) -> None:
        payload = make_synthetic_win64_dll(b"Existing WinMM proxy")
        _write(self.game, core.WINMM_DLL_NAME, payload)
        _write(self.game, core.PRESERVED_FOREIGN_WINMM_NAME, b"Existing user backup")
        self._expect_no_writes("foreign DLL backup already exists", self._winmm({"mod_tools/options.ini": "packaged"}))

    def test_matching_version_proxy_keeps_an_unloaded_restore_copy(self) -> None:
        payload = make_synthetic_win64_dll(b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.3.0\x00")
        primary = _write(self.game, core.HOST_DLL_NAME, payload)
        package = core.import_foreign_dll_from_game(self.game, self.data, primary.name)
        backup = self.game / core.RESTORE_ONLY_FOREIGN_HOST_NAME
        backup.write_bytes(b"Preexisting restore-only backup")
        self._expect_no_writes("foreign DLL backup already exists", package)
        backup.unlink()

        state = self._apply(package)
        alias, = state["managed_proxy_version_dlls"]
        self.assertEqual(state["chainload_dlls"], [alias])
        self.assertEqual(state["preserved_foreign_host"], backup.name)
        self.assertEqual(backup.read_bytes(), payload)
        self.assertFalse((self.game / core.PRESERVED_FOREIGN_HOST_NAME).exists())
        self.assertEqual(self._apply()["chainload_dlls"], [])

        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(result["restored_foreign_host"])
        self.assertEqual(primary.read_bytes(), payload)
        self.assertFalse(backup.exists())

    def test_preserved_chainload_disable_is_sticky_and_keeps_the_restore_copy(self) -> None:
        original = make_synthetic_win64_dll(b"original third-party version proxy")
        primary = _write(self.game, core.HOST_DLL_NAME, original)
        name = core.PRESERVED_FOREIGN_HOST_NAME
        manual = _write(self.game, "manual.dll", make_synthetic_win64_dll(b"manual proxy"))
        state = self._apply(load_preserved_chainload=False, chainload_dlls=[manual.name])
        self.assertFalse(state["load_preserved_chainload"])
        self.assertEqual(state["chainload_dlls"], [manual.name])
        backup = self.game / name
        self.assertEqual(backup.read_bytes(), original)
        self.assertEqual(state["preserved_foreign_host_sha256"], sha256_file(backup))

        cfg = self.game / core.CONFIG_FILENAME
        enabled, disabled, _ = core.parse_chainload_toml_ex(cfg.read_text(encoding="utf-8"))
        self.assertNotIn(name, enabled)
        self.assertIn(name, disabled)
        selected = core.inspect_game(self.game, self.kit, LOADER_DIR, profile_dir=self.profile)
        self.assertFalse(selected.load_preserved_chainload)
        self.assertIn(f"{name} · Preserved · Retained for restore", core.format_chainload_sources(selected))
        self.assertIn(f"{manual.name} · Manual · Configured", core.format_chainload_sources(selected))

        override = _write(self.game, core.INGAME_CONFIG_FILENAME, f'[chainload]\n"{name}" = true\n'.encode())
        for i in range(40):
            _write(self.game, f"dt_chainload_other_{i:02d}.dll", b"user file")
        state = self._apply(chainload_dlls=[manual.name, name])
        self.assertEqual(state["chainload_dlls"], [manual.name])
        self.assertFalse(state["load_preserved_chainload"])
        self.assertFalse(override.exists())
        disabled_lines = [line for line in cfg.read_text(encoding="utf-8").splitlines() if line.endswith(" = false")]
        self.assertEqual(disabled_lines[0], f'"{name}" = false')
        self.assertEqual(backup.read_bytes(), original)
        self.assertEqual((self.game / "dt_chainload_other_00.dll").read_bytes(), b"user file")

        state = self._apply(load_preserved_chainload=True, chainload_dlls=[manual.name])
        self.assertEqual(state["chainload_dlls"], [name, manual.name])
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(result["restored_foreign_host"])
        self.assertEqual(primary.read_bytes(), original)
        self.assertFalse(backup.exists())
        self.assertTrue(manual.exists())

    def test_legacy_explicit_preserved_alias_cannot_duplicate_a_managed_copy(self) -> None:
        original = make_synthetic_win64_dll(b"original third-party version proxy")
        primary = _write(self.game, core.HOST_DLL_NAME, original)
        package = core.import_foreign_dll_from_game(self.game, self.data, primary.name)
        name = core.PRESERVED_FOREIGN_HOST_NAME
        self.assertEqual(self._apply()["chainload_dlls"], [name])
        for _ in range(2):
            result = self._apply(package, chainload_dlls=[name])
            alias, = result["managed_proxy_version_dlls"]
            self.assertEqual(result["chainload_dlls"], [alias])
            self.assertEqual((self.game / alias).read_bytes(), original)
            self.assertEqual((self.game / name).read_bytes(), original)
            configured = (self.game / core.CONFIG_FILENAME).read_text(encoding="utf-8")
            self.assertIn(name, core.parse_chainload_toml_ex(configured)[1])
        status = core.inspect_game(self.game, self.kit, LOADER_DIR, profile_dir=self.profile)
        self.assertIn(f"{alias} · Library · Configured", core.format_chainload_sources(status))
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(result["restored_foreign_host"])
        self.assertEqual(primary.read_bytes(), original)

    def test_chainload_disable_rolls_back_the_config_and_receipt_if_apply_fails(self) -> None:
        original = make_synthetic_win64_dll(b"original third-party version proxy")
        _write(self.game, core.HOST_DLL_NAME, original)
        self._apply()
        _write(self.game, core.INGAME_CONFIG_FILENAME, b"[ui]\nvisible = true\n")
        previous = _image(self.game)
        write = core.atomic_write

        def fail_at_receipt(path, payload):
            write(path, payload)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated receipt failure")

        with patch.object(core, "atomic_write", side_effect=fail_at_receipt):
            with self.assertRaisesRegex(OSError, "simulated receipt failure"):
                self._apply(load_preserved_chainload=False)
        self.assertEqual(_image(self.game), previous)
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_changed_foreign_version_backup_stays_inactive_and_is_kept(self) -> None:
        _write(self.game, core.HOST_DLL_NAME, make_synthetic_win64_dll(b"original third-party version proxy"))
        self._apply()
        name = core.PRESERVED_FOREIGN_HOST_NAME
        modified = make_synthetic_win64_dll(b"different third-party version proxy")
        backup = _write(self.game, name, modified)

        state = self._apply(chainload_dlls=[name])
        self.assertNotIn(name, state["chainload_dlls"])
        self.assertIn(f'"{name}" = false', (self.game / core.CONFIG_FILENAME).read_text(encoding="utf-8"))
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertFalse(result["restored_foreign_host"])
        self.assertTrue(any(name in warning for warning in result["warnings"]))
        self.assertEqual(backup.read_bytes(), modified)
        self.assertFalse((self.game / core.HOST_DLL_NAME).exists())

    def test_winmm_reuses_identical_unmanaged_companion_without_claiming_it(self) -> None:
        payload = make_synthetic_win64_dll(b"preexisting WinMM proxy")
        primary = _write(self.game, "winmm.dll", payload)
        companion = _write(self.game, "mod_tools/settings.ini", b"preexisting settings")
        package = core.import_foreign_dll_from_game(self.game, self.data, primary.name)
        original = companion.stat()

        state = self._apply(package, full_verify=True)
        self.assertEqual(state["managed_winmm_files"], [primary.name])
        self.assertEqual((self.game / core.PRESERVED_FOREIGN_WINMM_NAME).read_bytes(), payload)
        self.assertEqual(companion.stat().st_mtime_ns, original.st_mtime_ns)
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(result["preserved_winmm_companions"], [])
        self.assertTrue(result["restored_foreign_winmm"])
        self.assertEqual(primary.read_bytes(), payload)
        self.assertEqual(companion.read_bytes(), b"preexisting settings")
        self.assertEqual(companion.stat().st_ino, original.st_ino)

    def test_changed_winmm_primary_and_original_backup_survive_apply_and_uninstall(self) -> None:
        package = self._winmm({})
        name = core.WINMM_DLL_NAME
        original = make_synthetic_win64_dll(b"installed before the loader")
        modified = make_synthetic_win64_dll(b"installed after the loader")
        primary = _write(self.game, name, original)
        state = self._apply(package)
        self.assertEqual(state["winmm_sha256"], sha256_file(primary))
        backup = self.game / core.PRESERVED_FOREIGN_WINMM_NAME
        self.assertEqual(state["preserved_foreign_winmm_sha256"], sha256_file(backup))
        primary.write_bytes(modified)

        self._expect_no_writes("An unmanaged or changed WinMM proxy", package)
        deselected = self._apply()
        self.assertTrue(any(name in warning for warning in deselected["warnings"]))
        self.assertEqual(primary.read_bytes(), modified)
        self.assertEqual(backup.read_bytes(), original)

        # Uninstall also preserves both when the old deployment still claims the primary.
        (self.game / core.STATE_FILENAME).write_text(json.dumps(state), encoding="utf-8")
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertFalse(result["restored_foreign_winmm"])
        self.assertTrue(any(name in warning for warning in result["warnings"]))
        self.assertTrue(any(backup.name in warning for warning in result["warnings"]))
        self.assertEqual(primary.read_bytes(), modified)
        self.assertEqual(backup.read_bytes(), original)

    @patch.object(core, "is_dirt_town_running", return_value=False)
    def test_retry_foreign_restore_keeps_occupied_and_changed_targets_pending(self, _running) -> None:
        original_version = make_synthetic_win64_dll(b"original foreign version proxy")
        original_winmm = make_synthetic_win64_dll(b"original foreign winmm proxy")
        version = _write(self.game, core.HOST_DLL_NAME, original_version)
        winmm = _write(self.game, core.WINMM_DLL_NAME, original_winmm)
        self._apply(self._winmm({}))
        version_backup = self.game / core.PRESERVED_FOREIGN_HOST_NAME
        winmm_backup = self.game / core.PRESERVED_FOREIGN_WINMM_NAME
        restore_receipt = self.game / core.FOREIGN_RESTORE_FILENAME
        config = _write(self.game, "player-settings.ini", b"keep these game settings")
        save = _write(self.profile, "saves/world.save", b"keep this profile save")

        version.write_bytes(original_version)
        other_winmm = make_synthetic_win64_dll(b"new unmanaged winmm proxy")
        winmm.write_bytes(other_winmm)
        occupied_version_inode = version.stat().st_ino
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertFalse(result["restored_foreign_host"])
        self.assertFalse(result["restored_foreign_winmm"])
        self.assertFalse((self.game / core.STATE_FILENAME).exists())
        self.assertTrue(restore_receipt.is_file())
        self.assertEqual(version_backup.read_bytes(), original_version)
        self.assertEqual(winmm_backup.read_bytes(), original_winmm)
        self.assertEqual(version.read_bytes(), original_version)
        self.assertEqual(version.stat().st_ino, occupied_version_inode)
        self.assertEqual(winmm.read_bytes(), other_winmm)

        result = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(result["restored"], [])
        self.assertCountEqual(result["pending"], [version.name, winmm.name])
        self.assertTrue(restore_receipt.is_file())
        self.assertEqual(version.stat().st_ino, occupied_version_inode)
        self.assertEqual(version.read_bytes(), original_version)
        self.assertEqual(winmm.read_bytes(), other_winmm)
        self.assertEqual(version_backup.read_bytes(), original_version)
        self.assertEqual(winmm_backup.read_bytes(), original_winmm)

        version.unlink()
        winmm.unlink()
        modified = make_synthetic_win64_dll(b"changed restore source bytes")
        winmm_backup.write_bytes(modified)
        result = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(result["restored"], [version.name])
        self.assertEqual(result["pending"], [winmm.name])
        self.assertEqual(version.read_bytes(), original_version)
        self.assertFalse(version_backup.exists())
        self.assertFalse(winmm.exists())
        self.assertEqual(winmm_backup.read_bytes(), modified)
        self.assertTrue(restore_receipt.is_file())

        winmm_backup.write_bytes(original_winmm)
        result = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(result["restored"], [winmm.name])
        self.assertEqual(result["pending"], [])
        self.assertEqual(version.read_bytes(), original_version)
        self.assertEqual(winmm.read_bytes(), original_winmm)
        self.assertFalse(winmm_backup.exists())
        self.assertFalse(restore_receipt.exists())
        self.assertEqual(config.read_bytes(), b"keep these game settings")
        self.assertEqual(save.read_bytes(), b"keep this profile save")

    def test_apply_cannot_reclaim_a_root_with_a_pending_foreign_restore(self) -> None:
        primary = _write(self.game, core.HOST_DLL_NAME, make_synthetic_win64_dll(b"original foreign proxy"))
        package = self._version_proxy()
        self._apply(package)
        primary.write_bytes(make_synthetic_win64_dll(b"later unmanaged version proxy"))
        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue((self.game / core.FOREIGN_RESTORE_FILENAME).is_file())
        self.assertFalse((self.game / core.STATE_FILENAME).exists())

        self._expect_no_writes(r"A pending version\.dll restore conflicts", package)
        primary.unlink()
        self._expect_no_writes(r"A pending version\.dll restore conflicts", package)

    def test_companions_cannot_create_a_directory_in_the_recovery_receipt_slot(self) -> None:
        nested = f"{core.FOREIGN_RESTORE_FILENAME.upper()}/settings.ini"
        with self.assertRaisesRegex(ValueError, "protected file"):
            core._winmm_companion_path(nested)
        package = self._adapter("recovery-slot", {nested: b"settings"})
        self._expect_no_writes("protected file", package)

    @patch.object(core, "is_dirt_town_running", return_value=False)
    def test_interrupted_uninstall_retires_deployment_before_returning_identical_winmm(self, _running) -> None:
        primary = _write(self.game, core.WINMM_DLL_NAME, make_synthetic_win64_dll(b"test WinMM proxy"))
        original = primary.read_bytes()
        state = self.game / core.STATE_FILENAME
        backup = self.game / core.PRESERVED_FOREIGN_WINMM_NAME
        receipt = self.game / core.FOREIGN_RESTORE_FILENAME
        self._apply(self._winmm({}))
        remove = Path.unlink

        def interrupt(path, *args, **kwargs):
            if path == state:
                raise OSError("simulated interruption before receipt retirement")
            return remove(path, *args, **kwargs)

        with patch.object(Path, "unlink", interrupt):
            with self.assertRaisesRegex(OSError, "simulated interruption"):
                core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(state.is_file())
        self.assertTrue(receipt.is_file())
        self.assertFalse(primary.exists())
        self.assertEqual(backup.read_bytes(), original)
        with self.assertRaisesRegex(ValueError, "Uninstall the current deployment"):
            core.restore_foreign_dlls(self.game, self.data)

        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(result["restored_foreign_winmm"])
        self.assertEqual(primary.read_bytes(), original)
        self.assertFalse(receipt.exists())

    @patch.object(core, "is_dirt_town_running", return_value=False)
    def test_retry_recognizes_move_completed_before_receipt_update(self, _running) -> None:
        original = make_synthetic_win64_dll(b"original third-party proxy")
        primary = _write(self.game, core.HOST_DLL_NAME, original)
        backup = self.game / core.PRESERVED_FOREIGN_HOST_NAME
        receipt = self.game / core.FOREIGN_RESTORE_FILENAME
        self._apply()
        primary.write_bytes(make_synthetic_win64_dll(b"competing root proxy"))
        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        primary.unlink()
        write = core._write_foreign_restores

        def interrupt(game, pending):
            if not pending:
                raise OSError("simulated interruption before receipt update")
            return write(game, pending)

        with patch.object(core, "_write_foreign_restores", interrupt):
            with self.assertRaisesRegex(OSError, "simulated interruption"):
                core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(primary.read_bytes(), original)
        self.assertFalse(backup.exists())
        self.assertTrue(receipt.is_file())
        retry = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(retry["restored"], [primary.name])
        self.assertEqual(retry["pending"], [])
        self.assertFalse(receipt.exists())

    @patch.object(core, "is_dirt_town_running", return_value=False)
    def test_retry_foreign_restore_handles_a_destination_created_during_publication(self, _running) -> None:
        original = make_synthetic_win64_dll(b"original foreign proxy")
        occupant = make_synthetic_win64_dll(b"newly installed version proxy")
        primary = _write(self.game, core.HOST_DLL_NAME, original)
        backup = self.game / core.PRESERVED_FOREIGN_HOST_NAME
        receipt = self.game / core.FOREIGN_RESTORE_FILENAME
        self._apply()
        primary.write_bytes(occupant)
        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertTrue(receipt.is_file())
        primary.unlink()

        publish_name = "rename" if os.name == "nt" else "link"
        publish = getattr(os, publish_name)

        def create_occupant(source, target, *args, **kwargs):
            if Path(target) == primary:
                primary.write_bytes(occupant)
            return publish(source, target, *args, **kwargs)

        with patch.object(os, publish_name, side_effect=create_occupant) as publication:
            result = core.restore_foreign_dlls(self.game, self.data)
        self.assertTrue(any(Path(call.args[1]) == primary for call in publication.call_args_list))
        self.assertEqual(result["restored"], [])
        self.assertEqual(result["pending"], [primary.name])
        self.assertEqual(primary.read_bytes(), occupant)
        self.assertEqual(backup.read_bytes(), original)
        self.assertTrue(receipt.is_file())

        primary.unlink()
        result = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(result["restored"], [primary.name])
        self.assertEqual(result["pending"], [])
        self.assertEqual(primary.read_bytes(), original)
        self.assertFalse(backup.exists())
        self.assertFalse(receipt.exists())

    def test_legacy_winmm_fingerprint_removes_primary_but_keeps_unverified_backup(self) -> None:
        primary = _write(self.game, core.WINMM_DLL_NAME, make_synthetic_win64_dll(b"preexisting WinMM proxy"))
        state = self._apply(self._winmm({}))
        backup = self.game / core.PRESERVED_FOREIGN_WINMM_NAME
        backup_bytes = backup.read_bytes()
        del state["winmm_sha256"]
        del state["preserved_foreign_winmm_sha256"]
        (self.game / core.STATE_FILENAME).write_text(json.dumps(state), encoding="utf-8")

        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertFalse(primary.exists())
        self.assertEqual(backup.read_bytes(), backup_bytes)
        self.assertFalse(result["restored_foreign_winmm"])
        self.assertTrue(any(backup.name in warning for warning in result["warnings"]))
        self.assertFalse((self.game / core.FOREIGN_RESTORE_FILENAME).exists())
        retry = core.restore_foreign_dlls(self.game, self.data)
        self.assertEqual(retry["restored"], [])
        self.assertEqual(retry["pending"], [])
        self.assertFalse(primary.exists())
        self.assertEqual(backup.read_bytes(), backup_bytes)

    def test_winmm_deselection_restores_verified_backup_and_can_retry_after_rollback(self) -> None:
        original = make_synthetic_win64_dll(b"preexisting WinMM proxy")
        primary = _write(self.game, core.WINMM_DLL_NAME, original)
        self._apply(self._winmm({}))
        deployed = primary.read_bytes()
        backup = self.game / core.PRESERVED_FOREIGN_WINMM_NAME
        receipt = self.game / core.STATE_FILENAME
        previous_receipt = receipt.read_bytes()
        write = core.atomic_write

        def fail_after_restore(path, data):
            write(path, data)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated WinMM restore receipt failure")

        with patch.object(core, "atomic_write", side_effect=fail_after_restore):
            with self.assertRaisesRegex(OSError, "simulated WinMM restore receipt failure"):
                self._apply()
        self.assertEqual(primary.read_bytes(), deployed)
        self.assertEqual(backup.read_bytes(), original)
        self.assertEqual(receipt.read_bytes(), previous_receipt)

        retry = self._apply()
        self.assertNotIn("preserved_foreign_winmm", retry)
        self.assertFalse(backup.exists())
        self.assertEqual(primary.read_bytes(), original)

    def test_winmm_updates_or_removes_owned_files_and_preserves_user_edits(self) -> None:
        import main as cli

        name = "mod_tools/settings.ini"
        original = self._winmm({name: "version 1", "mod_tools/obsolete.ini": "obsolete"})
        self._apply(original)
        updated = self._winmm({name: "version 2"})
        state = self._apply(updated)
        self.assertIn(name, state["managed_winmm_files"])
        self.assertEqual((self.game / name).read_text(), "version 2")
        self.assertFalse((self.game / "mod_tools/obsolete.ini").exists())

        edited = _write(self.game, name, b"player changed these settings")
        self._expect_no_writes("An unmanaged or changed WinMM companion already exists", updated)
        output = StringIO()
        with redirect_stdout(output):
            exit_code = cli.main(["--data", str(self.data), "uninstall", "--game", str(self.game),
                                  "--profile-dir", str(self.profile), "--no-save-backup"])
        self.assertEqual(exit_code, 0)
        self.assertIn(f"Preserved WinMM companion {name} because its ownership could not be verified.", output.getvalue())
        self.assertEqual(edited.read_bytes(), b"player changed these settings")

    def test_winmm_update_retries_after_apply_rolls_back(self) -> None:
        name = "mod_tools/settings.ini"
        self._apply(self._winmm({name: "original"}))
        updated = self._winmm({name: "replacement"})
        write = core.atomic_write

        def fail_after_receipt(path, data):
            write(path, data)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated WinMM receipt failure")

        with patch.object(core, "atomic_write", side_effect=fail_after_receipt):
            with self.assertRaisesRegex(OSError, "simulated WinMM receipt failure"):
                self._apply(updated)
        self.assertEqual((self.game / name).read_text(), "original")
        self._apply(updated)
        self.assertEqual((self.game / name).read_text(), "replacement")

    def test_winmm_preserves_an_edit_with_the_same_fingerprint(self) -> None:
        name = "mod_tools/settings.ini"
        package = self._winmm({name: "original"})
        self._apply(package)
        installed = self.game / name
        old = installed.stat()
        installed.write_bytes(b"my edits")
        os.utime(installed, ns=(old.st_atime_ns, old.st_mtime_ns))
        current = installed.stat()
        self.assertEqual((current.st_size, current.st_mtime_ns, current.st_ino),
                         (old.st_size, old.st_mtime_ns, old.st_ino))

        self._expect_no_writes("An unmanaged or changed WinMM companion already exists", package)
        self._apply()
        self.assertEqual(installed.read_bytes(), b"my edits")

    def test_winmm_rechecks_companion_ownership_before_copying(self) -> None:
        name = "mod_tools/settings.ini"
        package = self._winmm({name: "package config"})
        copy = core._copy_file_incremental

        def make_concurrent_file(source, destination, relative, *args, **kwargs):
            if relative == "winmm.dll":
                _write(self.game, name, b"settings copied manually during Apply")
            return copy(source, destination, relative, *args, **kwargs)

        with patch.object(core, "_copy_file_incremental", side_effect=make_concurrent_file):
            with self.assertRaisesRegex(ValueError, "An unmanaged or changed WinMM companion already exists"):
                self._apply(package)
        self.assertEqual((self.game / name).read_bytes(), b"settings copied manually during Apply")
        self.assertFalse((self.game / "winmm.dll").exists())
        self.assertFalse((self.game / core.STATE_FILENAME).exists())

    def test_winmm_stale_cleanup_preserves_companions_without_fingerprints(self) -> None:
        name = "mod_tools/legacy.ini"
        package = self._winmm({name: "older installation"})
        state = self._apply(package)
        state["schema"] = 2
        state.pop("deployed_fingerprints")
        state.pop("winmm_companion_sha256")
        (self.game / core.STATE_FILENAME).write_text(json.dumps(state), encoding="utf-8")

        result = self._apply()
        self.assertEqual(result["managed_winmm_files"], [])
        self.assertIn(f"Preserved WinMM companion {name} because its ownership could not be verified.", result["warnings"])
        self.assertEqual((self.game / name).read_text(), "older installation")

    def test_declared_chainload_companions_import_apply_and_uninstall_together(self) -> None:
        options = "mod_tools/adapter.ini"
        library = "adapter_helper.dll"
        helper = make_synthetic_win64_dll(b"Companion DLL fixture")
        entries = {
            "version.dll": make_synthetic_win64_dll(b"Foreign loader fixture"),
            "payload/options.ini": b"enabled=true",
            "payload/helper.dll": helper,
            core.CHAINLOAD_MANIFEST_FILENAME: json.dumps({
                "schema": 1, "id": "verified-adapter",
                "companions": {"payload/options.ini": options, "payload/helper.dll": library},
            }),
        }
        package = self._package("download-name", entries)
        self.assertEqual(package.id, "verified-adapter")
        self.assertEqual(package.source_format, core.CHAINLOAD_ADAPTER_SOURCE_FORMAT)
        self.assertIn(library, {entry.filename for entry in core.collect_untrusted_dll_entries(enabled_mods=[package])})

        state = self._apply(package)
        self.assertEqual((self.game / library).read_bytes(), helper)
        self.assertEqual(state["managed_chainload_companions"][library]["owner"], package.id)
        edited = _write(self.game, options, b"player preference")
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(result["preserved_chainload_companions"], [options])
        self.assertEqual(edited.read_bytes(), b"player preference")
        self.assertFalse((self.game / library).exists())
        self.assertFalse((self.game / "dt_chainload_verified-adapter.dll").exists())

    def test_declared_chainload_adapter_keeps_an_unrelated_library_package(self) -> None:
        existing = self._native("matching-id")
        old = _image(existing.root_dir)
        with self.assertRaisesRegex(ValueError, "A different mod already uses 'matching-id'"):
            self._package("different-package", {
                "version.dll": make_synthetic_win64_dll(b"Foreign loader fixture"),
                core.CHAINLOAD_MANIFEST_FILENAME: '{"schema":1,"id":"matching-id","companions":{}}',
            })
        self.assertEqual(_image(existing.root_dir), old)

    def test_chainload_companion_receipt_owns_exact_files_and_reuses_identical_files(self) -> None:
        settings = "tools/settings.ini"
        installed = "tools/content.bin"
        existing = _write(self.game, settings, b"outside the loader")
        adapter = self._adapter("adapter", {settings: b"outside the loader", installed: b"old asset"})
        initial = self._apply(adapter)
        self.assertEqual(initial["managed_chainload_companions"], {
            installed: {"owner": adapter.id, "sha256": sha256_file(self.game / installed)},
        })
        self.assertEqual(existing.read_bytes(), b"outside the loader")
        second = self._adapter("adapter", {settings: b"outside the loader", installed: b"new asset"})
        self._apply(second)
        self.assertEqual((self.game / installed).read_bytes(), b"new asset")
        from install_inventory import inspect_install_inventory

        inventory = inspect_install_inventory(self.game, self.profile, LOADER_DIR)
        self.assertIn(installed, {file.path for file in inventory.files})
        self.assertNotIn("managed_chainload_companions", self._apply())
        self.assertFalse((self.game / installed).exists())
        self.assertEqual(existing.read_bytes(), b"outside the loader")

    def test_chainload_companion_cleanup_preserves_user_changes(self) -> None:
        name = "tools/settings.ini"
        adapter = self._adapter("adapter", {name: b"default", "tools/data.bin": b"asset"})
        self._apply(adapter)
        user_file = _write(self.game, name, b"my own settings")
        self._expect_no_writes("An unmanaged or changed chainload companion already exists", adapter)
        result = core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(result["preserved_chainload_companions"], [name])
        self.assertFalse((self.game / "tools/data.bin").exists())
        self.assertEqual(user_file.read_bytes(), b"my own settings")

    def test_chainload_companion_planning_rejects_overlapping_paths_before_apply(self) -> None:
        first = self._adapter("left", {"tools/options.ini": b"content"})
        targets = (
            ("tools/options.ini", "conflicts with another installation path"),
            ("TOOLS/other.ini", "Case-colliding chainload companion destination"),
            ("TOOLS", "conflicts with another installation path"),
        )
        for target, diagnostic in targets:
            with self.subTest(target=target):
                other = self._adapter("right", {target: b"other content"})
                self._expect_no_writes(diagnostic, first, other)
        mixed = self._winmm({"tools/options.ini": "shared path"})
        self._expect_no_writes("conflicts with another installation path", first, mixed)
        native = self._native("native")
        self._apply(native)
        tree = self._adapter("right", {"mods/native/new.bin": b"outgoing exact tree"})
        self._expect_no_writes("conflicts with another installation path", tree)
        stock = self._adapter("right", {"game-definitions.bin": b"test file"})
        with patch.object(core, "load_stock_manifest", return_value={"game-definitions.bin": "0" * 64}):
            self._expect_no_writes("conflicts with another installation path", stock)
        alias = make_synthetic_win64_dll(b"foreign alias")
        _write(self.game, "external.dll", alias)
        external = self._adapter("right", {"external.dll": alias})
        self._expect_no_writes("conflicts with another installation path", external, chainload_dlls=["external.dll"])
        provider = self._adapter("right", {"shared-provider.dll": alias})
        with patch.object(core, "_verified_providers", return_value={"shared-provider.dll": object()}):
            self._expect_no_writes("conflicts with another installation path", provider, native)

    def test_chainload_companion_requires_current_descriptor_and_retries_rollback(self) -> None:
        name = "tools/file.bin"
        original = self._adapter("adapter", {name: b"original"})
        self._apply(original)
        next_version = self._adapter("adapter", {name: b"updated bytes"})
        descriptor = self.descriptors.pop(next_version.root_dir)
        self._expect_no_writes("declaration no longer matches", next_version)
        self.descriptors[next_version.root_dir] = descriptor
        write = core.atomic_write

        def fail_after_receipt(path, data):
            write(path, data)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated chainload receipt failure")

        with patch.object(core, "atomic_write", side_effect=fail_after_receipt):
            with self.assertRaisesRegex(OSError, "simulated chainload receipt failure"):
                self._apply(next_version)
        self.assertEqual((self.game / name).read_bytes(), b"original")
        self.assertFalse(pending_deployment(self.data, self.game))
        self._apply(next_version)
        self.assertEqual((self.game / name).read_bytes(), b"updated bytes")

    def test_reviewed_dtml_archive_deploys_and_removes_only_its_reviewed_companions(self) -> None:
        primary, companions = self._dtml_files()
        extra = PurePosixPath("mods/mod_loader/unreviewed.txt")
        package = self._dtml_archive(primary, {**companions, extra: b"Unreviewed archive file"})
        metadata = package.root_dir / core.PKG_META_FILENAME
        stored_metadata = metadata.read_bytes()
        self.assertEqual(package.source_format, "proxy_version_dll")
        self.assertIsNone(core.read_chainload_companions(package.root_dir))
        reopened = core.load_pkg_metadata(package.root_dir)
        self.assertEqual(reopened.deploy_meta, package.deploy_meta)
        trust = core.collect_untrusted_dll_entries(enabled_mods=[reopened])
        self.assertIn((core._DTML_UPDATE_DLL.as_posix(), sha256_bytes(primary)),
                      {(entry.filename, entry.sha256) for entry in trust})
        unmanaged = _write(self.game, "mods/mod_loader/player-options.toml", b"User settings")

        state = self._apply(reopened)
        alias, = state["managed_proxy_version_dlls"]
        self.assertEqual((self.game / alias).read_bytes(), primary)
        self.assertEqual(state["managed_chainload_companions"], {
            name.as_posix(): {"owner": package.id, "sha256": sha256_bytes(data)}
            for name, data in companions.items()
        })
        self.assertEqual({name: (self.game / name).read_bytes() for name in companions}, companions)
        self.assertFalse((self.game / extra).exists())
        self.assertEqual(metadata.read_bytes(), stored_metadata)
        self.assertEqual(self._apply(reopened)["managed_chainload_companions"], state["managed_chainload_companions"])

        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertFalse((self.game / alias).exists())
        self.assertTrue(all(not (self.game / name).exists() for name in companions))
        self.assertEqual(unmanaged.read_bytes(), b"User settings")

    def test_reviewed_dtml_root_only_import_leaves_existing_companions_unmanaged(self) -> None:
        primary, companions = self._dtml_files()
        root = _write(self.game, "version.dll", primary)
        installed = _write(self.game, core._DTML_UPDATE_DLL.as_posix(), companions[core._DTML_UPDATE_DLL])
        package = core.import_foreign_dll_from_game(self.game, self.data)

        self.assertEqual(package.source_format, "proxy_version_dll")
        self.assertFalse((package.root_dir / core._DTML_UPDATE_DLL).exists())
        state = self._apply(package)
        alias, = state["managed_proxy_version_dlls"]
        self.assertEqual((self.game / alias).read_bytes(), primary)
        self.assertNotIn("managed_chainload_companions", state)

        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(root.read_bytes(), primary)
        self.assertEqual(installed.read_bytes(), primary)

    def test_reviewed_dtml_reuses_identical_preexisting_companions_without_owning_them(self) -> None:
        primary, companions = self._dtml_files()
        package = self._dtml_archive(primary, companions)
        for name, data in companions.items():
            _write(self.game, name.as_posix(), data)
        tree = self.game / core._DTML_UPDATE_DLL.parent.parent
        before = _image(tree)

        self.assertNotIn("managed_chainload_companions", self._apply(package))
        self.assertEqual(_image(tree), before)
        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(_image(tree), before)

    def test_reviewed_dtml_health_detects_exact_foreign_root_without_kit(self) -> None:
        primary, companions = self._dtml_files()
        _write(self.game, "version.dll", primary)
        with patch.object(core, "find_host_dll", return_value=None):
            status = self._inspect_game()
            self.assertTrue(status.foreign_host_dll)
            self.assertFalse(status.host_installed)
            self.assertEqual(status.chainload_dlls, ())
            self.assertEqual(self._dtml_health(), {"dtml_updater_missing", "dtml_startup_unverified"})

            _write(self.game, core._DTML_UPDATE_DLL.as_posix(), companions[core._DTML_UPDATE_DLL])
            self.assertEqual(self._dtml_health(), {"dtml_startup_unverified"})

    def test_reviewed_dtml_health_distinguishes_updater_and_primary_changes(self) -> None:
        primary, companions = self._dtml_files()
        state = self._apply(self._dtml_archive(primary, companions))
        alias, = state["managed_proxy_version_dlls"]
        updater = self.game / core._DTML_UPDATE_DLL
        self.assertEqual(self._dtml_health(), {"dtml_startup_unverified"})
        with patch.object(core, "STOCK_EXE_27290801_SHA256", self.stock_sha):
            self.assertEqual(self._dtml_health(), set())

        updater.write_bytes(make_synthetic_win64_dll(b"Different updater"))
        self.assertEqual(self._dtml_health(), {"dtml_updater_changed", "dtml_startup_unverified"})
        updater.unlink()
        updater.mkdir()
        self.assertEqual(self._dtml_health(), {"dtml_updater_changed", "dtml_startup_unverified"})
        updater.rmdir()
        updater.write_bytes(primary)

        primary_path = self.game / alias
        primary_path.write_bytes(make_synthetic_win64_dll(b"Different primary"))
        self.assertEqual(self._inspect_game().managed_chainload_dlls, (alias,))
        issues = self._dtml_health()
        self.assertIn("dtml_chainload_changed", issues)
        self.assertNotIn("dtml_startup_unverified", issues)
        primary_path.unlink()
        self.assertIn("dtml_chainload_changed", self._dtml_health())

    def test_reviewed_dtml_health_uses_current_chainloads_and_retains_alias_ownership(self) -> None:
        primary, companions = self._dtml_files()
        manual = _write(self.game, "user-manual.dll", make_synthetic_win64_dll(b"Manual proxy"))
        state = self._apply(self._dtml_archive(primary, companions), chainload_dlls=[manual.name])
        alias, = state["managed_proxy_version_dlls"]
        auto = _write(self.game, "dt_chainload_unmanaged.dll", make_synthetic_win64_dll(b"Discovered proxy"))
        config = self.game / core.CONFIG_FILENAME
        self.assertEqual(set(self._inspect_game().chainload_dlls), {alias, manual.name, auto.name})

        overlay = (
            f"{core.INGAME_HEADER}{sha256_file(config)}\n[enabled]\n\n[chainload]\n"
            f'"{alias}" = false\n"{auto.name}" = false\n'
        )
        _write(self.game, core.INGAME_CONFIG_FILENAME, overlay.encode())
        baseline = _image(self.game)
        status = self._inspect_game()
        self.assertEqual(status.chainload_dlls, (manual.name,))
        self.assertEqual(status.managed_chainload_dlls, (alias,))
        self.assertEqual(status.manual_chainload_dlls, (manual.name,))
        self.assertEqual(self._dtml_health(), {"dtml_chainload_inactive"})
        self.assertEqual(_image(self.game), baseline)

        config.write_bytes(config.read_bytes() + b"\n# Base file changed\n")
        self.assertEqual(set(self._inspect_game().chainload_dlls), {alias, manual.name, auto.name})
        self.assertEqual(self._dtml_health(), {"dtml_startup_unverified"})

        config.write_text('[chainload]\nauto_discover = false\n', encoding="utf-8")
        status = self._inspect_game()
        self.assertEqual(status.chainload_dlls, ())
        self.assertEqual(status.managed_chainload_dlls, (alias,))
        self.assertEqual(status.manual_chainload_dlls, (manual.name,))
        self.assertEqual(self._dtml_health(), {"dtml_chainload_inactive"})

    def test_reviewed_dtml_health_requires_exact_provider_bytes(self) -> None:
        self._dtml_files()
        clone = self._version_proxy("other-provider", b"ModLoaderApi\x00DT-MOD-LOADER-VERSION=2.4.0\x00different")
        state = self._apply(clone)
        alias, = state["managed_proxy_version_dlls"]
        _write(self.game, core._DTML_UPDATE_DLL.as_posix(), b"Unrelated bytes")

        self.assertIn(alias, self._inspect_game().chainload_dlls)
        self.assertEqual(self._dtml_health(), set())

    def test_reviewed_dtml_health_and_apply_detect_duplicate_exact_aliases(self) -> None:
        primary, _ = self._dtml_files()
        first = _write(self.game, "first-dtml.dll", primary)
        second = _write(self.game, "second-dtml.dll", primary)
        names = [first.name, second.name]
        self._apply(chainload_dlls=[first.name])
        self._expect_no_writes(r"DTML 2\.4\.0 would load twice", chainload_dlls=names)
        self.assertFalse(pending_deployment(self.data, self.game))

        config = self.game / core.CONFIG_FILENAME
        config.write_text(f'[chainload]\n"{first.name}" = true\n"{second.name}" = true\n', encoding="utf-8")
        self.assertEqual(self._inspect_game().chainload_dlls, tuple(names))
        self.assertIn("dtml_chainload_duplicate", self._dtml_health())

    def test_reviewed_dtml_health_apply_warns_for_manual_and_preserved_on_unverified_sha(self) -> None:
        primary, _ = self._dtml_files()
        _write(self.game, "dirttown.exe", b"Different executable with the same Steam build label")
        manual = _write(self.game, "manual-dtml.dll", primary)
        helper = _write(self.game, "helper.dll", make_synthetic_win64_dll(b"Unrelated manual DLL"))
        startup_warning = "DTML 2.4.0 startup is unverified on this executable"
        updater_warning = "optional updater copy is missing"
        with patch.object(core.steam, "detect_steam_branch", return_value=("staging", "27290801")):
            manual_result = self._apply(chainload_dlls=[manual.name])
            self.assertEqual(manual_result["chainload_dlls"], [manual.name])
            self.assertTrue(any(startup_warning in message for message in manual_result["warnings"]))
            self.assertTrue(any(updater_warning in message for message in manual_result["warnings"]))
            self.assertIn("dtml_startup_unverified", self._dtml_health())
            core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)

            _write(self.game, core.HOST_DLL_NAME, primary)
            preserved_result = self._apply(chainload_dlls=[helper.name])
            self.assertIn(core.PRESERVED_FOREIGN_HOST_NAME, preserved_result["chainload_dlls"])
            self.assertTrue(any(startup_warning in message for message in preserved_result["warnings"]))
            self.assertTrue(any(updater_warning in message for message in preserved_result["warnings"]))

            parked = self._apply(chainload_dlls=[helper.name], load_preserved_chainload=False)
            self.assertEqual(parked["chainload_dlls"], [helper.name])
            self.assertFalse(any(startup_warning in message or updater_warning in message for message in parked["warnings"]))

    def test_reviewed_dtml_rejects_changed_source_and_destination_before_writing(self) -> None:
        primary, companions = self._dtml_files()
        package = self._dtml_archive(primary, companions)
        alternate = core._DTML_UPDATE_DLL.as_posix()
        changed = make_synthetic_win64_dll(b"Different nested DLL")
        _write(package.root_dir, alternate, changed)
        self._expect_no_writes(r"DTML 2\.4\.0 companion .*version\.dll", package)
        _write(package.root_dir, alternate, primary)

        installed = _write(self.game, alternate, changed)
        self._expect_no_writes("An unmanaged or changed chainload companion already exists", package)
        self.assertEqual(installed.read_bytes(), changed)
        installed.unlink()
        self._apply(package)
        installed.write_bytes(changed)
        self._expect_no_writes("An unmanaged or changed chainload companion already exists", package)

    def test_reviewed_dtml_uninstall_ignores_a_different_digest_for_the_protected_dll(self) -> None:
        primary, companions = self._dtml_files()
        package = self._dtml_archive(primary, companions)
        state = self._apply(package)
        alternate = core._DTML_UPDATE_DLL.as_posix()
        replacement = make_synthetic_win64_dll(b"Locally managed nested DLL")
        target = _write(self.game, alternate, replacement)
        state["managed_chainload_companions"][alternate]["sha256"] = sha256_bytes(replacement)
        _write(self.game, core.STATE_FILENAME, json.dumps(state).encode("utf-8"))

        core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)
        self.assertEqual(target.read_bytes(), replacement)
        for name in companions.keys() - {core._DTML_UPDATE_DLL}:
            self.assertFalse((self.game / name).exists())

    def test_reviewed_dtml_rejects_a_generic_descriptor_for_the_nested_version_dll(self) -> None:
        primary, _ = self._dtml_files()
        alternate = core._DTML_UPDATE_DLL.as_posix()
        with self.assertRaisesRegex(ValueError, "[Pp]rotected chainload companion destination"):
            self._package("dtml-custom-declaration", {
                "version.dll": primary,
                "payload/update.dll": primary,
                core.CHAINLOAD_MANIFEST_FILENAME: json.dumps({
                    "schema": 1, "id": "ordinary-adapter", "companions": {"payload/update.dll": alternate},
                }),
            })

    def test_late_apply_failure_restores_game_profile_and_receipt(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        previous_official = self._official("old-site-mod")
        incoming_official = self._official("new-site-mod")
        self._apply(previous, previous_official)
        _write(self.game, "mods/previous/user.txt", b"user file in the old mod")
        _write(self.game, "mods/manual/keep.txt", b"unrelated mod")
        _write(self.profile, "mods/old-site-mod/notes.txt", b"user file in the old profile mod")
        _write(self.profile, "saves/current.save", b"player save")
        game_before, profile_before = _image(self.game), _image(self.profile)
        write = core.atomic_write

        def fail_after_receipt(path, data):
            write(path, data)
            if path == self.game / core.STATE_FILENAME:
                raise OSError("simulated receipt write failure")

        with patch.object(core, "atomic_write", side_effect=fail_after_receipt):
            with self.assertRaisesRegex(OSError, "simulated receipt write failure"):
                self._apply(incoming, incoming_official)
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)
        self.assertFalse((self.game / "mods/incoming").exists())
        self.assertFalse((self.profile / "mods/new-site-mod").exists())
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_save_switch_can_resume_after_deployment_commit(self) -> None:
        package = self._official("profile-mod")
        _write(self.kit, "stock-files-27290801.sha256", f"{self.stock_sha}  dirttown.exe\n".encode())
        state_path = self.game / core.STATE_FILENAME
        installed = self.profile / "mods/profile-mod/asset.txt"

        def deploy():
            return core.deploy_to_steam(
                self.game, [package], self.kit, self.data, self.kit,
                profile_dir=self.profile, backup_saves=False, switch_saves=True,
            )

        with patch.object(core.saves, "is_dirt_town_running", return_value=False):
            with patch.object(save_sets, "finish_save_switch", side_effect=OSError("save switch interrupted")):
                with self.assertRaisesRegex(OSError, "save switch interrupted"):
                    deploy()
            self.assertTrue(save_sets.has_pending_save_switch(self.profile))
            self.assertFalse(pending_deployment(self.data, self.game))
            self.assertEqual(installed.read_text(), "profile-mod")
            receipt = json.loads(state_path.read_text())
            self.assertEqual(receipt["managed_official_mods"], ["profile-mod"])
            result = deploy()

        self.assertTrue(result["save_switch"]["switched"])
        self.assertEqual(result["save_set_context"], receipt["save_set_context"])
        self.assertFalse(save_sets.has_pending_save_switch(self.profile))

    def test_interrupted_apply_can_be_recovered_from_the_cli(self) -> None:
        previous = self._native("previous")
        incoming = self._native("incoming")
        incoming_official = self._official("profile-addition")
        self._apply(previous)
        _write(self.game, "mods/previous/notes.txt", b"old files and edits")
        _write(self.profile, "saves/current.save", b"player save")
        game_before, profile_before = _image(self.game), _image(self.profile)

        child_script = """
import os
from pathlib import Path
import sys
from unittest.mock import patch
sys.path.insert(0, sys.argv[1])
import core

game, profile, data, kit = map(Path, sys.argv[2:6])
packages = {mod.id: mod for mod in core.discover_mods(kit, data)}
write = core.atomic_write
def cut_power(path, payload):
    if path == game / core.CONFIG_FILENAME:
        os._exit(87)
    write(path, payload)

builds = {sys.argv[6]: ("27290801", "stock-files-27290801.sha256")}
with patch.object(core, "KNOWN_STOCK_BUILDS", builds), patch.object(core, "atomic_write", cut_power):
    core.deploy_to_steam(game, [packages[sys.argv[7]], packages[sys.argv[8]]], kit, data,
                         Path(sys.argv[1]), profile_dir=profile, verify_depot=False, backup_saves=False)
"""
        child = subprocess.run(
            [sys.executable, "-c", child_script, str(LOADER_DIR), str(self.game), str(self.profile),
             str(self.data), str(self.kit), self.stock_sha, incoming.id, incoming_official.id],
            capture_output=True, text=True, timeout=20,
        )
        self.assertEqual(child.returncode, 87, child.stderr)
        self.assertTrue(pending_deployment(self.data, self.game))
        self.assertTrue((self.game / "mods/incoming/incoming.dll").is_file())
        self.assertTrue((self.profile / "mods/profile-addition/asset.txt").is_file())
        self.assertIn("pending_apply_recovery", {
            issue.code for issue in core.inspect_game(
                self.game, self.kit, LOADER_DIR, profile_dir=self.profile, data_dir=self.data,
            ).health_issues
        })
        with self.assertRaisesRegex(ValueError, "unfinished Apply"):
            self._apply(previous)
        with self.assertRaisesRegex(ValueError, "unfinished Apply"):
            core.uninstall_from_steam(self.game, self.data, self.profile, backup_saves=False)

        from main import main

        command = ["--data", str(self.data), "recover-apply", "--game", str(self.game)]
        with patch.object(core.saves, "is_dirt_town_running", return_value=False):
            self.assertEqual(main(command), 1)
            self.assertTrue(pending_deployment(self.data, self.game))
            self.assertEqual(main([*command, "--profile-dir", str(self.profile)]), 0)
        self.assertFalse(pending_deployment(self.data, self.game))
        self.assertEqual(_image(self.game), game_before)
        self.assertEqual(_image(self.profile), profile_before)
