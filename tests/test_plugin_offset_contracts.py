"""Check the Public audio contract against a synthetic instruction-boundary fixture."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tests.test_port_staging_build import build_synthetic_pe64, vpo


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
