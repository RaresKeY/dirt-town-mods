#!/usr/bin/env python3
"""Build freestanding multiplayer_optimizations.dll (zero CRT, kernel32.dll-only import)."""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess

MOD_DIR = Path(__file__).resolve().parent
REPO_ROOT = MOD_DIR.parents[1]
SRC_DIR = MOD_DIR / "src"
SDK_DIR = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else REPO_ROOT / "sdk"


def find_tool(names: tuple[str, ...]) -> str:
    for name in names:
        hit = shutil.which(name)
        if hit:
            return hit
    raise SystemExit(f"Required toolchain binary not found (tried {', '.join(names)})")


def build_plugin_dll(out_dll: Path) -> Path:
    clang = find_tool(("clang++",))
    lld = find_tool(("lld-link",))
    dlltool = find_tool(("llvm-dlltool", "x86_64-w64-mingw32-dlltool"))

    out_dll = out_dll.resolve()
    build_dir = out_dll.parent
    build_dir.mkdir(parents=True, exist_ok=True)

    k32_lib = build_dir / "kernel32.lib"
    subprocess.run(
        [dlltool, "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
        check=True,
    )

    common_flags = [
        "--target=x86_64-pc-windows-msvc",
        "-std=c++20",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-ffreestanding",
        "-fno-builtin",
        "-fno-exceptions",
        "-fno-rtti",
        "-fno-stack-protector",
        "-fno-threadsafe-statics",
        "-mno-stack-arg-probe",
        "-funwind-tables",
        "-Wframe-larger-than=3072",
        f"-I{SDK_DIR}",
        f"-I{SRC_DIR}",
    ]

    units = (
        "plugin_main.cpp",
        "mp_cap_16p.cpp",
        "mp_terrain_opt.cpp",
        "mp_ghost_state_opt.cpp",
        "mp_chain_net_opt.cpp",
    )
    objs: list[Path] = []
    for src_name in units:
        obj = build_dir / (Path(src_name).stem + ".obj")
        subprocess.run(
            [clang, *common_flags, "-c", str(SRC_DIR / src_name), "-o", str(obj)],
            check=True,
        )
        objs.append(obj)

    subprocess.run(
        [
            lld,
            "/dll",
            "/nodefaultlib",
            "/entry:DllMain",
            "/subsystem:windows",
            "/opt:ref",
            "/opt:icf",
            "/timestamp:0",
            *[str(o) for o in objs],
            str(k32_lib),
            f"/out:{out_dll}",
        ],
        check=True,
    )
    return out_dll


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=MOD_DIR / "build" / "multiplayer_optimizations.dll")
    args = parser.parse_args(argv)
    dll = build_plugin_dll(args.out)
    print(f"Built {dll} ({dll.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
