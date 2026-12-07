#!/usr/bin/env python3
"""Standalone CLI installer for Dirt Town 1K Combined PBR Materials (mods/materials-combined/).

Reconstructs modified DXIL shaders locally from your own verified stock shaders/*.dxil
into <game_dir>/mods/materials-combined/shaders/ and stages materials.dtmat without
touching stock game files on disk. Requires Dirt Town Native Mod Loader and Material Runtime.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import sys

BUILD_ID = "27184849"
STOCK_EXE_SHA256 = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140"
KNOWN_BUILDS = {
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140": "27184849",
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee": "27140130",
}
PATCH_STEM_RE = re.compile(r"^([A-Za-z0-9_]+)(?:\.([0-9]+))?$")
MOD_ID = "materials-combined"
HERE = Path(__file__).resolve().parent


def _load_dxilpatch():
    for cand in (HERE, HERE.parent.parent / "loader"):
        if (cand / "dxilpatch.py").is_file():
            if str(cand) not in sys.path:
                sys.path.insert(0, str(cand))
            import dxilpatch

            return dxilpatch
    raise ValueError("Missing dxilpatch.py beside install.py")


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def atomic_copy(src: Path, dst: Path) -> None:
    if dst.is_file() and dst.stat().st_size == src.stat().st_size and sha256_file(dst) == sha256_file(src):
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_name(dst.name + ".dt-tmp")
    with src.open("rb") as fin, tmp.open("wb") as fout:
        shutil.copyfileobj(fin, fout, length=4 * 1024 * 1024)
    os.replace(tmp, dst)


def _select_patches(dxilpatch, patches_dir: Path, game_dir: Path, build_id: str | None) -> dict[str, Path]:
    grouped: dict[str, dict[str | None, Path]] = {}
    for pfile in sorted(patches_dir.glob("*.dxilpatch")):
        m = PATCH_STEM_RE.fullmatch(pfile.stem)
        if not m:
            continue
        grouped.setdefault(m.group(1), {})[m.group(2)] = pfile
    if not grouped:
        raise ValueError(f"No .dxilpatch files found under {patches_dir}")
    selected: dict[str, Path] = {}
    for stem, variants in sorted(grouped.items()):
        stock_shader = game_dir / "shaders" / f"{stem}.dxil"
        if not stock_shader.is_file():
            raise ValueError(f"Missing local stock shader: {stock_shader}")
        chosen = variants.get(build_id) if build_id else None
        if chosen is None:
            chosen = variants.get(None) or next(iter(variants.values()))
        if len(variants) > 1:
            stock_digest = sha256_file(stock_shader)
            if dxilpatch.inspect_dxil_patch(chosen.read_bytes())["stock_sha256"] != stock_digest:
                for cand in variants.values():
                    if dxilpatch.inspect_dxil_patch(cand.read_bytes())["stock_sha256"] == stock_digest:
                        chosen = cand
                        break
        selected[stem] = chosen
    return selected


def cmd_install(game_dir: Path) -> None:
    dxilpatch = _load_dxilpatch()
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    exe_sha = sha256_file(exe)
    build_id = KNOWN_BUILDS.get(exe_sha)
    if build_id is None:
        supported = ", ".join(KNOWN_BUILDS.values())
        raise ValueError(f"Expected stock Dirt Town Steam build ({supported}) dirttown.exe")

    patches_dir = HERE / "patches"
    if not patches_dir.is_dir():
        raise ValueError(f"No .dxilpatch files found under {patches_dir}")
    atlas_src = HERE / "materials.dtmat"
    if not atlas_src.is_file():
        raise ValueError("Missing materials.dtmat beside install.py")

    reconstructed: dict[str, bytes] = {}
    for stem, pfile in _select_patches(dxilpatch, patches_dir, game_dir, build_id).items():
        stock_shader = game_dir / "shaders" / f"{stem}.dxil"
        reconstructed[f"{stem}.dxil"] = dxilpatch.apply_dxil_patch(
            stock_shader.read_bytes(), pfile.read_bytes()
        )

    mod_dst = game_dir / "mods" / MOD_ID
    mod_dst.mkdir(parents=True, exist_ok=True)
    atomic_write(mod_dst / "mod.json", (HERE / "mod.json").read_bytes())
    atomic_write(mod_dst / "mod.toml", (HERE / "mod.toml").read_bytes())
    shaders_dst = mod_dst / "shaders"
    shaders_dst.mkdir(exist_ok=True)
    for fname, dxil_bytes in reconstructed.items():
        atomic_write(shaders_dst / fname, dxil_bytes)
    atomic_copy(atlas_src, mod_dst / "materials.dtmat")

    print(f"Installed {len(reconstructed)} combined PBR shaders + materials.dtmat into {mod_dst}.")
    if not (game_dir / "mods/material-runtime/material_runtime.dll").is_file():
        print("Note: Also install Dirt Town Material & Shader Runtime (material-runtime) to activate this pack.")


def cmd_uninstall(game_dir: Path) -> None:
    mod_dst = game_dir.expanduser().resolve() / "mods" / MOD_ID
    if mod_dst.is_dir() and not mod_dst.is_symlink():
        shutil.rmtree(mod_dst)
    print(f"Removed {mod_dst}.")


def cmd_status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    shaders = list((game_dir / "mods" / MOD_ID / "shaders").glob("*.dxil")) if (game_dir / "mods" / MOD_ID / "shaders").is_dir() else []
    has_atlas = (game_dir / "mods" / MOD_ID / "materials.dtmat").is_file()
    detected_build = KNOWN_BUILDS.get(sha256_file(exe))
    print(f"Game folder       : {game_dir}")
    print(f"dirttown.exe      : {'stock build ' + detected_build if detected_build else 'other build'}")
    print(f"Material runtime  : {'installed' if (game_dir / 'mods/material-runtime/material_runtime.dll').is_file() else 'missing'}")
    print(f"Combined materials: {len(shaders)} shader(s), materials.dtmat {'present' if has_atlas else 'missing'}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for name, help_text in (
        ("install", f"Reconstruct and install mods/{MOD_ID}/ into Steam game folder"),
        ("uninstall", f"Remove mods/{MOD_ID}/ folder"),
        ("status", "Inspect pack installation status"),
    ):
        p = sub.add_parser(name, help=help_text)
        p.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")
    args = parser.parse_args()
    try:
        if args.command == "install":
            cmd_install(args.game_dir)
        elif args.command == "uninstall":
            cmd_uninstall(args.game_dir)
        else:
            cmd_status(args.game_dir)
    except (OSError, ValueError) as err:
        print(f"Error: {err}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
