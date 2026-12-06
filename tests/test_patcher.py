"""Unit tests for the binary patch format and provider verification."""

from __future__ import annotations

from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))

from patcher import (  # noqa: E402
    DLSS_MAGIC,
    apply_payload,
    build_payload,
    inspect_payload,
    read_verified_provider,
    sha256_bytes,
)


class TestPatcher(unittest.TestCase):
    def test_roundtrip_and_inspect(self):
        stock = b"STOCK_EXE_HEADER_" + bytes(range(256)) * 8
        patched = bytearray(stock)
        patched[64:72] = b"HOOKED!!"
        patched[512:517] = b"\xe9\x10\x00\x00\x00"
        patched.extend(b"\x90" * 1024)

        payload = build_payload(stock, bytes(patched), DLSS_MAGIC)
        meta = inspect_payload(payload)
        self.assertEqual(meta["magic"], "DTDLS001")
        self.assertEqual(meta["original_sha256"], sha256_bytes(stock))
        self.assertEqual(meta["patched_sha256"], sha256_bytes(patched))
        self.assertEqual(meta["edit_count"], 2)
        self.assertEqual(meta["edit_bytes"], 13)
        self.assertEqual(meta["appended_bytes"], 1024)

        restored = apply_payload(stock, payload)
        self.assertEqual(bytes(restored), bytes(patched))

    def test_rejects_corrupt_payload_and_wrong_stock(self):
        stock = b"STOCK_DATA_" + bytes(range(256)) * 4
        patched = bytearray(stock)
        patched[16:20] = b"ABCD"
        patched.extend(b"\xcc" * 64)
        payload = build_payload(stock, bytes(patched), DLSS_MAGIC)

        # Single-bit flip in payload fails patched hash check.
        corrupt = bytearray(payload)
        corrupt[-1] ^= 0x01
        with self.assertRaises(ValueError):
            apply_payload(stock, bytes(corrupt))

        # Wrong stock binary fails original hash check.
        wrong = bytearray(stock)
        wrong[0] ^= 0xFF
        with self.assertRaises(ValueError):
            apply_payload(bytes(wrong), payload)

        # Truncated payload rejected.
        with self.assertRaises(ValueError):
            inspect_payload(payload[:16])

    def test_provider_verification(self):
        with tempfile.TemporaryDirectory() as td:
            dll = Path(td) / "nvngx_dlss.dll"
            body = b"FAKE_PROVIDER_DLL_BYTES"
            dll.write_bytes(body)
            good_hash = sha256_bytes(body)
            name, data = read_verified_provider(dll, "nvngx_dlss.dll", good_hash, "Test DLSS")
            self.assertEqual(name, "nvngx_dlss.dll")
            self.assertEqual(data, body)

            with self.assertRaises(ValueError):
                read_verified_provider(dll, "nvngx_dlss.dll", "0" * 64, "Test DLSS")


if __name__ == "__main__":
    unittest.main(verbosity=2)
