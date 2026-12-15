"""Unit tests for DXIL delta patching, Material & Shader Runtime, and shader-pack loader flows."""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import dxilpatch  # noqa: E402
from verify import sha256_bytes, verify_win64_dll  # noqa: E402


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


def _make_synthetic_dtmat(width: int = 16, layers: int = 16, version: int = 1) -> bytes:
    mips = width.bit_length()
    if version == 2:
        one_layer = sum(((max(1, width >> m) + 3) // 4) ** 2 * 16 for m in range(mips))
    else:
        one_layer = sum((width >> m) * (width >> m) * 4 for m in range(mips))
    one_array = one_layer * layers
    total = one_array * 2
    hdr = struct.pack("<4s7I", b"DTMT", version, width, width, layers, mips, 2, total)
    return hdr + (b"\x80" * total)


def _make_shader_pack_zip(
    dest: Path,
    pack_id: str,
    name: str,
    stock_exe_sha: str,
    patches: dict[str, bytes],
    atlas: bytes | None = None,
    priority: int = 50,
    include_raw_dxil: bool = False,
) -> None:
    manifest = {
        "schema": 2,
        "id": pack_id,
        "name": name,
        "version": "0.1.0",
        "summary": f"Synthetic shader pack {pack_id}",
        "steam_app_id": "5275590",
        "steam_build_id": "27140130",
        "stock_exe_sha256": stock_exe_sha,
        "shader_pack": {
            "patches_dir": "patches",
            "mod_toml": "mod.toml",
            "atlas": "materials.dtmat" if atlas is not None else None,
            "priority": priority,
        },
        "requires": ["material-runtime"],
        "conflicts": [],
        "providers": [],
    }
    mod_toml = (
        f'id = "{pack_id}"\n'
        f'name = "{name}"\n'
        'category = "materials"\n'
        f"priority = {priority}\n"
        "enabled = true\n"
    ).encode("utf-8")
    files: dict[str, bytes] = {
        "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
        "mod.toml": mod_toml,
    }
    for stem, patch_bytes in patches.items():
        files[f"patches/{stem}.dxilpatch"] = patch_bytes
    if include_raw_dxil:
        files["patches/illegal.dxil"] = b"DXBC" + b"\x00" * 60
    if atlas is not None:
        files["materials.dtmat"] = atlas
    sums = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
    files["SHA256SUMS"] = sums
    with zipfile.ZipFile(dest, "w") as zf:
        for fname, data in files.items():
            zf.writestr(fname, data)


class TestMaterialsPipeline(unittest.TestCase):
    def test_dxilpatch_bit_shifted_roundtrip_and_tamper_guards(self):
        stock = bytes((i * 73 + 19) & 0xFF for i in range(4096))
        # Simulate LLVM bitcode LSB-first bit-shift by 3 bits after inserting an HLSL block.
        shifted_tail = ((int.from_bytes(stock[256:], "little") << 3) & ((1 << (len(stock[256:]) * 8)) - 1)).to_bytes(
            len(stock) - 256, "little"
        )
        target = stock[:256] + b"NEW_HLSL_BLOCK_1234567890" + shifted_tail

        patch = dxilpatch.build_dxil_patch(stock, target)
        meta = dxilpatch.inspect_dxil_patch(patch)
        self.assertEqual(meta["target_size"], len(target))
        self.assertLess(len(patch), len(target) // 2)
        self.assertEqual(dxilpatch.apply_dxil_patch(stock, patch), target)

        # Wrong stock file must be rejected cleanly.
        wrong_stock = bytes([stock[0] ^ 1]) + stock[1:]
        with self.assertRaisesRegex(ValueError, "Stock DXIL SHA-256 mismatch"):
            dxilpatch.apply_dxil_patch(wrong_stock, patch)

        # Corrupted target SHA-256 in header must be rejected.
        bad_hash = bytearray(patch)
        bad_hash[40] ^= 0xFF
        with self.assertRaisesRegex(ValueError, "Reconstructed DXIL SHA-256 mismatch"):
            dxilpatch.apply_dxil_patch(stock, bytes(bad_hash))

        # Bad magic rejected.
        with self.assertRaisesRegex(ValueError, "Unsupported DXIL patch magic"):
            dxilpatch.inspect_dxil_patch(b"BADMAGIC" + patch[8:])

        # Oversized target_size / decompression bomb rejected cleanly.
        import zlib
        dummy_comp = zlib.compress(b"x" * 16)
        bomb_hdr = struct.pack(
            dxilpatch._HEADER_FMT,
            dxilpatch.DXIL_PATCH_MAGIC,
            bytes.fromhex(sha256_bytes(stock)),
            b"\x00" * 32,
            16 * 1024 * 1024 + 1,
            len(dummy_comp),
        )
        with self.assertRaisesRegex(ValueError, "exceeds 16 MiB safety limit"):
            dxilpatch.apply_dxil_patch(stock, bomb_hdr + dummy_comp)
        oversized_stream = zlib.compress(b"\x00" * (2 * 1024 * 1024))
        valid_hdr = struct.pack(
            dxilpatch._HEADER_FMT,
            dxilpatch.DXIL_PATCH_MAGIC,
            bytes.fromhex(sha256_bytes(stock)),
            bytes.fromhex(sha256_bytes(target)),
            len(target),
            len(oversized_stream),
        )
        with self.assertRaisesRegex(ValueError, "exceeds safety limit"):
            dxilpatch.apply_dxil_patch(stock, valid_hdr + oversized_stream)

    def test_shader_pack_import_reconstruct_deploy_and_uninstall(self):
        stock_exe = b"SYNTH_STOCK_EXE_MAT_" + bytes(range(64))
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_terrain = b"DXBC" + bytes((i * 31 + 7) & 0xFF for i in range(512))
        target_terrain = b"DXBC" + b"MODIFIED_TERRAIN_" + stock_terrain[21:]
        terrain_patch = dxilpatch.build_dxil_patch(stock_terrain, target_terrain)
        atlas_bytes = _make_synthetic_dtmat(width=16, layers=16)

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(_make_win64_dll(b"HOST"))
            game_dir = root / "Dirt Town"
            (game_dir / "shaders").mkdir(parents=True)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "shaders/terrain_fs.dxil").write_bytes(stock_terrain)
            data_dir = root / "data"

            # Reject shader packs carrying raw .dxil bytecode.
            bad_zip = root / "bad_pack.zip"
            _make_shader_pack_zip(
                bad_zip, "bad-pack", "Bad Pack", stock_exe_sha,
                {"terrain_fs": terrain_patch}, include_raw_dxil=True,
            )
            with self.assertRaisesRegex(ValueError, "Raw .dxil"):
                core.import_mod_zip(bad_zip, data_dir)

            # Import material-runtime plugin + combined shader pack.
            rt_zip = root / "material-runtime.zip"
            rt_manifest = {
                "schema": 2,
                "id": "material-runtime",
                "name": "Dirt Town Material & Shader Runtime",
                "version": "0.1.0",
                "summary": "Runtime",
                "steam_app_id": "5275590",
                "steam_build_id": "27140130",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "material_runtime.dll", "abi_version": 1, "priority": 60},
                "conflicts": [],
                "providers": [],
            }
            rt_dll = _make_win64_dll(b"MAT_RUNTIME")
            with zipfile.ZipFile(rt_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps(rt_manifest))
                zf.writestr("material_runtime.dll", rt_dll)
            pkg_rt = core.import_mod_zip(rt_zip, data_dir)

            pack_zip = root / "materials-combined.zip"
            _make_shader_pack_zip(
                pack_zip, "materials-combined", "1K Combined PBR Materials", stock_exe_sha,
                {"terrain_fs": terrain_patch}, atlas=atlas_bytes, priority=100,
            )
            pkg_pack = core.import_mod_zip(pack_zip, data_dir)
            self.assertTrue(pkg_pack.is_shader_pack)

            # Enabling shader pack without material-runtime must fail cleanly.
            with self.assertRaisesRegex(ValueError, "requires material-runtime"):
                core.deploy_to_steam(game_dir, [pkg_pack], kit_dir, data_dir, LOADER_DIR, verify_depot=False)

            # Deploying both reconstructs exact target DXIL locally and writes dt_materials.toml.
            state = core.deploy_to_steam(
                game_dir, [pkg_rt, pkg_pack], kit_dir, data_dir, LOADER_DIR, verify_depot=False
            )
            self.assertEqual(state["enabled_mods"], ["materials-combined", "material-runtime"])
            # Stock game shaders & exe remain 100% untouched.
            self.assertEqual((game_dir / "shaders/terrain_fs.dxil").read_bytes(), stock_terrain)
            self.assertEqual((game_dir / "dirttown.exe").read_bytes(), stock_exe)
            # Reconstructed shader & GPU atlas deployed cleanly under mods/materials-combined/.
            self.assertEqual(
                (game_dir / "mods/materials-combined/shaders/terrain_fs.dxil").read_bytes(),
                target_terrain,
            )
            self.assertEqual(
                (game_dir / "mods/materials-combined/materials.dtmat").read_bytes(),
                atlas_bytes,
            )
            self.assertIn('"material-runtime" = true', (game_dir / "dt_mods.toml").read_text(encoding="utf-8"))
            self.assertNotIn("materials-combined", (game_dir / "dt_mods.toml").read_text(encoding="utf-8"))
            self.assertIn('"materials-combined" = true', (game_dir / "dt_materials.toml").read_text(encoding="utf-8"))

            # Uninstall cleans dt_materials.toml and managed shader packs while keeping stock files untouched.
            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((game_dir / "dt_materials.toml").exists())
            self.assertFalse((game_dir / "mods/materials-combined").exists())
            self.assertEqual((game_dir / "shaders/terrain_fs.dxil").read_bytes(), stock_terrain)

    def test_shader_pack_multi_build_patch_selection(self):
        exe_new = b"SYNTH_EXE_NEW_" + bytes(range(32))
        exe_old = b"SYNTH_EXE_OLD_" + bytes(range(32))
        sha_new, sha_old = sha256_bytes(exe_new), sha256_bytes(exe_old)

        stock_same = b"DXBC" + bytes((i * 13 + 5) & 0xFF for i in range(256))
        target_same = b"DXBC" + b"MOD_SAME_" + stock_same[13:]
        stock_changed_new = b"DXBC" + bytes((i * 29 + 1) & 0xFF for i in range(256))
        target_changed_new = b"DXBC" + b"MOD_NEW__" + stock_changed_new[13:]
        stock_changed_old = b"DXBC" + bytes((i * 37 + 9) & 0xFF for i in range(256))
        target_changed_old = b"DXBC" + b"MOD_OLD__" + stock_changed_old[13:]

        patches = {
            "terrain_fs": dxilpatch.build_dxil_patch(stock_same, target_same),
            "mesh_fs": dxilpatch.build_dxil_patch(stock_changed_new, target_changed_new),
            "mesh_fs.27140130": dxilpatch.build_dxil_patch(stock_changed_old, target_changed_old),
        }

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", sha_new), patch.dict(
            core.KNOWN_STOCK_BUILDS,
            {
                sha_new: ("27184849", "stock-files.sha256"),
                sha_old: ("27140130", "stock-files-27140130.sha256"),
            },
            clear=True,
        ):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(_make_win64_dll(b"HOST"))
            data_dir = root / "data"

            rt_zip = root / "rt.zip"
            with zipfile.ZipFile(rt_zip, "w") as zf:
                zf.writestr("mod.json", json.dumps({
                    "schema": 2, "id": "material-runtime", "name": "Runtime", "version": "0.2.0",
                    "summary": "RT", "steam_app_id": "5275590", "steam_build_id": "27184849",
                    "stock_exe_sha256": sha_new, "supported_exe_sha256": [sha_new, sha_old],
                    "plugin": {"dll": "material_runtime.dll", "abi_version": 1, "priority": 60},
                    "conflicts": [], "providers": [],
                }))
                zf.writestr("material_runtime.dll", _make_win64_dll(b"MAT_RT"))
            pkg_rt = core.import_mod_zip(rt_zip, data_dir)

            pack_zip = root / "pack.zip"
            _make_shader_pack_zip(pack_zip, "surface-shaders", "Surface Shaders", sha_new, patches, priority=40)
            # Patch manifest in zip to declare both builds.
            with zipfile.ZipFile(pack_zip, "r") as zin:
                items = {n: zin.read(n) for n in zin.namelist() if n != "SHA256SUMS"}
            man = json.loads(items["mod.json"].decode("utf-8"))
            man["steam_build_id"] = "27184849"
            man["supported_steam_builds"] = ["27184849", "27140130"]
            man["supported_exe_sha256"] = [sha_new, sha_old]
            items["mod.json"] = (json.dumps(man, indent=2) + "\n").encode("utf-8")
            items["SHA256SUMS"] = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(items.items())).encode("utf-8")
            with zipfile.ZipFile(pack_zip, "w") as zout:
                for k, v in items.items():
                    zout.writestr(k, v)
            pkg_pack = core.import_mod_zip(pack_zip, data_dir)

            for tag, exe_b, mesh_stock, mesh_target in (
                ("new", exe_new, stock_changed_new, target_changed_new),
                ("old", exe_old, stock_changed_old, target_changed_old),
            ):
                gdir = root / f"game_{tag}"
                (gdir / "shaders").mkdir(parents=True)
                (gdir / "dirttown.exe").write_bytes(exe_b)
                (gdir / "shaders/terrain_fs.dxil").write_bytes(stock_same)
                (gdir / "shaders/mesh_fs.dxil").write_bytes(mesh_stock)
                core.deploy_to_steam(gdir, [pkg_rt, pkg_pack], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
                self.assertEqual((gdir / "mods/surface-shaders/shaders/terrain_fs.dxil").read_bytes(), target_same)
                self.assertEqual((gdir / "mods/surface-shaders/shaders/mesh_fs.dxil").read_bytes(), mesh_target)

    def test_unified_hybrid_materials_import_deploy_and_preserve_toggles(self):
        stock_exe = b"SYNTH_STOCK_EXE_UNI_" + bytes(range(64))
        stock_exe_sha = sha256_bytes(stock_exe)
        stock_terrain = b"DXBC" + bytes((i * 31 + 7) & 0xFF for i in range(512))
        target_pbr = b"DXBC" + b"MOD_PBR_TERRAIN__" + stock_terrain[21:]
        target_proc = b"DXBC" + b"MOD_PROC_TERRAIN_" + stock_terrain[21:]
        pbr_patch = dxilpatch.build_dxil_patch(stock_terrain, target_pbr)
        proc_patch = dxilpatch.build_dxil_patch(stock_terrain, target_proc)
        atlas_bytes = _make_synthetic_dtmat(width=16, layers=16)

        with tempfile.TemporaryDirectory() as td, patch.object(core, "STOCK_EXE_SHA256", stock_exe_sha):
            root = Path(td)
            kit_dir = root / "kit"
            (kit_dir / "runtime").mkdir(parents=True)
            (kit_dir / "runtime/version.dll").write_bytes(_make_win64_dll(b"HOST"))
            game_dir = root / "Dirt Town"
            (game_dir / "shaders").mkdir(parents=True)
            (game_dir / "dirttown.exe").write_bytes(stock_exe)
            (game_dir / "shaders/terrain_fs.dxil").write_bytes(stock_terrain)
            data_dir = root / "data"

            uni_zip = root / "materials.zip"
            manifest = {
                "schema": 2,
                "id": "materials",
                "name": "Dirt Town Materials & Shaders",
                "version": "0.3.0",
                "summary": "Unified materials mod",
                "steam_app_id": "5275590",
                "steam_build_id": "27140130",
                "stock_exe_sha256": stock_exe_sha,
                "plugin": {"dll": "materials.dll", "abi_version": 1, "priority": 60},
                "shader_pack": {
                    "patches_dir": "patches",
                    "procedural_patches_dir": "patches_procedural",
                    "atlas": "materials.dtmat",
                    "priority": 100,
                },
                "conflicts": [],
                "providers": [],
            }
            files = {
                "mod.json": (json.dumps(manifest, indent=2) + "\n").encode("utf-8"),
                "materials.dll": _make_win64_dll(b"UNIFIED_MAT"),
                "patches/terrain_fs.dxilpatch": pbr_patch,
                "patches_procedural/terrain_fs.dxilpatch": proc_patch,
                "materials.dtmat": atlas_bytes,
            }
            files["SHA256SUMS"] = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
            with zipfile.ZipFile(uni_zip, "w") as zf:
                for k, v in files.items():
                    zf.writestr(k, v)

            pkg = core.import_mod_zip(uni_zip, data_dir)
            self.assertTrue(pkg.is_plugin)
            self.assertTrue(pkg.is_shader_pack)

            # Existing user dt_materials.toml toggles must be preserved across desktop Apply.
            saved_toggles = '# Dirt Town Materials & Shaders configuration\n\n[toggles]\nterrain = "procedural"\n'
            (game_dir / "dt_materials.toml").write_text(saved_toggles, encoding="utf-8")

            state = core.deploy_to_steam(game_dir, [pkg], kit_dir, data_dir, LOADER_DIR, verify_depot=False)
            self.assertEqual(state["enabled_mods"], ["materials"])
            self.assertIn('"materials" = true', (game_dir / "dt_mods.toml").read_text(encoding="utf-8"))
            self.assertEqual((game_dir / "mods/materials/shaders/terrain_fs.dxil").read_bytes(), target_pbr)
            self.assertEqual((game_dir / "mods/materials/shaders_procedural/terrain_fs.dxil").read_bytes(), target_proc)
            self.assertEqual((game_dir / "mods/materials/materials.dtmat").read_bytes(), atlas_bytes)
            self.assertTrue((game_dir / "mods/materials/materials.dll").is_file())
            self.assertEqual((game_dir / "dt_materials.toml").read_text(encoding="utf-8"), saved_toggles)

            core.uninstall_from_steam(game_dir, data_dir)
            self.assertFalse((game_dir / "mods/materials").exists())
            self.assertFalse((game_dir / "dt_materials.toml").exists())

    def test_standalone_vehicle_patches_require_stock_inputs_and_companion_outputs(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("dt_materials_build", ROOT / "mods/materials/build.py")
        assert spec and spec.loader
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)

        def shader(inputs, outputs):
            return (struct.pack("<4s16x5I", b"DXBC", 1, 72, 2, 40, 56)
                    + struct.pack("<4sI8s4sI8s", b"ISG1", 8, inputs, b"OSG1", 8, outputs))

        with tempfile.TemporaryDirectory() as td:
            stock, clean, pbr, out = (Path(td) / part for part in ("stock", "shaders_clean", "shaders", "out"))
            for folder in (stock, clean, pbr):
                folder.mkdir()
            for name in ("mesh_vs.dxil", "part_vs.dxil"):
                (stock / name).write_bytes(shader(b"stock", b"plain"))
                (pbr / name).write_bytes(shader(b"extended", b"bake"))
                (clean / name).write_bytes(shader(b"stock", b"bake"))
            patches = build.build_clean_patches(stock, clean, out)
            self.assertEqual([p.stem for p in patches], ["mesh_vs", "part_vs"])
            for p in patches:
                name = p.with_suffix(".dxil").name
                target = dxilpatch.apply_dxil_patch((stock / name).read_bytes(), p.read_bytes())
                self.assertEqual(target, (clean / name).read_bytes())
            part = clean / "part_vs.dxil"
            for bad, reason in ((shader(b"extended", b"bake"), "stock vertex inputs"),
                                (shader(b"stock", b"plain"), "PBR vertex outputs"),
                                (part.read_bytes()[:-1], "invalid ISG1")):
                part.write_bytes(bad)
                with self.assertRaisesRegex(ValueError, reason):
                    build.build_clean_patches(stock, clean, out)
            part.unlink()
            with self.assertRaisesRegex(ValueError, "mesh_vs and part_vs"):
                build.build_clean_patches(stock, clean, out)

    def test_material_build_py_validates_dtmat_v1_and_v2_bc7(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("dt_materials_build", ROOT / "mods/materials/build.py")
        assert spec and spec.loader
        mat_build = importlib.util.module_from_spec(spec)
        prev_mod = sys.modules.get(spec.name)
        sys.modules[spec.name] = mat_build
        try:
            spec.loader.exec_module(mat_build)

            # Exact block-aligned BC7 mip sizes including 2x2 and 1x1 sub-block mips (16 bytes each).
            self.assertEqual(mat_build.dtmat_mip_bytes(1024, 1024, 2), 1048576)
            self.assertEqual(mat_build.dtmat_mip_bytes(4, 4, 2), 16)
            self.assertEqual(mat_build.dtmat_mip_bytes(2, 2, 2), 16)
            self.assertEqual(mat_build.dtmat_mip_bytes(1, 1, 2), 16)
            self.assertEqual(mat_build.dtmat_expected_data_bytes(1024, 1024, 20, 11, 2, 1), 223696160)
            self.assertEqual(mat_build.dtmat_expected_data_bytes(1024, 1024, 20, 11, 2, 2), 55925120)

            with tempfile.TemporaryDirectory() as td:
                root = Path(td)
                v1_path = root / "v1.dtmat"
                v2_path = root / "v2.dtmat"
                v1_path.write_bytes(_make_synthetic_dtmat(width=16, layers=20, version=1))
                v2_path.write_bytes(_make_synthetic_dtmat(width=16, layers=20, version=2))
                meta1 = mat_build.validate_dtmat_file(v1_path)
                meta2 = mat_build.validate_dtmat_file(v2_path)
                core._validate_dtmat_file(v1_path)
                core._validate_dtmat_file(v2_path)
                self.assertEqual(meta1["version"], 1)
                self.assertEqual(meta2["version"], 2)
                # 16x16 BC7 one layer: 256 + 64 + 16 + 16 + 16 = 368 B; x20 layers x2 arrays = 14720 B.
                self.assertEqual(meta2["data_bytes"], 14720)

                # Reject unsupported version 3 and mismatched v2 payload byte count.
                bad_ver = root / "bad_ver.dtmat"
                bad_ver.write_bytes(_make_synthetic_dtmat(width=16, layers=20, version=3))
                with self.assertRaisesRegex(ValueError, "Invalid materials.dtmat header"):
                    mat_build.validate_dtmat_file(bad_ver)
                with self.assertRaises(ValueError):
                    core._validate_dtmat_file(bad_ver)

                bad_sz = root / "bad_sz.dtmat"
                # v2 header with v1 RGBA8 payload size must be rejected.
                bad_sz.write_bytes(struct.pack("<4s7I", b"DTMT", 2, 16, 16, 20, 5, 2, meta1["data_bytes"]) + b"\x00" * meta1["data_bytes"])
                with self.assertRaisesRegex(ValueError, "Invalid materials.dtmat header"):
                    mat_build.validate_dtmat_file(bad_sz)
                with self.assertRaises(ValueError):
                    core._validate_dtmat_file(bad_sz)
        finally:
            if prev_mod is None:
                sys.modules.pop(spec.name, None)
            else:
                sys.modules[spec.name] = prev_mod

    def test_material_runtime_dll_builds_freestanding_and_clean(self):
        with tempfile.TemporaryDirectory() as td:
            out_dll = Path(td) / "materials.dll"
            subprocess.run(
                [sys.executable, str(ROOT / "mods/materials/build.py"), "--out", str(out_dll)],
                check=True,
                capture_output=True,
                text=True,
            )
            verify_win64_dll(out_dll)
            dump = subprocess.run(
                ["llvm-objdump", "-p", str(out_dll)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout
            dll_names = [line.split("DLL Name:", 1)[1].strip().lower() for line in dump.splitlines() if "DLL Name:" in line]
            self.assertEqual(dll_names, ["kernel32.dll"])
            self.assertIn("dt_mod_init", dump)

    def test_material_core_native_unit_checks(self):
        harness = r"""
#include "material_core.h"
#include <assert.h>
#include <string.h>

static bool always_exists(const char*, void*) { return true; }

int main() {
    using namespace dt_mat;
    MaterialState st{};
    reset_state(st);
    str_copy(st.game_dir, sizeof(st.game_dir), "C:/Games/Dirt Town");

    PackEntry p1{}, p2{};
    const char* m1 = "id = \"surface-shaders\"\nname = \"Procedural\"\npriority = 40\nenabled = true\n";
    const char* m2 = "id = \"materials-combined\"\nname = \"Combined 1K\"\npriority = 100\nenabled = true\n";
    assert(parse_pack_manifest(m1, strlen(m1), "surface-shaders", p1));
    assert(parse_pack_manifest(m2, strlen(m2), "materials-combined", p2));
    p1.has_shaders = 1; p1.shader_count = 7;
    p2.has_shaders = 1; p2.shader_count = 25; p2.has_atlas = 1;
    assert(add_discovered_pack(st, p1));
    assert(add_discovered_pack(st, p2));
    sort_packs_by_priority(st);
    assert(str_eq(st.packs[0].id, "materials-combined"));
    assert(str_eq(st.packs[1].id, "surface-shaders"));

    char resolved[kMaxPathLen];
    assert(resolve_shader_override(st, "shaders/terrain_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials-combined/shaders/terrain_fs.dxil"));

    // Path traversal stems must be rejected.
    assert(!extract_shader_stem("shaders/..evil.dxil", resolved, sizeof(resolved)));

    // Exclusive pack switch & config roundtrip.
    assert(first_atlas_pack_index(st) == 0);
    assert(select_active_pack(st, "surface-shaders"));
    assert(active_pack_index(st) == 1);
    assert(first_atlas_pack_index(st) == 0);
    // Verify first_atlas_pack_index skips higher-priority non-atlas packs and handles none.
    MaterialState st_no_atlas{};
    reset_state(st_no_atlas);
    assert(add_discovered_pack(st_no_atlas, p1));
    assert(first_atlas_pack_index(st_no_atlas) == -1);
    PackEntry p3 = p2;
    p3.priority = 10;
    assert(add_discovered_pack(st_no_atlas, p3));
    sort_packs_by_priority(st_no_atlas);
    assert(str_eq(st_no_atlas.packs[0].id, "surface-shaders"));
    assert(first_atlas_pack_index(st_no_atlas) == 1);
    char toml[1024];
    size_t n = serialize_materials_config(st, toml, sizeof(toml));
    assert(n > 0);
    MaterialState st2 = st;
    select_active_pack(st2, "materials-combined");
    assert(parse_materials_config(toml, n, st2));
    assert(active_pack_index(st2) == 1);

    // Valid & invalid .dtmat v1 (RGBA8) and v2 (BC7) header & block-aligned mip math checks.
    assert(!is_dtmat_bc7(kDtMatVersionRgba8));
    assert(is_dtmat_bc7(kDtMatVersionBc7));
    assert(dtmat_mip_bytes(1024u, 1024u, kDtMatVersionRgba8) == 4194304u);
    assert(dtmat_mip_bytes(2u, 2u, kDtMatVersionRgba8) == 16u);
    assert(dtmat_mip_bytes(1u, 1u, kDtMatVersionRgba8) == 4u);
    assert(dtmat_mip_bytes(1024u, 1024u, kDtMatVersionBc7) == 1048576u);
    assert(dtmat_mip_bytes(4u, 4u, kDtMatVersionBc7) == 16u);
    assert(dtmat_mip_bytes(2u, 2u, kDtMatVersionBc7) == 16u);
    assert(dtmat_mip_bytes(1u, 1u, kDtMatVersionBc7) == 16u);
    assert(dtmat_transfer_stride_texels(1024u, kDtMatVersionBc7) == 1024u);
    assert(dtmat_transfer_stride_texels(4u, kDtMatVersionBc7) == 4u);
    assert(dtmat_transfer_stride_texels(2u, kDtMatVersionBc7) == 4u);
    assert(dtmat_transfer_stride_texels(1u, kDtMatVersionBc7) == 4u);
    assert(dtmat_transfer_stride_texels(2u, kDtMatVersionRgba8) == 2u);
    assert(dtmat_transfer_stride_texels(1u, kDtMatVersionRgba8) == 1u);

    DtMatHeader hdr{kDtMatMagic, kDtMatVersionRgba8, 1024, 1024, 20, 11, 2, 223696160u};
    uint32_t arr_bytes = 0;
    assert(validate_dtmat_header(hdr, arr_bytes));
    assert(arr_bytes == 111848080u);

    // 1024x1024x20 BC7: one layer = 1,398,128 B (incl. 16 B each for 2x2 & 1x1 mips);
    // 20 layers = 27,962,560 B per array; 2 arrays = 55,925,120 B total payload.
    DtMatHeader hdr_bc7{kDtMatMagic, kDtMatVersionBc7, 1024, 1024, 20, 11, 2, 55925120u};
    assert(validate_dtmat_header(hdr_bc7, arr_bytes));
    assert(arr_bytes == 27962560u);

    // 16x16x16 BC7: one layer = 256+64+16+16+16 = 368 B; 16 layers = 5,888 B/array; 2 arrays = 11,776 B.
    DtMatHeader hdr_bc7_16{kDtMatMagic, kDtMatVersionBc7, 16, 16, 16, 5, 2, 11776u};
    assert(validate_dtmat_header(hdr_bc7_16, arr_bytes));
    assert(arr_bytes == 5888u);

    // Reject mismatched version/size, unsupported version, and out-of-range layers.
    DtMatHeader hdr_bad = hdr_bc7;
    hdr_bad.data_bytes = 223696160u;
    assert(!validate_dtmat_header(hdr_bad, arr_bytes));
    hdr_bad = hdr_bc7;
    hdr_bad.version = 3u;
    assert(!validate_dtmat_header(hdr_bad, arr_bytes));
    hdr_bad = hdr_bc7;
    hdr_bad.version = 0u;
    assert(!validate_dtmat_header(hdr_bad, arr_bytes));
    hdr.layers = 64;
    assert(!validate_dtmat_header(hdr, arr_bytes));

    // Unified per-category toggles, classification, preset detection, and shader/atlas routing.
    assert(classify_shader_stem("terrain_fs") == scat_terrain);
    assert(classify_shader_stem("mesh_paint_fs") == scat_vehicles);
    assert(classify_shader_stem("tree_fs") == scat_foliage);
    assert(classify_shader_stem("log_fs") == scat_foliage);
    assert(classify_shader_stem("grass_vs") == scat_grass);
    assert(classify_shader_stem("grass_fs") == scat_grass);
    assert(classify_shader_stem("grass_tuft_fs") == scat_grass);
    assert(classify_shader_stem("clod_vs") == scat_particles);
    assert(classify_shader_stem("sky_fs") == scat_none);

    MaterialState uni{};
    reset_state(uni);
    str_copy(uni.game_dir, sizeof(uni.game_dir), "C:/Games/Dirt Town");
    str_copy(uni.mod_dir, sizeof(uni.mod_dir), "C:/Games/Dirt Town/mods/materials");
    uni.has_unified_pbr = 1;
    uni.has_unified_procedural = 1;
    uni.has_unified_atlas = 1;
    assert(uni.toggles.grass == mode_pbr);
    assert(detect_preset(uni.toggles) == preset_combined_pbr);
    assert(any_pbr_enabled(uni.toggles));
    assert(resolve_shader_override(uni, "shaders/terrain_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials/shaders/terrain_fs.dxil"));
    assert(resolve_shader_override(uni, "shaders/grass_vs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials/shaders/grass_vs.dxil"));
    assert(resolve_pack_atlas_path(uni, resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials/materials.dtmat"));

    // Independent grass toggle: disable grass while keeping foliage/trees on.
    uni.toggles.grass = mode_off;
    assert(detect_preset(uni.toggles) == preset_custom);
    assert(resolve_shader_override(uni, "shaders/tree_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_shader_override(uni, "shaders/grass_vs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_shader_override(uni, "shaders/grass_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(!resolve_shader_override(uni, "shaders/grass_tuft_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));

    // Custom mix: procedural ground + 1K vehicles + off foliage + 1K grass + procedural particles.
    uni.toggles.terrain = mode_procedural;
    uni.toggles.vehicles = mode_pbr;
    uni.toggles.foliage = mode_off;
    uni.toggles.grass = mode_pbr;
    uni.toggles.particles = mode_procedural;
    assert(detect_preset(uni.toggles) == preset_custom);
    assert(any_pbr_enabled(uni.toggles));
    assert(resolve_shader_override(uni, "shaders/terrain_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials/shaders_procedural/terrain_fs.dxil"));
    assert(resolve_shader_override(uni, "shaders/mesh_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(str_eq(resolved, "C:/Games/Dirt Town/mods/materials/shaders/mesh_fs.dxil"));
    assert(!resolve_shader_override(uni, "shaders/tree_fs.dxil", resolved, sizeof(resolved), always_exists, nullptr));
    assert(resolve_shader_override(uni, "shaders/grass_vs.dxil", resolved, sizeof(resolved), always_exists, nullptr));

    // Serialize & parse [toggles] roundtrip (with explicit grass = "off").
    uni.toggles.grass = mode_off;
    char uni_toml[1024];
    size_t un = serialize_materials_config(uni, uni_toml, sizeof(uni_toml));
    assert(un > 0);
    MaterialState uni2{};
    reset_state(uni2);
    assert(parse_materials_config(uni_toml, un, uni2));
    assert(uni2.toggles.terrain == mode_procedural);
    assert(uni2.toggles.vehicles == mode_pbr);
    assert(uni2.toggles.foliage == mode_off);
    assert(uni2.toggles.grass == mode_off);
    assert(uni2.toggles.particles == mode_procedural);

    // Legacy TOML without `grass` inherits `foliage` for backward compatibility.
    const char* legacy_toml = "[toggles]\nterrain = \"pbr\"\nvehicles = \"pbr\"\nfoliage = \"off\"\nparticles = \"pbr\"\n";
    MaterialState uni_legacy{};
    reset_state(uni_legacy);
    assert(parse_materials_config(legacy_toml, strlen(legacy_toml), uni_legacy));
    assert(uni_legacy.toggles.foliage == mode_off);
    assert(uni_legacy.toggles.grass == mode_off);

    // Grass alone in 1K PBR still enables atlas loading.
    apply_preset(uni.toggles, preset_off);
    uni.toggles.grass = mode_pbr;
    assert(any_pbr_enabled(uni.toggles));
    assert(any_shader_enabled(uni.toggles));
    assert(resolve_pack_atlas_path(uni, resolved, sizeof(resolved), always_exists, nullptr));

    // Pure procedural preset disables 1K atlas load.
    apply_preset(uni.toggles, preset_procedural);
    assert(uni.toggles.grass == mode_off);
    assert(!any_pbr_enabled(uni.toggles));
    assert(!resolve_pack_atlas_path(uni, resolved, sizeof(resolved), always_exists, nullptr));

    // Textures config & env checks.
    bool disabled = false;
    assert(parse_textures_env("off", 3, disabled) && disabled);
    assert(parse_textures_env("on", 2, disabled) && !disabled);
    char tcfg[64];
    size_t tn = serialize_textures_config(true, tcfg, sizeof(tcfg));
    assert(parse_textures_config(tcfg, tn, disabled) && disabled);

    // O(1) HandleSlotMap<64> backward-shift deletion stress test vs linear reference map.
    HandleSlotMap<64> hmap{};
    hmap.clear();
    uint32_t ref_vals[64]{};
    uint32_t ref_used[64]{};
    uint64_t rng = 0x123456789ABCDEF0ull;
    auto next_u32 = [&]() -> uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<uint32_t>((rng * 0x2545F4914F6CDD1Dull) >> 32);
    };
    for (int step = 0; step < 10000; ++step) {
        const uint32_t id = next_u32() % 48u;
        void* const key = reinterpret_cast<void*>(0x100000u + static_cast<uintptr_t>(id) * 64u);
        const uint32_t op = next_u32() % 3u;
        if (op == 0u) {
            const uint32_t val = next_u32() & 0xFFFFu;
            assert(hmap.insert(key, val));
            ref_vals[id] = val;
            ref_used[id] = 1u;
        } else if (op == 1u) {
            uint32_t got = 0u;
            const bool found = hmap.lookup(key, got);
            assert(found == (ref_used[id] != 0u));
            if (found) assert(got == ref_vals[id]);
        } else {
            const bool erased = hmap.remove(key);
            assert(erased == (ref_used[id] != 0u));
            ref_used[id] = 0u;
        }
    }
    for (uint32_t id = 0; id < 48u; ++id) {
        void* const key = reinterpret_cast<void*>(0x100000u + static_cast<uintptr_t>(id) * 64u);
        uint32_t got = 0u;
        const bool found = hmap.lookup(key, got);
        assert(found == (ref_used[id] != 0u));
        if (found) assert(got == ref_vals[id]);
    }
    return 0;
}
"""
        cxx = shutil.which("clang++") or shutil.which("g++") or shutil.which("c++")
        if cxx is None:
            self.skipTest("Host C++20 compiler required for material_core native unit checks")
        is_win = sys.platform == "win32"
        is_clang = "clang" in Path(cxx).name.lower()
        win_flags = ["-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH", "-D_CRT_SECURE_NO_WARNINGS"] if (is_win and is_clang) else []
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "test_core.cpp"
            exe = Path(td) / ("test_core.exe" if is_win else "test_core")
            src.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                    *win_flags,
                    f"-I{ROOT / 'mods/materials/src'}",
                    str(src), str(ROOT / "mods/materials/src/material_core.cpp"),
                    "-o", str(exe),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            subprocess.run([str(exe)], check=True)

    def test_multi_build_shader_pack_lockstep_guard(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("dt_build_release", ROOT / "scripts/build_release.py")
        assert spec and spec.loader
        br = importlib.util.module_from_spec(spec)
        prev_mod = sys.modules.get(spec.name)
        sys.modules[spec.name] = br
        try:
            spec.loader.exec_module(br)

            manifest = {
                "id": "materials",
                "steam_build_id": "27184849",
                "supported_steam_builds": ["27184849", "27140130"],
                "shader_pack": {"patches_dir": "patches"},
            }
            import dxilpatch
            patch_data = dxilpatch.build_dxil_patch(b"stock", b"custom")
            def stock_patch(stem, receipt):
                digest = br.read_checksums(ROOT / "loader" / receipt)[f"shaders/{stem}.dxil"]
                return patch_data[:8] + bytes.fromhex(digest) + patch_data[40:]

            stem = "mesh_paint_fs"
            valid = {f"patches/{stem}.dxilpatch": stock_patch(stem, "stock-files.sha256"),
                     f"patches/{stem}.27140130.dxilpatch": stock_patch(stem, "stock-files-27140130.sha256")}
            br.verify_shader_pack_multi_build_coverage(manifest, valid)
            manifest["shader_pack"]["clean_patches_dir"] = "clean"
            with self.assertRaisesRegex(ValueError, "clean"):
                br.verify_shader_pack_multi_build_coverage(manifest, valid)
            valid[f"clean/{stem}.dxilpatch"] = valid[f"patches/{stem}.dxilpatch"]
            with self.assertRaisesRegex(ValueError, "clean/mesh_paint_fs.*27140130"):
                br.verify_shader_pack_multi_build_coverage(manifest, valid)
            br.verify_shader_pack_multi_build_coverage(manifest, {}, allow_single_build_dev=True)
        finally:
            if prev_mod is None:
                sys.modules.pop(spec.name, None)
            else:
                sys.modules[spec.name] = prev_mod

    def test_prebuilt_shader_pack_dependency_manifest_matches_source(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("dt_build_release_dep_test", ROOT / "scripts/build_release.py")
        assert spec and spec.loader
        br = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, {spec.name: br}):
            spec.loader.exec_module(br)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            manifest_path = root / "mods" / "materials" / "mod.json"
            manifest_path.parent.mkdir(parents=True)
            manifest = {
                "schema": 2, "id": "materials", "version": "1.0.0", "shader_pack": {"patches_dir": "patches"},
                "plugin": {"dll": "materials.dll", "abi_version": 1}, "stock_exe_sha256": "a" * 64,
                "requires": ["asset-overlay"], "requires_versions": {"asset-overlay": "1.2.3"},
                "provides_services": {"telemetry": 1}, "requires_services": {"asset-overlay": {"positions": 2}},
            }
            source_bytes = (json.dumps(manifest, indent=3) + "\n").encode("utf-8")
            manifest_path.write_bytes(source_bytes)
            pack = br.ShaderPackReleaseSpec("materials", "dirt-town-materials", "materials", has_atlas=False, has_plugin=True)
            prebuilt_dir, out_dir = root / "prebuilt", root / "out"
            out_dir.mkdir()
            archive = prebuilt_dir / f"{pack.zip_stem}-{manifest['version']}-b{br.BUILD_ID}.zip"

            def write_prebuilt(content):
                br.write_zip(archive, {
                    "mod.json": (json.dumps(content).encode("utf-8"), 0o644),
                    "materials.dll": (_make_win64_dll(b"PACKAGING"), 0o644),
                    "patches/test.dxilpatch": (dxilpatch.build_dxil_patch(b"stock", b"modified"), 0o644),
                })

            with patch.object(br, "ROOT", root):
                self.assertEqual(br.read_release_manifest(manifest_path)[1][0], source_bytes)
                for key, changed in (
                    ("requires", []),
                    ("requires_versions", {}),
                    ("requires_versions", {"asset-overlay": "1.2.4"}),
                    ("provides_services", {"telemetry": 2}),
                    ("requires_services", {}),
                    ("requires_services", {"asset-overlay": {"positions": 3}}),
                ):
                    with self.subTest(key=key, changed=changed):
                        write_prebuilt({**manifest, key: changed})
                        with self.assertRaisesRegex(ValueError, f"manifest mismatch for {key}"):
                            br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)
                        self.assertEqual(list(out_dir.iterdir()), [])

                write_prebuilt(manifest)
                copied = br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)
                self.assertEqual(copied.read_bytes(), archive.read_bytes())
                bundled, _, _ = br.stage_mod_zips_for_bundle([copied], root / "staged-valid")
                self.assertEqual(json.loads(bundled["mods/materials/mod.json"][0]), manifest)

                malformed_services = {**manifest, "provides_services": {"telemetry": True}}
                write_prebuilt(malformed_services)
                with self.assertRaisesRegex(ValueError, "positive 32-bit service version"):
                    br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)
                with self.assertRaisesRegex(ValueError, "positive 32-bit service version"):
                    br.stage_mod_zips_for_bundle([archive], root / "staged-invalid")

                manifest_path.write_text(json.dumps(malformed_services), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "positive 32-bit service version"):
                    br.read_release_manifest(manifest_path)
                manifest_path.write_bytes(source_bytes)

                duplicate = json.dumps(manifest).replace('"asset-overlay": "1.2.3"',
                                                         '"asset-overlay": "1.0.0", "asset-overlay": "1.2.3"')
                br.write_zip(archive, {"mod.json": (duplicate.encode("utf-8"), 0o644)})
                with self.assertRaisesRegex(ValueError, "Duplicate fields"):
                    br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)

                service_fields = {"requires_versions", "provides_services", "requires_services"}
                legacy = {key: value for key, value in manifest.items() if key not in service_fields}
                manifest_path.write_text(json.dumps(legacy), encoding="utf-8")
                write_prebuilt(legacy)
                copied = br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)
                self.assertEqual(copied.read_bytes(), archive.read_bytes())
                write_prebuilt({**legacy, "requires_versions": None})
                with self.assertRaisesRegex(ValueError, "manifest mismatch for requires_versions"):
                    br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)

                malformed = {**manifest, "requires_versions": {"asset-overlay": "1.02.3"}}
                manifest_path.write_text(json.dumps(malformed), encoding="utf-8")
                write_prebuilt(malformed)
                with self.assertRaisesRegex(ValueError, "Invalid minimum version"):
                    br.copy_verified_prebuilt_shader_pack(pack, prebuilt_dir, out_dir, allow_single_build_dev=True)


if __name__ == "__main__":
    unittest.main()
