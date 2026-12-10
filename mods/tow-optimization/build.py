#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town Tow-Chain Optimization plugin (tow_optimization.dll).

Compiles plugin_main.cpp without AVX2 (safe CPUID guard on all x86-64 CPUs) and compiles the
AVX2+FMA linear solver, wrap solver, and contact pipeline units freestanding with zero CRT.
Requires only Clang + LLD (clang, clang++, llvm-dlltool, lld-link); zero game files needed.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"

AVX2_SOURCES = (
    "structured_solver.cpp",
    "wrap_solver.cpp",
    "contact_and_pipeline.cpp",
    "heightfield_narrowphase.cpp",
    "gen2_solver.cpp",
)


def build_plugin_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_dir = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else MOD_DIR.parent.parent / "sdk"

    with tempfile.TemporaryDirectory(prefix="dt-tow-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )

        objects: list[Path] = []
        asm_obj = work / "chain_hooks.obj"
        subprocess.run(
            ["clang", "--target=x86_64-pc-windows-msvc", "-c", str(SRC_DIR / "chain_hooks.S"), "-o", str(asm_obj)],
            check=True,
        )
        objects.append(asm_obj)

        # plugin_main.cpp compiles at baseline x86-64 so CPUID guard executes safely before AVX2 hooks activate.
        main_obj = work / "plugin_main.obj"
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
                f"-I{sdk_dir}",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
                "-fno-stack-protector", "-fno-threadsafe-statics", "-mno-stack-arg-probe", "-fno-builtin",
                "-DDT_CHAIN_FREESTANDING",
                "-c", str(SRC_DIR / "plugin_main.cpp"), "-o", str(main_obj),
            ],
            check=True,
        )
        objects.append(main_obj)

        # Hot solver units compile with AVX2+FMA, bounded 20 KiB ceiling on outlined helpers, and freestanding __chkstk.
        avx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O3",
            "-mavx2", "-mfma",
            "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=20480",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
            "-fno-stack-protector", "-fno-threadsafe-statics", "-fno-builtin",
            "-DDT_CHAIN_FREESTANDING",
        ]
        for cpp_name in AVX2_SOURCES:
            obj = work / f"{cpp_name}.obj"
            subprocess.run([*avx_flags, "-c", str(SRC_DIR / cpp_name), "-o", str(obj)], check=True)
            objects.append(obj)

        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64", "/timestamp:0",
                f"/out:{output_dll}",
                *map(str, objects),
                str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for tow_optimization.dll")
    args = parser.parse_args()
    built = build_plugin_dll(args.out)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
