#!/usr/bin/env python3
"""Reproducible freestanding Win64 C++20 builder for the hello-plugin starter (hello_plugin.dll).

Default toolchain: Clang + LLD (clang++, llvm-dlltool, lld-link) with zero Windows SDK required.
Optional toolchain: --toolchain mingw (x86_64-w64-mingw32-g++ + x86_64-w64-mingw32-dlltool).
"""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"
SDK_DIR = MOD_DIR.parent.parent


def resolve_sdk_dir() -> Path:
    local_sdk = MOD_DIR / "sdk"
    if (local_sdk / "dt_mod_api.h").is_file():
        return local_sdk
    if (SDK_DIR / "dt_mod_api.h").is_file():
        return SDK_DIR
    raise FileNotFoundError("Could not locate Dirt Town SDK headers (dt_mod_api.h)")


def build_with_clang(output_dll: Path, sdk_dir: Path) -> Path:
    for tool in ("clang++", "llvm-dlltool", "lld-link"):
        if shutil.which(tool) is None:
            raise FileNotFoundError(f"Required LLVM tool not found on PATH: {tool}")

    with tempfile.TemporaryDirectory(prefix="dt-hello-plugin-") as td:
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
                "-ffreestanding", "-fno-exceptions", "-fno-rtti",
                "-fno-threadsafe-statics", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(SRC_DIR / "plugin_main.cpp"), "-o", str(obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64", "/timestamp:0",
                f"/out:{output_dll}",
                str(obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def build_with_mingw(output_dll: Path, sdk_dir: Path) -> Path:
    for tool in ("x86_64-w64-mingw32-g++", "x86_64-w64-mingw32-dlltool"):
        if shutil.which(tool) is None:
            raise FileNotFoundError(f"Required MinGW-w64 tool not found on PATH: {tool}")

    with tempfile.TemporaryDirectory(prefix="dt-hello-plugin-mingw-") as td:
        work = Path(td)
        k32_lib = work / "libkernel32_min.a"

        subprocess.run(
            ["x86_64-w64-mingw32-dlltool", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            [
                "x86_64-w64-mingw32-g++", "-std=c++20", "-O2", "-shared",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
                f"-I{sdk_dir}",
                "-ffreestanding", "-nostdlib", "-fno-exceptions", "-fno-rtti",
                "-fno-threadsafe-statics", "-fno-stack-protector",
                "-mno-stack-arg-probe", "-fno-builtin",
                "-Wl,--entry,DllMain", "-Wl,--enable-stdcall-fixup",
                str(SRC_DIR / "plugin_main.cpp"), str(k32_lib),
                "-o", str(output_dll),
            ],
            check=True,
        )
    return output_dll


def build_plugin_dll(output_dll: Path, toolchain: str = "clang") -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_dir = resolve_sdk_dir()
    if toolchain == "mingw":
        return build_with_mingw(output_dll, sdk_dir)
    return build_with_clang(output_dll, sdk_dir)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--out",
        type=Path,
        default=MOD_DIR / "hello_plugin.dll",
        help="Output path for hello_plugin.dll (default: alongside mod.json)",
    )
    parser.add_argument(
        "--toolchain",
        choices=("clang", "mingw"),
        default="clang",
        help="Compiler toolchain to use (default: clang)",
    )
    args = parser.parse_args()
    built = build_plugin_dll(args.out, args.toolchain)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
