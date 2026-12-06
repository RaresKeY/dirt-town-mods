#!/usr/bin/env python3
"""Build clean, separate release ZIPs for Dirt Town Native Mod Loader and Dirt Town DLSS & DLAA."""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import stat
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))
sys.path.insert(0, str(ROOT / "mods/dlss"))

from build import build_dlss_exe, compile_motion_shaders  # noqa: E402
from patcher import BUILD_ID, DLSS_MAGIC, apply_payload, build_payload, inspect_payload  # noqa: E402


VERSION = "0.1.0"


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def write_zip(dest: Path, entries: dict[str, tuple[bytes, int]]) -> str:
    """Write a deterministic flat ZIP (with SHA256SUMS) and return its SHA-256."""
    sums = "".join(f"{sha256_bytes(data)}  {name}\n" for name, (data, _) in sorted(entries.items())).encode("utf-8")
    all_entries = {**entries, "SHA256SUMS": (sums, 0o644)}
    dest.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name, (data, mode) in sorted(all_entries.items()):
            info = zipfile.ZipInfo(name, date_time=(2026, 12, 6, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    return sha256_bytes(dest.read_bytes())


def read_entry(path: Path, crlf: bool = False) -> tuple[bytes, int]:
    data = path.read_bytes()
    if crlf:
        data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
    mode = stat.S_IMODE(path.stat().st_mode)
    return data, mode


def build_loader_zip(out_dir: Path) -> Path:
    entries: dict[str, tuple[bytes, int]] = {}
    loader_dir = ROOT / "loader"
    for name in ("main.py", "core.py", "patcher.py", "steam.py", "theme.py", "ui.py", "ui_tk.py", "stock-files.sha256"):
        entries[f"loader/{name}"] = read_entry(loader_dir / name)
    # Root launcher scripts delegate cleanly into loader/main.py.
    sh_data = b'#!/usr/bin/env bash\nset -euo pipefail\ncd -- "$(dirname -- "$0")"\nexec python3 loader/main.py "$@"\n'
    cmd_data = (
        "@echo off\r\n"
        "setlocal\r\n"
        'cd /d "%~dp0"\r\n'
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 (\r\n"
        "    py -3 loader\\main.py %*\r\n"
        "    exit /b %errorlevel%\r\n"
        ")\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 (\r\n"
        "    python loader\\main.py %*\r\n"
        "    exit /b %errorlevel%\r\n"
        ")\r\n"
        "echo Dirt Town Native Mod Loader requires Python 3.10 or later.\r\n"
        "echo Download Python from https://www.python.org/downloads/ (include tcl/tk for the GUI).\r\n"
        "pause\r\n"
        "exit /b 1\r\n"
    ).encode("utf-8")
    entries["Start Loader.sh"] = (sh_data, 0o755)
    entries["Start Loader.cmd"] = (cmd_data, 0o644)
    for doc in ("README.md", "PROVENANCE.md", "vendored/THIRD_PARTY_NOTICES.md"):
        entries[doc] = read_entry(ROOT / doc)

    dest = out_dir / f"dirt-town-native-mod-loader-{VERSION}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    return dest


def build_dlss_zip(out_dir: Path, patch_bytes: bytes) -> Path:
    mod_dir = ROOT / "mods/dlss"
    entries: dict[str, tuple[bytes, int]] = {
        "mod.json": read_entry(mod_dir / "mod.json"),
        "dlss.patch": (patch_bytes, 0o644),
        "install.py": read_entry(mod_dir / "install.py"),
        "build.py": read_entry(mod_dir / "build.py"),
        "README.md": read_entry(mod_dir / "README.md"),
        "PROVENANCE.md": read_entry(ROOT / "PROVENANCE.md"),
        "vendored/THIRD_PARTY_NOTICES.md": read_entry(ROOT / "vendored/THIRD_PARTY_NOTICES.md"),
    }
    for src_file in sorted((mod_dir / "src").iterdir()):
        if src_file.is_file():
            entries[f"src/{src_file.name}"] = read_entry(src_file)

    dest = out_dir / f"dirt-town-dlss-dlaa-{VERSION}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    return dest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock-exe", type=Path, required=True, help="Local stock Dirt Town build 27140130 dirttown.exe")
    parser.add_argument("--dxc", type=Path, help="Path to Linux DXC v1.10.2611 binary")
    parser.add_argument("--shader-dir", type=Path, help="Directory containing precompiled motion DXIL shaders")
    parser.add_argument("--out", type=Path, required=True, help="Output directory for release ZIPs and SHA256SUMS")
    parser.add_argument("--raw-bss", action="store_true", help="Disable PE virtual BSS optimization")
    args = parser.parse_args()

    if not args.dxc and not args.shader_dir:
        parser.error("Provide --dxc or --shader-dir")

    out_dir = args.out.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    stock_exe = args.stock_exe.expanduser().resolve()

    with tempfile.TemporaryDirectory(prefix="dt-release-") as td:
        work = Path(td)
        if args.dxc:
            shaders = compile_motion_shaders(args.dxc.expanduser().resolve(), work, ROOT / "mods/dlss/src")
        else:
            sd = args.shader_dir.expanduser().resolve()
            shaders = {
                "camera": sd / "camera-motion.dxil",
                "rigid_vs": sd / "rigid-vs.dxil",
                "rigid_ps": sd / "rigid-ps.dxil",
                "skin_vs": sd / "skin-motion.dxil",
            }
        stock_bytes, patched_bytes = build_dlss_exe(
            stock_exe,
            work / "dirttown-dlss.exe",
            shaders["camera"],
            shaders["rigid_vs"],
            shaders["rigid_ps"],
            shaders["skin_vs"],
            virtual_bss=not args.raw_bss,
        )
        patch_bytes = build_payload(stock_bytes, patched_bytes, DLSS_MAGIC)
        # Round-trip verification before packaging.
        reconstructed = apply_payload(stock_bytes, patch_bytes)
        if bytes(reconstructed) != patched_bytes:
            raise RuntimeError("dlss.patch round-trip mismatch")
        meta = inspect_payload(patch_bytes)

    loader_zip = build_loader_zip(out_dir)
    dlss_zip = build_dlss_zip(out_dir, patch_bytes)
    patch_out = out_dir / "dlss.patch"
    patch_out.write_bytes(patch_bytes)

    sums_lines = []
    for artifact in (loader_zip, dlss_zip):
        digest = sha256_bytes(artifact.read_bytes())
        sums_lines.append(f"{digest}  {artifact.name}\n")
    (out_dir / "SHA256SUMS").write_text("".join(sums_lines), encoding="utf-8")

    print(
        f"Built dlss.patch: {len(patch_bytes)} bytes "
        f"(edits={meta['edit_count']} / {meta['edit_bytes']} B, appended={meta['appended_bytes']} B)"
    )
    print(f"Built {loader_zip.name}: {loader_zip.stat().st_size} bytes")
    print(f"Built {dlss_zip.name}: {dlss_zip.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
