from contextlib import redirect_stdout
import io
import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
import native_hooks


class TestNativeHooks(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        self.game = self.root / "game"
        self.kit = self.root / "kit"
        self.data = self.root / "data"
        self.catalog_dir = self.root / "loader"
        self.game.mkdir()
        self.catalog_dir.mkdir()
        (self.kit / "runtime").mkdir(parents=True)
        self.host = self.kit / "runtime/version.dll"
        self.host.write_bytes(make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.exe = self.game / "dirttown.exe"
        self.exe.write_bytes(b"exact game fixture")
        self.digest = core.sha256_file(self.exe)
        self.records = {}

    def add_package(self, name, sites):
        archive = self.root / f"{name}.zip"
        make_synthetic_plugin_zip(archive, name, name, f"{name}.dll", self.digest)
        package = core.import_mod_zip(archive, self.data)
        self.add_record(name, package.plugin_dll, sites)
        return package

    def add_record(self, mod_id, dll, sites):
        self.records[mod_id] = {"dll_sha256": core.sha256_file(dll), "sites": sites}

    def write_catalog(self):
        catalog = {"schema": 1, "release": "v0.6.8", "builds": {
            self.digest: {"build_id": "27184849", "mods": self.records},
        }}
        (self.catalog_dir / native_hooks.CATALOG_FILENAME).write_text(json.dumps(catalog), encoding="utf-8")

    def inspect(self, *packages, explicit_chainloads=False):
        return native_hooks.inspect_native_hooks(
            self.game, packages, self.kit, self.catalog_dir, explicit_chainloads=explicit_chainloads,
        )

    def test_host_roles_translate_only_exact_named_calls_between_verified_builds(self):
        host_sha = core.sha256_file(self.host)
        source_sha = "1" * 64

        def build(key, site, signature):
            return {
                "build_id": key,
                "host_call_roles": {"title_site": [site, signature]},
                "mods": {"<host>": {"dll_sha256": host_sha, "sites": [[site, 5, "hook_call", signature]]}},
            }

        source = build("27140130", 420, "2" * 64)
        dest = build("27290801", 200, "3" * 64)
        catalog = {"schema": 1, "release": "v" + core.LOADER_VERSION, "builds": {
            source_sha: source, self.digest: dest,
        }}

        def translate():
            (self.catalog_dir / native_hooks.CATALOG_FILENAME).write_text(json.dumps(catalog))
            return native_hooks.inspect_native_hooks(self.game, [], self.kit, self.catalog_dir, from_build="27140130")

        with patch.dict(core.KNOWN_STOCK_BUILDS, {
            source_sha: ("27140130", ""), self.digest: ("27290801", ""),
        }, clear=True):
            report = translate()
            item, = report.translations
            self.assertEqual((item.role, item.source.rva, item.destination.rva), ("title_site", 420, 200))
            self.assertIn("preview only", native_hooks.format_native_hooks(report))
            self.assertEqual(self.exe.read_bytes(), b"exact game fixture")
            source["host_call_roles"]["title_site"][1] = "4" * 64
            with self.assertRaisesRegex(ValueError, "audited target"):
                translate()
            source["host_call_roles"]["title_site"][1] = "2" * 64
            source["host_call_roles"]["other"] = [420, "2" * 64]
            with self.assertRaisesRegex(ValueError, "audited target"):
                translate()
            del source["host_call_roles"]["other"]
            source["mods"]["<host>"]["dll_sha256"] = "0" * 64
            with self.assertRaisesRegex(ValueError, "verified call roles"):
                translate()
            self.exe.write_bytes(b"other executable")
            with self.assertRaisesRegex(ValueError, "audited host"):
                translate()

    def test_exact_sites_distinguish_shared_exclusive_and_unknown_ranges(self):
        first_signature, different_signature = "a" * 64, "b" * 64
        self.add_record("<host>", self.host, [[100, 5, "hook_call", first_signature]])
        alpha = self.add_package("alpha", [
            [100, 5, "hook_call", first_signature], [108, 7, "hook_sdl_thunk", first_signature],
            [115, 2, "patch_bytes", first_signature], [120, 6, "hook_jump", None],
            [128, 2, "patch_bytes", None], [130, 7, "hook_sdl_thunk", first_signature],
        ])
        beta = self.add_package("beta", [
            [100, 5, "hook_call", first_signature], [108, 7, "hook_sdl_thunk", first_signature],
            [115, 2, "patch_bytes", first_signature], [117, 2, "patch_bytes", different_signature],
            [125, 2, "patch_bytes", different_signature], [128, 2, "patch_bytes", None],
            [130, 7, "hook_sdl_thunk", different_signature],
        ])
        self.write_catalog()
        report = self.inspect(alpha, beta, explicit_chainloads=True)
        package_overlaps = [item for item in report.overlaps if item.left.mod_id != "<host>"]
        self.assertEqual([(item.left.rva, item.right.rva, item.status) for item in package_overlaps], [
            (100, 100, "chainable"), (108, 108, "chainable"), (115, 115, "identical-patch"),
            (120, 125, "collision"), (128, 128, "unverified"), (130, 130, "collision"),
        ])
        self.assertEqual(sum(item.left.mod_id == "<host>" for item in report.overlaps), 2)
        self.assertEqual([item.status for item in report.coverage], ["audited"] * 3)
        summary = native_hooks.format_native_hooks(report)
        self.assertIn("Explicit chainloads have no native hook evidence", summary)
        self.assertIn("[chainable site] alpha and beta · 2 site(s)", summary)
        self.assertLess(summary.index("[conflicting ranges]"), summary.index("[chainable site]"))

        import main as cli

        args = ["--data", str(self.data), "--kit", str(self.kit), "native-hooks", "--game", str(self.game),
                "--mod", alpha.id, "--mod", beta.id, "--json"]
        with patch.object(cli, "LOADER_DIR", self.catalog_dir), redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cli.main(args), 0)
        self.assertEqual(len(json.loads(output.getvalue())["overlaps"]), len(report.overlaps))

    def test_changed_binary_and_unrecognized_build_have_no_verified_overlap(self):
        alpha = self.add_package("alpha", [[100, 5, "hook_call", "a" * 64]])
        beta = self.add_package("beta", [[100, 5, "hook_call", "a" * 64]])
        self.write_catalog()
        beta.plugin_dll.write_bytes(make_synthetic_win64_dll(b"different payload"))

        report = self.inspect(alpha, beta)
        self.assertEqual(report.build_id, "27184849")
        self.assertEqual(report.overlaps, ())
        self.assertEqual(report.coverage[1].status, "audited")
        self.assertIn("SHA-256 differs", report.coverage[2].detail)

        self.exe.write_bytes(b"other executable")
        report = self.inspect(alpha, beta)
        self.assertIsNone(report.build_id)
        self.assertEqual(report.overlaps, ())
        self.assertTrue(all(entry.status == "unverified" for entry in report.coverage))

    def test_report_rehashes_changed_dlls_despite_preserved_archive_timestamps(self):
        self.add_record("<host>", self.host, [[100, 5, "hook_call", "a" * 64]])
        alpha = self.add_package("alpha", [[100, 5, "hook_call", "a" * 64]])
        beta = self.add_package("beta", [[100, 5, "hook_call", "a" * 64]])
        self.write_catalog()

        for mod_id, dll in (("<host>", self.host), ("beta", beta.plugin_dll)):
            with self.subTest(mod_id=mod_id):
                old = time.time_ns() - core.RACILY_CLEAN_WINDOW_NS - 1_000_000_000
                os.utime(dll, ns=(old, old))
                original = dll.read_bytes()
                original_stat = dll.stat()
                original_digest = core.cached_sha256_file(dll)
                dll.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
                os.utime(dll, ns=(original_stat.st_atime_ns, original_stat.st_mtime_ns))
                self.assertNotEqual(core.sha256_file(dll), original_digest)
                self.assertEqual(core.cached_sha256_file(dll), original_digest)

                report = self.inspect(alpha, beta)

                evidence = next(item for item in report.coverage if item.mod_id == mod_id)
                self.assertEqual(evidence.status, "unverified")
                self.assertIn("SHA-256 differs", evidence.detail)
                self.assertTrue(all(mod_id not in (item.left.mod_id, item.right.mod_id)
                                    for item in report.overlaps))
                dll.write_bytes(original)

    def test_report_rehashes_executable_despite_preserved_archive_timestamp(self):
        self.add_record("<host>", self.host, [[100, 5, "hook_call", "a" * 64]])
        alpha = self.add_package("alpha", [[100, 5, "hook_call", "a" * 64]])
        self.write_catalog()
        old = time.time_ns() - core.RACILY_CLEAN_WINDOW_NS - 1_000_000_000
        os.utime(self.exe, ns=(old, old))
        original_stat = self.exe.stat()
        original_digest = core.cached_sha256_file(self.exe)
        original = self.exe.read_bytes()
        self.exe.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        os.utime(self.exe, ns=(original_stat.st_atime_ns, original_stat.st_mtime_ns))
        self.assertNotEqual(core.sha256_file(self.exe), original_digest)
        self.assertEqual(core.cached_sha256_file(self.exe), original_digest)

        report = self.inspect(alpha)

        self.assertIsNone(report.build_id)
        self.assertTrue(all(item.status == "unverified" for item in report.coverage))
        self.assertEqual(report.overlaps, ())

    def test_translation_rejects_a_source_role_missing_from_destination(self):
        host_sha = core.sha256_file(self.host)
        source_sha = "1" * 64
        signature = "a" * 64
        source_roles = {"title_site": [100, signature], "pause_end_card_site": [200, signature]}
        destination_roles = {"title_site": [300, signature]}

        def build(build_id, roles):
            return {"build_id": build_id, "host_call_roles": roles, "mods": {
                "<host>": {"dll_sha256": host_sha,
                           "sites": [[rva, 5, "hook_call", sig] for rva, sig in roles.values()]},
            }}

        catalog = {"schema": 1, "release": "v" + core.LOADER_VERSION, "builds": {
            source_sha: build("27140130", source_roles),
            self.digest: build("27290801", destination_roles),
        }}
        (self.catalog_dir / native_hooks.CATALOG_FILENAME).write_text(json.dumps(catalog))
        with patch.dict(core.KNOWN_STOCK_BUILDS, {
            source_sha: ("27140130", ""), self.digest: ("27290801", ""),
        }, clear=True):
            with self.assertRaisesRegex(ValueError, "destination.*pause_end_card_site"):
                native_hooks.inspect_native_hooks(
                    self.game, [], self.kit, self.catalog_dir, from_build="27140130",
                )

    def test_invalid_site_cannot_count_as_audited_coverage(self):
        alpha = self.add_package("alpha", [[100, 6, "hook_call", "a" * 64]])
        self.write_catalog()

        report = self.inspect(alpha)

        self.assertEqual(report.coverage[1].status, "unverified")
        self.assertIn("invalid hook", report.coverage[1].detail)
        self.assertEqual(report.overlaps, ())
