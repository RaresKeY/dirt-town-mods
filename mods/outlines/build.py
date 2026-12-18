#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town Outline Toggle & Core Optimization plugin (outlines.dll).

Compiles the 5 clean-room SM 6.2 HLSL outline shaders with DXC (-O3 -WX), validates them with DXV
when present, embeds them into a temporary C++ header, and builds freestanding Win64 outlines.dll
using Clang + LLD with zero Windows SDK and zero stock game files required.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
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
    ver = str(meta.get("version") or "0.7.3")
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
            f'      VALUE "ProductVersion", "0.7.3.0\\0"\n'
            f'    END\n  END\n  BLOCK "VarFileInfo"\n  BEGIN\n    VALUE "Translation", 0x0409, 1200\n  END\nEND\n',
            encoding="utf-8",
        )
        subprocess.run([rc_tool, "/fo", str(res_path), str(rc_path)], check=True)
        args.append(str(res_path))
    return args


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


def find_dxc(explicit: Path | None = None) -> Path:
    if explicit is not None:
        p = explicit.expanduser().resolve()
        if p.is_file():
            return p
        raise FileNotFoundError(f"DXC binary not found at {p}")
    env_dxc = os.environ.get("DT_DXC_PATH") or os.environ.get("DXC")
    if env_dxc and Path(env_dxc).is_file():
        return Path(env_dxc).resolve()
    which = shutil.which("dxc")
    if which:
        return Path(which).resolve()
    raise FileNotFoundError("DXC v1.10.2611 not found; pass --dxc or set DT_DXC_PATH")


def compile_outline_shaders(dxc: Path, out_dir: Path, shaders_dir: Path = SHADERS_DIR) -> dict[str, Path]:
    """Compile all five clean-room SM 6.2 outline shaders via DXC (-O3 -WX) and validate with DXV if available."""
    jobs = (
        ("fullscreen_vs", "vs_6_2", "main", "fullscreen_vs.hlsl", "fullscreen_vs.dxil"),
        ("outline_off_hover_ps", "ps_6_2", "main", "outline_off_hover_ps.hlsl", "outline_off_hover_ps.dxil"),
        ("outline_on_no_hover_ps", "ps_6_2", "main", "outline_on_no_hover_ps.hlsl", "outline_on_no_hover_ps.dxil"),
        ("outline_on_no_hover_quad_ps", "ps_6_2", "main", "outline_on_no_hover_quad_ps.hlsl", "outline_on_no_hover_quad_ps.dxil"),
        ("outline_on_hover_ps", "ps_6_2", "main", "outline_on_hover_ps.hlsl", "outline_on_hover_ps.dxil"),
    )
    dxv = dxc.with_name("dxv.exe" if dxc.suffix.lower() == ".exe" else "dxv")
    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [
                str(dxc), "-T", target, "-E", entry, "-O3", "-WX",
                "-I", str(shaders_dir), "-Fo", str(dest), str(shaders_dir / source),
            ],
            check=True,
        )
        if dxv.is_file():
            subprocess.run([str(dxv), str(dest)], check=True, stdout=subprocess.DEVNULL)
        outputs[key] = dest
    return outputs


def emit_embedded_shaders_header(shaders: dict[str, Path], out_header: Path) -> None:
    """Emit a temporary C++ header embedding the verified DXIL 6.2 shader byte arrays."""
    specs = (
        (shaders["fullscreen_vs"], "fullscreen_vs_dxil", 1),
        (shaders["outline_off_hover_ps"], "outline_off_hover_ps_dxil", 0),
        (shaders["outline_on_no_hover_ps"], "outline_on_no_hover_ps_dxil", 0),
        (shaders["outline_on_no_hover_quad_ps"], "outline_on_no_hover_quad_ps_dxil", 0),
        (shaders["outline_on_hover_ps"], "outline_on_hover_ps_dxil", 0),
    )
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "namespace outline_embedded {",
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
    lines.append("} // namespace outline_embedded")
    out_header.write_text("\n".join(lines) + "\n", encoding="utf-8")


def build_outlines_dll(output_dll: Path, shaders: dict[str, Path]) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_inc_flags = [f"-I{cand}" for cand in (MOD_DIR / "sdk", REPO_ROOT / "sdk") if cand.is_dir()]
    if not sdk_inc_flags:
        raise FileNotFoundError("Could not locate Dirt Town SDK headers under mod or repo sdk/")

    with tempfile.TemporaryDirectory(prefix="dt-outlines-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        obj = work / "outline-toggle.obj"

        emit_embedded_shaders_header(shaders, work / "outline_embedded_shaders.h")
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O3",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
                f"-I{work}", *sdk_inc_flags, f"-I{SRC_DIR}",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti",
                "-fno-threadsafe-statics", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(SRC_DIR / "outline-toggle.cpp"), "-o", str(obj),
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
                str(obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def build_plugin_dll(output_dll: Path, dxc: Path | None = None) -> Path:
    dxc_bin = find_dxc(dxc)
    with tempfile.TemporaryDirectory(prefix="dt-outlines-dxil-") as td:
        shaders = compile_outline_shaders(dxc_bin, Path(td))
        return build_outlines_dll(output_dll, shaders)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Output path for outlines.dll")
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary")
    args = parser.parse_args()
    built = build_plugin_dll(args.out, args.dxc)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
