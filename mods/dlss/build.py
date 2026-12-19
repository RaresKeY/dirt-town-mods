#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town DLSS & DLAA runtime plugin (dlss.dll).

Compiles clean-room freestanding Win64 C++20/x86-64 sources and embeds the 4 DXIL 6.2
motion-vector shaders into a standalone dlss.dll loaded by version.dll via DtHostApi v1.
Requires ZERO game files and ZERO Windows SDK — only Clang, LLD, llvm-dlltool, and DXC.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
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

DLSS_PRESETS = {"default": 0, "e": 5, "f": 6, "j": 10, "k": 11, "l": 12, "m": 13}

ASM_SOURCES = (
    "capture-view.S",
    "jitter-view.S",
    "temporal-controls-hooks.S",
    "rigid-hooks.S",
    "game_thunks.S",
)

CPP_SOURCES = (
    "plugin_main.cpp",
    "motion-pass.cpp",
    "ngx-probe.cpp",
    "ngx-present.cpp",
    "temporal-present.cpp",
    "temporal-controls.cpp",
    "dlss-mip-fxaa.cpp",
    "rigid-draws.cpp",
    "rigid-replay.cpp",
    "skin-draws.cpp",
)


def dxil_parts(shader: bytes) -> dict[bytes, bytes]:
    if len(shader) < 32 or shader[:4] != b"DXBC":
        raise ValueError("Expected a DXIL container")
    size, count = struct.unpack_from("<2I", shader, 24)
    if size != len(shader) or 32 + 4 * count > size:
        raise ValueError("Invalid DXIL directory")
    parts = {}
    for (offset,) in struct.iter_unpack("<I", shader[32:32 + 4 * count]):
        if not 32 + 4 * count <= offset <= size - 8:
            raise ValueError("Invalid DXIL part location")
        name, length = struct.unpack_from("<4sI", shader, offset)
        if name in parts or offset + 8 + length > size:
            raise ValueError("Invalid DXIL part bounds")
        parts[name] = shader[offset + 8:offset + 8 + length]
    return parts


def compile_motion_shaders(dxc: Path, out_dir: Path, src_dir: Path = SRC_DIR) -> dict[str, Path]:
    """Compile the four clean-room HLSL motion-vector shaders to DXIL 6.2 using DXC."""
    jobs = (
        ("camera", "cs_6_2", "main", "camera-motion.hlsl", "camera-motion.dxil"),
        ("rigid_vs", "vs_6_2", "vertex_main", "rigid-motion.hlsl", "rigid-vs.dxil"),
        ("rigid_ps", "ps_6_2", "pixel_main", "rigid-motion.hlsl", "rigid-ps.dxil"),
        ("skin_vs", "vs_6_2", "skin_vertex_main", "skin-motion.hlsl", "skin-motion.dxil"),
    )
    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [str(dxc), "-T", target, "-E", entry, "-Fo", str(dest), str(src_dir / source)],
            check=True,
        )
        outputs[key] = dest
    return outputs


