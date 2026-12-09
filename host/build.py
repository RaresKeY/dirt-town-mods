#!/usr/bin/env python3
"""Build the Dirt Town Native Mod Loader runtime host (version.dll) from clean-room source.

Requires only Clang + LLD (clang++, llvm-dlltool, lld-link); needs zero game files and no Windows SDK.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

HOST_DIR = Path(__file__).resolve().parent


def build_host_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="dt-host-build-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        proxy_obj = work / "version_proxy.obj"
        host_obj = work / "host.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(HOST_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            ["clang", "--target=x86_64-pc-windows-msvc", "-c", str(HOST_DIR / "version_proxy.S"), "-o", str(proxy_obj)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(HOST_DIR / "host.cpp"), "-o", str(host_obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/machine:x64", "/timestamp:0",
                f"/def:{HOST_DIR / 'version.def'}",
                f"/out:{output_dll}",
                str(host_obj), str(proxy_obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for version.dll")
    args = parser.parse_args()
    built = build_host_dll(args.out)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
