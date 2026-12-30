"""Cross-check the native helicopter and glider profiles without a game install."""

import json
from pathlib import Path
import unittest

from scripts import verify_plugin_offsets as offsets


MODS = Path(__file__).resolve().parents[1] / "mods"


def supported_builds(slug):
    meta = json.loads((MODS / slug / "mod.json").read_text(encoding="utf-8"))
    return dict(zip(meta["supported_steam_builds"], meta["supported_exe_sha256"], strict=True))


def flight_profiles(slug):
    source = (MODS / slug / "src/plugin_main.cpp").read_text(encoding="utf-8")
    tables = offsets._parse_file_consts(offsets._strip_comments(source))[3]
    return {key.removeprefix("kBuild"): value for key, value in tables.items() if key.startswith("kBuild")}


class FlightProfileTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.vf = flight_profiles("vehicle-framework")
        cls.heli = flight_profiles("qh400-helicopter")
        cls.glider = flight_profiles("ridge10-glider")

    def test_build_claims_match_compiled_profiles_and_stock_hashes(self):
        for slug, profiles in (
            ("vehicle-framework", self.vf),
            ("qh400-helicopter", self.heli),
            ("ridge10-glider", self.glider),
        ):
            with self.subTest(slug=slug):
                self.assertEqual(supported_builds(slug), {b: offsets.BUILD_SHAS[b] for b in profiles})

    def test_flight_plugins_agree_on_shared_world_and_draw_hooks(self):
        for build in self.heli.keys() & self.glider.keys():
            with self.subTest(build=build):
                heli, glider = self.heli[build], self.glider[build]
                for field in sorted(heli.keys() & glider.keys()):
                    self.assertEqual(heli[field], glider[field], field)
                if build in self.vf:
                    vf = self.vf[build]
                    for field in sorted(vf.keys() & heli.keys()):
                        self.assertEqual(vf[field], heli[field], f"vf vs qh400 {field}")
                    for field in sorted(vf.keys() & glider.keys()):
                        self.assertEqual(vf[field], glider[field], f"vf vs ridge10 {field}")

    def test_walker_and_sling_layouts_are_independent(self):
        # The climb state moved on Public even though the Walker size stayed the same.
        for build, stride, climb, pose, count, solver in (
            ("27314317", 0x71E0, 0x1840, 0x128, 0x150, 0x5C0),
            ("27366926", 0x71E0, 0x1844, 0x148, 0x170, 0x5C0),
            ("27397682", 0x7200, 0x1864, 0x158, 0x180, 0x5E0),
            ("27427751", 0x7200, 0x1864, 0x158, 0x180, 0x5E0),
            ("27489676", 0x7240, 0x18A4, 0x158, 0x180, 0x5E0),
            ("27601761", 0x7260, 0x18C4, 0x160, 0x188, 0x5E0),
            ("27634278", 0x7260, 0x18C4, 0x160, 0x188, 0x5E0),
            ("27700264", 0x7260, 0x18C4, 0x160, 0x188, 0x5E0),
        ):
            with self.subTest(build=build):
                glider = self.glider[build]
                self.assertEqual(glider["walker_stride"], stride)
                self.assertEqual(glider["off_avatar_climb_state"], climb)
                self.assertEqual(glider["off_vtable_get_seat_pose"], pose)
                self.assertEqual(glider["off_vtable_get_seat_count"], count)
                self.assertEqual(self.heli[build]["chain_solver_entry_stride"], solver)
        with self.subTest(build="27535554"):
            glider = self.glider["27535554"]
            self.assertEqual(glider["walker_stride"], 0x7260)
            self.assertEqual(glider["walker_input_stride"], 0xE4)
            self.assertEqual(glider["off_avatar_jolt_body"], 0x1048)
            self.assertEqual(glider["off_avatar_climb_state"], 0x18C4)
            self.assertEqual(glider["off_vtable_get_seat_pose"], 0x158)
            self.assertEqual(glider["off_vtable_get_seat_count"], 0x180)
            self.assertTrue(glider["vec_size_abi"])

    def test_pack_and_flight_manifests_pin_both_current_builds(self):
        for slug in ("baja-buggy", "s70-skidsteer", "tx240-trencher", "qh400-helicopter", "ridge10-glider"):
            with self.subTest(slug=slug):
                builds = supported_builds(slug)
                for build in ("27366926", "27397682", "27427751", "27489676", "27601761", "27634278", "27700264"):
                    self.assertEqual(builds[build], offsets.BUILD_SHAS[build])
