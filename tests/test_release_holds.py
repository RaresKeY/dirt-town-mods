"""Release holds exclude downloads without weakening source/profile auditing."""
from __future__ import annotations

import contextlib
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import build_release as br
import verify_plugin_offsets as offsets


class ReleaseHoldTests(unittest.TestCase):
    def test_default_discovery_omits_held_download(self):
        plugins, shader_packs = br.discover_release_specs()
        self.assertNotIn("resolution-picker", {s.slug for s in (*plugins, *shader_packs)})
        self.assertIn("resolution-picker", offsets.AUDITED_MODS)

    def test_explicit_filter_cannot_silently_drop_unavailable_slugs(self):
        for slug in ("resolution-picker", "typo"):
            with self.subTest(slug=slug), tempfile.TemporaryDirectory() as directory:
                dest = Path(directory) / "dist"
                args = ["build_release.py", "--out", str(dest), "--only", "asset-overlay", "--only", slug]
                with patch.object(sys, "argv", args), contextlib.redirect_stderr(io.StringIO()) as stderr:
                    with self.assertRaises(SystemExit) as failure:
                        br.main()
                self.assertEqual(failure.exception.code, 2)
                self.assertIn(f"Unknown or held release targets: {slug}", stderr.getvalue())
                self.assertFalse(dest.exists())

    def test_direct_held_package_rejected_before_loading_builder(self):
        spec = br.PluginReleaseSpec("resolution-picker", "dirt-town-resolution-picker", False)
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(br, "_load_module", side_effect=AssertionError("builder was reached")):
                with self.assertRaisesRegex(ValueError, "held.*resolution-picker"):
                    br.build_plugin_zip(spec, Path(directory), Path(directory), None)

    def _fixture(self, root: Path, *, include_held=False, include_eligible=True):
        """Opaque DLL bytes suffice: this fixture tests receipts/source identity, not PE parsing."""
        dist = root / "dist"
        dist.mkdir()
        revision = "a" * 40
        version = "0.7.1-rc1"
        host = b"synthetic host identity"
        mod_ids = (["asset-overlay"] if include_eligible else []) + (["resolution-picker"] if include_held else [])
        payloads = {mod_id: (mod_id + " synthetic DLL identity").encode() for mod_id in mod_ids}
        manifests = {
            mod_id: json.dumps({"id": mod_id, "plugin": {"dll": mod_id + ".dll"}}).encode()
            for mod_id in mod_ids
        }
        for mod_id in ("asset-overlay", "resolution-picker"):
            source = root / "mods" / mod_id / "src" / "plugin_main.cpp"
            source.parent.mkdir(parents=True)
            source.write_text("// synthetic native source: " + mod_id + "\n")
            if mod_id in mod_ids:
                br.write_zip(dist / (mod_id + ".zip"), {
                    "mod.json": (manifests[mod_id], 0o644),
                    mod_id + ".dll": (payloads[mod_id], 0o644),
                    "src/plugin_main.cpp": (source.read_bytes(), 0o644),
                })
        pins = "".join(f"{hashlib.sha256(value).hexdigest()}  {name}\n" for name, value in sorted({
            "version.dll": host, **{mod_id + ".dll": payloads[mod_id] for mod_id in mod_ids}
        }.items())).encode()
        # Both bundle variants share exact host, mod payloads and the offline pin catalog.
        for suffix in ("", "-windows-x64"):
            entries = {
                "runtime/version.dll": (host, 0o644),
                "loader/first-party-dlls.sha256": (pins, 0o644),
            }
            for mod_id in mod_ids:
                entries[f"mods/{mod_id}/mod.json"] = manifests[mod_id], 0o644
                entries[f"mods/{mod_id}/{mod_id}.dll"] = payloads[mod_id], 0o644
            br.write_zip(dist / f"dirt-town-all-mods-bundle-{version}-b27184849{suffix}.zip", entries)
        br.write_zip(dist / f"dirt-town-native-mod-loader-runtime-{version}-b27184849.zip", {
            "runtime/version.dll": (host, 0o644),
            "README.md": (f"[host](https://example.invalid/tree/{revision}/host)".encode(), 0o644),
        })
        (dist / "SHA256SUMS").write_text("".join(
            f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(dist.glob("*.zip"))
        ))
        return dist, revision

    def test_catalog_receipts_accept_complete_nonheld_release(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dist, revision = self._fixture(root)
            with patch.object(offsets, "ROOT", root), patch.object(
                offsets, "AUDITED_MODS", ("asset-overlay", "resolution-picker")
            ):
                result = offsets._release_dlls(dist, "v0.7.1-rc1", revision)
            self.assertEqual(set(result), {"<host>", "asset-overlay"})

    def test_catalog_receipts_still_require_every_nonheld_mod(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dist, revision = self._fixture(root, include_eligible=False)
            with patch.object(offsets, "ROOT", root), patch.object(
                offsets, "AUDITED_MODS", ("asset-overlay", "resolution-picker")
            ):
                with self.assertRaisesRegex(ValueError, "Missing standalone.*asset-overlay"):
                    offsets._release_dlls(dist, "v0.7.1-rc1", revision)

    def test_catalog_receipts_reject_held_standalone(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dist, revision = self._fixture(root, include_held=True)
            with patch.object(offsets, "ROOT", root), patch.object(
                offsets, "AUDITED_MODS", ("asset-overlay", "resolution-picker")
            ):
                with self.assertRaisesRegex(ValueError, "held.*resolution-picker"):
                    offsets._release_dlls(dist, "v0.7.1-rc1", revision)

    def test_catalog_omits_held_sites_after_all_profiles_are_audited(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            exe = base / "synthetic.exe"
            exe.write_bytes(b"synthetic stock identity")
            digest = hashlib.sha256(exe.read_bytes()).hexdigest()
            ops = [SimpleNamespace(mod=mod_id, kind="hook_call", rva=0x100, length=5)
                   for mod_id in ("asset-overlay", "resolution-picker")]
            with patch.object(offsets, "_verify_catalog_sources", return_value="a" * 40), \
                 patch.object(offsets, "_release_dlls", return_value={"<host>": "b" * 64, "asset-overlay": "c" * 64}), \
                 patch.object(offsets, "SHA_TO_BUILD", {digest: "synthetic"}), \
                 patch.object(offsets, "verify_exe", return_value=0) as verify_exe, \
                 patch.object(offsets, "collect_plugin_ops", return_value=(ops, {}, [])) as collect, \
                 patch.object(offsets, "host_hook_ops", return_value=[]), \
                 patch.object(offsets, "host_call_roles", return_value={}), \
                 patch.object(offsets, "_hook_signature", return_value=None):
                output = base / "catalog.json"
                offsets.write_hook_catalog(output, "v0.7.1-rc1", base, [exe], "a" * 40)
                verify_exe.assert_called_once_with(exe, forced_build="synthetic")
                collect.assert_called_once_with("synthetic")
            result = json.loads(output.read_text())
            self.assertEqual(set(result["builds"][digest]["mods"]), {"<host>", "asset-overlay"})


if __name__ == "__main__":
    unittest.main()
