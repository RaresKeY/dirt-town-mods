#!/usr/bin/env python3
"""Dirt Town Native Mod Loader — CLI and Desktop GUI entry point.

CLI commands require only the Python 3.10+ standard library.
Desktop GUI prefers PySide6 when installed and automatically falls back to
Python's built-in tkinter GUI (standard on Windows Python installers).
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

LOADER_DIR = Path(__file__).resolve().parent
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

from core import (  # noqa: E402
    default_data_dir,
    discover_mods,
    import_mod_zip,
    inspect_game,
    install_to_steam,
    load_stock_manifest,
    restore_steam,
    stage_copy,
)
import steam  # noqa: E402


def parse_provider_args(items: list[str] | None) -> dict[str, Path]:
    result: dict[str, Path] = {}
    for item in items or []:
        if "=" not in item:
            raise ValueError(f"Expected --provider id=/path/to/file.dll, got {item!r}")
        key, raw = item.split("=", 1)
        result[key.strip()] = Path(raw.strip())
    return result


def select_mod(mods, mod_id: str):
    for mod in mods:
        if mod.id == mod_id:
            return mod
    available = ", ".join(m.id for m in mods) or "(none imported)"
    raise ValueError(f"Unknown mod {mod_id!r}. Available: {available}")


def run_gui(kit_dir: Path, data_dir: Path, backend: str) -> int:
    if backend in ("auto", "qt"):
        try:
            from ui import run as run_qt

            return run_qt(kit_dir, data_dir, LOADER_DIR)
        except ImportError:
            if backend == "qt":
                raise
    if backend in ("auto", "tk"):
        from ui_tk import run as run_tk

        return run_tk(kit_dir, data_dir, LOADER_DIR)
    raise ValueError(f"Unsupported UI backend: {backend}")


def run_smoke_test(kit_dir: Path, data_dir: Path, backend: str) -> int:
    entries = load_stock_manifest(LOADER_DIR)
    if len(entries) != 136:
        raise ValueError(f"Expected 136 stock manifest entries, got {len(entries)}")
    if backend in ("auto", "qt"):
        try:
            from PySide6.QtWidgets import QApplication
            from ui import Window

            app = QApplication([])
            win = Window(kit_dir, data_dir, LOADER_DIR)
            win.close()
            print("Smoke test passed (PySide6 GUI + 136-file stock manifest).")
            return 0
        except ImportError:
            if backend == "qt":
                raise
    if backend in ("auto", "tk"):
        from ui_tk import smoke_test as tk_smoke

        rc = tk_smoke(kit_dir, data_dir, LOADER_DIR)
        print("Smoke test passed (tkinter GUI + 136-file stock manifest).")
        return rc
    raise ValueError(f"Unsupported UI backend: {backend}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, default=LOADER_DIR.parent, help="Loader root folder")
    parser.add_argument("--data", type=Path, default=default_data_dir(), help="Backups and imported mods folder")
    parser.add_argument("--ui", choices=("auto", "qt", "tk"), default="auto", help="GUI toolkit preference")
    parser.add_argument("--smoke-test", action="store_true", help="Verify runtime, manifest, and GUI startup then exit")
    sub = parser.add_subparsers(dest="command")

    sub.add_parser("discover", help="Find Dirt Town Steam installations")
    sub.add_parser("list", help="List available / imported mods")

    p_imp = sub.add_parser("import", help="Import a standalone mod ZIP archive")
    p_imp.add_argument("zip_path", type=Path, help="Path to a Dirt Town mod ZIP")

    p_stat = sub.add_parser("status", help="Inspect Steam game mod and backup status")
    p_stat.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_stat.add_argument("--full-verify", action="store_true", help="Verify all 136 stock depot files")

    p_inst = sub.add_parser("install", help="Back up stock dirttown.exe and install a mod into Steam")
    p_inst.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_inst.add_argument("--mod", required=True, help="Mod ID (see 'list')")
    p_inst.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_inst.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")
    p_inst.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash")

    p_rest = sub.add_parser("restore", help="Restore verified stock dirttown.exe and remove managed mod files")
    p_rest.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")

    p_stage = sub.add_parser("stage", help="Stage patched files to a separate folder without modifying Steam")
    p_stage.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_stage.add_argument("--output", type=Path, required=True, help="New staging folder")
    p_stage.add_argument("--mod", required=True, help="Mod ID (see 'list')")
    p_stage.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_stage.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")

    args = parser.parse_args()
    kit_dir = args.kit.expanduser().resolve()
    data_dir = args.data.expanduser().resolve()

    try:
        if args.smoke_test:
            return run_smoke_test(kit_dir, data_dir, args.ui)
        if args.command == "discover":
            games = steam.discover()
            for game in games:
                print(game)
            if not games:
                print("No Dirt Town Steam installation found.", file=sys.stderr)
                return 1
        elif args.command == "list":
            mods = discover_mods(kit_dir, data_dir)
            if not mods:
                print("No mods imported yet. Use 'import path/to/mod.zip' to add a mod.")
            for mod in mods:
                print(f"{mod.id}\t{mod.name}\tv{mod.version}\tbuild {mod.steam_build_id}")
        elif args.command == "import":
            pkg = import_mod_zip(args.zip_path, data_dir)
            print(f"Imported {pkg.name} v{pkg.version} ({pkg.id}) into {pkg.root_dir}")
        elif args.command == "status":
            st = inspect_game(args.game, data_dir, LOADER_DIR, check_all_files=args.full_verify)
            print(f"Game folder : {st.game_dir}")
            if st.state == "modded":
                print(f"Status      : modded ({st.active_mod_name or st.active_mod_id} v{st.active_mod_version or '?'})")
            else:
                print(f"Status      : {st.state}")
            print(f"dirttown.exe: {st.exe_sha256[:16]}...")
            print(f"Stock backup: {'verified' if st.backup_verified else 'none'} ({st.backup_path})")
            if st.missing_stock_files:
                print(f"Depot diffs : {len(st.missing_stock_files)} file(s)")
        elif args.command == "install":
            mods = discover_mods(kit_dir, data_dir)
            mod = select_mod(mods, args.mod)
            providers = parse_provider_args(args.provider)
            if args.ngx:
                providers["ngx"] = args.ngx
            state = install_to_steam(
                args.game, mod, data_dir, LOADER_DIR,
                provider_paths=providers, verify_depot=not args.skip_depot_verify,
            )
            print(f"Installed {state['mod_name']} v{state['mod_version']} into {args.game.expanduser().resolve()}")
            print(f"Stock backup preserved at {state['backup_path']}")
        elif args.command == "restore":
            restored = restore_steam(args.game, data_dir)
            print(f"Restored verified stock {restored}")
        elif args.command == "stage":
            mods = discover_mods(kit_dir, data_dir)
            mod = select_mod(mods, args.mod)
            providers = parse_provider_args(args.provider)
            if args.ngx:
                providers["ngx"] = args.ngx
            out = stage_copy(args.game, args.output, mod, data_dir, provider_paths=providers)
            print(f"Staged {mod.name} files in {out}")
            print("Note: Dirt Town uses SteamAPI_RestartAppIfNecessary; launch via Steam or use 'install'.")
        else:
            return run_gui(kit_dir, data_dir, args.ui)
    except ImportError as error:
        print(
            f"GUI toolkit unavailable ({error}). Install PySide6 or tkinter, or use CLI commands (--help).",
            file=sys.stderr,
        )
        return 1
    except (OSError, ValueError, KeyError) as error:
        print(f"Dirt Town Native Mod Loader • {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
