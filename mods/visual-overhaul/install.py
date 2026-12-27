#!/usr/bin/env python3
"""Standalone installer for Dirt Town Visual Overhaul (visual_overhaul.dll + multi-lane shader patches).

Requires only the Python 3.10+ standard library. Reconstructs Heavy PBR, Clean 1K, and Procedural
DXIL shaders locally from the player's own Steam installation using verified DTDP0001 bit-shifted
deltas without modifying any stock game file on disk.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
if not (HERE / "dxilpatch.py").is_file() and (HERE.parent.parent / "loader/dxilpatch.py").is_file():
    sys.path.insert(0, str(HERE.parent.parent / "loader"))
import dxilpatch  # noqa: E402

MOD_ID = "visual-overhaul"
DLL_NAME = "visual_overhaul.dll"
BUILD_ID = "27184849"
KNOWN_EXE_SHAS = {
    "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc": "27700264",
    "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876": "27634278",
    "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6": "27601761",
    "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c": "27535554",
    "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970": "27489676",
    "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24": "27427751",
    "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef": "27397682",
    "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35": "27366926",
    "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd": "27314317",
    "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1": "27290801",
    "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f": "27267753",
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140": "27184849",
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee": "27140130",
}
# Shaders introduced in Build 27184849 that do not exist in Build 27140130 stock shaders/.
OPTIONAL_LEGACY_SHADERS = frozenset({"mesh_glass_paint_fs", "mesh_glass_paint_over_fs"})
PATCH_STEM_RE = re.compile(r"^([a-z0-9][a-z0-9_-]{0,47})(?:\.([0-9]{5,12}))?$")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def atomic_copy(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_file() and dst.stat().st_size == src.stat().st_size and sha256_file(dst) == sha256_file(src):
        return
    tmp = dst.with_name(dst.name + ".dt-tmp")
    with src.open("rb") as fin, tmp.open("wb") as fout:
        shutil.copyfileobj(fin, fout, length=4 * 1024 * 1024)
    os.replace(tmp, dst)


def dtmat_expected_data_bytes(width: int, height: int, layers: int, mips: int, arrs: int, version: int) -> int:
    one_layer = 0
    mw, mh = width, height
    for _ in range(mips):
        if version == 2:
            one_layer += ((mw + 3) // 4) * ((mh + 3) // 4) * 16
        else:
            one_layer += mw * mh * 4
        if mw > 1:
            mw >>= 1
        if mh > 1:
            mh >>= 1
    return one_layer * layers * arrs


def validate_dtmat_file(atlas: Path) -> dict[str, int]:
    if not atlas.is_file():
        raise FileNotFoundError(f"Missing GPU material atlas: {atlas}")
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


def select_patches(patches_dir: Path, stock_shaders_dir: Path, build_id: str) -> dict[str, Path]:
    grouped: dict[str, dict[str | None, Path]] = {}
    for pf in sorted(patches_dir.glob("*.dxilpatch")):
        m = PATCH_STEM_RE.fullmatch(pf.stem)
        if not m:
            raise ValueError(f"Invalid patch filename: {pf.name}")
        grouped.setdefault(m.group(1), {})[m.group(2)] = pf
    selected: dict[str, Path] = {}
    for stem, variants in sorted(grouped.items()):
        stock_file = stock_shaders_dir / f"{stem}.dxil"
        if not stock_file.is_file():
            if build_id == "27140130" and stem in OPTIONAL_LEGACY_SHADERS:
                continue
            raise FileNotFoundError(f"Missing stock shader: {stock_file}")
        chosen = variants.get(build_id) or variants.get(None) or next(iter(variants.values()))
        if len(variants) > 1:
            stock_digest = sha256_file(stock_file)
            if dxilpatch.inspect_dxil_patch(chosen.read_bytes())["stock_sha256"] != stock_digest:
                for cand in variants.values():
                    if dxilpatch.inspect_dxil_patch(cand.read_bytes())["stock_sha256"] == stock_digest:
                        chosen = cand
                        break
        selected[stem] = chosen
    return selected


def clean_stale_dxil(shaders_dir: Path, keep_stems: set[str]) -> None:
    if not shaders_dir.is_dir() or shaders_dir.is_symlink():
        return
    for existing in list(shaders_dir.glob("*.dxil")):
        if existing.stem not in keep_stems and not existing.is_dir():
            existing.unlink()


def reconstruct_dir(patches_dir: Path, stock_shaders_dir: Path, out_shaders_dir: Path, build_id: str) -> int:
    selected = select_patches(patches_dir, stock_shaders_dir, build_id)
    out_shaders_dir.mkdir(parents=True, exist_ok=True)
    for stem, patch_file in selected.items():
        stock_file = stock_shaders_dir / f"{stem}.dxil"
        out_bytes = dxilpatch.apply_dxil_patch(stock_file.read_bytes(), patch_file.read_bytes())
        atomic_write(out_shaders_dir / f"{stem}.dxil", out_bytes)
    clean_stale_dxil(out_shaders_dir, set(selected.keys()))
    return len(selected)


def copy_presets(src_presets: Path, dst_presets: Path) -> int:
    if not src_presets.is_dir() or src_presets.is_symlink():
        return 0
    if dst_presets.is_symlink():
        raise ValueError(f"Refusing to write presets into symlinked directory: {dst_presets}")
    dst_presets.mkdir(parents=True, exist_ok=True)
    copied = 0
    for preset in sorted(src_presets.glob("*.toml")):
        if preset.is_file() and not preset.is_symlink():
            atomic_copy(preset, dst_presets / preset.name)
            copied += 1
    return copied


def install(game_dir: Path, source_dir: Path = HERE) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise FileNotFoundError(f"dirttown.exe not found in {game_dir}")
    exe_sha = sha256_file(exe)
    build_id = KNOWN_EXE_SHAS.get(exe_sha)
    if build_id is None:
        builds = ", ".join(dict.fromkeys(KNOWN_EXE_SHAS.values()))
        raise ValueError(f"Expected stock Dirt Town build ({builds}) dirttown.exe")

    dll = source_dir / DLL_NAME
    manifest = source_dir / "mod.json"
    if not dll.is_file():
        raise FileNotFoundError(f"Missing {DLL_NAME} in {source_dir}")
    if not manifest.is_file():
        raise FileNotFoundError(f"Missing mod.json in {source_dir}")

    src_atlas = source_dir / "materials.dtmat"
    has_atlas = src_atlas.is_file()
    if has_atlas:
        validate_dtmat_file(src_atlas)

    dst = game_dir / "mods" / MOD_ID
    stock_shaders = game_dir / "shaders"

    n_heavy = 0
    if (source_dir / "patches").is_dir() and any((source_dir / "patches").glob("*.dxilpatch")):
        n_heavy = reconstruct_dir(source_dir / "patches", stock_shaders, dst / "shaders", build_id)
    else:
        clean_stale_dxil(dst / "shaders", set())

    n_clean = 0
    if (source_dir / "clean_patches").is_dir() and any((source_dir / "clean_patches").glob("*.dxilpatch")):
        n_clean = reconstruct_dir(source_dir / "clean_patches", stock_shaders, dst / "shaders_clean", build_id)
    else:
        clean_stale_dxil(dst / "shaders_clean", set())

    n_proc = 0
    if (source_dir / "procedural_patches").is_dir() and any((source_dir / "procedural_patches").glob("*.dxilpatch")):
        n_proc = reconstruct_dir(source_dir / "procedural_patches", stock_shaders, dst / "shaders_procedural", build_id)
    else:
        clean_stale_dxil(dst / "shaders_procedural", set())

    n_presets = copy_presets(source_dir / "presets", dst / "presets")

    atomic_write(dst / "mod.json", manifest.read_bytes())
    atomic_write(dst / DLL_NAME, dll.read_bytes())
    dst_atlas = dst / "materials.dtmat"
    if has_atlas:
        atomic_copy(src_atlas, dst_atlas)
    elif dst_atlas.exists() or dst_atlas.is_symlink():
        dst_atlas.unlink()

    atlas_note = " + 1K atlas" if has_atlas else ""
    preset_note = f" + {n_presets} presets" if n_presets else ""
    print(
        f"Installed {MOD_ID} (build {build_id}, {n_heavy} heavy + {n_clean} clean + "
        f"{n_proc} procedural shaders{preset_note}{atlas_note}) -> {dst}"
    )
    if not (game_dir / "version.dll").is_file():
        print("Note: Install Dirt Town Native Mod Loader (version.dll) into the game folder to activate plugins.")


def uninstall(game_dir: Path) -> None:
    dst = game_dir.expanduser().resolve() / "mods" / MOD_ID
    if dst.is_symlink():
        raise ValueError(f"Refusing to remove symlinked mod directory: {dst}")
    if dst.is_dir():
        shutil.rmtree(dst)
        print(f"Removed {dst}")
    else:
        print(f"Not installed in {dst}")


def status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise FileNotFoundError(f"dirttown.exe not found in {game_dir}")
    bid = KNOWN_EXE_SHAS.get(sha256_file(exe))
    dst = game_dir / "mods" / MOD_ID
    heavy_count = len(list((dst / "shaders").glob("*.dxil"))) if (dst / "shaders").is_dir() else 0
    clean_count = len(list((dst / "shaders_clean").glob("*.dxil"))) if (dst / "shaders_clean").is_dir() else 0
    proc_count = len(list((dst / "shaders_procedural").glob("*.dxil"))) if (dst / "shaders_procedural").is_dir() else 0
    preset_count = len(list((dst / "presets").glob("*.toml"))) if (dst / "presets").is_dir() else 0
    atlas_state = "not present"
    atlas_path = dst / "materials.dtmat"
    if atlas_path.is_file():
        try:
            meta = validate_dtmat_file(atlas_path)
            fmt = "BC7" if meta["version"] == 2 else "RGBA8"
            atlas_state = f"valid ({meta['width']}x{meta['height']}x{meta['layers']} {fmt})"
        except ValueError:
            atlas_state = "invalid/corrupted"
    print(f"Game folder          : {game_dir}")
    print(f"dirttown.exe         : {'stock build ' + bid if bid else 'other build'}")
    print(f"Runtime host         : {'version.dll present' if (game_dir / 'version.dll').is_file() else 'missing (install Native Mod Loader)'}")
    print(f"Visual Overhaul DLL  : {'installed' if (dst / DLL_NAME).is_file() else 'not installed'}")
    print(f"Reconstructed DXIL   : {heavy_count} heavy, {clean_count} clean, {proc_count} procedural shaders")
    print(f"Presets              : {preset_count} .toml files")
    print(f"GPU atlas            : {atlas_state}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    for name in ("install", "uninstall", "status"):
        p = sub.add_parser(name)
        p.add_argument("--game", type=Path, required=True, help="Path to Steam Dirt Town folder")
    args = parser.parse_args()
    try:
        if args.cmd == "install":
            install(args.game)
        elif args.cmd == "uninstall":
            uninstall(args.game)
        else:
            status(args.game)
    except (OSError, ValueError) as err:
        print(f"Error: {err}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
