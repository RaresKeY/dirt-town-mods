"""Unit tests for Dirt Town Visual Overhaul manifest, conflicts, loader multi-lane deployment, and release packaging."""

from __future__ import annotations

import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
SCRIPTS_DIR = ROOT / "scripts"
sys.path.insert(0, str(LOADER_DIR))
sys.path.insert(0, str(SCRIPTS_DIR))

import build_release  # noqa: E402
import core  # noqa: E402
import dxilpatch  # noqa: E402
from verify import sha256_bytes  # noqa: E402


def _make_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


def _make_synthetic_dtmat(width: int = 16, layers: int = 16, version: int = 2) -> bytes:
    mips = width.bit_length()
    if version == 2:
        one_layer = sum(((max(1, width >> m) + 3) // 4) ** 2 * 16 for m in range(mips))
    else:
        one_layer = sum((width >> m) * (width >> m) * 4 for m in range(mips))
    total = one_layer * layers * 2
    hdr = struct.pack("<4s7I", b"DTMT", version, width, width, layers, mips, 2, total)
    return hdr + (b"\x80" * total)


class TestVisualOverhaul(unittest.TestCase):
    def test_visual_packs_agree_on_supported_builds_and_shader_reuse(self) -> None:
        required = {"27700264", "27634278", "27601761", "27535554", "27489676", "27427751", "27397682", "27366926", "27314317", "27290801", "27267753", "27184849", "27140130"}
        for slug in ("visual-overhaul", "materials", "heavy-shaders", "flowing-water"):
            with self.subTest(slug=slug):
                root = ROOT / "mods" / slug
                meta = json.loads((root / "mod.json").read_text(encoding="utf-8"))
                builds = meta["supported_steam_builds"]
                self.assertTrue(required.issubset(builds))
                by_digest = dict(zip(meta["supported_exe_sha256"], builds, strict=True))
                self.assertEqual(len(by_digest), len(builds))
                for digest, build_id in by_digest.items():
                    self.assertEqual(core.KNOWN_STOCK_BUILDS[digest][0], build_id)
                if slug == "flowing-water":
                    continue
                with patch.object(sys, "path", list(sys.path)):
                    installer = build_release._load_module(f"{slug}_installer_test", root / "install.py")
                self.assertEqual(installer.KNOWN_EXE_SHAS, by_digest)
                with tempfile.TemporaryDirectory() as td:
                    shaders = Path(td)
                    baseline, current = b"DXBC-main", b"DXBC-staging2"
                    (shaders / "grass_vs.dxil").write_bytes(current)
                    for suffix, stock in (("", baseline), (".27314317", current)):
                        (shaders / f"grass_vs{suffix}.dxilpatch").write_bytes(
                            dxilpatch.build_dxil_patch(stock, b"DXBC-mod")
                        )
                    for build_id in ("27366926", "27397682", "27427751", "27489676", "27535554", "27601761", "27634278", "27700264"):
                        chosen = installer.select_patches(shaders, shaders, build_id)
                        self.assertEqual(chosen["grass_vs"].name, "grass_vs.27314317.dxilpatch")
                        self.assertEqual(dxilpatch.apply_dxil_patch(current, chosen["grass_vs"].read_bytes()), b"DXBC-mod")
                    (shaders / "grass_vs.dxil").write_bytes(b"DXBC-different")
                    output = shaders / "output"
                    with self.assertRaisesRegex(ValueError, "Stock DXIL SHA-256 mismatch"):
                        installer.reconstruct_dir(shaders, shaders, output, "27489676")
                    self.assertFalse((output / "grass_vs.dxil").exists())

    def test_manifest_conflict_symmetry_and_shipped_presets(self) -> None:
        vo_dir = ROOT / "mods" / "visual-overhaul"
        vo_meta = json.loads((vo_dir / "mod.json").read_text(encoding="utf-8"))
        mat_meta = json.loads((ROOT / "mods/materials/mod.json").read_text(encoding="utf-8"))
        hvy_meta = json.loads((ROOT / "mods/heavy-shaders/mod.json").read_text(encoding="utf-8"))

        self.assertEqual(vo_meta["schema"], 2)
        self.assertEqual(vo_meta["id"], "visual-overhaul")
        self.assertEqual(vo_meta["name"], "Dirt Town Visual Overhaul")
        self.assertEqual(vo_meta["version"], "1.0.9")
        self.assertEqual(vo_meta["plugin"]["dll"], "visual_overhaul.dll")
        self.assertEqual(vo_meta["plugin"]["abi_version"], 1)
        self.assertEqual(vo_meta["plugin"]["priority"], 38)

        sp = vo_meta["shader_pack"]
        self.assertEqual(sp["patches_dir"], "patches")
        self.assertEqual(sp["clean_patches_dir"], "clean_patches")
        self.assertEqual(sp["procedural_patches_dir"], "procedural_patches")
        self.assertEqual(sp["presets_dir"], "presets")
        self.assertEqual(sp["atlas"], "materials.dtmat")
        self.assertEqual(sp["priority"], 110)

        # Symmetric 3-way conflict among visual-overhaul, materials, heavy-shaders
        self.assertEqual(set(vo_meta["conflicts"]), {"materials", "heavy-shaders"})
        self.assertIn("visual-overhaul", mat_meta["conflicts"])
        self.assertIn("heavy-shaders", mat_meta["conflicts"])
        self.assertIn("visual-overhaul", hvy_meta["conflicts"])
        self.assertIn("materials", hvy_meta["conflicts"])
        self.assertIn("vehicle-optimization", vo_meta["recommended"])

        # Shipped user-editable presets exist and are valid TOML
        presets_dir = vo_dir / "presets"
        soil = core._parse_toml_tolerant((presets_dir / "natural-soil.toml").read_text(encoding="utf-8"))
        settings = soil["visual_overhaul"]
        self.assertEqual((settings["ground"], settings["particles"]), ("stock", "stock"))
        self.assertEqual((settings["vehicles"], settings["foliage"], settings["grass"]), ("clean", "pbr", "v5"))
        expected_presets = {
            "natural-soil.toml",
            "clean-meadow.toml",
            "heavy-industrial.toml",
            "performance-no-grass.toml",
            "procedural-zero-vram.toml",
        }
        actual_presets = {p.name for p in presets_dir.glob("*.toml")}
        self.assertEqual(actual_presets, expected_presets)
        for name in expected_presets:
            text = (presets_dir / name).read_text(encoding="utf-8")
            self.assertIn("[visual_overhaul]", text)
            self.assertIn("name =", text)
        self.assertIn("glass = false", (presets_dir / "clean-meadow.toml").read_text(encoding="utf-8"))
        self.assertTrue((vo_dir / "install.py").is_file())

    def test_loader_clean_patches_and_presets_reconstruct_deploy_uninstall(self) -> None:
        stock_exe = b"SYNTH_STOCK_EXE_VO_" + bytes(range(64))
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_mesh = b"DXBC" + bytes((i * 19 + 3) & 0xFF for i in range(512))
        stock_terr = b"DXBC" + bytes((i * 29 + 11) & 0xFF for i in range(512))
        stock_grass = b"DXBC" + bytes((i * 41 + 5) & 0xFF for i in range(512))

        heavy_mesh = b"DXBC" + b"HEAVY_MESH_VO___" + stock_mesh[20:]
        clean_mesh = b"DXBC" + b"CLEAN_MESH_VO___" + stock_mesh[20:]
        clean_grass = b"DXBC" + b"CLEAN_GRASS_VO__" + stock_grass[20:]
        proc_terr = b"DXBC" + b"PROC_TERR_VO____" + stock_terr[20:]

        atlas_bytes = _make_synthetic_dtmat(width=16, layers=16, version=2)

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(_make_win64_dll(b"HOST"))

            game_dir = root / "Dirt Town"
            (game_dir / "shaders").mkdir(parents=True)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "shaders/mesh_fs.dxil").write_bytes(stock_mesh)
            (game_dir / "shaders/terrain_fs.dxil").write_bytes(stock_terr)
            (game_dir / "shaders/grass_fs.dxil").write_bytes(stock_grass)
            data_dir = root / "data"

            manifest = {
                "schema": 2,
                "id": "visual-overhaul",
                "name": "Dirt Town Visual Overhaul",
                "version": "1.0.0",
                "summary": "Unified Visual Overhaul",
                "steam_app_id": "5275590",
                "steam_build_id": "27184849",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "visual_overhaul.dll", "abi_version": 1, "priority": 38},
                "shader_pack": {
                    "patches_dir": "patches",
                    "clean_patches_dir": "clean_patches",
                    "procedural_patches_dir": "procedural_patches",
                    "presets_dir": "presets",
                    "atlas": "materials.dtmat",
                    "priority": 110,
                },
                "conflicts": ["materials", "heavy-shaders"],
                "recommended": ["vehicle-optimization"],
                "providers": [],
            }

            vo_zip = root / "visual-overhaul.zip"
            with zipfile.ZipFile(vo_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(manifest, indent=2))
                zf.writestr("visual_overhaul.dll", _make_win64_dll(b"VO_RT"))
                zf.writestr("patches/mesh_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_mesh, heavy_mesh))
                zf.writestr("clean_patches/mesh_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_mesh, clean_mesh))
                zf.writestr("clean_patches/grass_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_grass, clean_grass))
                zf.writestr("procedural_patches/terrain_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_terr, proc_terr))
                zf.writestr("presets/clean-meadow.toml", 'name = "Clean Meadow"\n[visual_overhaul]\nvehicles = "clean"\n')
                zf.writestr("materials.dtmat", atlas_bytes)

            pkg = core.import_mod_zip(vo_zip, data_dir)
            self.assertTrue(pkg.is_plugin)
            self.assertTrue(pkg.is_shader_pack)
            assert pkg.shader_pack is not None
            self.assertEqual(pkg.shader_pack.clean_patches_dir, "clean_patches")
            self.assertEqual(len(pkg.shader_pack.clean_patch_files), 2)
            self.assertEqual(pkg.shader_pack.procedural_patches_dir, "procedural_patches")
            self.assertEqual(len(pkg.shader_pack.procedural_patch_files), 1)
            self.assertEqual(pkg.shader_pack.presets_dir, "presets")
            self.assertEqual(pkg.shader_pack.preset_files, ("presets/clean-meadow.toml",))

            summary = core.format_mod_summary(pkg)
            self.assertIn("2 clean", summary)
            self.assertIn("1 procedural", summary)

            # Deploy reconstructs all 3 shader lanes + copies presets/ + atlas!
            state = core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            self.assertEqual(state["enabled_mods"], ["visual-overhaul"])
            mod_dst = game_dir / "mods/visual-overhaul"
            self.assertEqual((mod_dst / "shaders/mesh_fs.dxil").read_bytes(), heavy_mesh)
            self.assertEqual((mod_dst / "shaders_clean/mesh_fs.dxil").read_bytes(), clean_mesh)
            self.assertEqual((mod_dst / "shaders_clean/grass_fs.dxil").read_bytes(), clean_grass)
            self.assertEqual((mod_dst / "shaders_procedural/terrain_fs.dxil").read_bytes(), proc_terr)
            self.assertTrue((mod_dst / "presets/clean-meadow.toml").is_file())
            self.assertEqual((mod_dst / "materials.dtmat").read_bytes(), atlas_bytes)

            # User-created custom preset in game_dir survives a re-deploy!
            user_preset = mod_dst / "presets/my-custom.toml"
            user_preset.write_text('name = "My Custom"\n[visual_overhaul]\ngrass = "hidden"\n', encoding="utf-8")
            core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            self.assertTrue(user_preset.is_file())

            # Plant dt_visual_overhaul.toml + .tmp and confirm uninstall removes them cleanly.
            (game_dir / core.VISUAL_OVERHAUL_CONFIG_FILENAME).write_text("[visual_overhaul]\nmaster = true\n", encoding="utf-8")
            (game_dir / (core.VISUAL_OVERHAUL_CONFIG_FILENAME + ".tmp")).write_text("tmp", encoding="utf-8")
            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((game_dir / core.VISUAL_OVERHAUL_CONFIG_FILENAME).exists())
            self.assertFalse((game_dir / (core.VISUAL_OVERHAUL_CONFIG_FILENAME + ".tmp")).exists())
            self.assertFalse(mod_dst.exists())
            self.assertEqual((game_dir / "shaders/mesh_fs.dxil").read_bytes(), stock_mesh)

            # Reject raw .dxil in clean_patches_dir
            bad_zip = root / "bad-vo.zip"
            with zipfile.ZipFile(bad_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(manifest, indent=2))
                zf.writestr("visual_overhaul.dll", _make_win64_dll(b"VO_RT"))
                zf.writestr("patches/mesh_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_mesh, heavy_mesh))
                zf.writestr("clean_patches/illegal.dxil", b"DXBC" + b"\x00" * 60)
                zf.writestr("procedural_patches/terrain_fs.dxilpatch", dxilpatch.build_dxil_patch(stock_terr, proc_terr))
                zf.writestr("presets/clean-meadow.toml", 'name = "Clean"\n')
                zf.writestr("materials.dtmat", atlas_bytes)
            with self.assertRaisesRegex(ValueError, "Raw .dxil"):
                core.import_mod_zip(bad_zip, data_dir)

    def test_build_release_discovers_and_packages_visual_overhaul(self) -> None:
        _, shader_packs = build_release.discover_release_specs(ROOT)
        by_slug = {sp.slug: sp for sp in shader_packs}
        self.assertEqual(build_release.KNOWN_SHADER_SUBDIRS.get("visual-overhaul"), "visual-overhaul")
        self.assertIn("visual-overhaul", by_slug)
        vo = by_slug["visual-overhaul"]
        self.assertEqual(vo.source_subdir, "visual-overhaul")
        self.assertTrue(vo.has_atlas)
        self.assertTrue(vo.has_plugin)
        self.assertTrue(vo.needs_dxc)
        self.assertEqual(vo.clean_subdir, "shaders_clean")
        self.assertEqual(vo.procedural_subdir, "shaders_procedural")
        self.assertEqual(vo.presets_dir, "presets")

        # Verify build_shader_pack_zip packages patches/, clean_patches/, procedural_patches/, presets/, and atlas.
        stock_mesh = b"DXBC" + bytes((i * 17 + 1) & 0xFF for i in range(256))
        stock_terr = b"DXBC" + bytes((i * 23 + 9) & 0xFF for i in range(256))
        heavy_mesh = b"DXBC" + b"HVY_" + stock_mesh[8:]
        clean_mesh = b"DXBC" + b"CLN_" + stock_mesh[8:]
        proc_terr = b"DXBC" + b"PRC_" + stock_terr[8:]
        atlas_bytes = _make_synthetic_dtmat(width=16, layers=16, version=2)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            stock_dir = root / "stock"
            stock_dir.mkdir()
            (stock_dir / "mesh_fs.dxil").write_bytes(stock_mesh)
            (stock_dir / "terrain_fs.dxil").write_bytes(stock_terr)

            mat_build = root / "mat_build"
            (mat_build / "visual-overhaul/shaders").mkdir(parents=True)
            (mat_build / "visual-overhaul/shaders_clean").mkdir(parents=True)
            (mat_build / "visual-overhaul/shaders_procedural").mkdir(parents=True)
            (mat_build / "visual-overhaul/shaders/mesh_fs.dxil").write_bytes(heavy_mesh)
            (mat_build / "visual-overhaul/shaders_clean/mesh_fs.dxil").write_bytes(clean_mesh)
            (mat_build / "visual-overhaul/shaders_procedural/terrain_fs.dxil").write_bytes(proc_terr)
            (mat_build / "visual-overhaul/materials.dtmat").write_bytes(atlas_bytes)

            out_dir = root / "out"
            work_dir = root / "work"
            out_dir.mkdir()
            work_dir.mkdir()

            def _fake_load_module(name: str, path: Path):
                mod = orig_load(name, path)
                def _fake_dll(output_dll: Path, dxc: Path | None = None, dxc_dir: Path | None = None) -> Path:
                    output_dll.parent.mkdir(parents=True, exist_ok=True)
                    output_dll.write_bytes(_make_win64_dll(b"VO_TEST"))
                    return output_dll
                mod.build_plugin_dll = _fake_dll
                return mod

            orig_load = build_release._load_module
            with patch.object(build_release, "_load_module", side_effect=_fake_load_module):
                zip_path = build_release.build_shader_pack_zip(
                    vo, stock_dir, mat_build, out_dir, work_dir, allow_single_build_dev=True
                )

            with zipfile.ZipFile(zip_path, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("visual_overhaul.dll", names)
                self.assertIn("install.py", names)
                self.assertIn("materials.dtmat", names)
                self.assertIn("patches/mesh_fs.dxilpatch", names)
                self.assertIn("clean_patches/mesh_fs.dxilpatch", names)
                self.assertIn("procedural_patches/terrain_fs.dxilpatch", names)
                self.assertIn("presets/clean-meadow.toml", names)
                self.assertIn("presets/heavy-industrial.toml", names)
                self.assertIn("presets/performance-no-grass.toml", names)
                self.assertIn("presets/procedural-zero-vram.toml", names)

    def test_standalone_installer_dual_build_and_optional_legacy_shaders(self) -> None:
        installer = build_release._load_module(
            "vo_installer_test", ROOT / "mods/visual-overhaul/install.py"
        )
        stock_exe_new = b"SYNTH_EXE_27184849_" + bytes(range(64))
        stock_exe_old = b"SYNTH_EXE_27140130_" + bytes(range(64))
        stock_mesh = b"DXBC" + bytes((i * 19 + 3) & 0xFF for i in range(256))
        stock_glass = b"DXBC" + bytes((i * 31 + 7) & 0xFF for i in range(256))
        stock_terr = b"DXBC" + bytes((i * 43 + 11) & 0xFF for i in range(256))
        heavy_mesh = b"DXBC" + b"HVY_" + stock_mesh[8:]
        heavy_glass = b"DXBC" + b"GLS_" + stock_glass[8:]
        clean_mesh = b"DXBC" + b"CLN_" + stock_mesh[8:]
        proc_terr = b"DXBC" + b"PRC_" + stock_terr[8:]
        atlas_bytes = _make_synthetic_dtmat(width=16, layers=16, version=2)

        fake_shas = {
            sha256_bytes(stock_exe_new): "27184849",
            sha256_bytes(stock_exe_old): "27140130",
        }
        with tempfile.TemporaryDirectory() as td, patch.object(installer, "KNOWN_EXE_SHAS", fake_shas):
            root = Path(td)
            pkg_dir = root / "pkg"
            (pkg_dir / "patches").mkdir(parents=True)
            (pkg_dir / "clean_patches").mkdir(parents=True)
            (pkg_dir / "procedural_patches").mkdir(parents=True)
            (pkg_dir / "presets").mkdir(parents=True)
            (pkg_dir / "mod.json").write_text('{"id": "visual-overhaul"}', encoding="utf-8")
            (pkg_dir / "visual_overhaul.dll").write_bytes(_make_win64_dll(b"VO_INST"))
            (pkg_dir / "materials.dtmat").write_bytes(atlas_bytes)
            (pkg_dir / "patches/mesh_fs.dxilpatch").write_bytes(dxilpatch.build_dxil_patch(stock_mesh, heavy_mesh))
            (pkg_dir / "patches/mesh_glass_paint_fs.dxilpatch").write_bytes(
                dxilpatch.build_dxil_patch(stock_glass, heavy_glass)
            )
            (pkg_dir / "clean_patches/mesh_fs.dxilpatch").write_bytes(dxilpatch.build_dxil_patch(stock_mesh, clean_mesh))
            (pkg_dir / "procedural_patches/terrain_fs.dxilpatch").write_bytes(
                dxilpatch.build_dxil_patch(stock_terr, proc_terr)
            )
            (pkg_dir / "presets/clean-meadow.toml").write_text('name = "Clean Meadow"\n', encoding="utf-8")

            # Build 27184849: installs all 3 lanes including mesh_glass_paint_fs + presets + atlas
            game_new = root / "game_27184849"
            (game_new / "shaders").mkdir(parents=True)
            (game_new / "dirttown.exe").write_bytes(stock_exe_new)
            (game_new / "shaders/mesh_fs.dxil").write_bytes(stock_mesh)
            (game_new / "shaders/mesh_glass_paint_fs.dxil").write_bytes(stock_glass)
            (game_new / "shaders/terrain_fs.dxil").write_bytes(stock_terr)

            installer.install(game_new, source_dir=pkg_dir)
            dst_new = game_new / "mods/visual-overhaul"
            self.assertEqual((dst_new / "shaders/mesh_fs.dxil").read_bytes(), heavy_mesh)
            self.assertEqual((dst_new / "shaders/mesh_glass_paint_fs.dxil").read_bytes(), heavy_glass)
            self.assertEqual((dst_new / "shaders_clean/mesh_fs.dxil").read_bytes(), clean_mesh)
            self.assertEqual((dst_new / "shaders_procedural/terrain_fs.dxil").read_bytes(), proc_terr)
            self.assertTrue((dst_new / "presets/clean-meadow.toml").is_file())
            self.assertEqual((dst_new / "materials.dtmat").read_bytes(), atlas_bytes)

            # Preserves user-created custom presets across re-install
            user_preset = dst_new / "presets/my-own.toml"
            user_preset.write_text('name = "My Own"\n', encoding="utf-8")
            installer.install(game_new, source_dir=pkg_dir)
            self.assertTrue(user_preset.is_file())
            installer.status(game_new)
            installer.uninstall(game_new)
            self.assertFalse(dst_new.exists())

            # Build 27140130: skips Build-27184849-only mesh_glass_paint_fs cleanly without failing
            game_old = root / "game_27140130"
            (game_old / "shaders").mkdir(parents=True)
            (game_old / "dirttown.exe").write_bytes(stock_exe_old)
            (game_old / "shaders/mesh_fs.dxil").write_bytes(stock_mesh)
            (game_old / "shaders/terrain_fs.dxil").write_bytes(stock_terr)

            installer.install(game_old, source_dir=pkg_dir)
            dst_old = game_old / "mods/visual-overhaul"
            self.assertEqual((dst_old / "shaders/mesh_fs.dxil").read_bytes(), heavy_mesh)
            self.assertFalse((dst_old / "shaders/mesh_glass_paint_fs.dxil").exists())
            self.assertEqual((dst_old / "shaders_clean/mesh_fs.dxil").read_bytes(), clean_mesh)
            self.assertEqual((dst_old / "shaders_procedural/terrain_fs.dxil").read_bytes(), proc_terr)

            # Missing required shader STILL fails loudly on Build 27140130
            (game_old / "shaders/mesh_fs.dxil").unlink()
            with self.assertRaises(FileNotFoundError):
                installer.install(game_old, source_dir=pkg_dir)


if __name__ == "__main__":
    unittest.main(verbosity=2)
