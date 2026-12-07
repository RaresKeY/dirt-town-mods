#!/usr/bin/env python3
"""Reproducible builder for the Dirt Town Material & Shader Runtime plugin (material_runtime.dll).

Requires only Clang + LLD (clang++, llvm-dlltool, lld-link); zero game files and zero Windows SDK.
"""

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
    sdk_dir = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else MOD_DIR.parent.parent / "sdk"

    with tempfile.TemporaryDirectory(prefix="dt-material-runtime-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        core_obj = work / "material_core.obj"
        rt_obj = work / "material_runtime.obj"
        cap_obj = work / "capture-renderer.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        cxx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
            "-Wall", "-Wextra", "-Werror",
            f"-I{sdk_dir}", f"-I{SRC_DIR}",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
        ]
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "material_core.cpp"), "-o", str(core_obj)], check=True)
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "material_runtime.cpp"), "-o", str(rt_obj)], check=True)
        subprocess.run(
            [
                "clang", "--target=x86_64-pc-windows-msvc",
                "-c", str(SRC_DIR / "capture-renderer.S"), "-o", str(cap_obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/machine:x64", "/timestamp:0",
                f"/out:{output_dll}",
                str(core_obj), str(rt_obj), str(cap_obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for material_runtime.dll")
    args = parser.parse_args()
    built = build_plugin_dll(args.out)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
