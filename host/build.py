#!/usr/bin/env python3
"""Build the Dirt Town Native Mod Loader runtime host (version.dll) from clean-room source.

Requires only Clang + LLD (clang++, llvm-dlltool, llvm-rc, lld-link); needs zero game files and no Windows SDK.
"""

from __future__ import annotations

import argparse
import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile

HOST_DIR = Path(__file__).resolve().parent
REPO_ROOT = HOST_DIR.parent


def _read_host_version() -> str:
    core_h = (HOST_DIR / "host_core.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+DT_HOST_VERSION\s+"([^"]+)"', core_h)
    return m.group(1) if m else "0.7.5-rc1"


def _load_pe_metadata():
    helper_path = REPO_ROOT / "scripts" / "pe_metadata.py"
    spec = importlib.util.spec_from_file_location("dt_pe_metadata", helper_path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load PE metadata helper: {helper_path}")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def build_host_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    host_version = _read_host_version()
    pe_meta = _load_pe_metadata()

    with tempfile.TemporaryDirectory(prefix="dt-host-build-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        proxy_obj = work / "version_proxy.obj"
        host_obj = work / "host.obj"

        meta_link_args = pe_meta.pe_link_args(
            work,
            file_description="Dirt Town Native Mod Loader Runtime Host",
            file_version=host_version,
            internal_name="version",
            original_filename="version.dll",
            product_version=host_version,
        )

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
                "/machine:x64",
                *meta_link_args,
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
