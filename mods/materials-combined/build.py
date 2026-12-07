#!/usr/bin/env python3
"""Build clean-room DTDP0001 .dxilpatch files and verified materials.dtmat for materials-combined."""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import struct
import sys

MOD_DIR = Path(__file__).resolve().parent
EXPECTED_SHADERS = (
    "clod_fs.dxil",
    "clod_vs.dxil",
    "clump_vs.dxil",
    "dust_fs.dxil",
    "g_grain_fs.dxil",
    "grain_fs.dxil",
    "grain_vs.dxil",
    "grass_fs.dxil",
    "grass_tuft_fs.dxil",
    "log_fs.dxil",
    "mesh_fade_fs.dxil",
    "mesh_fs.dxil",
    "mesh_paint_fade_fs.dxil",
    "mesh_paint_fs.dxil",
    "part_fade_fs.dxil",
    "part_fs.dxil",
    "rock_fs.dxil",
    "sheet_fs.dxil",
    "skin_tex_fade_fs.dxil",
    "skin_tex_fs.dxil",
    "terrain_culvert_fs.dxil",
    "terrain_fs.dxil",
    "terrain_fs_sheet.dxil",
    "tree_fade_fs.dxil",
    "tree_fs.dxil",
)


def _load_dxilpatch():
    for cand in (MOD_DIR, MOD_DIR.parent.parent / "loader"):
        if (cand / "dxilpatch.py").is_file():
            if str(cand) not in sys.path:
                sys.path.insert(0, str(cand))
            import dxilpatch

            return dxilpatch
    raise RuntimeError("Could not locate loader/dxilpatch.py")


def _verify_dtmat(path: Path) -> None:
    if not path.is_file():
        raise FileNotFoundError(f"Missing GPU material atlas: {path}")
    size = path.stat().st_size
    with path.open("rb") as stream:
        hdr = stream.read(32)
    magic, version, width, height, layers, mips, arrays, data_bytes = struct.unpack("<4s7I", hdr)
    if magic != b"DTMT" or version != 1 or width != height or not (16 <= layers <= 32) or arrays != 2:
        raise ValueError(f"Invalid materials.dtmat header: {path}")
    if data_bytes + 32 != size:
        raise ValueError(f"Truncated materials.dtmat: expected {data_bytes + 32} B, got {size} B")


def build_shader_pack(stock_shaders_dir: Path, built_pack_dir: Path, out_dir: Path) -> tuple[list[Path], Path]:
    dxilpatch = _load_dxilpatch()
    stock_shaders_dir = stock_shaders_dir.expanduser().resolve()
    built_pack_dir = built_pack_dir.expanduser().resolve()
    built_shaders_dir = built_pack_dir / "shaders"
    out_dir = out_dir.expanduser().resolve()
    patches_out = out_dir / "patches"
    patches_out.mkdir(parents=True, exist_ok=True)

    written: list[Path] = []
    for fname in EXPECTED_SHADERS:
        stock_file = stock_shaders_dir / fname
        target_file = built_shaders_dir / fname
        if not stock_file.is_file():
            raise FileNotFoundError(f"Missing stock shader: {stock_file}")
        if not target_file.is_file():
            raise FileNotFoundError(f"Missing built shader: {target_file}")
        patch_bytes = dxilpatch.build_dxil_patch(stock_file.read_bytes(), target_file.read_bytes())
        dest = patches_out / f"{Path(fname).stem}.dxilpatch"
        dest.write_bytes(patch_bytes)
        written.append(dest)

    atlas_src = built_pack_dir / "materials.dtmat"
    _verify_dtmat(atlas_src)
    atlas_dst = out_dir / "materials.dtmat"
    shutil.copyfile(atlas_src, atlas_dst)
    return written, atlas_dst


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock-shaders", type=Path, required=True, help="Local stock Dirt Town shaders/ directory")
    parser.add_argument("--built-pack", type=Path, required=True, help="Compiled pack dir containing shaders/ and materials.dtmat")
    parser.add_argument("--out", type=Path, required=True, help="Output staging directory")
    args = parser.parse_args()
    written, atlas = build_shader_pack(args.stock_shaders, args.built_pack, args.out)
    total = sum(p.stat().st_size for p in written)
    print(f"Generated {len(written)} .dxilpatch files ({total / 1024:.1f} KiB) + {atlas.name} ({atlas.stat().st_size / (1024*1024):.1f} MiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
