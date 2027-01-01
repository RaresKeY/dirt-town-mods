"""Exercise native profile and synthetic disassembly contracts without game files."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tests.test_port_staging_build import build_synthetic_pe64, vpo


class CurrentProfileTests(unittest.TestCase):
    def test_native_audit_includes_both_slot_layouts(self):
        # The three service-only packs have no executable sites of their own.
        expected = set(vpo.AUDITED_MODS) - {"baja-buggy", "s70-skidsteer", "tx240-trencher"}
        for build, count in (("27366926", 30), ("27397682", 32), ("27427751", 32), ("27489676", 32)):
            with self.subTest(build=build):
                ops, _, errors = vpo.collect_plugin_ops(build)
                self.assertEqual(errors, [])
                self.assertEqual({op.mod for op in ops}, expected)
                patches = [op.detail for op in ops if op.mod == "multiplayer-optimizations"
                           and op.kind == "patch_bytes"]
                self.assertEqual(len(patches), count)
                self.assertIn("kExpV02WelcomeSlot", patches)
                self.assertIn("kExpV02RosterWarning", patches)
                for name in ("kExpRequestOwner", "kExpRequestSender"):
                    self.assertEqual(name in patches, build in ("27397682", "27427751", "27489676"))


class SharedUiProfileTests(unittest.TestCase):
    def test_audited_build_uses_one_translate_rva(self):
        build = "27535554"
        _, profiles, errors = vpo.collect_plugin_ops(build)
        self.assertEqual(errors, [])
        vehicle = profiles[f"vehicle-optimization:kBuild{build}"]
        vehicle["translate"] = int(vehicle["translate"]) + 1

        errors = vpo.check_ui_translate_profiles(build, profiles)
        self.assertEqual(len(errors), 1)
        self.assertIn(f"build {build}", errors[0])
        self.assertIn("vehicle-optimization.translate", errors[0])
        self.assertIn("qh400-helicopter.ui_translate", errors[0])

    def test_profiles_from_other_builds_and_unaudited_plugins_are_ignored(self):
        build = "27535554"
        profiles = {
            f"dlss:kBuild{build}": {"translate": 0x2000},
            f"qh400-helicopter:kBuild{build}": {"ui_translate": 0x2000},
            "dlss:kBuild27634278": {"translate": 0x3000},
            f"unaudited-plugin:kBuild{build}": {"translate": 0x3000},
        }
        self.assertEqual(vpo.check_ui_translate_profiles(build, profiles), [])


@unittest.skipUnless(shutil.which("llvm-objdump") or shutil.which("objdump"),
                     "LLVM/GNU objdump is required")
class PublicAudioContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        _, cls.profiles, errors = vpo.collect_plugin_ops("27184849")
        if errors:
            raise AssertionError(errors)

    def audio_errors(self, missing_offset=None):
        # A synthetic six-byte JNE precedes six independent VMOVSS reads.
        # Beginning inside its displacement misaligns the VEX instructions.
        # No game executable is needed or executed by this fixture.
        members = (0x3C, 0x40, 0x44, 0x48, 0x4C, 0x50)
        reads = b"".join(
            b"\x90" * 6 if offset == missing_offset
            else bytes.fromhex("c4c17a1046") + bytes((offset,))
            for offset in members
        )
        text = b"\x90" * 0x2D5 + b"\x0f\x85\x00\x00\x00\x00" + reads + b"\xc3"
        raw, _ = build_synthetic_pe64(text=text, text_rva=0xA5A000)
        with tempfile.TemporaryDirectory(prefix="dt-audio-contract-") as folder:
            path = Path(folder) / "synthetic.exe"
            path.write_bytes(raw)
            pe = vpo.PeImage(path)
            real_disassembly = subprocess.check_output

            def fixture_disassembly(command, **kwargs):
                start = next(int(arg.split("=", 1)[1], 16) for arg in command
                             if arg.startswith("--start-address="))
                if pe.image_base + 0xA5A000 <= start < pe.image_base + 0xA5A000 + len(text):
                    return real_disassembly(command, **kwargs)
                # This partial fixture contains no other audited functions.
                return ""

            with patch.object(vpo.subprocess, "check_output", side_effect=fixture_disassembly):
                errors, _ = vpo.verify_disassembly_struct_contracts(pe, "27184849", self.profiles)
        return [error for error in errors if "AudioVoice stereo gain smoothing" in error]

    def test_idle_reference_starter_and_target_are_independent(self):
        build = "27184849"
        voice = self.profiles["engine-sounds:kBuild" + build]
        raw, _ = build_synthetic_pe64(text=b"\xc3")
        with tempfile.TemporaryDirectory(prefix="dt-voice-") as folder:
            path = Path(folder) / "fixture.exe"
            path.write_bytes(raw)
            pe = vpo.PeImage(path)
            writer = vpo.VOICE_WRITERS[build]
            reader = voice["sample_engine_target"]
            blocks = {
                writer: ["vmovlps %xmm0, 0x270(%rdx)", "vmovss %xmm2, 0x58(%rdx)",
                         "vmovss %xmm0, 0xd0(%rdx)", "cmpb $0x1, %al", "cmpb $0x2, %al"],
                reader: ["vmovss 0x54(%rbx), %xmm1", "vmovss 0x58(%rbx), %xmm2",
                         "vmovss 0x270(%rbx), %xmm3", "vmovss 0xd0(%rbx), %xmm4",
                         "vmovss %xmm2, 0x54(%rbx)"],
            }

            def check(omit):
                def listing(command, **kwargs):
                    start = next(int(arg.split("=")[1], 16) for arg in command if arg.startswith("--start-address="))
                    return "\n".join(line for line in blocks.get(start - pe.image_base, []) if line != omit)

                with patch.object(vpo.subprocess, "check_output", side_effect=listing):
                    errors, _ = vpo.verify_disassembly_struct_contracts(pe, build, self.profiles)
                return [error for error in errors if "starter and RPM" in error]

            self.assertEqual(check(None), [])
            for block in blocks.values():
                for instruction in block:
                    with self.subTest(omitted=instruction):
                        self.assertEqual(len(check(instruction)), 1)

    def test_public_gain_reads_start_at_an_instruction_boundary(self):
        self.assertEqual(self.audio_errors(), [])

    def test_each_required_gain_read_is_still_checked(self):
        for offset, name in ((0x3C, "cur_L"), (0x40, "aim_L"), (0x44, "alpha_L"),
                             (0x48, "cur_R"), (0x4C, "aim_R"), (0x50, "alpha_R")):
            with self.subTest(member=name):
                errors = self.audio_errors(offset)
                self.assertEqual(len(errors), 1)
                self.assertIn(f"{name} +0x{offset:x}", errors[0])


if __name__ == "__main__":
    unittest.main()
