#!/usr/bin/env python3
"""Reproducible freestanding Win64 DLL builder for Dirt Town Engine Sounds Mod (engine_sounds.dll)."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"
DLL_LIMIT_BYTES = 256 * 1024


def build_plugin_dll(output_dll: Path) -> Path:
    version = json.loads((MOD_DIR / "mod.json").read_text(encoding="utf-8"))["version"]
    version_define = "-DDT_ENGINE_SOUNDS_VERSION=" + json.dumps(version, ensure_ascii=True)
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_dir = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else MOD_DIR.parent.parent / "sdk"

    with tempfile.TemporaryDirectory(prefix="dt-engine-sounds-dll-", dir=output_dll.parent) as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        obj = work / "plugin_main.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        # Some Clang versions duplicate the string builders at every diagnostic call site.
        candidate = work / output_dll.name
        for extra_flags in ((), ("-DDT_ENGINE_COMPACT_LOGS=1",)):
            subprocess.run(
                [
                    "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2", "-fno-unroll-loops",
                    *extra_flags,
                    "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
                    f"-I{sdk_dir}", f"-I{SRC_DIR}", version_define,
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
                    f"/out:{candidate}",
                    str(obj), str(k32_lib),
                ],
                check=True,
            )
            if candidate.stat().st_size < DLL_LIMIT_BYTES:
                candidate.replace(output_dll)
                return output_dll
        raise RuntimeError(f"Engine Sounds DLL must be smaller than {DLL_LIMIT_BYTES} bytes")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=MOD_DIR / "engine_sounds.dll")
    args = parser.parse_args()
    out = build_plugin_dll(args.out)
    print(f"Built {out} ({out.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
