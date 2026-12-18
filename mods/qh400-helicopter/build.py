#!/usr/bin/env python3
"""Reproducible builder for Dirt Town Quartz QH-400 Utility Helicopter (qh400_heli.dll).

Compiles clean-room freestanding Win64 C++20 sources and embeds the three DXIL 6.2
shaders compiled from src/qh400.hlsl into qh400_heli.dll loaded by version.dll via DtHostApi v1.
Requires zero game files and zero Windows SDK — only Clang, LLD, llvm-dlltool, and DXC.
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
REPO_ROOT = MOD_DIR.parent.parent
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


def _make_stub_dxil(stage: int) -> bytes:
    """Minimal syntactically valid DXBC/DXIL 6.2 container for freestanding stub builds."""
    part = b"DXIL" + struct.pack("<I", 4) + bytes((0x62, 0, stage, 0))
    total_size = 32 + 4 + len(part)
    header = b"DXBC" + (b"\x00" * 16) + struct.pack("<III", 1, total_size, 1) + struct.pack("<I", 36)
    return header + part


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


def compile_qh400_shaders(dxc: Path, out_dir: Path, src_dir: Path = SRC_DIR) -> dict[str, Path]:
    """Compile the clean-room QH-400 HLSL shaders (including CSM receive & shadow-cast PS) to DXIL 6.2 using DXC."""
    jobs = (
        ("vs_main", "vs_6_2", "vs_main", "qh400.hlsl", "qh400_vs.dxil", ()),
        ("ps_opaque", "ps_6_2", "ps_opaque", "qh400.hlsl", "qh400_ps_opaque.dxil", ()),
        ("ps_opaque_shadow", "ps_6_2", "ps_opaque", "qh400.hlsl", "qh400_ps_opaque_shadow.dxil", ("-DQH400_ENABLE_CSM_SHADOW=1",)),
        ("ps_transparent", "ps_6_2", "ps_transparent", "qh400.hlsl", "qh400_ps_transparent.dxil", ()),
        ("ps_shadow", "ps_6_2", "ps_shadow", "qh400.hlsl", "qh400_ps_shadow.dxil", ()),
    )
    env = os.environ.copy()
    dxc_lib = dxc.parent.parent / "lib"
    if dxc_lib.is_dir():
        env["LD_LIBRARY_PATH"] = f"{dxc_lib}:{env.get('LD_LIBRARY_PATH', '')}".rstrip(":")
    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name, extra_args in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [str(dxc), "-T", target, "-E", entry, "-O3", *extra_args, "-Fo", str(dest), str(src_dir / source)],
            env=env,
            check=True,
        )
        outputs[key] = dest
    return outputs


def emit_embedded_shaders_header(shaders: dict[str, Path], out_header: Path) -> None:
    """Emit a temporary C++ header embedding the verified DXIL 6.2 shader byte arrays.

    Optional CSM shader keys (`ps_opaque_shadow`, `ps_shadow`) gracefully fall back to a
    minimal valid DXIL 6.2 PS stub when callers pass only the legacy 3-shader dictionary.
    """
    specs = (
        ("vs_main", "vs_main_dxil", 1, True),
        ("ps_opaque", "ps_opaque_dxil", 0, True),
        ("ps_opaque_shadow", "ps_opaque_shadow_dxil", 0, False),
        ("ps_transparent", "ps_transparent_dxil", 0, True),
        ("ps_shadow", "ps_shadow_dxil", 0, False),
    )
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "namespace qh400_shaders {",
    ]
    for key, sym, stage, required in specs:
        path = shaders.get(key)
        if path is not None:
            blob = path.read_bytes()
            src_label = str(path)
        elif required:
            raise KeyError(f"Missing required shader key: {key}")
        else:
            blob = _make_stub_dxil(stage)
            src_label = f"<stub:{key}>"
        if dxil_parts(blob).get(b"DXIL", b"")[:4] != bytes((0x62, 0, stage, 0)):
            raise ValueError(f"Unexpected DXIL 6.2 shader stage in {src_label}")
        lines.append(f"static constexpr uint32_t {sym}_len = {len(blob)}u;")
        lines.append(f"alignas(16) static constexpr uint8_t {sym}[{len(blob)}] = {{")
        for off in range(0, len(blob), 16):
            chunk = ", ".join(f"0x{b:02x}" for b in blob[off:off + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
    lines.append("} // namespace qh400_shaders")
    out_header.write_text("\n".join(lines) + "\n", encoding="utf-8")


def _sdk_include_flags() -> list[str]:
    """Resolve SDK headers from MOD_DIR/sdk with fallback to REPO_ROOT/sdk."""
    flags: list[str] = []
    mod_sdk = MOD_DIR / "sdk"
    repo_sdk = REPO_ROOT / "sdk"
    if mod_sdk.is_dir():
        flags.append(f"-I{mod_sdk}")
    if repo_sdk.is_dir() and repo_sdk != mod_sdk:
        flags.append(f"-I{repo_sdk}")
    return flags


def build_qh400_dll(output_dll: Path, shaders: dict[str, Path]) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    sdk_flags = _sdk_include_flags()

    with tempfile.TemporaryDirectory(prefix="dt-qh400-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        obj = work / "plugin_main.obj"

        emit_embedded_shaders_header(shaders, work / "qh400_shaders.h")
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-O2",
                "-Wall", "-Wextra", "-Werror",
                f"-I{work}", *sdk_flags, f"-I{SRC_DIR}",
                "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-Wframe-larger-than=3584",
                "-c", str(SRC_DIR / "plugin_main.cpp"), "-o", str(obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/machine:x64",
                *_pe_metadata_link_args(work, output_dll.name),
                f"/out:{output_dll}",
                str(obj), str(k32_lib),
            ],
            check=True,
        )
    return output_dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--dxc",
        type=Path,
        default=None,
        help="Path to DXC v1.10.2611 binary (falls back to $DXC, $DIRTTOWN_DXC, or PATH)",
    )
    parser.add_argument("--out", type=Path, required=True, help="Output path for qh400_heli.dll")
    args = parser.parse_args()
    dxc_path = args.dxc
    if dxc_path is None:
        env_dxc = os.environ.get("DXC") or os.environ.get("DIRTTOWN_DXC") or shutil.which("dxc")
        if not env_dxc:
            parser.error("--dxc is required when DXC/DIRTTOWN_DXC is not set and dxc is not on PATH")
        dxc_path = Path(env_dxc)
    with tempfile.TemporaryDirectory(prefix="dt-qh400-shaders-") as td:
        shaders = compile_qh400_shaders(dxc_path.expanduser().resolve(), Path(td))
        built = build_qh400_dll(args.out, shaders)
    print(f"Built {built} ({built.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
