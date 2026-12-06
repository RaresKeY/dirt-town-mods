#!/usr/bin/env python3
"""Standalone CLI installer for the Dirt Town Temporal FSR runtime plugin (mods/fsr/).

Requires only the Python 3.10+ standard library. Never modifies dirttown.exe on disk.
Requires Dirt Town Native Mod Loader's version.dll runtime host in the game folder.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import sys

BUILD_ID = "27140130"
STOCK_EXE_SHA256 = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"
FSR_NAME = "amd_fidelityfx_upscaler_dx12.dll"
FSR_SHA256 = "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace"
FSR_LABEL = "AMD FidelityFX FSR SDK 2.4.0 Windows x64"
HERE = Path(__file__).resolve().parent


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def cmd_install(game_dir: Path, fsr_path: Path | None) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    if sha256_file(exe) != STOCK_EXE_SHA256:
        raise ValueError(f"Expected stock Dirt Town Steam build {BUILD_ID} dirttown.exe")

    dll_src = HERE / "fsr.dll"
    manifest_src = HERE / "mod.json"
    if not dll_src.is_file() or not manifest_src.is_file():
        raise ValueError("Missing fsr.dll or mod.json beside install.py")

    if fsr_path is not None:
        fsr_file = fsr_path.expanduser().resolve()
        if not fsr_file.is_file() or sha256_file(fsr_file) != FSR_SHA256:
            raise ValueError(f"Expected {FSR_LABEL} ({FSR_NAME}, SHA-256 {FSR_SHA256[:16]}...)")
        atomic_write(game_dir / FSR_NAME, fsr_file.read_bytes())

    mod_dst = game_dir / "mods" / "fsr"
    mod_dst.mkdir(parents=True, exist_ok=True)
    atomic_write(mod_dst / "mod.json", manifest_src.read_bytes())
    atomic_write(mod_dst / "fsr.dll", dll_src.read_bytes())

    print(f"Installed Dirt Town Temporal FSR plugin into {mod_dst} (dirttown.exe untouched).")
    if not (game_dir / "version.dll").is_file():
        print("Note: Install Dirt Town Native Mod Loader (version.dll) into the game folder to activate plugins.")
    if not (game_dir / FSR_NAME).is_file():
        print(f"Note: Place {FSR_NAME} ({FSR_LABEL}) beside dirttown.exe to enable FSR.")
    if (game_dir / "mods" / "dlss").is_dir():
        print("Warning: mods/dlss is also installed; disable DLSS when using FSR (mutually exclusive upscalers).")


def cmd_uninstall(game_dir: Path) -> None:
    mod_dst = game_dir.expanduser().resolve() / "mods" / "fsr"
    if mod_dst.is_dir() and not mod_dst.is_symlink():
        shutil.rmtree(mod_dst)
    print(f"Removed {mod_dst}.")


def cmd_status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    print(f"Game folder : {game_dir}")
    print(f"dirttown.exe: {'stock build ' + BUILD_ID if sha256_file(exe) == STOCK_EXE_SHA256 else 'other build'}")
    print(f"Runtime host: {'version.dll present' if (game_dir / 'version.dll').is_file() else 'missing (install Native Mod Loader)'}")
    print(f"FSR plugin  : {'installed' if (game_dir / 'mods/fsr/fsr.dll').is_file() else 'not installed'}")
    dll = game_dir / FSR_NAME
    print(f"AMD FSR DLL : {'verified' if dll.is_file() and sha256_file(dll) == FSR_SHA256 else ('present (unverified)' if dll.is_file() else 'missing')}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_in = sub.add_parser("install", help="Install mods/fsr/ plugin into Steam game folder")
    p_in.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")
    p_in.add_argument("--fsr-dll", type=Path, help="Path to local AMD FSR SDK 2.4.0 amd_fidelityfx_upscaler_dx12.dll")

    p_un = sub.add_parser("uninstall", help="Remove mods/fsr/ plugin folder")
    p_un.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")

    p_st = sub.add_parser("status", help="Inspect FSR plugin installation status")
    p_st.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")

    args = parser.parse_args()
    try:
        if args.command == "install":
            cmd_install(args.game_dir, args.fsr_dll)
        elif args.command == "uninstall":
            cmd_uninstall(args.game_dir)
        else:
            cmd_status(args.game_dir)
    except (OSError, ValueError) as err:
        print(f"Error: {err}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
