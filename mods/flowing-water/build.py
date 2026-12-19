#!/usr/bin/env python3
"""Reproducible builder for Dirt Town Flowing Water (flowing_water.dll + .dxilpatch deltas).

Builds freestanding Win64 flowing_water.dll using Clang + LLD with zero Windows SDK and zero stock
game files required, and optionally encodes DTDP0001 .dxilpatch deltas for water_patch_fs,
water_patch_culvert_fs (dual-build 27184849 + 27140130), and water_fs.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"
REPO_ROOT = MOD_DIR.parent.parent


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
if (MOD_DIR / "dxilpatch.py").is_file():
    sys.path.insert(0, str(MOD_DIR))
else:
    sys.path.insert(0, str(REPO_ROOT / "loader"))

import dxilpatch  # noqa: E402


def build_flowing_water_dll(output_dll: Path) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_inc_flags = [f"-I{cand}" for cand in (MOD_DIR / "sdk", REPO_ROOT / "sdk") if cand.is_dir()]
    if not sdk_inc_flags:
        raise FileNotFoundError("Could not locate Dirt Town SDK headers under mod or repo sdk/")

    with tempfile.TemporaryDirectory(prefix="dt-flowing-water-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        core_obj = work / "fw_core.obj"
        rt_obj = work / "fw_runtime.obj"

        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        cxx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O3",
            "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
            *sdk_inc_flags, f"-I{SRC_DIR}",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-threadsafe-statics", "-funwind-tables",
            "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
        ]
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "fw_core.cpp"), "-o", str(core_obj)], check=True)
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "fw_runtime.cpp"), "-o", str(rt_obj)], check=True)
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64",
                *_pe_metadata_link_args(work, output_dll.name),
                f"/out:{output_dll}",
                str(core_obj), str(rt_obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


build_plugin_dll = build_flowing_water_dll


def encode_water_patches(stock_shaders_dir: Path, target_shaders_dir: Path, out_dir: Path,
                         build_suffix: str = "") -> list[Path]:
    stock_shaders_dir = stock_shaders_dir.expanduser().resolve()
    target_shaders_dir = target_shaders_dir.expanduser().resolve()
    out_dir = out_dir.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for name in ("water_patch_fs.dxil", "water_patch_culvert_fs.dxil", "water_fs.dxil"):
        target = target_shaders_dir / name
        stock = stock_shaders_dir / name
        if not target.is_file() or not stock.is_file():
            raise FileNotFoundError(f"Missing stock or built shader for {name}")
        patch_bytes = dxilpatch.build_dxil_patch(stock.read_bytes(), target.read_bytes())
        if dxilpatch.apply_dxil_patch(stock.read_bytes(), patch_bytes) != target.read_bytes():
            raise RuntimeError(f"Delta round-trip failed for {name}")
        stem = target.stem
        if build_suffix:
            # Skip emitting duplicate legacy patch when stock shader is identical to primary build.
            primary = out_dir / f"{stem}.dxilpatch"
            if primary.is_file():
                p_info = dxilpatch.inspect_dxil_patch(primary.read_bytes())
                c_info = dxilpatch.inspect_dxil_patch(patch_bytes)
                if p_info["stock_sha256"] == c_info["stock_sha256"]:
                    continue
            dest = out_dir / f"{stem}.{build_suffix}.dxilpatch"
        else:
            dest = out_dir / f"{stem}.dxilpatch"
        dest.write_bytes(patch_bytes)
        written.append(dest)
    return written


def build_shader_pack(stock_shaders_dir: Path, target_shaders_dir: Path, out_dir: Path) -> list[Path]:
    """Release-pipeline entry point matching scripts/build_release.py."""
    return encode_water_patches(stock_shaders_dir, target_shaders_dir, out_dir)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", type=Path, default=MOD_DIR / "flowing_water.dll", help="Output DLL path")
    ap.add_argument("--stock-shaders", type=Path, help="Optional stock Build 27184849 shaders/ dir for .dxilpatch")
    ap.add_argument("--built-shaders", type=Path, help="Optional built Build 27184849 shaders/ dir for .dxilpatch")
    ap.add_argument("--legacy-stock-shaders", type=Path, help="Optional legacy Build 27140130 stock shaders/ dir")
    ap.add_argument("--legacy-built-shaders", type=Path, help="Optional legacy Build 27140130 built shaders/ dir")
    ap.add_argument("--patches-out", type=Path, default=MOD_DIR / "patches", help="Output .dxilpatch dir")
    args = ap.parse_args()

    dll = build_flowing_water_dll(args.out)
    print(f"Built {dll} ({dll.stat().st_size} bytes)")
    if args.stock_shaders and args.built_shaders:
        written = encode_water_patches(args.stock_shaders, args.built_shaders, args.patches_out)
        print(f"Encoded {len(written)} primary water .dxilpatch files in {args.patches_out}")
    if args.legacy_stock_shaders and args.legacy_built_shaders:
        written = encode_water_patches(
            args.legacy_stock_shaders, args.legacy_built_shaders, args.patches_out, build_suffix="27140130"
        )
        print(f"Encoded {len(written)} legacy 27140130 water .dxilpatch files in {args.patches_out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
