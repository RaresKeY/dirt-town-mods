#!/usr/bin/env python3
"""Standalone installer for Dirt Town Materials & Shaders (unified runtime + 1K PBR + procedural shaders).

Reconstructs modified DXIL shaders locally from the player's own Steam installation using
verified DTDP0001 bit-shifted deltas without modifying any stock game file on disk.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
if not (HERE / "dxilpatch.py").is_file() and (HERE.parent.parent / "loader/dxilpatch.py").is_file():
    sys.path.insert(0, str(HERE.parent.parent / "loader"))
import dxilpatch  # noqa: E402

MOD_ID = "materials"
DLL_NAME = "materials.dll"
BUILD_ID = "27184849"
KNOWN_EXE_SHAS = {
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140": "27184849",
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee": "27140130",
}
PATCH_STEM_RE = re.compile(r"^([a-z0-9][a-z0-9_-]{0,47})(?:\.([0-9]{5,12}))?$")


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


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


def reconstruct_dir(patches_dir: Path, stock_shaders_dir: Path, out_shaders_dir: Path, build_id: str) -> int:
    selected = select_patches(patches_dir, stock_shaders_dir, build_id)
    out_shaders_dir.mkdir(parents=True, exist_ok=True)
    for stem, patch_file in selected.items():
        stock_file = stock_shaders_dir / f"{stem}.dxil"
        out_bytes = dxilpatch.apply_dxil_patch(stock_file.read_bytes(), patch_file.read_bytes())
        atomic_write(out_shaders_dir / f"{stem}.dxil", out_bytes)
    return len(selected)


def install(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise FileNotFoundError(f"dirttown.exe not found in {game_dir}")
    exe_sha = sha256_file(exe)
    build_id = KNOWN_EXE_SHAS.get(exe_sha)
    if build_id is None:
        raise ValueError(f"Expected stock Dirt Town build {BUILD_ID} or 27140130 dirttown.exe")

    dll = HERE / DLL_NAME
    if not dll.is_file():
        raise FileNotFoundError(f"Missing {DLL_NAME} in {HERE}")

    dst = game_dir / "mods" / MOD_ID
    stock_shaders = game_dir / "shaders"
    n_pbr = reconstruct_dir(HERE / "patches", stock_shaders, dst / "shaders", build_id)
    n_proc = 0
    if (HERE / "patches_procedural").is_dir():
        n_proc = reconstruct_dir(HERE / "patches_procedural", stock_shaders, dst / "shaders_procedural", build_id)

    atomic_write(dst / "mod.json", (HERE / "mod.json").read_bytes())
    atomic_write(dst / DLL_NAME, dll.read_bytes())
    if (HERE / "materials.dtmat").is_file():
        atomic_copy(HERE / "materials.dtmat", dst / "materials.dtmat")
    print(f"Installed {MOD_ID} (build {build_id}, {n_pbr} PBR + {n_proc} procedural shaders + 1K atlas) -> {dst}")


def uninstall(game_dir: Path) -> None:
    dst = game_dir.expanduser().resolve() / "mods" / MOD_ID
    if dst.is_dir():
        shutil.rmtree(dst)
        print(f"Removed {dst}")
    else:
        print(f"Not installed in {dst}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    for name in ("install", "uninstall"):
        p = sub.add_parser(name)
        p.add_argument("--game", type=Path, required=True, help="Path to Steam Dirt Town folder")
    args = parser.parse_args()
    if args.cmd == "install":
        install(args.game)
    else:
        uninstall(args.game)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
