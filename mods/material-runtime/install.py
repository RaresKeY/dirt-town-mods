#!/usr/bin/env python3
"""Standalone CLI installer for the Dirt Town Material & Shader Runtime plugin (mods/material-runtime/).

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
MOD_ID = "material-runtime"
DLL_NAME = "material_runtime.dll"
HERE = Path(__file__).resolve().parent


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def cmd_install(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    if sha256_file(exe) != STOCK_EXE_SHA256:
        raise ValueError(f"Expected stock Dirt Town Steam build {BUILD_ID} dirttown.exe")
    dll_src = HERE / DLL_NAME
    manifest_src = HERE / "mod.json"
    if not dll_src.is_file() or not manifest_src.is_file():
        raise ValueError(f"Missing {DLL_NAME} or mod.json beside install.py")

    mod_dst = game_dir / "mods" / MOD_ID
    mod_dst.mkdir(parents=True, exist_ok=True)
    atomic_write(mod_dst / "mod.json", manifest_src.read_bytes())
    atomic_write(mod_dst / DLL_NAME, dll_src.read_bytes())
    print(f"Installed Dirt Town Material & Shader Runtime plugin into {mod_dst} (dirttown.exe untouched).")
    if not (game_dir / "version.dll").is_file():
        print("Note: Install Dirt Town Native Mod Loader (version.dll) into the game folder to activate plugins.")


def cmd_uninstall(game_dir: Path) -> None:
    mod_dst = game_dir.expanduser().resolve() / "mods" / MOD_ID
    if mod_dst.is_dir() and not mod_dst.is_symlink():
        shutil.rmtree(mod_dst)
    print(f"Removed {mod_dst}.")


def cmd_status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    print(f"Game folder     : {game_dir}")
    print(f"dirttown.exe    : {'stock build ' + BUILD_ID if sha256_file(exe) == STOCK_EXE_SHA256 else 'other build'}")
    print(f"Runtime host    : {'version.dll present' if (game_dir / 'version.dll').is_file() else 'missing (install Native Mod Loader)'}")
    print(f"Material runtime: {'installed' if (game_dir / 'mods' / MOD_ID / DLL_NAME).is_file() else 'not installed'}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for name, help_text in (
        ("install", f"Install mods/{MOD_ID}/ plugin into Steam game folder"),
        ("uninstall", f"Remove mods/{MOD_ID}/ plugin folder"),
        ("status", "Inspect plugin installation status"),
    ):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")
    args = parser.parse_args()
    try:
        if args.command == "install":
            cmd_install(args.game_dir)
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
