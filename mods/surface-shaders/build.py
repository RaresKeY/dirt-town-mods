#!/usr/bin/env python3
"""Build clean-room DTDP0001 .dxilpatch delta files for Dirt Town Procedural Surface Shaders.

Produces bit-shifted delta patches against stock Dirt Town build 27140130 shaders so zero
stock shader bytecode is ever redistributed.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

MOD_DIR = Path(__file__).resolve().parent
EXPECTED_SHADERS = (
    "clod_fs.dxil",
    "grain_fs.dxil",
    "rock_fs.dxil",
    "sheet_fs.dxil",
    "terrain_culvert_fs.dxil",
    "terrain_fs.dxil",
    "terrain_fs_sheet.dxil",
)


def _load_dxilpatch():
    for cand in (MOD_DIR, MOD_DIR.parent.parent / "loader"):
        if (cand / "dxilpatch.py").is_file():
            if str(cand) not in sys.path:
                sys.path.insert(0, str(cand))
            import dxilpatch

            return dxilpatch
    raise RuntimeError("Could not locate loader/dxilpatch.py")


def build_shader_pack(stock_shaders_dir: Path, built_shaders_dir: Path, out_dir: Path) -> list[Path]:
    dxilpatch = _load_dxilpatch()
    stock_shaders_dir = stock_shaders_dir.expanduser().resolve()
    built_shaders_dir = built_shaders_dir.expanduser().resolve()
    patches_out = out_dir.expanduser().resolve() / "patches"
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
    return written


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock-shaders", type=Path, required=True, help="Local stock Dirt Town shaders/ directory")
    parser.add_argument("--built-shaders", type=Path, required=True, help="Compiled procedural shaders/ directory")
    parser.add_argument("--out", type=Path, required=True, help="Output staging directory")
    args = parser.parse_args()
    written = build_shader_pack(args.stock_shaders, args.built_shaders, args.out)
    total = sum(p.stat().st_size for p in written)
    print(f"Generated {len(written)} .dxilpatch files ({total / 1024:.1f} KiB total) in {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
