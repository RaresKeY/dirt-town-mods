#!/usr/bin/env python3
"""Reproducible freestanding Win64 DLL builder for Dirt Town Vehicle Framework (vehicle_framework.dll).

Compiles clean-room freestanding Win64 C++20 sources and embeds the six DXIL 6.2
shaders compiled from src/vf_vehicle.hlsl and src/vf_cab_display.hlsl (vs_main with
TyreU_0 tyre deflation, ps_opaque 0-sampler fallback, ps_opaque_shadow with 3-cascade
CSM 2x2 PCF receiving, ps_shadow depth-only CSM caster, ps_transparent with glass
Fresnel + ground shadow, and ps_cab_display live SDF instrumentation) into
vehicle_framework.dll.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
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
    import os as _os
    import re as _re
    import shutil as _shutil
    meta = json.loads((MOD_DIR / "mod.json").read_text(encoding="utf-8")) if (MOD_DIR / "mod.json").is_file() else {}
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


def _make_stub_dxil(stage: int) -> bytes:
    """Minimal syntactically valid DXBC/DXIL 6.2 container for DXC-less freestanding CI checks."""
    part = b"DXIL" + struct.pack("<I", 4) + bytes((0x62, 0, stage, 0))
    total_size = 32 + 4 + len(part)
    header = b"DXBC" + (b"\x00" * 16) + struct.pack("<III", 1, total_size, 1) + struct.pack("<I", 36)
    return header + part


def _find_dxc(explicit: Path | None = None) -> Path | None:
    if explicit is not None:
        return explicit.expanduser().resolve()
    for env_key in ("DXC", "DIRTTOWN_DXC"):
        val = os.environ.get(env_key, "").strip()
        if val and Path(val).is_file():
            return Path(val).expanduser().resolve()
    which = shutil.which("dxc")
    if which:
        return Path(which).resolve()
    return None


def compile_vf_shaders(dxc: Path, out_dir: Path, src_dir: Path = SRC_DIR) -> dict[str, Path]:
    """Compile the six clean-room Vehicle Framework HLSL shaders to DXIL 6.2 using DXC."""
    jobs = (
        ("vs_main", "vs_6_2", "vs_main", "vf_vehicle.hlsl", "vf_vs.dxil", ()),
        ("ps_opaque", "ps_6_2", "ps_opaque", "vf_vehicle.hlsl", "vf_ps_opaque.dxil", ()),
        (
            "ps_opaque_shadow",
            "ps_6_2",
            "ps_opaque",
            "vf_vehicle.hlsl",
            "vf_ps_opaque_shadow.dxil",
            ("-DVF_ENABLE_CSM_SHADOW=1",),
        ),
        ("ps_shadow", "ps_6_2", "ps_shadow", "vf_vehicle.hlsl", "vf_ps_shadow.dxil", ()),
        ("ps_transparent", "ps_6_2", "ps_transparent", "vf_vehicle.hlsl", "vf_ps_transparent.dxil", ()),
        ("ps_cab_display", "ps_6_2", "ps_cab_display", "vf_cab_display.hlsl", "vf_ps_cab_display.dxil", ()),
    )
    env = os.environ.copy()
    dxc_lib = dxc.parent.parent / "lib"
    if dxc_lib.is_dir():
        env["LD_LIBRARY_PATH"] = f"{dxc_lib}:{env.get('LD_LIBRARY_PATH', '')}".rstrip(":")

    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name, extra_flags in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [
                str(dxc), "-T", target, "-E", entry, *extra_flags,
                "-O3", "-WX", "-Fo", str(dest), str(src_dir / source),
            ],
            env=env,
            check=True,
        )
        outputs[key] = dest
    return outputs


def emit_embedded_shaders_header(shaders: dict[str, Path], out_header: Path) -> None:
    """Emit a temporary C++ header embedding the verified DXIL 6.2 shader byte arrays."""
    specs = (
        ("vs_main", "vs_main_dxil", 1, False),
        ("ps_opaque", "ps_opaque_dxil", 0, False),
        ("ps_opaque_shadow", "ps_opaque_shadow_dxil", 0, True),
        ("ps_shadow", "ps_shadow_dxil", 0, True),
        ("ps_transparent", "ps_transparent_dxil", 0, False),
        ("ps_cab_display", "ps_cab_display_dxil", 0, False),
    )
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "namespace vf_shaders {",
    ]
    for key, sym, stage, allow_stub_fallback in specs:
        path = shaders.get(key)
        if path is None:
            if not allow_stub_fallback:
                raise KeyError(key)
            blob = _make_stub_dxil(stage)
        else:
            blob = path.read_bytes()
        if dxil_parts(blob).get(b"DXIL", b"")[:4] != bytes((0x62, 0, stage, 0)):
            raise ValueError(f"Unexpected DXIL 6.2 shader stage in {path or key}")
        lines.append(f"static constexpr uint32_t {sym}_len = {len(blob)}u;")
        lines.append(f"alignas(16) static constexpr uint8_t {sym}[{len(blob)}] = {{")
        for off in range(0, len(blob), 16):
            chunk = ", ".join(f"0x{b:02x}" for b in blob[off:off + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
    lines.append("} // namespace vf_shaders")
    out_header.write_text("\n".join(lines) + "\n", encoding="utf-8")


def build_vehicle_framework_dll(output_dll: Path, shaders: dict[str, Path]) -> Path:
    output_dll = output_dll.expanduser().resolve()
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    version = json.loads((MOD_DIR / "mod.json").read_text(encoding="utf-8"))["version"]
    inc_flags: list[str] = []
    if (MOD_DIR / "sdk").is_dir():
        inc_flags.append(f"-I{MOD_DIR / 'sdk'}")
    if (MOD_DIR.parent.parent / "sdk").is_dir():
        inc_flags.append(f"-I{MOD_DIR.parent.parent / 'sdk'}")

    with tempfile.TemporaryDirectory(prefix="dt-vehicle-framework-dll-") as td:
        work = Path(td)
        k32_lib = work / "kernel32.lib"
        obj = work / "plugin_main.obj"

        emit_embedded_shaders_header(shaders, work / "vf_shaders.h")
        subprocess.run(
            ["llvm-dlltool", "-m", "i386:x86-64", "-d", str(SRC_DIR / "kernel32.def"), "-l", str(k32_lib)],
            check=True,
        )
        subprocess.run(
            [
                "clang++", "--target=x86_64-pc-windows-msvc", "-std=c++20", "-Os",
                "-ffunction-sections", "-fdata-sections",
                "-Wall", "-Wextra", "-Werror", "-Wframe-larger-than=3584",
                f"-I{work}", *inc_flags, f"-I{SRC_DIR}",
                "-DDT_VEHICLE_FRAMEWORK_VERSION=" + json.dumps(version, ensure_ascii=True),
                "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-funwind-tables",
                "-fno-stack-protector", "-mno-stack-arg-probe", "-fno-builtin",
                "-c", str(SRC_DIR / "plugin_main.cpp"), "-o", str(obj),
            ],
            check=True,
        )
        subprocess.run(
            [
                "lld-link", "/dll", "/entry:DllMain", "/nodefaultlib",
                "/machine:x64", "/opt:ref", "/opt:icf",
                *_pe_metadata_link_args(work, output_dll.name),
                f"/out:{output_dll}",
                str(obj), str(k32_lib),
            ],
            check=True,
        )
    if f"Vehicle Framework v{version} initialized".encode() not in output_dll.read_bytes():
        raise RuntimeError("Vehicle Framework startup banner does not match mod.json")
    return output_dll


def build_plugin_dll(output_dll: Path, dxc: Path | None = None, allow_stub_shaders: bool = False) -> Path:
    """Build vehicle_framework.dll with DXC-compiled DXIL 6.2 shaders.

    Fails cleanly if DXC is not available unless ``allow_stub_shaders=True`` is explicitly requested.
    """
    resolved_dxc = _find_dxc(dxc)
    if resolved_dxc is None and not allow_stub_shaders:
        raise RuntimeError(
            "DXC compiler not found (set DXC/DIRTTOWN_DXC, add dxc to PATH, pass --dxc <path>, "
            "or pass --allow-stub-shaders explicitly for offline CI checks)."
        )
    with tempfile.TemporaryDirectory(prefix="dt-vf-shaders-") as td:
        sdir = Path(td)
        if resolved_dxc is not None:
            shaders = compile_vf_shaders(resolved_dxc, sdir)
        else:
            shaders = {
                "vs_main": sdir / "vf_vs.dxil",
                "ps_opaque": sdir / "vf_ps_opaque.dxil",
                "ps_opaque_shadow": sdir / "vf_ps_opaque_shadow.dxil",
                "ps_shadow": sdir / "vf_ps_shadow.dxil",
                "ps_transparent": sdir / "vf_ps_transparent.dxil",
                "ps_cab_display": sdir / "vf_ps_cab_display.dxil",
            }
            shaders["vs_main"].write_bytes(_make_stub_dxil(1))
            shaders["ps_opaque"].write_bytes(_make_stub_dxil(0))
            shaders["ps_opaque_shadow"].write_bytes(_make_stub_dxil(0))
            shaders["ps_shadow"].write_bytes(_make_stub_dxil(0))
            shaders["ps_transparent"].write_bytes(_make_stub_dxil(0))
            shaders["ps_cab_display"].write_bytes(_make_stub_dxil(0))
        return build_vehicle_framework_dll(output_dll, shaders)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dxc", type=Path, default=None, help="Path to DXC v1.10.2611 binary")
    parser.add_argument("--out", type=Path, default=MOD_DIR / "vehicle_framework.dll")
    parser.add_argument(
        "--allow-stub-shaders",
        action="store_true",
        help="Explicitly allow minimal stub DXIL when DXC is unavailable (CI/compile-only checks)",
    )
    args = parser.parse_args()
    try:
        out = build_plugin_dll(args.out, args.dxc, allow_stub_shaders=args.allow_stub_shaders)
    except RuntimeError as exc:
        print(f"ERROR: {exc}")
        return 1
    print(f"Built {out} ({out.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
