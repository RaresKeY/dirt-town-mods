"""Check current Apply inputs, ordinary updates, and unchanged output reuse.

All executable-looking files are inert first-party test fixtures; no DLL runs.
"""
from contextlib import contextmanager
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from tests.test_loader import make_synthetic_plugin_zip, make_synthetic_win64_dll

import core
from deployment_journal import pending_deployment
from verify import sha256_bytes, sha256_file


class TestDeployContentIdentity(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.game = self.root / "game"
        self.kit = self.root / "kit"
        self.data = self.root / "data"
        self.profile = self.root / "profile"
        self.loader = self.root / "loader"
        for path in (self.game, self.kit / "runtime", self.profile, self.loader):
            path.mkdir(parents=True)
        exe = self._write(self.game / "dirttown.exe", b"inert stock executable")
        self._write(self.kit / "runtime/version.dll",
                    make_synthetic_win64_dll(core.OWN_HOST_SIGNATURE))
        self.stock_sha = sha256_file(exe)
        manifest = "stock-files.sha256"
        self._write(self.loader / manifest, f"{self.stock_sha}  dirttown.exe\n".encode())
        self.enterContext(patch.object(core, "KNOWN_STOCK_BUILDS", {
            self.stock_sha: ("27184849", manifest),
        }))

    def _write(self, path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def _native(self, provider=None):
        archive = self.root / "sample.zip"
        make_synthetic_plugin_zip(archive, "sample", "Sample", "sample.dll",
                                  self.stock_sha, provider_bytes=provider)
        mod = core.import_mod_zip(archive, self.data)
        asset = self._write(mod.root_dir / "assets/message.txt", b"first asset revision")
        manifest = json.loads((mod.root_dir / "mod.json").read_text())
        manifest["assets"] = ["assets/message.txt"]
        (mod.root_dir / "mod.json").write_text(json.dumps(manifest))
        return core.load_mod_manifest(mod.root_dir), asset

    def _provider_fixture(self):
        content = make_synthetic_win64_dll(b"inert provider fixture")
        source = self._write(self.root / "nvngx_dlss.dll", content)
        mod, asset = self._native(provider=content)
        return mod, asset, source, content

    def _apply(self, *mods, **options):
        return core.deploy_to_steam(
            self.game, list(mods), self.kit, self.data, self.loader,
            profile_dir=self.profile, backup_saves=False, **options,
        )

    def _image(self):
        return {path.relative_to(self.game).as_posix(): path.read_bytes()
                for path in self.game.rglob("*") if path.is_file()}

    @contextmanager
    def _unreadable(self, target):
        """Model an ordinary temporary source-read failure without changing metadata."""
        original_io_open = io.open
        original_os_open = os.open

        def same_path(value):
            return isinstance(value, (str, bytes, os.PathLike)) and Path(os.fsdecode(value)) == target

        def io_open(file, mode="r", *args, **kwargs):
            if same_path(file) and ("r" in mode or "+" in mode):
                raise PermissionError("Fixture source temporarily unreadable")
            return original_io_open(file, mode, *args, **kwargs)

        # Windows Python exposes the access flags but has no O_ACCMODE.
        access_mask = os.O_WRONLY | os.O_RDWR

        def os_open(file, flags, *args, **kwargs):
            if same_path(file) and (flags & access_mask) == os.O_RDONLY:
                raise PermissionError("Fixture source temporarily unreadable")
            return original_os_open(file, flags, *args, **kwargs)

        with patch.object(io, "open", side_effect=io_open), patch.object(os, "open", side_effect=os_open):
            yield

    def _assert_failed_apply_preserved_game(self, source, mod, **options):
        before = self._image()
        with self._unreadable(source):
            with self.assertRaisesRegex(OSError, "temporarily unreadable"):
                self._apply(mod, **options)
        self.assertEqual(self._image(), before)
        self.assertFalse(pending_deployment(self.data, self.game))

    def test_reapply_does_not_claim_success_with_unreadable_selected_asset(self):
        mod, asset = self._native()
        self._apply(mod)
        self._assert_failed_apply_preserved_game(asset, mod)

    def test_reapply_validates_supplied_provider_before_reusing_output(self):
        mod, _, source, _ = self._provider_fixture()
        self._apply(mod, provider_paths={"ngx": source})
        self._assert_failed_apply_preserved_game(source, mod, provider_paths={"ngx": source})

    def test_reapply_validates_reused_provider_before_success(self):
        mod, _, source, _ = self._provider_fixture()
        self._apply(mod, provider_paths={"ngx": source})
        self._assert_failed_apply_preserved_game(self.game / "nvngx_dlss.dll", mod)

    def test_ordinary_asset_and_manifest_edits_are_applied(self):
        mod, asset = self._native()
        self._apply(mod)
        asset.write_bytes(b"updated ordinary asset revision")
        manifest_path = mod.root_dir / "mod.json"
        manifest = json.loads(manifest_path.read_text())
        manifest["version"] = "0.2.1"
        manifest_path.write_text(json.dumps(manifest))
        updated = core.load_mod_manifest(mod.root_dir)
        self._apply(updated)
        self.assertEqual((self.game / "mods/sample/assets/message.txt").read_bytes(), asset.read_bytes())
        self.assertEqual((self.game / "mods/sample/mod.json").read_bytes(), manifest_path.read_bytes())

    def test_ordinary_provider_selection_mismatch_fails_before_writes(self):
        mod, _, source, _ = self._provider_fixture()
        self._apply(mod, provider_paths={"ngx": source})
        before = self._image()
        source.write_bytes(b"different ordinary selected file")
        with self.assertRaisesRegex(ValueError, "Expected Test NVIDIA DLSS"):
            self._apply(mod, provider_paths={"ngx": source})
        self.assertEqual(self._image(), before)

    def test_supplied_provider_restores_an_ordinary_changed_output(self):
        mod, _, source, content = self._provider_fixture()
        self._apply(mod, provider_paths={"ngx": source})
        target = self.game / "nvngx_dlss.dll"
        target.write_bytes(b"outdated provider copy")
        self._apply(mod, provider_paths={"ngx": source})
        self.assertEqual(target.read_bytes(), content)

    def test_ordinary_proxy_update_records_its_deployed_content(self):
        archive = self.root / "proxy.zip"
        with ZipFile(archive, "w") as zipped:
            zipped.writestr("version.dll", make_synthetic_win64_dll(b"inert proxy revision one"))
        mod = core.import_mod_zip(archive, self.data)
        state = self._apply(mod)
        alias = state["managed_proxy_version_dlls"][0]
        source = mod.root_dir / "version.dll"
        content = make_synthetic_win64_dll(b"inert proxy revision two")
        source.write_bytes(content)
        state = self._apply(mod)
        self.assertEqual((self.game / alias).read_bytes(), content)
        self.assertEqual(state["proxy_version_alias_sha256"][alias], sha256_bytes(content))

    def test_validated_unchanged_assets_and_provider_are_not_rewritten(self):
        mod, asset, source, _ = self._provider_fixture()
        self._apply(mod, provider_paths={"ngx": source})
        targets = [self.game / "mods/sample/mod.json",
                   self.game / "mods/sample/assets/message.txt",
                   self.game / "nvngx_dlss.dll"]
        before = {p: (p.stat().st_ino, p.stat().st_mtime_ns, p.read_bytes()) for p in targets}
        for providers in ({"ngx": source}, {}):
            with self.subTest(providers=bool(providers)):
                self._apply(mod, provider_paths=providers)
                self.assertEqual({p: (p.stat().st_ino, p.stat().st_mtime_ns, p.read_bytes()) for p in targets},
                                 before)


if __name__ == "__main__":
    unittest.main()
