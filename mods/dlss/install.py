#!/usr/bin/env python3
"""Standalone CLI installer for Dirt Town DLSS & DLAA (Steam build 27140130).

Requires only the Python 3.10+ standard library. Works on Windows and Linux:
  - install: verifies stock dirttown.exe, saves a verified backup, applies dlss.patch,
             and copies your local nvngx_dlss.dll into the Steam game folder.
  - restore: restores the verified stock dirttown.exe and removes managed mod files.
  - stage:   writes patched dirttown.exe + nvngx_dlss.dll into a separate folder without
             modifying your Steam installation.
  - status:  inspects the current game directory and backup state.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import sys


APP_ID = "5275590"
BUILD_ID = "27140130"
STOCK_EXE_SHA256 = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"
DLSS_MAGIC = b"DTDLS001"
HEADER = struct.Struct("<8s32s32sIII")
EDIT = struct.Struct("<II")
NGX_NAME = "nvngx_dlss.dll"
NGX_SHA256 = "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e"
NGX_LABEL = "NVIDIA DLSS 310.9.16 Windows x64"
STATE_FILE = ".dt-mod-state.json"
BACKUP_NAME = "dirttown.exe.stock-27140130.bak"


def sha256_bytes(data: bytes | bytearray) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def apply_payload(stock: bytes, payload: bytes) -> bytearray:
    if len(payload) < HEADER.size:
        raise ValueError("Truncated patch payload")
    magic, original_hash, patched_hash, original_size, patched_size, count = HEADER.unpack_from(payload)
    if magic != DLSS_MAGIC or patched_size <= original_size:
        raise ValueError("Unsupported DLSS patch payload")
    if len(stock) != original_size or hashlib.sha256(stock).digest() != original_hash:
        raise ValueError(f"Expected stock Dirt Town Steam build {BUILD_ID} dirttown.exe")
    output = bytearray(stock)
    cursor, previous_end = HEADER.size, 0
    for _ in range(count):
        if cursor + EDIT.size > len(payload):
            raise ValueError("Truncated patch edit")
        start, size = EDIT.unpack_from(payload, cursor)
        cursor += EDIT.size
        end = start + size
        if not size or start < previous_end or end > original_size or cursor + size > len(payload):
            raise ValueError("Invalid patch edit")
        output[start:end] = payload[cursor:cursor + size]
        previous_end = end
        cursor += size
    if len(payload) - cursor != patched_size - original_size:
        raise ValueError("Unexpected patch section size")
    output.extend(payload[cursor:])
    if hashlib.sha256(output).digest() != patched_hash:
        raise ValueError("Patched executable failed integrity check")
    return output


def read_ngx(dll_path: Path) -> bytes:
    if not dll_path.is_file():
        raise ValueError(f"NVIDIA DLL not found: {dll_path}")
    data = dll_path.read_bytes()
    digest = sha256_bytes(data)
    if digest != NGX_SHA256:
        raise ValueError(
            f"Expected {NGX_LABEL} ({NGX_NAME}, SHA-256 {NGX_SHA256[:16]}...), "
            f"got {digest[:16]}... at {dll_path}"
        )
    return data


def atomic_write(path: Path, data: bytes | bytearray) -> None:
    tmp = path.with_name(path.name + ".dt-tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def resolve_stock_bytes(game_dir: Path, backup_path: Path) -> tuple[bytes, bool]:
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    current = exe.read_bytes()
    if sha256_bytes(current) == STOCK_EXE_SHA256:
        return current, True
    if backup_path.is_file():
        backup = backup_path.read_bytes()
        if sha256_bytes(backup) == STOCK_EXE_SHA256:
            return backup, False
    raise ValueError(
        f"dirttown.exe does not match stock Steam build {BUILD_ID} and no verified stock backup was found. "
        "Run Steam Verify Integrity of Game Files first."
    )


def cmd_install(game_dir: Path, payload_path: Path, ngx_path: Path | None) -> None:
    game_dir = game_dir.expanduser().resolve()
    backup_path = game_dir / BACKUP_NAME
    stock_bytes, was_stock = resolve_stock_bytes(game_dir, backup_path)
    if was_stock and not backup_path.is_file():
        atomic_write(backup_path, stock_bytes)
        if sha256_file(backup_path) != STOCK_EXE_SHA256:
            raise ValueError("Backup verification failed; aborted before modifying dirttown.exe")

    payload = payload_path.expanduser().resolve().read_bytes()
    patched = apply_payload(stock_bytes, payload)
    managed_files: list[str] = []
    if ngx_path is not None:
        ngx_bytes = read_ngx(ngx_path.expanduser().resolve())
        atomic_write(game_dir / NGX_NAME, ngx_bytes)
        managed_files.append(NGX_NAME)
    elif (game_dir / NGX_NAME).is_file() and sha256_file(game_dir / NGX_NAME) == NGX_SHA256:
        managed_files.append(NGX_NAME)

    atomic_write(game_dir / "dirttown.exe", patched)
    state = {
        "schema": 1,
        "installer": "dirt-town-dlss-standalone",
        "mod_id": "dlss",
        "build_id": BUILD_ID,
        "stock_sha256": STOCK_EXE_SHA256,
        "patched_sha256": sha256_bytes(patched),
        "backup_file": BACKUP_NAME,
        "managed_files": managed_files,
    }
    atomic_write(game_dir / STATE_FILE, (json.dumps(state, indent=2) + "\n").encode("utf-8"))
    print(f"Installed Dirt Town DLSS & DLAA into {game_dir}")
    print(f"Stock backup preserved at {backup_path}")
    if not managed_files:
        print(f"Note: supply {NGX_NAME} ({NGX_LABEL}) beside dirttown.exe to enable DLSS/DLAA.")


def cmd_restore(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    backup_path = game_dir / BACKUP_NAME
    if not backup_path.is_file():
        raise ValueError(f"No stock backup found at {backup_path}")
    stock_bytes = backup_path.read_bytes()
    if sha256_bytes(stock_bytes) != STOCK_EXE_SHA256:
        raise ValueError(f"Backup checksum mismatch at {backup_path}; use Steam Verify Integrity")
    atomic_write(game_dir / "dirttown.exe", stock_bytes)
    state_path = game_dir / STATE_FILE
    if state_path.is_file():
        try:
            state = json.loads(state_path.read_text(encoding="utf-8"))
            for rel in state.get("managed_files", []):
                target = game_dir / rel
                if target.is_file() and not target.is_symlink():
                    target.unlink()
        finally:
            state_path.unlink(missing_ok=True)
    backup_path.unlink(missing_ok=True)
    print(f"Restored stock Dirt Town build {BUILD_ID} in {game_dir}")


def cmd_stage(game_dir: Path, output_dir: Path, payload_path: Path, ngx_path: Path | None) -> None:
    game_dir = game_dir.expanduser().resolve()
    output_dir = output_dir.expanduser().resolve()
    if output_dir.exists():
        raise ValueError(f"Choose a new output directory that does not exist yet: {output_dir}")
    stock_bytes = (game_dir / "dirttown.exe").read_bytes()
    patched = apply_payload(stock_bytes, payload_path.expanduser().resolve().read_bytes())
    ngx_bytes = read_ngx(ngx_path.expanduser().resolve()) if ngx_path else None
    output_dir.mkdir(parents=True)
    (output_dir / "dirttown.exe").write_bytes(patched)
    if ngx_bytes is not None:
        (output_dir / NGX_NAME).write_bytes(ngx_bytes)
    print(f"Staged patched files in {output_dir}")
    print("Note: Dirt Town launches through Steam (SteamAPI_RestartAppIfNecessary); "
          "use 'install' for automatic Steam backup/restore.")


def cmd_status(game_dir: Path) -> None:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    digest = sha256_file(exe)
    backup = game_dir / BACKUP_NAME
    ngx = game_dir / NGX_NAME
    if digest == STOCK_EXE_SHA256:
        status = f"stock (build {BUILD_ID})"
    elif (game_dir / STATE_FILE).is_file():
        state = json.loads((game_dir / STATE_FILE).read_text(encoding="utf-8"))
        status = f"modded ({state.get('mod_id', 'unknown')})" if digest == state.get("patched_sha256") else "modified (unknown hash)"
    else:
        status = "modified or different game build"
    print(f"Game folder : {game_dir}")
    print(f"dirttown.exe: {status} ({digest[:16]}...)")
    print(f"Stock backup: {'present' if backup.is_file() else 'none'}")
    print(f"NVIDIA DLL  : {'verified' if ngx.is_file() and sha256_file(ngx) == NGX_SHA256 else ('present (unverified)' if ngx.is_file() else 'missing')}")


def main() -> int:
    default_patch = Path(__file__).resolve().with_name("dlss.patch")
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_inst = sub.add_parser("install", help="Back up stock dirttown.exe and install DLSS into Steam")
    p_inst.add_argument("game_dir", type=Path, help="Steam Dirt Town installation folder")
    p_inst.add_argument("--payload", type=Path, default=default_patch, help="Path to dlss.patch")
    p_inst.add_argument("--ngx-dll", type=Path, help="Path to local NVIDIA DLSS 310.9.16 nvngx_dlss.dll")

    p_rest = sub.add_parser("restore", help="Restore stock dirttown.exe and remove managed mod files")
    p_rest.add_argument("game_dir", type=Path, help="Steam Dirt Town installation folder")

    p_stage = sub.add_parser("stage", help="Write patched files into a separate folder without modifying Steam")
    p_stage.add_argument("game_dir", type=Path, help="Steam Dirt Town installation folder")
    p_stage.add_argument("output_dir", type=Path, help="New staging folder")
    p_stage.add_argument("--payload", type=Path, default=default_patch, help="Path to dlss.patch")
    p_stage.add_argument("--ngx-dll", type=Path, help="Path to local NVIDIA DLSS 310.9.16 nvngx_dlss.dll")

    p_stat = sub.add_parser("status", help="Inspect game folder mod and backup status")
    p_stat.add_argument("game_dir", type=Path, help="Steam Dirt Town installation folder")

    args = parser.parse_args()
    try:
        if args.command == "install":
            cmd_install(args.game_dir, args.payload, args.ngx_dll)
        elif args.command == "restore":
            cmd_restore(args.game_dir)
        elif args.command == "stage":
            cmd_stage(args.game_dir, args.output_dir, args.payload, args.ngx_dll)
        elif args.command == "status":
            cmd_status(args.game_dir)
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
