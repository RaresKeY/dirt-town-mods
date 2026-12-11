"""Check that destination conflicts stop Apply before changing an installation."""

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import LOADER_DIR, make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
from verify import sha256_file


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

    def _native(self, mod_id: str) -> core.ModPackage:
        archive = self.root / f"{mod_id}.zip"
        make_synthetic_plugin_zip(archive, mod_id, mod_id, f"{mod_id}.dll", self.stock_sha)
        return core.import_mod_zip(archive, self.data)

    def _package(self, name: str, entries: dict[str, str]) -> core.ModPackage:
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

    def _apply(self, *mods: core.ModPackage, **options):
        return core.deploy_to_steam(
            self.game, list(mods), self.kit, self.data, LOADER_DIR,
            profile_dir=self.profile, verify_depot=False, backup_saves=False, **options,
        )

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
