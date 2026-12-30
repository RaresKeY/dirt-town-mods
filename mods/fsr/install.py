#!/usr/bin/env python3
"""Standalone CLI installer for the Dirt Town Temporal FSR runtime plugin (mods/fsr/).

Requires only the Python 3.10+ standard library. Never modifies dirttown.exe on disk.
Requires Dirt Town Native Mod Loader's version.dll runtime host in the game folder.
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import stat
import sys
import time

KNOWN_STOCK_BUILDS = {
    "27700264": "e657244cd510d797dbb0f9dce853051fdbb509ecb1f228be1060a4d8a7b14dcc",
    "27634278": "d89a27086e3216095316de691b247a2f03c538ccd04f6ec7aaa48a646bdb8876",
    "27601761": "6161434fdf27273dc8df018da12a4fa0ee2c0e48658223e863aa693cc386d0c6",
    "27535554": "9f02cd8c62056b51927afb3ed1f094f2ffa8d0e5589c74083d604a2231cc906c",
    "27489676": "90797f31c8da8544c7fc6d7211c56e4046955430145b9b534544ecbd04bb6970",
    "27427751": "23b81f87b20f689ab21103520d9e616d9dcbd7b0379f2bc5478297323ea14d24",
    "27397682": "e9b60553eff875a45072db1b701897813184771be79452bdeaaa447c6cc4c5ef",
    "27366926": "c8569b9d05f75550d7adc4ef868e2826fe792bcf194290c20979ca76e01acf35",
    "27314317": "8555122314ab4b2a00a3540532561a20bfd71c6757a611952cdb72a008f2fcbd",
    "27290801": "669f09a3627b38e7ca06119b6f39a6220142ea0dd7d417cf2765d531291c73e1",
    "27267753": "bde071012dc9fd1dff41ebf5cc85c10862aa9f9600db3478d3d045487915f16f",
    "27184849": "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140",
    "27140130": "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee",
}
FSR_NAME = "amd_fidelityfx_upscaler_dx12.dll"
FSR_SHA256 = "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace"
FSR_LABEL = "AMD FidelityFX FSR SDK 2.4.0 Windows x64"
HERE = Path(__file__).resolve().parent


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def stock_build_for_exe(exe: Path) -> str | None:
    digest = sha256_file(exe)
    for build_id, expected in KNOWN_STOCK_BUILDS.items():
        if digest == expected:
            return build_id
    return None


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    for attempt in range(5):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:
            if attempt == 4:
                try:
                    tmp.unlink(missing_ok=True)
                except OSError:
                    pass
                raise
            time.sleep(0.05 * (attempt + 1))


def _handle_remove_readonly(func, path, _exc_info) -> None:
    try:
        os.chmod(path, stat.S_IWRITE)
    except OSError:
        pass
    func(path)


def cmd_install(game_dir: Path, fsr_path: Path | None) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    if stock_build_for_exe(exe) is None:
        raise ValueError(
            "Expected stock Dirt Town Steam build "
            + " or ".join(KNOWN_STOCK_BUILDS)
            + " dirttown.exe"
        )

    dll_src = HERE / "fsr.dll"
    manifest_src = HERE / "mod.json"
    if not dll_src.is_file() or not manifest_src.is_file():
        raise ValueError("Missing fsr.dll or mod.json beside install.py")

    if fsr_path is not None:
        fsr_file = fsr_path.expanduser().resolve()
        if not fsr_file.is_file() or sha256_file(fsr_file) != FSR_SHA256:
            raise ValueError(f"Expected {FSR_LABEL} ({FSR_NAME}, SHA-256 {FSR_SHA256[:16]}...)")
        atomic_write(game_dir / FSR_NAME, fsr_file.read_bytes())

    mod_dst = game_dir / "mods" / "fsr"
    mod_dst.mkdir(parents=True, exist_ok=True)
    atomic_write(mod_dst / "mod.json", manifest_src.read_bytes())
    atomic_write(mod_dst / "fsr.dll", dll_src.read_bytes())

    print(f"Installed Dirt Town Temporal FSR plugin into {mod_dst} (dirttown.exe untouched).")
    if not (game_dir / "version.dll").is_file():
        print("Note: Install Dirt Town Native Mod Loader (version.dll) into the game folder to activate plugins.")
    if not (game_dir / FSR_NAME).is_file() and not (mod_dst / FSR_NAME).is_file():
        print(f"Note: Place {FSR_NAME} ({FSR_LABEL}) beside dirttown.exe or in mods/fsr/ to enable FSR.")
    if (game_dir / "mods" / "dlss").is_dir():
        print("Warning: mods/dlss is also installed; disable DLSS when using FSR (mutually exclusive upscalers).")


def cmd_uninstall(game_dir: Path) -> None:
    mod_dst = game_dir.expanduser().resolve() / "mods" / "fsr"
    if mod_dst.is_dir() and not mod_dst.is_symlink():
        if sys.version_info >= (3, 12):
            shutil.rmtree(mod_dst, onexc=_handle_remove_readonly)
        else:
            shutil.rmtree(mod_dst, onerror=_handle_remove_readonly)
    print(f"Removed {mod_dst}.")


def cmd_status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    print(f"Game folder : {game_dir}")
    build_id = stock_build_for_exe(exe)
    print(f"dirttown.exe: {'stock build ' + build_id if build_id else 'other build'}")
    print(f"Runtime host: {'version.dll present' if (game_dir / 'version.dll').is_file() else 'missing (install Native Mod Loader)'}")
    print(f"FSR plugin  : {'installed' if (game_dir / 'mods/fsr/fsr.dll').is_file() else 'not installed'}")
    dll = next((p for p in (game_dir / "mods" / "fsr" / FSR_NAME, game_dir / FSR_NAME) if p.is_file()), None)
    print(f"AMD FSR DLL : {'verified' if dll and sha256_file(dll) == FSR_SHA256 else ('present (unverified)' if dll else 'missing')}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_in = sub.add_parser("install", help="Install mods/fsr/ plugin into Steam game folder")
    p_in.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")
    p_in.add_argument("--fsr-dll", type=Path, help="Path to local AMD FSR SDK 2.4.0 amd_fidelityfx_upscaler_dx12.dll")

    p_un = sub.add_parser("uninstall", help="Remove mods/fsr/ plugin folder")
    p_un.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")

    p_st = sub.add_parser("status", help="Inspect FSR plugin installation status")
    p_st.add_argument("game_dir", type=Path, help="Steam Dirt Town folder")

    args = parser.parse_args()
    try:
        if args.command == "install":
            cmd_install(args.game_dir, args.fsr_dll)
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
