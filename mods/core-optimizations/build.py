#!/usr/bin/env python3
"""Build freestanding core_optimizations.dll (zero CRT, kernel32.dll-only import)."""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

MOD_DIR = Path(__file__).resolve().parent
REPO_ROOT = MOD_DIR.parents[1]
SRC_DIR = MOD_DIR / "src"
SDK_DIR = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else REPO_ROOT / "sdk"
BASELINE_UNITS = (
    "plugin_main.cpp",
    "grain_gpu_opt.cpp",
    "cpu_sim_opt.cpp",
    "shader_compile_opt.cpp",
    "tow_chain_opt.cpp",
)
AVX2_UNITS = (
    "structured_solver.cpp",
    "wrap_solver.cpp",
    "contact_and_pipeline.cpp",
    "heightfield_narrowphase.cpp",
    "gen2_solver.cpp",
)


def find_tool(names: tuple[str, ...]) -> str:
    for name in names:
        hit = shutil.which(name)
        if hit:
            return hit
    raise SystemExit(f"Required toolchain binary not found (tried {', '.join(names)})")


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
    meta = _json.loads((MOD_DIR / "mod.json").read_text(encoding="utf-8")) if (MOD_DIR / "mod.json").is_file() else {}
    ver = str(meta.get("version") or "0.7.3")
    nums = [min(int(p, 10), 65535) for p in _re.findall(r"\d+", ver)[:4]]
    while len(nums) < 4:
        nums.append(0)
    raw_ts = _os.environ.get("SOURCE_DATE_EPOCH", "").strip()
    ts = int(raw_ts, 10) if raw_ts.isdigit() and 0 < int(raw_ts, 10) <= 0xFFFFFFFF else 1797580800
    args = ["/release", f"/timestamp:{ts}", f"/version:{nums[0]}.{nums[1]}"]
    rc_tool = shutil.which("llvm-rc")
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
            f'      VALUE "ProductVersion", "0.7.3.0\\0"\n'
            f'    END\n  END\n  BLOCK "VarFileInfo"\n  BEGIN\n    VALUE "Translation", 0x0409, 1200\n  END\nEND\n',
            encoding="utf-8",
        )
        subprocess.run([rc_tool, "/fo", str(res_path), str(rc_path)], check=True)
        args.append(str(res_path))
    return args


def build_plugin_dll(out_dll: Path) -> Path:
    clang = find_tool(("clang++",))
    lld = find_tool(("lld-link",))
    dlltool = find_tool(("llvm-dlltool", "x86_64-w64-mingw32-dlltool"))

    out_dll = out_dll.resolve()
    out_dll.parent.mkdir(parents=True, exist_ok=True)
    target = "--target=x86_64-pc-windows-msvc"
    common_flags = [
        target,
        "-std=c++20",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-ffreestanding",
        "-fno-builtin",
        "-fno-exceptions",
        "-fno-rtti",
        "-funwind-tables",
        "-fno-stack-protector",
        "-fno-threadsafe-statics",
        f"-I{SDK_DIR}",
        f"-I{SRC_DIR}",
    ]

    baseline_flags = ["-O2", "-mno-stack-arg-probe", "-Wframe-larger-than=3072", "-DDT_CHAIN_FREESTANDING"]
    # The outlined solver frames can cross a guard page. chain_hooks.S supplies __chkstk.
    avx2_flags = ["-O3", "-mavx2", "-mfma", "-Wframe-larger-than=20480", "-DDT_CHAIN_FREESTANDING"]
    with tempfile.TemporaryDirectory(prefix="dt-core-dll-") as work_dir:
        build_dir = Path(work_dir)
        k32_lib = build_dir / "kernel32.lib"
        subprocess.run(
            [dlltool, "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )

        asm_obj = build_dir / "chain_hooks.obj"
        subprocess.run(
            [clang, target, "-c", str(SRC_DIR / "chain_hooks.S"), "-o", str(asm_obj)],
            check=True,
        )
        objs = [str(asm_obj)]
        for units, flags in ((BASELINE_UNITS, baseline_flags), (AVX2_UNITS, avx2_flags)):
            for src_name in units:
                obj = build_dir / (Path(src_name).stem + ".obj")
                subprocess.run(
                    [clang, *common_flags, *flags, "-c", str(SRC_DIR / src_name), "-o", str(obj)],
                    check=True,
                )
                objs.append(str(obj))

        subprocess.run(
            [
                lld,
                "/dll",
                "/nodefaultlib",
                "/entry:DllMain",
                "/subsystem:windows",
                "/machine:x64",
                "/opt:ref",
                "/opt:icf",
                *_pe_metadata_link_args(build_dir, out_dll.name),
                *objs,
                str(k32_lib),
                f"/out:{out_dll}",
            ],
            check=True,
        )
    return out_dll


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=MOD_DIR / "build" / "core_optimizations.dll")
    args = parser.parse_args(argv)
    dll = build_plugin_dll(args.out)
    print(f"Built {dll} ({dll.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
