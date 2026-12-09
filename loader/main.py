#!/usr/bin/env python3
"""Dirt Town Native Mod Loader — CLI and Desktop GUI entry point (v0.6.0).

Manages the version.dll runtime plugin host and multiple independent native mods
under <game_dir>/mods/<id>/ without modifying dirttown.exe on disk.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys

LOADER_DIR = Path(__file__).resolve().parent
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

from core import (  # noqa: E402
    INGAME_CONTROL_ID,
    MOD_KIND_LABELS,
    default_data_dir,
    default_enabled_for_mod,
    delete_profile,
    deploy_to_steam,
    detect_overlay_conflicts,
    discover_mods,
    import_mod_zip,
    inspect_game,
    load_overlay_order,
    load_profiles,
    load_stock_manifest,
    reconcile_mod_selection,
    save_overlay_order,
    save_profile,
    uninstall_from_steam,
)
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle  # noqa: E402
import steam  # noqa: E402


def parse_provider_args(items: list[str] | None) -> dict[str, Path]:
    result: dict[str, Path] = {}
    for item in items or []:
        if "=" not in item:
            raise ValueError(f"Expected --provider id=/path/to/file.dll, got {item!r}")
        key, raw = item.split("=", 1)
        result[key.strip()] = Path(raw.strip())
    return result


def select_mods(mods, mod_ids: list[str]):
    by_id = {m.id: m for m in mods}
    chosen = []
    for mid in mod_ids:
        if mid not in by_id:
            avail = ", ".join(sorted(by_id)) or "(none imported)"
            raise ValueError(f"Unknown mod {mid!r}. Available: {avail}")
        if by_id[mid] not in chosen:
            chosen.append(by_id[mid])
    return chosen


def run_smoke_test(kit_dir: Path, data_dir: Path, backend: str) -> int:
    entries = load_stock_manifest(LOADER_DIR)
    if len(entries) != 138:
        raise ValueError(f"Expected 138 stock manifest entries, got {len(entries)}")
    if backend in ("auto", "qt"):
        try:
            from PySide6.QtWidgets import QApplication
            from ui import Window

            app = QApplication([])
            win = Window(kit_dir, data_dir, LOADER_DIR)
            win.close()
            print("Smoke test passed (PySide6 GUI + 138-file stock manifest).")
            return 0
        except ImportError:
            if backend == "qt":
                raise
    if backend in ("auto", "tk"):
        from ui_tk import smoke_test as tk_smoke

        rc = tk_smoke(kit_dir, data_dir, LOADER_DIR)
        print("Smoke test passed (tkinter GUI + 138-file stock manifest).")
        return rc
    raise ValueError(f"Unsupported UI backend: {backend}")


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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, default=LOADER_DIR.parent, help="Loader root folder")
    parser.add_argument("--data", type=Path, default=default_data_dir(), help="Imported mods and settings folder")
    parser.add_argument("--ui", choices=("auto", "qt", "tk"), default="auto", help="GUI toolkit preference")
    parser.add_argument("--smoke-test", action="store_true", help="Verify runtime, manifest, and GUI startup then exit")
    sub = parser.add_subparsers(dest="command")

    sub.add_parser("discover", help="Find Dirt Town Steam installations")
    sub.add_parser("list", help="List available / imported mods across all supported kinds")

    p_imp = sub.add_parser("import", help="Import any supported Dirt Town mod ZIP archive")
    p_imp.add_argument("zip_path", type=Path, help="Path to a Dirt Town mod ZIP")

    p_stat = sub.add_parser("status", help="Inspect Steam game runtime host and active mod status")
    p_stat.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_stat.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_stat.add_argument("--full-verify", action="store_true", help="Verify all stock depot files for the installed build")

    p_health = sub.add_parser("health", help="Show install health, Steam branch/build, and migration report")
    p_health.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_health.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_health.add_argument("--full-verify", action="store_true", help="Verify all stock depot files for the installed build")

    p_inst = sub.add_parser("apply", aliases=["install"], help="Deploy runtime host and selected mods to Steam")
    p_inst.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_inst.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_inst.add_argument("--mod", action="append", default=[], help="Mod ID to enable (repeatable for multiple mods)")
    p_inst.add_argument("--order", action="append", default=[], help="Overlay priority order mod ID (repeatable, later overrides earlier)")
    p_inst.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_inst.add_argument("--fsr", type=Path, help="Shortcut for --provider fsr=PATH (amd_fidelityfx_upscaler_dx12.dll)")
    p_inst.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")
    p_inst.add_argument("--chainload", action="append", default=[], help="Sibling DLL beside dirttown.exe to chainload via [chainload] (repeatable)")
    p_inst.add_argument("--no-preserve-foreign-host", action="store_true", help="Overwrite an existing third-party version.dll instead of preserving and chainloading it")
    p_inst.add_argument("--no-survival", action="store_true", help="Fail instead of using update-safe survival mode on unrecognized builds")
    p_inst.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash")

    p_un = sub.add_parser("uninstall", aliases=["restore"], help="Remove runtime host and all managed mods (vanilla)")
    p_un.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_un.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")

    p_prof = sub.add_parser("profile", help="Manage named mod profiles")
    prof_sub = p_prof.add_subparsers(dest="profile_action", required=True)
    prof_sub.add_parser("list", help="List saved profiles")

    p_psave = prof_sub.add_parser("save", help="Save a named mod profile")
    p_psave.add_argument("name", help="Profile name")
    p_psave.add_argument("--mod", action="append", default=[], help="Mod ID to include (repeatable)")
    p_psave.add_argument("--order", action="append", default=[], help="Overlay mod ID in priority order (repeatable)")
    p_psave.add_argument("--chainload", action="append", default=[], help="Sibling DLL to chainload (repeatable)")

    p_pload = prof_sub.add_parser("load", help="Inspect or apply a saved mod profile")
    p_pload.add_argument("name", help="Profile name")
    p_pload.add_argument("--game", type=Path, help="Steam Dirt Town folder (when provided, deploys the profile)")
    p_pload.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_pload.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_pload.add_argument("--fsr", type=Path, help="Shortcut for --provider fsr=PATH (amd_fidelityfx_upscaler_dx12.dll)")
    p_pload.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")
    p_pload.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash")

    p_pdel = prof_sub.add_parser("delete", help="Delete a saved mod profile")
    p_pdel.add_argument("name", help="Profile name")

    p_ord = sub.add_parser("order", help="View or set overlay load order and check for TOML/file collisions")
    p_ord.add_argument("mod_ids", nargs="*", help="Overlay mod IDs in ascending priority order (later overrides earlier)")
    p_ord.add_argument("--profile", help="Inspect or update overlay_order inside a named profile")

    p_diag = sub.add_parser(
        "export-diagnostics",
        aliases=["diagnostics"],
        help="Export a 100%% offline, privacy-scrubbed diagnostic support ZIP",
    )
    p_diag.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_diag.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_diag.add_argument("--out", type=Path, help="Output ZIP file path (defaults to current folder)")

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
                kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
                mp_lbl = mod.multiplayer.short_label
                if mod.shader_pack:
                    artifact = f"shader-pack ({len(mod.shader_pack.patch_files)})"
                elif mod.plugin_dll_name:
                    artifact = mod.plugin_dll_name
                else:
                    artifact = mod.source_format
                print(f"{mod.id}\t[{kind_lbl}]\t[{mp_lbl}]\t{mod.name}\tv{mod.version}\t{artifact}\tbuild {mod.steam_build_id}")
        elif args.command == "import":
            pkg = import_mod_zip(args.zip_path, data_dir)
            kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
            print(f"Imported {pkg.name} v{pkg.version} ({pkg.id}) [{kind_lbl}] [{pkg.multiplayer.short_label}] into {pkg.root_dir}")
            print(f"  Co-op   : {pkg.multiplayer.label} — {pkg.multiplayer.effective_note}")
            if pkg.summary:
                print(f"  Summary : {pkg.summary}")
            if pkg.requires:
                print(f"  Requires: {', '.join(pkg.requires)}")
        elif args.command == "status":
            st = inspect_game(
                args.game, kit_dir, LOADER_DIR,
                check_all_files=args.full_verify,
                profile_dir=args.profile_dir,
            )
            print(f"Game folder : {st.game_dir}")
            print(f"dirttown.exe: {'stock (build ' + st.build_id + ')' if st.exe_is_stock else 'modified/other build'} ({st.exe_sha256[:16]}...)")
            if st.steam_branch or st.steam_manifest_build:
                print(f"Steam branch: {st.steam_branch or 'unknown'} (manifest build {st.steam_manifest_build or 'unknown'})")
            if st.profile_dir is not None:
                print(f"Profile dir : {st.profile_dir}")
            host_txt = (
                "installed (current)" if st.host_up_to_date
                else ("installed (update available)" if st.host_installed
                      else (f"third-party version.dll present ({st.foreign_host_kind or 'unknown'}, auto-chainloads on apply)" if st.foreign_host_dll
                            else "not installed"))
            )
            print(f"Runtime host: {host_txt}")
            print(f"Active mods : {', '.join(st.active_mods) if st.active_mods else 'none'}")
            if st.active_non_native:
                print(f"Non-native  : {', '.join(st.active_non_native)}")
            if st.chainload_dlls:
                print(f"Chainload   : {', '.join(st.chainload_dlls)}")
            if st.data_pack_modified:
                print("data.pack   : modified (compatible — stock dirttown.exe verified)")
            if st.third_party_items:
                print(f"Coexisting  : {', '.join(st.third_party_items)}")
            if st.missing_stock_files:
                print(f"Depot diffs : {len(st.missing_stock_files)} file(s)")
            if st.health_issues:
                print(f"Health notes: {len(st.health_issues)} issue(s) (run 'health --game ...' for details)")
        elif args.command == "health":
            st = inspect_game(
                args.game, kit_dir, LOADER_DIR,
                check_all_files=args.full_verify,
                profile_dir=args.profile_dir,
            )
            print(f"Game folder : {st.game_dir}")
            print(f"Steam branch: {st.steam_branch or 'unknown'} (manifest build {st.steam_manifest_build or 'unknown'})")
            print(f"dirttown.exe: {'stock (build ' + st.build_id + ')' if st.exe_is_stock else 'unrecognized/modified'} ({st.exe_sha256[:16]}...)")
            print(f"Profile dir : {st.profile_dir if st.profile_dir else 'not found'}")
            if not st.health_issues:
                print("[OK] No install health issues detected.")
            else:
                for issue in st.health_issues:
                    sev = issue.severity.upper()
                    print(f"[{sev}] ({issue.code}) {issue.title}")
                    print(f"  {issue.detail}")
                    if issue.action:
                        print(f"  Suggested action: {issue.action}")
        elif args.command in ("apply", "install"):
            mods = discover_mods(kit_dir, data_dir)
            if args.mod:
                chosen = select_mods(mods, args.mod)
            else:
                chosen = []
                for mod in mods:
                    if default_enabled_for_mod(mod, kit_dir, chosen, available_mods=mods):
                        chosen.append(mod)
                valid_ids, _ = reconcile_mod_selection(mods, {m.id for m in chosen})
                chosen = [m for m in mods if m.id in valid_ids]
            providers = parse_provider_args(args.provider)
            if args.ngx:
                providers["ngx"] = args.ngx
            if args.fsr:
                providers["fsr"] = args.fsr
            eff_order = args.order if args.order else (load_overlay_order(data_dir) or None)
            state = deploy_to_steam(
                args.game, chosen, kit_dir, data_dir, LOADER_DIR,
                provider_paths=providers, verify_depot=not args.skip_depot_verify,
                chainload_dlls=args.chainload,
                preserve_foreign_host=not args.no_preserve_foreign_host,
                overlay_order=eff_order,
                profile_dir=args.profile_dir,
                allow_unknown_build_survival=not args.no_survival,
            )
            host_label = "version.dll host + " if state.get("host_dll") else ""
            print(f"Deployed {host_label}{len(state['enabled_mods'])} mod(s) into {args.game.expanduser().resolve()}")
            print(f"Active mods: {', '.join(state['enabled_mods']) or '(host only)'}")
            if state.get("skipped_mods"):
                print(f"Skipped    : {', '.join(state['skipped_mods'])}")
            if state.get("chainload_dlls"):
                print(f"Chainload  : {', '.join(state['chainload_dlls'])}")
            for note in state.get("warnings", ()):
                print(f"Notice     : {note}")
            if sys.platform.startswith("linux") and state.get("host_dll"):
                if state.get("proton_override"):
                    print("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    print('Proton prefix not found yet; launch Dirt Town once and re-apply, or set Steam Launch Option: WINEDLLOVERRIDES="version=n,b" %command%')
        elif args.command in ("uninstall", "restore"):
            res = uninstall_from_steam(args.game, data_dir, profile_dir=args.profile_dir)
            if res.get("restored_foreign_host"):
                print(f"Removed our runtime host and managed mods from {args.game.expanduser().resolve()} and restored previous third-party version.dll.")
            else:
                print(f"Removed runtime host and managed mods from {args.game.expanduser().resolve()} (dirttown.exe untouched).")
        elif args.command == "profile":
            if args.profile_action == "list":
                profiles = load_profiles(data_dir)
                if not profiles:
                    print("No saved profiles.")
                for pname, rec in profiles.items():
                    print(
                        f"{pname}\t{len(rec['enabled_ids'])} mod(s)"
                        f"\torder={len(rec['overlay_order'])}\tchainload={len(rec['chainload_dlls'])}"
                    )
            elif args.profile_action == "save":
                rec = save_profile(
                    data_dir,
                    args.name,
                    args.mod,
                    overlay_order=args.order,
                    chainload_dlls=args.chainload,
                )
                print(f"Saved profile '{args.name}' ({len(rec['enabled_ids'])} mod(s)).")
            elif args.profile_action == "load":
                profiles = load_profiles(data_dir)
                if args.name not in profiles:
                    raise ValueError(f"Profile not found: {args.name}")
                rec = profiles[args.name]
                if args.game:
                    mods = discover_mods(kit_dir, data_dir)
                    chosen = select_mods(mods, rec["enabled_ids"])
                    providers = parse_provider_args(args.provider)
                    if args.ngx:
                        providers["ngx"] = args.ngx
                    if args.fsr:
                        providers["fsr"] = args.fsr
                    state = deploy_to_steam(
                        args.game, chosen, kit_dir, data_dir, LOADER_DIR,
                        provider_paths=providers,
                        verify_depot=not args.skip_depot_verify,
                        chainload_dlls=rec["chainload_dlls"],
                        overlay_order=rec["overlay_order"] or None,
                        profile_dir=args.profile_dir,
                    )
                    print(f"Loaded and applied profile '{args.name}' ({len(state['enabled_mods'])} mod(s) active).")
                else:
                    print(f"Profile     : {args.name}")
                    print(f"Enabled mods: {', '.join(rec['enabled_ids']) or 'none'}")
                    print(f"Overlay ord : {', '.join(rec['overlay_order']) or '(default)'}")
                    print(f"Chainload   : {', '.join(rec['chainload_dlls']) or 'none'}")
            elif args.profile_action == "delete":
                if not delete_profile(data_dir, args.name):
                    raise ValueError(f"Profile not found: {args.name}")
                print(f"Deleted profile '{args.name}'.")
        elif args.command == "order":
            mods = discover_mods(kit_dir, data_dir)
            overlay_mods = [m for m in mods if m.kind == "overlay"]
            overlay_ids = {m.id for m in overlay_mods}
            if args.mod_ids:
                unknown = [mid for mid in args.mod_ids if mid not in overlay_ids]
                if unknown:
                    raise ValueError(f"Not an imported overlay mod: {', '.join(unknown)}")
                if args.profile:
                    profiles = load_profiles(data_dir)
                    if args.profile not in profiles:
                        raise ValueError(f"Profile not found: {args.profile}")
                    rec = profiles[args.profile]
                    save_profile(
                        data_dir,
                        args.profile,
                        rec["enabled_ids"],
                        overlay_order=args.mod_ids,
                        chainload_dlls=rec["chainload_dlls"],
                    )
                    current_order = list(args.mod_ids)
                else:
                    current_order = save_overlay_order(data_dir, args.mod_ids)
                print(f"Saved overlay load order: {', '.join(current_order)}")
            else:
                if args.profile:
                    profiles = load_profiles(data_dir)
                    if args.profile not in profiles:
                        raise ValueError(f"Profile not found: {args.profile}")
                    current_order = profiles[args.profile]["overlay_order"]
                else:
                    current_order = load_overlay_order(data_dir)
                if not overlay_mods:
                    print("No overlay mods imported.")
                else:
                    rank = {mid: idx for idx, mid in enumerate(current_order)}
                    ordered_ov = sorted(
                        overlay_mods,
                        key=lambda m: (0, rank[m.id], m.id) if m.id in rank else (1, -m.default_priority, m.id),
                    )
                    for idx, mod in enumerate(ordered_ov, start=1):
                        print(f"{idx * 10}\t{mod.id}\t{mod.name}")
            conflicts = detect_overlay_conflicts(mods, overlay_ids, overlay_order=current_order or None)
            for item in conflicts:
                print(f"  [{item['severity'].upper()}] {item['summary']}")
        elif args.command in ("export-diagnostics", "diagnostics"):
            out_path = args.out if args.out else Path.cwd() / default_diagnostics_filename()
            res = export_diagnostics_bundle(
                args.game, kit_dir, data_dir, LOADER_DIR, out_path,
                profile_dir=args.profile_dir,
            )
            print(f"Exported offline diagnostics bundle: {res.zip_path}")
            print(f"Files included ({len(res.files_included)}): {', '.join(res.files_included)}")
            print(f"Privacy self-audit: PASS ({res.redactions_total} sensitive token(s) scrubbed)")
            for finding in res.findings:
                print(f"  {finding}")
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
