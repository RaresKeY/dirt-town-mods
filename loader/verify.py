"""Zero-dependency SHA-256 and PE verification helpers for Dirt Town Native Mod Loader."""

from __future__ import annotations

import hashlib
from pathlib import Path
import struct


APP_ID = "5275590"
STAGING_BUILD_27267753 = "27267753"
STOCK_EXE_27267753_SHA256 = "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f"
BUILD_ID = "27184849"
STOCK_EXE_SHA256 = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140"
PREV_BUILD_27140130 = "27140130"
STOCK_EXE_27140130_SHA256 = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"
STAGING_BUILD_27700264 = "27700264"
STAGING_BUILD_27634278 = "27634278"
STAGING_BUILD_27601761 = "27601761"
PUBLIC_BUILD_27535554 = "27535554"
STAGING_BUILD_27489676 = "27489676"
STOCK_EXE_27700264_SHA256 = "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc"
STOCK_EXE_27634278_SHA256 = "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876"
STOCK_EXE_27601761_SHA256 = "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6"
STOCK_EXE_27535554_SHA256 = "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c"
STOCK_EXE_27489676_SHA256 = "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970"
STAGING_BUILD_27427751 = "27427751"
STOCK_EXE_27427751_SHA256 = "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24"
STAGING_BUILD_27397682 = "27397682"
STOCK_EXE_27397682_SHA256 = "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef"
PUBLIC_BUILD_27366926 = "27366926"
STOCK_EXE_27366926_SHA256 = "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35"
STAGING_BUILD_27314317 = "27314317"
STOCK_EXE_27314317_SHA256 = "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd"
STAGING_BUILD_27290801 = "27290801"
STOCK_EXE_27290801_SHA256 = "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1"

# Maps known untouched Steam dirttown.exe SHA-256 digests to (build_id, manifest_filename).
KNOWN_STOCK_BUILDS: dict[str, tuple[str, str]] = {
    STOCK_EXE_27700264_SHA256: (STAGING_BUILD_27700264, "stock-files-27700264.sha256"),
    STOCK_EXE_27634278_SHA256: (STAGING_BUILD_27634278, "stock-files-27634278.sha256"),
    STOCK_EXE_27601761_SHA256: (STAGING_BUILD_27601761, "stock-files-27601761.sha256"),
    STOCK_EXE_27535554_SHA256: (PUBLIC_BUILD_27535554, "stock-files-27535554.sha256"),
    STOCK_EXE_27489676_SHA256: (STAGING_BUILD_27489676, "stock-files-27489676.sha256"),
    STOCK_EXE_27427751_SHA256: (STAGING_BUILD_27427751, "stock-files-27427751.sha256"),
    STOCK_EXE_27397682_SHA256: (STAGING_BUILD_27397682, "stock-files-27397682.sha256"),
    STOCK_EXE_27366926_SHA256: (PUBLIC_BUILD_27366926, "stock-files-27366926.sha256"),
    STOCK_EXE_27314317_SHA256: (STAGING_BUILD_27314317, "stock-files-27314317.sha256"),
    STOCK_EXE_27290801_SHA256: (STAGING_BUILD_27290801, "stock-files-27290801.sha256"),
    STOCK_EXE_27267753_SHA256: (STAGING_BUILD_27267753, "stock-files-27267753.sha256"),
    STOCK_EXE_SHA256: (BUILD_ID, "stock-files.sha256"),
    STOCK_EXE_27140130_SHA256: (PREV_BUILD_27140130, "stock-files-27140130.sha256"),
}

