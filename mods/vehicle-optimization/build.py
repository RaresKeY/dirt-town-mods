#!/usr/bin/env python3
"""Reproducible freestanding Win64 DLL builder for Dirt Town Stock Vehicle Optimization (vehicle_optimization.dll)."""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"
REPO_ROOT = MOD_DIR.parent.parent


def build_plugin_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    mod_sdk = MOD_DIR / "sdk"
    repo_sdk = REPO_ROOT / "sdk"
    sdk_dirs: list[Path] = []
    if mod_sdk.is_dir():
        sdk_dirs.append(mod_sdk)
    if repo_sdk.is_dir() and repo_sdk != mod_sdk:
        sdk_dirs.append(repo_sdk)
    if not sdk_dirs:
        raise FileNotFoundError(f"Could not locate Dirt Town SDK headers in {mod_sdk} or {repo_sdk}")

    with tempfile.TemporaryDirectory(prefix="dt-vehicle-opt-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        core_obj = work / "vehicle_opt_core.obj"
        rt_obj = work / "vehicle_opt_runtime.obj"
        tramp_obj = work / "lod_trampoline.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        cxx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
            "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
            "-funwind-tables", "-fno-threadsafe-statics",
            *[f"-I{d}" for d in sdk_dirs], f"-I{SRC_DIR}",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
        ]
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "vehicle_opt_core.cpp"), "-o", str(core_obj)], check=True)
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "vehicle_opt_runtime.cpp"), "-o", str(rt_obj)], check=True)
        subprocess.run(
            [
                "clang", "--target=x86_64-pc-windows-msvc",
                "-c", str(SRC_DIR / "lod_trampoline.S"), "-o", str(tramp_obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64", "/timestamp:0",
                f"/out:{output_dll}",
                str(core_obj), str(rt_obj), str(tramp_obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=MOD_DIR / "vehicle_optimization.dll")
    args = parser.parse_args()
    out = build_plugin_dll(args.out)
    print(f"Built {out} ({out.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
