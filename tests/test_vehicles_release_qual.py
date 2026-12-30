"""Release qualification regression tests for native vehicle and flight mods."""

import json
from pathlib import Path
import re
import struct
import unittest

from scripts import verify_plugin_offsets as offsets


ROOT = Path(__file__).resolve().parents[1]
MODS = ROOT / "mods"


def _load_profiles(slug: str) -> dict[str, dict[str, object]]:
    source = (MODS / slug / "src/plugin_main.cpp").read_text(encoding="utf-8")
    tables = offsets._parse_file_consts(offsets._strip_comments(source))[3]
    return {k.removeprefix("kBuild"): v for k, v in tables.items() if k.startswith("kBuild")}


class VehiclesReleaseQualificationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.vf = _load_profiles("vehicle-framework")
        cls.qh = _load_profiles("qh400-helicopter")
        cls.r10 = _load_profiles("ridge10-glider")

    def test_27535554_requires_matching_native_profiles(self) -> None:
        for slug, profiles in (("vehicle-framework", self.vf), ("qh400-helicopter", self.qh),
                               ("ridge10-glider", self.r10)):
            with self.subTest(slug=slug):
                meta = json.loads((MODS / slug / "mod.json").read_text(encoding="utf-8"))
                idx = meta["supported_steam_builds"].index("27535554")
                self.assertEqual(meta["supported_exe_sha256"][idx], offsets.BUILD_SHAS["27535554"])
                self.assertFalse(meta.get("allow_unknown_build", False))
                self.assertEqual(profiles["27535554"]["avatar_seat_sync"], 0x5F4760)
                self.assertEqual(profiles["27535554"]["off_vtable_get_seat_pose"], 0x158)
        for profiles in (self.vf, self.qh):
            for build, expected in (("27535554", 0x4AE1A0), ("27634278", 0x4BD010), ("27700264", 0x4E1080)):
                self.assertEqual(profiles[build]["phys_set_body_xform"], expected)
            self.assertEqual(profiles["27489676"]["phys_destroy_body"], 0x49F760)
            self.assertEqual(profiles["27535554"]["phys_destroy_body"], 0x4C7400)
        self.assertEqual(self.vf["27535554"]["off_shop_on_site"], 0x290)

        # Pack DLLs carry zero direct game hooks and strictly require vehicle-framework.
        for slug in ("tx240-trencher", "s70-skidsteer", "baja-buggy"):
            with self.subTest(slug=slug):
                meta = json.loads((MODS / slug / "mod.json").read_text(encoding="utf-8"))
                self.assertIn("vehicle-framework", meta.get("requires", []))
                src = (MODS / slug / "src/plugin_main.cpp").read_text(encoding="utf-8")
                self.assertNotIn("hook_call(", src)
                self.assertNotIn("hook_jump(", src)
                self.assertNotIn("patch_bytes(", src)

    def test_27601761_crash_and_abi_fixes_pinned(self) -> None:
        vf2760 = self.vf["27601761"]
        qh2760 = self.qh["27601761"]
        r10_2760 = self.r10["27601761"]

        # Vehicle Framework GrainSystem::setTools, spawnGrainDedup, World::balance, and Shop ON SITE flag
        self.assertEqual(vf2760["grain_set_tools_site"], 0x114A2F3)
        self.assertEqual(vf2760["grain_set_tools_target"], 0x13618C0)
        self.assertEqual(vf2760["grain_spawn_dedup"], 0x135C640)
        self.assertEqual(vf2760["off_world_credits"], 0xFC10)
        self.assertEqual(vf2760["off_shop_on_site"], 0x290)
        for build, prof in self.vf.items():
            if build not in ("27535554", "27601761", "27634278", "27700264"):
                self.assertEqual(prof["off_shop_on_site"], 0, build)

        # Shared Avatar::seat_sync across VF, QH-400, and RIDGE 10 (never Walker::step 0x5EF910)
        self.assertEqual(vf2760["avatar_seat_sync"], 0x5E75F0)
        self.assertEqual(qh2760["avatar_seat_sync"], 0x5E75F0)
        self.assertEqual(r10_2760["avatar_seat_sync"], 0x5E75F0)

        # Controls EDIT scroll_end vs auto_showing parity between VF and QH-400
        self.assertEqual(qh2760["controls_scroll_end_site"], 0x122DF97)
        self.assertEqual(qh2760["controls_scroll_end_target"], 0x12C4220)
        self.assertEqual(qh2760["controls_auto_showing_site"], 0x1242AAE)
        self.assertEqual(qh2760["controls_auto_showing_target"], 0x130C350)

        # Real Physics::destroyBody (not Physics::isBodySleeping) on all three locally verified stock EXEs
        for build, expected in (("27601761", 0x4D0D60), ("27290801", 0x409E00), ("27140130", 0x2F89C0)):
            with self.subTest(build=build):
                self.assertEqual(self.vf[build]["phys_destroy_body"], expected)
                self.assertEqual(self.qh[build]["phys_destroy_body"], expected)

        # RIDGE 10 WalkerInput stride & Jump input compatibility across 27601761 / Staging / Public
        self.assertEqual(r10_2760["walker_input_stride"], 0xE8)
        self.assertEqual(self.r10["27290801"]["walker_input_stride"], 0xE4)
        self.assertEqual(self.r10["27184849"]["walker_input_stride"], 0x68)
        self.assertEqual(self.r10["27140130"]["walker_input_stride"], 0x68)

    def test_qh400_find_local_avatar_forwards_vec_size_abi(self) -> None:
        src = (MODS / "qh400-helicopter/src/plugin_main.cpp").read_text(encoding="utf-8")
        m = re.search(
            r"void\*\s+find_local_avatar\s*\(void\*\s+world\)\s*\{(?P<body>.*?)return\s+walker;",
            src,
            re.S,
        )
        self.assertIsNotNone(m)
        assert m is not None
        self.assertIn("g_build->vec_size_abi", m.group("body"))

    def test_sdk_avatar_tools_covers_every_declared_riding_offset(self) -> None:
        header = (ROOT / "sdk/dt_avatar_tools.h").read_text(encoding="utf-8")
        supported = {int(tok, 16) for tok in re.findall(r"riding_offset\s*!=\s*0x([0-9A-Fa-f]+)u", header)}
        for slug, profiles in (
            ("vehicle-framework", self.vf),
            ("qh400-helicopter", self.qh),
            ("ridge10-glider", self.r10),
        ):
            for build, prof in profiles.items():
                off = int(prof["off_avatar_riding"])  # type: ignore[arg-type]
                with self.subTest(slug=slug, build=build, off=hex(off)):
                    self.assertIn(off, supported)

    def test_terrain_writes_normal_and_cards_consistent_across_all_builds(self) -> None:
        for build in sorted(self.vf.keys()):
            exp_normal = int(build in offsets.EXPANDED_BUILDS)
            with self.subTest(build=build):
                self.assertEqual(self.vf[build]["terrain_writes_normal"], exp_normal)
                self.assertEqual(self.qh[build]["terrain_writes_normal"], exp_normal)
                self.assertEqual(self.r10[build]["terrain_writes_normal"], exp_normal)

        for slug in ("tx240-trencher", "s70-skidsteer", "baja-buggy", "qh400-helicopter"):
            with self.subTest(card=slug):
                meta = json.loads((MODS / slug / "mod.json").read_text(encoding="utf-8"))
                self.assertIn("media/card.png", meta["assets"])
                png = (MODS / slug / "media/card.png").read_bytes()
                self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(png[12:16], b"IHDR")
                width, height, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", png[16:29])
                self.assertEqual((width, height, bit_depth, interlace), (480, 200, 8, 0))
                self.assertIn(color_type, (0, 2, 4, 6))


if __name__ == "__main__":
    unittest.main()
