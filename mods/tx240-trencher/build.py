#!/usr/bin/env python3
"""Reproducible freestanding Win64 DLL builder for STRATA TX240 Tracked Rock Trencher (tx240_trencher.dll)."""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"


def build_plugin_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    inc_flags: list[str] = []
    if (MOD_DIR / "sdk").is_dir():
        inc_flags.append(f"-I{MOD_DIR / 'sdk'}")
    if (MOD_DIR.parent.parent / "sdk").is_dir():
        inc_flags.append(f"-I{MOD_DIR.parent.parent / 'sdk'}")

    with tempfile.TemporaryDirectory(prefix="dt-tx240-trencher-dll-") as td:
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
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
                *inc_flags, f"-I{SRC_DIR}",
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
    parser.add_argument("--out", type=Path, default=MOD_DIR / "tx240_trencher.dll")
    args = parser.parse_args()
    out = build_plugin_dll(args.out)
    print(f"Built {out} ({out.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
