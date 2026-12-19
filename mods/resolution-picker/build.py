#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town Resolution Picker plugin (resolution_picker.dll).

Requires only Clang + LLD (clang, clang++, llvm-dlltool, lld-link); zero game files and zero Windows SDK.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"


def _pe_metadata_link_args(work_dir: Path, dll_name: str) -> list[str]:
    helper = MOD_DIR.parent.parent / "scripts" / "pe_metadata.py"
    if helper.is_file():
        import importlib.util
        spec = importlib.util.spec_from_file_location("dt_pe_metadata", helper)
        if spec is not None and spec.loader is not None:
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            return mod.pe_link_args_for_mod(MOD_DIR, work_dir, dll_name)
    import json as _json
    import os as _os
    import re as _re
    import shutil as _shutil
    meta = _json.loads((MOD_DIR / "mod.json").read_text(encoding="utf-8")) if (MOD_DIR / "mod.json").is_file() else {}
    ver = str(meta.get("version") or "0.7.4")
    nums = [min(int(p, 10), 65535) for p in _re.findall(r"\d+", ver)[:4]]
    while len(nums) < 4:
        nums.append(0)
    raw_ts = _os.environ.get("SOURCE_DATE_EPOCH", "").strip()
    ts = int(raw_ts, 10) if raw_ts.isdigit() and 0 < int(raw_ts, 10) <= 0xFFFFFFFF else 1797580800
    args = ["/release", f"/timestamp:{ts}", f"/version:{nums[0]}.{nums[1]}"]
    rc_tool = _shutil.which("llvm-rc")
    if rc_tool:
        name = str(meta.get("name") or MOD_DIR.name).replace("\\", "\\\\").replace('"', '""')
        rc_path = work_dir / "version_info.rc"
        res_path = work_dir / "version_info.res"
        v_c = f"{nums[0]},{nums[1]},{nums[2]},{nums[3]}"
        v_s = f"{nums[0]}.{nums[1]}.{nums[2]}.{nums[3]}"
        rc_path.write_text(
            f'1 VERSIONINFO\nFILEVERSION {v_c}\nPRODUCTVERSION 0,7,3,0\n'
            f'FILEFLAGSMASK 0x3fL\nFILEFLAGS 0x0L\nFILEOS 0x40004L\nFILETYPE 0x2L\nFILESUBTYPE 0x0L\n'
            f'BEGIN\n  BLOCK "StringFileInfo"\n  BEGIN\n    BLOCK "040904b0"\n    BEGIN\n'
            f'      VALUE "CompanyName", "Small Loop Works\\0"\n'
            f'      VALUE "FileDescription", "{name}\\0"\n'
            f'      VALUE "FileVersion", "{v_s}\\0"\n'
            f'      VALUE "InternalName", "{Path(dll_name).stem}\\0"\n'
            f'      VALUE "OriginalFilename", "{Path(dll_name).name}\\0"\n'
            f'      VALUE "ProductName", "Dirt Town Universal Mod Loader\\0"\n'
            f'      VALUE "ProductVersion", "0.7.4.0\\0"\n'
            f'    END\n  END\n  BLOCK "VarFileInfo"\n  BEGIN\n    VALUE "Translation", 0x0409, 1200\n  END\nEND\n',
            encoding="utf-8",
        )
        subprocess.run([rc_tool, "/fo", str(res_path), str(rc_path)], check=True)
        args.append(str(res_path))
    return args


def build_plugin_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_dir = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else MOD_DIR.parent.parent / "sdk"

    with tempfile.TemporaryDirectory(prefix="dt-res-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        asm_obj = work / "resolution_hooks.obj"
        cpp_obj = work / "resolution-picker.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            ["clang", "--target=x86_64-pc-windows-msvc", "-c", str(SRC_DIR / "resolution_hooks.S"), "-o", str(asm_obj)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
                "-funwind-tables", "-fno-threadsafe-statics",
                f"-I{sdk_dir}", f"-I{SRC_DIR}",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(SRC_DIR / "resolution-picker.cpp"), "-o", str(cpp_obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64",
                *_pe_metadata_link_args(work, output_dll.name),
                f"/out:{output_dll}",
                str(cpp_obj), str(asm_obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for resolution_picker.dll")
    args = parser.parse_args()
    built = build_plugin_dll(args.out)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