def emit_embedded_shaders_cpp(shaders: dict[str, Path], out_cpp: Path) -> None:
    """Emit a C++ source file embedding the verified DXIL 6.2 shader byte arrays into .rdata."""
    specs = (
        (shaders["camera"], "dt_motion_dxil", 5),
        (shaders["rigid_vs"], "dt_rigid_vertex", 1),
        (shaders["rigid_ps"], "dt_rigid_pixel", 0),
        (shaders["skin_vs"], "dt_skin_vertex", 1),
    )
    lines = ["#include <stdint.h>", 'extern "C" {']
    for path, sym, stage in specs:
        blob = path.read_bytes()
        if dxil_parts(blob).get(b"DXIL", b"")[:4] != bytes((0x62, 0, stage, 0)):
            raise ValueError(f"Unexpected DXIL 6.2 shader stage in {path}")
        lines.append(f"extern const uint32_t {sym}_length = {len(blob)}u;")
        lines.append(f"alignas(16) extern const unsigned char {sym}[{len(blob)}] = {{")
        for off in range(0, len(blob), 16):
            chunk = ", ".join(f"0x{b:02x}" for b in blob[off:off + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
    lines.append("}")
    out_cpp.write_text("\n".join(lines) + "\n", encoding="utf-8")


def build_dlss_dll(
    output_dll: Path,
    shaders: dict[str, Path],
    dlss_preset: str = "m",
) -> Path:
    if dlss_preset not in DLSS_PRESETS:
        raise ValueError(f"Unsupported DLSS preset: {dlss_preset}")
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="dt-dlss-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )

        objects: list[Path] = []
        asm_defs = [
            "-Wa,--defsym,DT_JITTER=1",
            "-Wa,--defsym,DT_COMPUTE=1",
            "-Wa,--defsym,DT_PRESENT_TEMPORAL=1",
            "-Wa,--defsym,DT_TRACK_RIGID=1",
            "-Wa,--defsym,DT_REPLAY_RIGID=1",
            "-Wa,--defsym,DT_REPLAY_SKIN=1",
        ]
        for asm_name in ASM_SOURCES:
            obj = work / f"{asm_name}.obj"
            subprocess.run(
                ["clang", "--target=x86_64-pc-windows-msvc", *asm_defs, "-c", str(SRC_DIR / asm_name), "-o", str(obj)],
                check=True,
            )
            objects.append(obj)

        sdk_dir = MOD_DIR / "sdk" if (MOD_DIR / "sdk" / "dt_mod_api.h").is_file() else MOD_DIR.parent.parent / "sdk"
        cxx_flags = [
            "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O3",
            "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3072",
            f"-I{sdk_dir}",
            "-ffreestanding", "-fno-exceptions", "-fno-rtti",
            "-fno-threadsafe-statics", "-funwind-tables",
            "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
            "-DDT_PROBE_NGX", "-DDT_PRESENT_NGX", "-DDT_PRESENT_TEMPORAL",
            f"-DDT_DLSS_PRESET={DLSS_PRESETS[dlss_preset]}u",
            "-DDT_TRACK_RIGID", "-DDT_REPLAY_RIGID", "-DDT_REPLAY_SKIN",
        ]
        for cpp_name in CPP_SOURCES:
            obj = work / f"{cpp_name}.obj"
            subprocess.run([*cxx_flags, "-c", str(SRC_DIR / cpp_name), "-o", str(obj)], check=True)
            objects.append(obj)

        shaders_cpp = work / "embedded_shaders.cpp"
        emit_embedded_shaders_cpp(shaders, shaders_cpp)
        shaders_obj = work / "embedded_shaders.obj"
        subprocess.run([*cxx_flags, "-c", str(shaders_cpp), "-o", str(shaders_obj)], check=True)
        objects.append(shaders_obj)

        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/subsystem:windows", "/opt:ref", "/opt:icf",
                "/machine:x64",
                *_pe_metadata_link_args(work, output_dll.name),
                f"/out:{output_dll}",
                *map(str, objects),
                str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for dlss.dll")
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary (compiles motion HLSL shaders)")
    parser.add_argument("--shader-dir", type=Path, help="Directory with precompiled DXIL motion shaders")
    parser.add_argument("--preset", choices=sorted(DLSS_PRESETS), default="m", help="Default DLSS preset hint")
    args = parser.parse_args()

    if not args.dxc and not args.shader_dir:
        parser.error("Specify --dxc /path/to/dxc or --shader-dir /path/to/dxil")

    with tempfile.TemporaryDirectory(prefix="dt-dlss-shaders-") as td:
        work = Path(td)
        if args.dxc:
            shaders = compile_motion_shaders(args.dxc.expanduser().resolve(), work)
        else:
            sd = args.shader_dir.expanduser().resolve()
            shaders = {
                "camera": sd / "camera-motion.dxil",
                "rigid_vs": sd / "rigid-vs.dxil",
                "rigid_ps": sd / "rigid-ps.dxil",
                "skin_vs": sd / "skin-motion.dxil",
            }
        built = build_dlss_dll(args.out, shaders, dlss_preset=args.preset)
        print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
