#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town Asset & TOML Overlay plugin (asset_overlay.dll).

Requires only Clang + LLD (clang++, llvm-dlltool, lld-link); zero game files and zero Windows SDK.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
REPO_ROOT = MOD_DIR.parent.parent
SRC_DIR = MOD_DIR / "src"


def resolve_sdk_dir() -> Path:
    local_sdk = MOD_DIR / "sdk"
    if (local_sdk / "dt_mod_api.h").is_file() and (local_sdk / "dt_asset_overlay_api.h").is_file():
        return local_sdk
    return REPO_ROOT / "sdk"


def build_plugin_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_dir = resolve_sdk_dir()

    with tempfile.TemporaryDirectory(prefix="dt-asset-overlay-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        obj = work / "plugin_main.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
                f"-I{sdk_dir}",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(SRC_DIR / "plugin_main.cpp"), "-o", str(obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/machine:x64", "/timestamp:0",
                f"/out:{output_dll}",
                str(obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for asset_overlay.dll")
    args = parser.parse_args()
    built = build_plugin_dll(args.out)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
