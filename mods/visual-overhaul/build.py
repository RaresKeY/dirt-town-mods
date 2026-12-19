#!/usr/bin/env python3
"""Reproducible builder for Dirt Town Visual Overhaul (visual_overhaul.dll + .dxilpatch deltas).

Compiles the four embedded clean-room SM 6.2 screen-space HLSL shaders (GTAO + contact shadows +
colored bounce compute, separable bilateral denoise compute, fullscreen VS, and linear-decoded
composite PS) with DXC, embeds them into a temporary C++ header, and builds freestanding Win64
visual_overhaul.dll using Clang + LLD with zero Windows SDK and zero stock game files required.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

MOD_DIR = Path(__file__).resolve().parent
SRC_DIR = MOD_DIR / "src"
SHADERS_DIR = MOD_DIR / "shaders"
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


def dxil_parts(shader: bytes) -> dict[bytes, bytes]:
    if len(shader) < 32 or shader[:4] != b"DXBC":
        raise ValueError("Expected a DXIL container")
    size, count = struct.unpack_from("<2I", shader, 24)
    if size != len(shader) or 32 + 4 * count > size:
        raise ValueError("Invalid DXIL directory")
    parts: dict[bytes, bytes] = {}
    for (offset,) in struct.iter_unpack("<I", shader[32:32 + 4 * count]):
        if not 32 + 4 * count <= offset <= size - 8:
            raise ValueError("Invalid DXIL part location")
        name, length = struct.unpack_from("<4sI", shader, offset)
        if name in parts or offset + 8 + length > size:
            raise ValueError("Invalid DXIL part bounds")
        parts[name] = shader[offset + 8:offset + 8 + length]
    return parts


def compile_embedded_shaders(dxc: Path, out_dir: Path, shaders_dir: Path = SHADERS_DIR) -> dict[str, Path]:
    """Compile all four clean-room Visual Overhaul SM 6.2 HLSL shaders via DXC."""
    jobs = (
        ("gtao_main", "cs_6_2", "main", "gtao_main.hlsl", "gtao_main.dxil"),
        ("gtao_bilateral", "cs_6_2", "main", "gtao_bilateral.hlsl", "gtao_bilateral.dxil"),
        ("fullscreen_vs", "vs_6_2", "main", "fullscreen_vs.hlsl", "fullscreen_vs.dxil"),
        ("heavy_post_apply", "ps_6_2", "main", "heavy_post_apply.hlsl", "heavy_post_apply.dxil"),
    )
    env = os.environ.copy()
    lib_dir = dxc.parent.parent / "lib"
    if lib_dir.is_dir():
        prev = env.get("LD_LIBRARY_PATH", "")
        env["LD_LIBRARY_PATH"] = f"{lib_dir}:{prev}" if prev else str(lib_dir)

    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [str(dxc), "-T", target, "-E", entry, "-O3", "-WX", "-Fo", str(dest), str(shaders_dir / source)],
            check=True,
            env=env,
        )
        outputs[key] = dest
    return outputs


def emit_embedded_shaders_header(shaders: dict[str, Path], out_header: Path) -> None:
    """Emit a temporary C++ header embedding the verified DXIL 6.2 shader byte arrays."""
    specs = (
        (shaders["gtao_main"], "gtao_main_dxil", 5),
        (shaders["gtao_bilateral"], "gtao_bilateral_dxil", 5),
        (shaders["fullscreen_vs"], "fullscreen_vs_dxil", 1),
        (shaders["heavy_post_apply"], "heavy_post_apply_dxil", 0),
    )
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "namespace vo_embedded {",
    ]
    for path, sym, stage in specs:
        blob = path.read_bytes()
        if dxil_parts(blob).get(b"DXIL", b"")[:4] != bytes((0x62, 0, stage, 0)):
            raise ValueError(f"Unexpected DXIL 6.2 shader stage in {path} (expected stage={stage})")
        lines.append(f"static constexpr uint32_t {sym}_len = {len(blob)}u;")
        lines.append(f"alignas(16) static constexpr uint8_t {sym}[{len(blob)}] = {{")
        for off in range(0, len(blob), 16):
            chunk = ", ".join(f"0x{b:02x}" for b in blob[off:off + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
    lines.append("} // namespace vo_embedded")
    out_header.write_text("\n".join(lines) + "\n", encoding="utf-8")


def build_visual_overhaul_dll(output_dll: Path, shaders: dict[str, Path]) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_inc_flags = [f"-I{cand}" for cand in (MOD_DIR / "sdk", REPO_ROOT / "sdk") if cand.is_dir()]
    if not sdk_inc_flags:
        raise FileNotFoundError("Could not locate Dirt Town SDK headers under mod or repo sdk/")

    with tempfile.TemporaryDirectory(prefix="dt-visual-overhaul-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        core_obj = work / "vo_core.obj"
        rt_obj = work / "vo_runtime.obj"

        emit_embedded_shaders_header(shaders, work / "vo_embedded_shaders.h")
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        cxx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O3",
            "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
            f"-I{work}", *sdk_inc_flags, f"-I{SRC_DIR}",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-threadsafe-statics", "-funwind-tables",
            "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
        ]
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "vo_core.cpp"), "-o", str(core_obj)], check=True)
        subprocess.run([*cxx_flags, "-c", str(SRC_DIR / "vo_runtime.cpp"), "-o", str(rt_obj)], check=True)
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


def _encode_shader_dir(stock_shaders_dir: Path, target_shaders_dir: Path, out_dir: Path) -> list[Path]:
    stock_shaders_dir = stock_shaders_dir.expanduser().resolve()
    target_shaders_dir = target_shaders_dir.expanduser().resolve()
    out_dir = out_dir.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for target in sorted(target_shaders_dir.glob("*.dxil")):
        stock = stock_shaders_dir / target.name
        if not stock.is_file():
            raise FileNotFoundError(f"Missing stock shader {stock}")
        patch_bytes = dxilpatch.build_dxil_patch(stock.read_bytes(), target.read_bytes())
        if dxilpatch.apply_dxil_patch(stock.read_bytes(), patch_bytes) != target.read_bytes():
            raise RuntimeError(f"Delta round-trip failed for {target.name}")
        dest = out_dir / f"{target.stem}.dxilpatch"
        dest.write_bytes(patch_bytes)
        written.append(dest)
    if not written:
        raise ValueError(f"No compiled .dxil shaders found in {target_shaders_dir}")
    return written


def dtmat_mip_bytes(width: int, height: int, version: int) -> int:
    if version == 2:
        return ((width + 3) // 4) * ((height + 3) // 4) * 16
    return width * height * 4


def dtmat_expected_data_bytes(width: int, height: int, layers: int, mips: int, arrs: int, version: int) -> int:
    one_layer = 0
    mw, mh = width, height
    for _ in range(mips):
        one_layer += dtmat_mip_bytes(mw, mh, version)
        if mw > 1:
            mw >>= 1
        if mh > 1:
            mh >>= 1
    return one_layer * layers * arrs


def validate_dtmat_file(atlas: Path) -> dict[str, int]:
    if not atlas.is_file():
        raise FileNotFoundError(f"Missing GPU material atlas {atlas}")
    size = atlas.stat().st_size
    if size < 32:
        raise ValueError(f"Invalid materials.dtmat header in {atlas}")
    with atlas.open("rb") as f:
        hdr = f.read(32)
    magic, ver, w, h, layers, mips, arrs, data_bytes = struct.unpack("<4s7I", hdr)
    if (
        magic != b"DTMT"
        or ver not in (1, 2)
        or w < 16
        or w > 2048
        or w != h
        or (w & (w - 1)) != 0
        or not (16 <= layers <= 32)
        or arrs != 2
        or mips != w.bit_length()
        or data_bytes != dtmat_expected_data_bytes(w, h, layers, mips, arrs, ver)
        or data_bytes + 32 != size
    ):
        raise ValueError(f"Invalid materials.dtmat header in {atlas}")
    return {
        "version": ver,
        "width": w,
        "height": h,
        "layers": layers,
        "mip_levels": mips,
        "array_count": arrs,
        "data_bytes": data_bytes,
    }


def find_dxc(explicit: Path | None = None, dxc_dir: Path | None = None) -> Path:
    if explicit is not None:
        p = explicit.expanduser().resolve()
        if p.is_file():
            return p
        raise FileNotFoundError(f"DXC binary not found at {p}")
    if dxc_dir is not None:
        base = dxc_dir.expanduser().resolve()
        for cand in (base / "bin" / "dxc", base / "bin" / "dxc.exe", base / "dxc", base / "dxc.exe"):
            if cand.is_file():
                return cand
        raise FileNotFoundError(f"DXC binary not found under --dxc-dir {base}")
    env_dxc = os.environ.get("DT_DXC_PATH") or os.environ.get("DXC")
    if env_dxc and Path(env_dxc).is_file():
        return Path(env_dxc).resolve()
    which = shutil.which("dxc")
    if which:
        return Path(which).resolve()
    raise FileNotFoundError("DXC v1.10.2611 not found; pass --dxc, --dxc-dir, or set DT_DXC_PATH")


def build_plugin_dll(output_dll: Path, dxc: Path | None = None, dxc_dir: Path | None = None) -> Path:
    """Standard release-builder entry point: compile embedded SM 6.2 shaders + build visual_overhaul.dll."""
    dxc_bin = find_dxc(dxc, dxc_dir)
    with tempfile.TemporaryDirectory(prefix="dt-visual-overhaul-dxil-") as td:
        shaders = compile_embedded_shaders(dxc_bin, Path(td))
        return build_visual_overhaul_dll(output_dll, shaders)


def build_shader_pack(stock_shaders_dir: Path, target_pack_dir: Path, out_dir: Path) -> tuple[list[Path], Path]:
    """Standard release-builder entry point: validate materials.dtmat and emit main DTDP0001 .dxilpatch deltas."""
    pack_dir = target_pack_dir.expanduser().resolve()
    atlas = pack_dir / "materials.dtmat"
    validate_dtmat_file(atlas)
    shaders_dir = pack_dir / "shaders" if (pack_dir / "shaders").is_dir() else pack_dir
    written = _encode_shader_dir(stock_shaders_dir, shaders_dir, out_dir)
    return written, atlas


def build_clean_patches(stock_shaders_dir: Path, clean_shaders_dir: Path, out_dir: Path) -> list[Path]:
    """Encode clean-lane (1K Clean PBR vehicles + Tileable 1K grass) DTDP0001 .dxilpatch deltas."""
    return _encode_shader_dir(stock_shaders_dir, clean_shaders_dir, out_dir)


def build_procedural_patches(stock_shaders_dir: Path, proc_shaders_dir: Path, out_dir: Path) -> list[Path]:
    """Encode zero-VRAM procedural ground & particle DTDP0001 .dxilpatch deltas."""
    return _encode_shader_dir(stock_shaders_dir, proc_shaders_dir, out_dir)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, help="Output path for visual_overhaul.dll")
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary")
    parser.add_argument("--dxc-dir", type=Path, help="Unpacked DXC directory containing bin/dxc and lib/")
    parser.add_argument("--stock-shaders", type=Path, help="Stock Dirt Town shaders/ directory")
    parser.add_argument("--target-pack", type=Path, help="Compiled Visual Overhaul pack dir (shaders/ + materials.dtmat)")
    parser.add_argument("--clean-shaders", type=Path, help="Compiled Clean 1K shaders_clean/ directory")
    parser.add_argument("--procedural-shaders", type=Path, help="Compiled procedural shaders_procedural/ directory")
    parser.add_argument("--patches-out", type=Path, help="Output directory for main .dxilpatch files")
    parser.add_argument("--clean-out", type=Path, help="Output directory for clean .dxilpatch files")
    parser.add_argument("--procedural-out", type=Path, help="Output directory for procedural .dxilpatch files")
    args = parser.parse_args()

    if args.out:
        built = build_plugin_dll(args.out, dxc=args.dxc, dxc_dir=args.dxc_dir)
        print(f"Built {built} ({built.stat().st_size} bytes)")

    if args.stock_shaders and args.target_pack and args.patches_out:
        written, _ = build_shader_pack(args.stock_shaders, args.target_pack, args.patches_out)
        print(f"Encoded {len(written)} main .dxilpatch files")
    if args.stock_shaders and args.clean_shaders and args.clean_out:
        clean = build_clean_patches(args.stock_shaders, args.clean_shaders, args.clean_out)
        print(f"Encoded {len(clean)} clean .dxilpatch files")
    if args.stock_shaders and args.procedural_shaders and args.procedural_out:
        proc = build_procedural_patches(args.stock_shaders, args.procedural_shaders, args.procedural_out)
        print(f"Encoded {len(proc)} procedural .dxilpatch files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