# Human-friendly branch/build labels across Public, Legacy, and Staging builds.
KNOWN_BUILD_LABELS: dict[str, str] = {
    BUILD_ID: f"Public {BUILD_ID}",
    PREV_BUILD_27140130: f"Legacy {PREV_BUILD_27140130}",
    STAGING_BUILD_27267753: f"Staging {STAGING_BUILD_27267753}",
    STAGING_BUILD_27700264: f"Staging5 {STAGING_BUILD_27700264}",
    STAGING_BUILD_27634278: f"Staging4 {STAGING_BUILD_27634278}",
    STAGING_BUILD_27601761: f"Staging4 {STAGING_BUILD_27601761}",
    PUBLIC_BUILD_27535554: f"Public / Staging3 {PUBLIC_BUILD_27535554}",
    STAGING_BUILD_27489676: f"Staging3 {STAGING_BUILD_27489676}",
    STAGING_BUILD_27427751: f"Staging3 {STAGING_BUILD_27427751}",
    STAGING_BUILD_27397682: f"Staging3 {STAGING_BUILD_27397682}",
    PUBLIC_BUILD_27366926: f"Public {PUBLIC_BUILD_27366926}",
    STAGING_BUILD_27314317: f"Staging {STAGING_BUILD_27314317}",
    STAGING_BUILD_27290801: f"Staging {STAGING_BUILD_27290801}",
}


def format_build_label(build_id: str | None, steam_branch: str | None = None) -> str:
    """Return a clean human-readable branch/build label (e.g. 'Public 27184849', 'Legacy 27140130', 'Staging 27267753')."""
    bid = (build_id or "").strip()
    branch = (steam_branch or "").strip()
    if bid and bid in KNOWN_BUILD_LABELS:
        known = KNOWN_BUILD_LABELS[bid]
        if branch and branch.lower() != "public" and not known.lower().startswith(branch.lower() + " "):
            return f"{branch.capitalize()} {bid}"
        return known
    if bid and bid != "unknown":
        if branch:
            return f"{branch.capitalize()} {bid}"
        return f"Build {bid}"
    if branch:
        return branch.capitalize()
    return "Unknown build"


def sha256_bytes(data: bytes | bytearray) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        if hasattr(hashlib, "file_digest"):
            return hashlib.file_digest(stream, "sha256").hexdigest()
        digest = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
        return digest.hexdigest()


def verify_win64_dll(path: Path) -> None:
    """Confirm that a file is a valid x86-64 PE32+ DLL (without executing it)."""
    if not path.is_file() or path.is_symlink():
        raise ValueError(f"Plugin DLL not found: {path}")
    data = path.read_bytes()
    if len(data) < 0x100 or data[:2] != b"MZ":
        raise ValueError(f"Not a valid PE binary: {path.name}")
    pe_off, = struct.unpack_from("<I", data, 0x3C)
    if pe_off + 24 > len(data) or data[pe_off:pe_off + 4] != b"PE\0\0":
        raise ValueError(f"Corrupt PE header: {path.name}")
    machine, _, _, _, _, opt_sz, chars = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    if machine != 0x8664:
        raise ValueError(f"Expected x86-64 DLL (machine 0x8664), got {machine:#x}: {path.name}")
    if (chars & 0x2000) == 0:
        raise ValueError(f"Expected a DLL image (IMAGE_FILE_DLL): {path.name}")
    optional_header = pe_off + 24
    if opt_sz < 2 or optional_header + opt_sz > len(data):
        raise ValueError(f"Truncated PE32+ header: {path.name}")
    if struct.unpack_from("<H", data, optional_header)[0] != 0x20B:
        raise ValueError(f"Expected PE32+ header: {path.name}")


def read_verified_provider(dll_path: Path, expected_name: str, expected_sha256: str, label: str) -> tuple[str, bytes]:
    """Read a user-supplied vendor DLL and verify its exact SHA-256 digest."""
    if not dll_path.is_file():
        raise ValueError(f"Provider DLL not found: {dll_path}")
    data = dll_path.read_bytes()
    actual = sha256_bytes(data)
    if actual != expected_sha256:
        raise ValueError(
            f"Expected {label} ({expected_name}, SHA-256 {expected_sha256[:16]}...), "
            f"got {actual[:16]}... at {dll_path}"
        )
    return expected_name, data
