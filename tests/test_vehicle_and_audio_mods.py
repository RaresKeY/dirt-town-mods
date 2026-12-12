"""End-to-end verification framework for Engine Sounds Mod, Vehicle Framework Mod,
WAV asset integrity, and loader vanilla-rollback isolation."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import wave
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))
import core  # noqa: E402


class TestVehicleAndAudioMods(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "linux" and shutil.which("clang++"), "Requires Linux Clang and ELF section GC")
    def test_vehicle_terrain_cuts(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "test_terrain_cut"
            subprocess.run([
                "clang++", "-std=c++20", "-fdeclspec", "-Wno-ignored-attributes",
                "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                f"-I{ROOT / 'sdk'}", str(ROOT / "mods/vehicle-framework/tests/test_terrain_cut.cpp"),
                "-o", str(exe),
            ], check=True)
            subprocess.run([str(exe)], check=True)

    def test_engine_sounds_assets_are_48khz_mono_pcm16(self):
        mod_dir = ROOT / "mods" / "engine-sounds"
        meta = json.loads((mod_dir / "mod.json").read_text(encoding="utf-8"))
        assets = meta["assets"]
        self.assertEqual(len(assets), 209)
        self.assertLess((mod_dir / "mod.json").stat().st_size, 16384)
        for rel in assets:
            wav_path = mod_dir / rel
            self.assertTrue(wav_path.is_file(), f"Missing declared WAV asset: {rel}")
            with wave.open(str(wav_path), "rb") as wf:
                self.assertEqual(wf.getnchannels(), 1, f"{rel}: must be mono")
                self.assertEqual(wf.getsampwidth(), 2, f"{rel}: must be PCM16")
                self.assertEqual(wf.getframerate(), 48000, f"{rel}: must be 48000 Hz")
                self.assertGreater(wf.getnframes(), 0, f"{rel}: empty WAV")

    def test_vehicle_framework_and_engine_sounds_priorities_and_non_conflict(self):
        eng = json.loads((ROOT / "mods/engine-sounds/mod.json").read_text(encoding="utf-8"))
        vf = json.loads((ROOT / "mods/vehicle-framework/mod.json").read_text(encoding="utf-8"))
        skid = json.loads((ROOT / "mods/s70-skidsteer/mod.json").read_text(encoding="utf-8"))
        baja = json.loads((ROOT / "mods/baja-buggy/mod.json").read_text(encoding="utf-8"))
        heli = json.loads((ROOT / "mods/qh400-helicopter/mod.json").read_text(encoding="utf-8"))
        mp = json.loads((ROOT / "mods/multiplayer-optimizations/mod.json").read_text(encoding="utf-8"))

        # Engine Sounds (45) > Vehicle Framework (35) > S70 Skid-Steer (25) > Baja Buggy (24) > QH-400 (20)
        self.assertGreater(eng["plugin"]["priority"], vf["plugin"]["priority"])
        self.assertGreater(vf["plugin"]["priority"], skid["plugin"]["priority"])
        self.assertGreater(skid["plugin"]["priority"], baja["plugin"]["priority"])
        self.assertGreater(baja["plugin"]["priority"], heli["plugin"]["priority"])
        self.assertIn("vehicle-framework", skid.get("requires", []))
        self.assertIn("vehicle-framework", baja.get("requires", []))
        self.assertEqual(eng["conflicts"], [])
        self.assertEqual(vf["conflicts"], [])
        self.assertEqual(skid["conflicts"], [])
        self.assertEqual(baja["conflicts"], [])
        self.assertNotIn("engine-sounds", mp.get("conflicts", []))
        self.assertNotIn("vehicle-framework", mp.get("conflicts", []))

    def test_public_sdk_headers_compile_under_strict_c11(self):
        if shutil.which("clang") is None:
            self.skipTest("clang required for C11 header audit")
        src = (
            '#include "sdk/dt_mod_api.h"\n'
            '#include "sdk/dt_asset_overlay_api.h"\n'
            '#include "sdk/dt_controls_ui_api.h"\n'
            '#include "sdk/dt_engine_sounds_api.h"\n'
            '#include "sdk/dt_temporal_mv_api.h"\n'
            '#include "sdk/dt_vehicle_framework_api.h"\n'
            '#include "sdk/dt_vehicle_opt_api.h"\n'
            'int check_c11(void) {\n'
            '    return DT_HOST_API_VERSION + DT_ASSET_OVERLAY_API_VERSION + DT_CONTROLS_UI_API_VERSION\n'
            '         + DT_ENGINE_SOUNDS_API_VERSION + DT_TEMPORAL_MV_API_VERSION\n'
            '         + DT_VEHICLE_FRAMEWORK_API_VERSION + DT_VEHICLE_OPT_ABI_VERSION;\n'
            '}\n'
        )
        proc = subprocess.run(
            ["clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", f"-I{ROOT}", "-x", "c", "-"],
            input=src, capture_output=True, text=True,
        )
        self.assertEqual(proc.returncode, 0, f"Strict C11 SDK check failed:\n{proc.stderr}")

    def test_loader_deploy_and_vanilla_rollback_cleanliness(self):
        """Verify importing, deploying, and uninstalling engine-sounds + vehicle-framework leaves zero trace."""
        tools = ("clang++", "lld-link", "llvm-dlltool")
        if any(shutil.which(t) is None for t in tools):
            self.skipTest("Clang/LLD required to build test DLLs")

        with tempfile.TemporaryDirectory(prefix="dt-vf-rollback-") as td:
            root = Path(td)
            kit_dir = root / "kit"
            data_dir = root / "data"
            game_dir = root / "game"
            (kit_dir / "runtime").mkdir(parents=True)
            data_dir.mkdir()
            game_dir.mkdir()

            # Build real version.dll runtime host + engine_sounds + vehicle_framework + standalone vehicle packs
            host_dll = kit_dir / "runtime" / "version.dll"
            eng_dll = root / "engine_sounds.dll"
            vf_dll = root / "vehicle_framework.dll"
            skid_dll = root / "s70_skidsteer.dll"
            baja_dll = root / "baja_buggy.dll"
            subprocess.run([sys.executable, str(ROOT / "host/build.py"), "--out", str(host_dll)], check=True)
            subprocess.run([sys.executable, str(ROOT / "mods/engine-sounds/build.py"), "--out", str(eng_dll)], check=True)
            vf_cmd = [sys.executable, str(ROOT / "mods/vehicle-framework/build.py"), "--out", str(vf_dll)]
            if not (shutil.which("dxc") or os.environ.get("DT_DXC_PATH")):
                vf_cmd.append("--allow-stub-shaders")
            subprocess.run(vf_cmd, check=True)
            subprocess.run([sys.executable, str(ROOT / "mods/s70-skidsteer/build.py"), "--out", str(skid_dll)], check=True)
            subprocess.run([sys.executable, str(ROOT / "mods/baja-buggy/build.py"), "--out", str(baja_dll)], check=True)

            # Seed mock vanilla game directory with dirttown.exe + vanilla save/config sentinels
            from verify import sha256_bytes
            stock_bytes = b"SYNTH_STOCK_EXE_VF_" + bytes(range(256)) * 4
            stock_sha = sha256_bytes(stock_bytes)
            vanilla_files = {
                "dirttown.exe": stock_bytes,
                "DIGSAVEG": b"VANILLA_WORLD_SAVE_BYTES_UNTOUCHED",
                "owned.toml": b"[owned]\ntruck = true\n",
                "paint.toml": b"[paint]\ntruck = [0.9, 0.4, 0.1]\n",
            }
            for name, content in vanilla_files.items():
                (game_dir / name).write_bytes(content)

            # Package all 4 mods into flat ZIPs with SHA256SUMS and import via loader/core.py
            for slug, dll_path in (
                ("engine-sounds", eng_dll),
                ("vehicle-framework", vf_dll),
                ("s70-skidsteer", skid_dll),
                ("baja-buggy", baja_dll),
            ):
                meta = json.loads((ROOT / "mods" / slug / "mod.json").read_text(encoding="utf-8"))
                meta["assets"] = []  # Keep temp ZIP compact
                meta["stock_exe_sha256"] = stock_sha
                meta["supported_exe_sha256"] = [stock_sha]
                mod_json_bytes = (json.dumps(meta, indent=2) + "\n").encode("utf-8")
                dll_bytes = dll_path.read_bytes()
                dll_name = meta["plugin"]["dll"]
                sums = f"{sha256_bytes(dll_bytes)}  {dll_name}\n{sha256_bytes(mod_json_bytes)}  mod.json\n".encode("utf-8")
                zpath = root / f"{slug}.zip"
                with zipfile.ZipFile(zpath, "w") as zf:
                    zf.writestr("mod.json", mod_json_bytes)
                    zf.writestr(dll_name, dll_bytes)
                    zf.writestr("SHA256SUMS", sums)
                imported = core.import_mod_zip(zpath, data_dir)
                self.assertEqual(imported.id, slug)

            installed = core.discover_mods(kit_dir, data_dir)
            self.assertEqual(
                {m.id for m in installed},
                {"engine-sounds", "vehicle-framework", "s70-skidsteer", "baja-buggy"},
            )
            core.check_mod_conflicts(installed)
            core.check_mod_requirements(installed)

            # Real deploy -> verify installed files & untouched vanilla sentinels -> real uninstall -> zero trace!
            old_stock_hash = core.STOCK_EXE_SHA256
            core.STOCK_EXE_SHA256 = stock_sha
            try:
                core.deploy_to_steam(
                    game_dir, installed, kit_dir, data_dir, ROOT / "loader", verify_depot=False
                )
                self.assertTrue((game_dir / "version.dll").is_file())
                self.assertTrue((game_dir / "dt_mods.toml").is_file())
                self.assertTrue((game_dir / "mods/engine-sounds/engine_sounds.dll").is_file())
                self.assertTrue((game_dir / "mods/vehicle-framework/vehicle_framework.dll").is_file())
                self.assertTrue((game_dir / "mods/s70-skidsteer/s70_skidsteer.dll").is_file())
                self.assertTrue((game_dir / "mods/baja-buggy/baja_buggy.dll").is_file())
                for name, content in vanilla_files.items():
                    self.assertEqual((game_dir / name).read_bytes(), content)

                core.uninstall_from_steam(game_dir, data_dir)
                remaining = sorted(p.relative_to(game_dir).as_posix() for p in game_dir.rglob("*"))
                self.assertEqual(remaining, sorted(vanilla_files.keys()))
                for name, content in vanilla_files.items():
                    self.assertEqual((game_dir / name).read_bytes(), content)
            finally:
                core.STOCK_EXE_SHA256 = old_stock_hash

    def test_qh400_paint_hlsl_dxc_and_blueprint_parity(self):
        """Verify QH-400 live g_vf_paint[5] HLSL compiles to DXIL 6.2 and blueprint defaults stay synced."""
        hlsl_text = (ROOT / "mods/qh400-helicopter/src/qh400.hlsl").read_text(encoding="utf-8")
        render_text = (ROOT / "mods/qh400-helicopter/src/qh400_render.h").read_text(encoding="utf-8")
        bp_text = (ROOT / "mods/vehicle-framework/src/vf_blueprints.h").read_text(encoding="utf-8")

        for sym in ("paintPrimary", "paintAccent", "paintDetail", "paintMode", "applyAirframePaint"):
            self.assertIn(sym, hlsl_text)
        self.assertIn("static_assert(sizeof(LightPS) == 256);", render_text)
        self.assertIn("apply_paint_to_light_ps", render_text)
        # Reconciled S70 Skidsteer & Class-1 Baja Buggy CAD/rig markers
        self.assertIn("skid_hd_tires_10x16.5", bp_text)
        self.assertIn("bucket_mouth_floor", bp_text)
        self.assertIn("solve_skidsteer_hydraulics", bp_text)
        self.assertIn("baja_29in_beadlock_knobby", bp_text)
        self.assertIn("assets/buggy_1seater.qh4m", bp_text)

        dxc_env = os.environ.get("DXC") or os.environ.get("DIRTTOWN_DXC") or ""
        dxc = Path(dxc_env) if dxc_env and Path(dxc_env).is_file() else (Path(shutil.which("dxc")) if shutil.which("dxc") else None)
        if dxc is None:
            self.skipTest("DXC not installed on this runner")

        env = os.environ.copy()
        dxc_lib = dxc.parent.parent / "lib"
        if dxc_lib.is_dir():
            env["LD_LIBRARY_PATH"] = f"{dxc_lib}:{env.get('LD_LIBRARY_PATH', '')}".rstrip(":")

        with tempfile.TemporaryDirectory(prefix="dt-qh400-dxc-test-") as td:
            out_dll = Path(td) / "qh400_heli.dll"
            proc = subprocess.run(
                [sys.executable, str(ROOT / "mods/qh400-helicopter/build.py"), "--dxc", str(dxc), "--out", str(out_dll)],
                env=env, capture_output=True, text=True,
            )
            self.assertEqual(proc.returncode, 0, f"QH-400 DXC build failed:\n{proc.stdout}\n{proc.stderr}")
            self.assertTrue(out_dll.is_file() and out_dll.stat().st_size > 100_000)

            vf_dll = Path(td) / "vehicle_framework.dll"
            proc_vf = subprocess.run(
                [sys.executable, str(ROOT / "mods/vehicle-framework/build.py"), "--dxc", str(dxc), "--out", str(vf_dll)],
                env=env, capture_output=True, text=True,
            )
            self.assertEqual(proc_vf.returncode, 0, f"Vehicle Framework DXC build failed:\n{proc_vf.stdout}\n{proc_vf.stderr}")
            self.assertTrue(vf_dll.is_file() and vf_dll.stat().st_size > 100_000)

    def test_vehicle_framework_bundled_assets_qh4m_and_wav_integrity(self):
        """Verify vehicle-framework bundles the 5 shared undercarriage WAVs + byte-identical DSP headers,
        while s70-skidsteer, baja-buggy, and tx240-trencher each ship their own complete QH4M/WAV/TOML assets."""
        import struct
        vf_dir = ROOT / "mods/vehicle-framework"
        es_dir = ROOT / "mods/engine-sounds"
        vf_meta = json.loads((vf_dir / "mod.json").read_text(encoding="utf-8"))
        expected_under = [
            "assets/audio/undercarriage/heavy_tires.wav",
            "assets/audio/undercarriage/moto_tires.wav",
            "assets/audio/undercarriage/offroad_tires.wav",
            "assets/audio/undercarriage/rubber_tracks.wav",
            "assets/audio/undercarriage/steel_tracks.wav",
        ]
        self.assertEqual(vf_meta.get("assets", []), expected_under)
        self.assertNotIn("engine-sounds", vf_meta.get("requires", []))
        self.assertNotIn("engine-sounds", vf_meta.get("recommended", []))
        for rel in expected_under:
            wav_path = vf_dir / rel
            self.assertTrue(wav_path.is_file(), f"vehicle-framework: missing shared undercarriage WAV {rel}")
            with wave.open(str(wav_path), "rb") as wf:
                self.assertEqual(wf.getnchannels(), 1, f"vehicle-framework/{rel}: must be mono")
                self.assertEqual(wf.getsampwidth(), 2, f"vehicle-framework/{rel}: must be PCM16")
                self.assertEqual(wf.getframerate(), 48000, f"vehicle-framework/{rel}: must be 48000 Hz")
                self.assertGreater(wf.getnframes(), 0, f"vehicle-framework/{rel}: empty WAV")

        # Keep shared freestanding engine DSP headers byte-identical between vehicle-framework and engine-sounds
        # so both standalone release ZIPs rebuild reproducibly with zero header drift.
        for hdr in ("dt_engine_math.h", "dt_engine_sim.h", "dt_engine_audio.h", "engine_voice_pool.h"):
            self.assertEqual(
                (vf_dir / "src" / hdr).read_bytes(),
                (es_dir / "src" / hdr).read_bytes(),
                f"Shared engine DSP header drifted between vehicle-framework/src/{hdr} and engine-sounds/src/{hdr}",
            )

        expected_packs = {
            "s70-skidsteer": {
                "asset_count": 36,
                "wav_count": 32,
                "qh4m": ("skidsteer_compact.qh4m", (36, 43)),
            },
            "baja-buggy": {
                "asset_count": 33,
                "wav_count": 29,
                "qh4m": ("buggy_1seater.qh4m", (43, 46)),
            },
            "tx240-trencher": {
                "asset_count": 35,
                "wav_count": 31,
                "qh4m": ("tx240_trencher.qh4m", (47, 52)),
            },
        }
        for slug, spec in expected_packs.items():
            mod_dir = ROOT / "mods" / slug
            meta = json.loads((mod_dir / "mod.json").read_text(encoding="utf-8"))
            self.assertNotIn("engine-sounds", meta.get("requires", []), f"{slug}: must not require engine-sounds")
            self.assertNotIn("engine-sounds", meta.get("recommended", []), f"{slug}: must not recommend engine-sounds")
            assets = meta["assets"]
            self.assertEqual(len(assets), spec["asset_count"], f"{slug}: unexpected asset count")
            self.assertIn("media/card.png", assets, f"{slug}: missing vanilla-style card thumbnail asset")
            wav_count = 0
            qh4m_checked = {}
            for rel in assets:
                fpath = mod_dir / rel
                self.assertTrue(fpath.is_file(), f"{slug}: missing declared asset {rel}")
                if fpath.suffix.lower() == ".png":
                    self.assertEqual(fpath.read_bytes()[:8], b"\x89PNG\r\n\x1a\n", f"{slug}/{rel}: bad PNG magic")
                elif fpath.suffix.lower() == ".wav":
                    wav_count += 1
                    with wave.open(str(fpath), "rb") as wf:
                        self.assertEqual(wf.getnchannels(), 1, f"{slug}/{rel}: must be mono")
                        self.assertEqual(wf.getsampwidth(), 2, f"{slug}/{rel}: must be PCM16")
                        self.assertEqual(wf.getframerate(), 48000, f"{slug}/{rel}: must be 48000 Hz")
                        self.assertGreater(wf.getnframes(), 0, f"{slug}/{rel}: empty WAV")
                elif fpath.suffix.lower() == ".qh4m":
                    raw = fpath.read_bytes()
                    magic, ver, parts, chunks, verts, idxs = struct.unpack_from("<6I", raw, 0)
                    self.assertEqual(magic, 0x4D344851, f"{slug}/{rel}: bad QH4M magic")
                    self.assertEqual(ver, 2, f"{slug}/{rel}: expected QH4M v2")
                    self.assertGreater(verts, 1000)
                    self.assertGreater(idxs, 3000)
                    qh4m_checked[fpath.name] = (parts, chunks)
            self.assertEqual(wav_count, spec["wav_count"], f"{slug}: unexpected WAV count")
            qh_name, qh_shape = spec["qh4m"]
            self.assertEqual(qh4m_checked.get(qh_name), qh_shape, f"{slug}: unexpected QH4M shape")


if __name__ == "__main__":
    unittest.main(verbosity=2)
