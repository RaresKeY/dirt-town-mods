#!/usr/bin/env python3
"""Dirt Town Native Mod Loader — CLI and Desktop GUI entry point (v0.7.10).

Manages the version.dll runtime plugin host and multiple independent native mods
under <game_dir>/mods/<id>/ without modifying dirttown.exe on disk.
"""

from __future__ import annotations

import argparse
from dataclasses import asdict, is_dataclass
import inspect
import json
from pathlib import Path
import sys
from typing import Any, Sequence
from zipfile import BadZipFile

LOADER_DIR = Path(__file__).resolve().parent
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

from core import (  # noqa: E402
    INGAME_CONTROL_ID,
    MOD_KIND_LABELS,
    ModPackage,
    UntrustedDllEntry,
    _order_overlay_mods,
    collect_untrusted_dll_entries,
    compatible_mod_subset,
    create_save_backup,
    default_data_dir,
    default_enabled_for_mod,
    delete_profile,
    deploy_to_steam,
    detect_overlay_conflicts,
    discover_mods,
    format_build_label,
    format_mod_build_compatibility,
    format_untrusted_dll_lines,
    import_mod_source,
    inspect_game,
    inspect_mod_build_compatibility,
    inspect_save_overview,
    inspect_uninstall_plan,
    load_overlay_order,
    load_profiles,
    load_stock_manifest,
    migrate_tow_profile_selection,
    mod_build_compatibility,
    reconcile_mod_selection,
    resolve_profile_revisions,
    resolve_save_operation_profile,
    restore_game_backup,
    restore_loader_backup,
    save_overlay_order,
    save_profile,
    set_profile_revision,
    uninstall_from_steam,
)
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle  # noqa: E402
from install_inventory import inspect_install_inventory  # noqa: E402
from library import (  # noqa: E402
    InboxReplacementRequired, copy_archives_from_kit, import_inbox_entry, list_inbox_entries, mod_inbox_path,
)
from package_check import check_package, known_build_ids  # noqa: E402
try:
    from packs import (  # noqa: E402
        PACK_ZIP_SUFFIX,
        PRESET_FILE_SUFFIX,
        SHARE_CODE_PREFIX,
        apply_pack_import,
        default_pack_filename,
        export_pack_zip,
        export_preset_json,
        export_share_code,
        inspect_pack,
        is_pack_file,
        is_share_code,
    )
    _PACKS_AVAILABLE = True
except ModuleNotFoundError as _packs_import_err:
    if _packs_import_err.name != "packs":
        raise
    _PACKS_AVAILABLE = False
from saves import format_bytes  # noqa: E402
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


def _require_packs() -> None:
    if not _PACKS_AVAILABLE:
        raise ValueError("Mod pack support (loader/packs.py) is not available.")


def _default_enabled_mods(mods, kit_dir: Path):
    chosen = []
    for mod in mods:
        if default_enabled_for_mod(mod, kit_dir, chosen, available_mods=mods):
            chosen.append(mod)
    valid_ids, _ = reconcile_mod_selection(mods, {m.id for m in chosen})
    return [m for m in mods if m.id in valid_ids]


def _format_bytes(size: int) -> str:
    if size < 1024:
        return f"{size} B"
    if size < 1024 * 1024:
        return f"{size / 1024:.1f} KiB"
    return f"{size / (1024 * 1024):.2f} MiB"


def _mod_id_label(item: Any) -> str:
    if isinstance(item, str):
        return item
    mod_id = getattr(item, "id", None)
    if mod_id:
        return str(mod_id)
    return str(item)


def _parse_pack_source(raw: str) -> Path | str:
    text = raw.strip()
    if is_share_code(text):
        return text
    return Path(raw).expanduser()


def _detect_game_build_and_branch(
    game_dir: Path | None,
    kit_dir: Path,
    profile_dir: Path | None = None,
    *,
    require_exe: bool = False,
) -> tuple[str, str]:
    if game_dir is None:
        return "", ""
    resolved = game_dir.expanduser()
    if not require_exe:
        if not resolved.is_dir():
            raise ValueError(f"Game folder not found: {resolved}")
        if not (resolved / "dirttown.exe").is_file():
            branch, manifest_build = steam.detect_steam_branch(resolved)
            return manifest_build or "", branch or ""
    st = inspect_game(
        resolved,
        kit_dir,
        LOADER_DIR,
        check_all_files=False,
        profile_dir=profile_dir.expanduser() if profile_dir else None,
    )
    build = st.build_id if st.build_id and st.build_id != "unknown" else (st.steam_manifest_build or "")
    branch = st.steam_branch or ""
    return build, branch


def _resolve_pack_export_inputs(
    args: argparse.Namespace,
    mods,
    kit_dir: Path,
    data_dir: Path,
    *,
    allow_default_name: bool = False,
) -> tuple[str, list[str], list[str] | None, list[str] | None, list[ModPackage]]:
    if args.profile and args.mod:
        raise ValueError("Use either --profile or --mod, not both.")
    if args.profile:
        profiles = load_profiles(data_dir)
        if args.profile not in profiles:
            raise ValueError(f"Profile not found: {args.profile}")
        rec = profiles[args.profile]
        mods, _ = resolve_profile_revisions(mods, rec, data_dir, args.game, LOADER_DIR)
        chosen = select_mods(mods, rec["enabled_ids"])
        enabled_ids = [m.id for m in chosen]
        overlay_order = list(args.order) if args.order else (list(rec.get("overlay_order") or ()) or None)
        chainload_dlls = list(args.chainload) if args.chainload else (list(rec.get("chainload_dlls") or ()) or None)
        pack_name = (args.name or "").strip() or args.profile
        return pack_name, enabled_ids, overlay_order, chainload_dlls, mods

    pack_name = (args.name or "").strip()
    if not pack_name:
        if allow_default_name:
            pack_name = "Dirt Town Mod Pack"
        else:
            raise ValueError("--name is required unless --profile is specified.")

    if args.mod:
        chosen = select_mods(mods, args.mod)
    else:
        chosen = _default_enabled_mods(mods, kit_dir)
    enabled_ids = [m.id for m in chosen]
    overlay_order = list(args.order) if args.order else (load_overlay_order(data_dir) or None)
    chainload_dlls = list(args.chainload) if args.chainload else None
    return pack_name, enabled_ids, overlay_order, chainload_dlls, mods


def _serialize_json_item(value: Any) -> Any:
    if isinstance(value, Path):
        return str(value)
    if is_dataclass(value) and not isinstance(value, type):
        return _serialize_json_item(asdict(value))
    if isinstance(value, dict):
        return {str(k): _serialize_json_item(v) for k, v in value.items()}
    if isinstance(value, (list, tuple, set)):
        return [_serialize_json_item(v) for v in value]
    return value


def _print_console_report(report: str) -> None:
    # A redirected Windows console can use a legacy code page even in the portable loader.
    encoding = getattr(sys.stdout, "encoding", None)
    if encoding:
        report = report.replace("→", "->").encode(encoding, errors="replace").decode(encoding)
    print(report)


def _pack_inspection_to_dict(insp: Any) -> dict[str, Any]:
    mods_payload = []
    for mi in insp.mods:
        entry = mi.entry
        mods_payload.append({
            "id": entry.id,
            "name": entry.name,
            "version": entry.version,
            "kind": entry.kind,
            "multiplayer_scope": entry.multiplayer_scope,
            "content_sha256": entry.content_sha256,
            "bundled": bool(entry.bundled),
            "contains_dll": bool(mi.contains_dll or entry.contains_dll),
            "source_hint": entry.source_hint,
            "needs_provider": bool(entry.needs_provider),
            "status": mi.status,
            "local_version": mi.local_version,
            "local_sha256": mi.local_sha256,
            "local_revision_sha256": mi.local_revision_sha256,
            "local_from_kit": bool(mi.local_from_kit),
            "overwrite_risk": bool(mi.overwrite_risk),
            "bundled_bytes": int(mi.bundled_bytes),
        })
    return {
        "source_kind": insp.source_kind,
        "source_label": str(insp.source_label),
        "mode": insp.mode,
        "name": insp.name,
        "description": insp.description,
        "author": insp.author,
        "created_utc": insp.created_utc,
        "loader_version": insp.loader_version,
        "game_build": insp.game_build,
        "steam_branch": insp.steam_branch,
        "scope_filter": insp.scope_filter,
        "overlay_order": list(insp.overlay_order),
        "chainload_dlls": list(insp.chainload_dlls),
        "mods": mods_payload,
        "config_count": len(insp.configs),
        "configs": _serialize_json_item(insp.configs),
        "dll_mod_ids": list(insp.dll_mod_ids),
        "untrusted_dll_mod_ids": list(getattr(insp, "untrusted_dll_mod_ids", insp.dll_mod_ids)),
        "solo_only_ids": list(insp.solo_only_ids),
        "provider_mod_ids": list(insp.provider_mod_ids),
        "warnings": list(insp.warnings),
    }


def _print_pack_export_summary(res: Any) -> None:
    if res.share_code and res.out_path is None:
        print(f"Exported mod pack share code: {res.name}")
    else:
        print(f"Exported mod pack: {res.name}")
    print(f"Mode      : {res.mode}")
    if res.out_path is not None:
        print(f"Output    : {res.out_path} ({_format_bytes(res.total_bytes)})")
    print(
        f"Mods      : {res.mod_count} included "
        f"({res.bundled_mod_count} bundled, {len(res.excluded_mod_ids)} excluded)"
    )
    if res.excluded_mod_ids:
        print(f"Excluded  : {', '.join(res.excluded_mod_ids)}")
    print(f"Configs   : {res.config_count}")
    if res.share_code:
        print("Share code:")
        print(res.share_code)
    for warning in res.warnings:
        print(f"Warning   : {warning}")


def _print_pack_inspection(insp: Any) -> None:
    print(f"Pack       : {insp.name} [{insp.mode}]")
    print(f"Source     : {insp.source_label} ({insp.source_kind})")
    if insp.author:
        print(f"Author     : {insp.author}")
    if insp.description:
        print(f"Description: {insp.description}")
    print(f"Game build : {insp.game_build or 'unspecified'} (branch: {insp.steam_branch or 'unspecified'})")
    if insp.scope_filter:
        print(f"Scope      : {insp.scope_filter}")
    if insp.overlay_order:
        print(f"Overlay ord: {', '.join(insp.overlay_order)}")
    if insp.chainload_dlls:
        print(f"Chainload  : {', '.join(insp.chainload_dlls)}")
    print(f"Configs    : {len(insp.configs)}")
    if insp.dll_mod_ids:
        print(f"DLL mods   : {', '.join(insp.dll_mod_ids)}")
    if insp.provider_mod_ids:
        print(f"Providers  : {', '.join(insp.provider_mod_ids)}")
    if insp.solo_only_ids:
        print(f"Solo/unsync: {', '.join(insp.solo_only_ids)}")
    print(f"Mods ({len(insp.mods)}):")
    for mi in insp.mods:
        entry = mi.entry
        dll_tag = " [DLL]" if (mi.contains_dll or entry.contains_dll) else ""
        ver_text = f"v{entry.version}" if entry.version else "v?"
        if mi.status == "version_mismatch" and mi.local_version:
            ver_text += f" (local v{mi.local_version})"
        print(
            f"  {entry.id}\t[{mi.status}]\t[{entry.kind}]\t[{entry.multiplayer_scope}]"
            f"{dll_tag}\t{entry.name}\t{ver_text}"
        )
        if mi.status == "missing" and entry.source_hint:
            print(f"    Source hint: {entry.source_hint}")
    for warning in insp.warnings:
        print(f"Warning    : {warning}")


def _print_pack_import_result(res: Any) -> None:
    imported_ids = [_mod_id_label(item) for item in res.imported_mods]
    configs_list = [str(item) for item in res.configs_written]
    print(f"Imported mod pack into profile '{res.profile_name}' [{res.mode}]")
    print(f"  Enabled mods   : {', '.join(res.enabled_ids) if res.enabled_ids else 'none'}")
    print(f"  Imported mods  : {', '.join(imported_ids) if imported_ids else 'none'}")
    print(f"  Exact matches  : {', '.join(res.exact_match_ids) if res.exact_match_ids else 'none'}")
    if res.skipped_existing_ids:
        print(f"  Skipped exist. : {', '.join(res.skipped_existing_ids)}")
    print(f"  Mismatches     : {', '.join(res.mismatched_ids) if res.mismatched_ids else 'none'}")
    print(f"  Missing mods   : {', '.join(res.missing_ids) if res.missing_ids else 'none'}")
    if res.overlay_order:
        print(f"  Overlay order  : {', '.join(res.overlay_order)}")
    if res.chainload_dlls:
        print(f"  Chainload DLLs : {', '.join(res.chainload_dlls)}")
    cfg_detail = f" ({', '.join(configs_list)})" if configs_list else ""
    print(f"  Configs written: {len(configs_list)}{cfg_detail}")
    for warning in res.warnings:
        print(f"  Warning        : {warning}")


def _handle_pack_export(
    args: argparse.Namespace,
    kit_dir: Path,
    data_dir: Path,
    *,
    force_mode: str | None = None,
    raw_code: bool = False,
) -> int:
    _require_packs()
    mods = discover_mods(kit_dir, data_dir)
    mode = force_mode or args.mode
    pack_name, enabled_ids, overlay_order, chainload_dlls, mods = _resolve_pack_export_inputs(
        args,
        mods,
        kit_dir,
        data_dir,
        allow_default_name=(force_mode == "code"),
    )
    game_dir = args.game.expanduser() if args.game else None
    profile_dir = args.profile_dir.expanduser() if args.profile_dir else None
    game_build, steam_branch = _detect_game_build_and_branch(
        game_dir, kit_dir, profile_dir=profile_dir, require_exe=False
    )

    common_kwargs = {
        "overlay_order": overlay_order,
        "chainload_dlls": chainload_dlls,
        "coop_only": args.coop_only,
        "include_configs": args.include_configs,
        "game_dir": game_dir,
        "profile_dir": profile_dir,
        "kit_dir": kit_dir,
        "data_dir": data_dir,
        "game_build": game_build,
        "steam_branch": steam_branch,
        "description": args.description,
        "author": args.author,
    }
    if mode == "zip":
        out_path = (
            args.out.expanduser()
            if args.out
            else Path.cwd() / default_pack_filename(pack_name, bundled=True)
        )
        res = export_pack_zip(
            out_path,
            pack_name,
            mods,
            enabled_ids,
            omit_media=not args.include_media,
            **common_kwargs,
        )
    elif mode == "preset":
        out_path = (
            args.out.expanduser()
            if args.out
            else Path.cwd() / default_pack_filename(pack_name, bundled=False)
        )
        res = export_preset_json(out_path, pack_name, mods, enabled_ids, **common_kwargs)
    elif mode == "code":
        res = export_share_code(pack_name, mods, enabled_ids, **common_kwargs)
        if getattr(args, "out", None):
            out_file = args.out.expanduser()
            out_file.parent.mkdir(parents=True, exist_ok=True)
            out_file.write_text(res.share_code + "\n", encoding="utf-8")
    else:
        raise ValueError(f"Unsupported pack export mode: {mode}")

    if raw_code:
        print(res.share_code)
    else:
        _print_pack_export_summary(res)
    return 0


def _handle_pack_inspect(args: argparse.Namespace, kit_dir: Path, data_dir: Path) -> int:
    _require_packs()
    src = _parse_pack_source(args.source)
    current_build, _ = _detect_game_build_and_branch(
        args.game,
        kit_dir,
        profile_dir=args.profile_dir,
        require_exe=True,
    )
    insp = inspect_pack(src, kit_dir, data_dir, current_game_build=current_build)
    if args.as_json:
        print(json.dumps(_pack_inspection_to_dict(insp), indent=2, default=str))
    else:
        _print_pack_inspection(insp)
    return 0


def _print_cli_trust_warnings(entries: Sequence[UntrustedDllEntry], action_label: str) -> None:
    """Print non-interactive third-party DLL trust warnings without ever blocking on stdin."""
    if not entries:
        return
    print(
        f"Warning   : {action_label} includes third-party native DLL(s). "
        "Native DLLs run with full access on your computer — only add or run them from trusted sources:"
    )
    for line in format_untrusted_dll_lines(entries):
        print(f"  {line}")


def _confirm_cli_import(
    entries: list[UntrustedDllEntry], override: bool, *, label: str, allow_override: bool,
) -> bool:
    _print_cli_trust_warnings(entries, label)
    if override and not allow_override:
        raise ValueError("Use --load-dll-anyway to approve importing this DLL for chainloading.")
    return True


def _print_save_switch(state: dict[str, Any]) -> None:
    result = state.get("save_switch")
    if not result:
        return
    if result.get("restored_snapshot"):
        print(f"Resumed save set {result['restored_snapshot']}.")
    elif result.get("save_set_status") == "parked":
        print("Previous progress is archived. The new loadout has its own save set.")
    else:
        print("The active saves were retained.")


def _handle_pack_import(args: argparse.Namespace, kit_dir: Path, data_dir: Path) -> int:
    _require_packs()
    if args.apply and not args.game:
        raise ValueError("--apply requires --game PATH.")
    providers = parse_provider_args(args.provider) if args.apply else {}
    src = _parse_pack_source(args.source)
    game_dir = args.game.expanduser() if args.game else None
    profile_dir = args.profile_dir.expanduser() if args.profile_dir else None
    selected_mod_ids = list(args.mod) if args.mod else None
    if isinstance(src, Path):
        _print_cli_trust_warnings(
            collect_untrusted_dll_entries(archive_paths=[src]),
            f"Pack import ({src.name})",
        )

    res = apply_pack_import(
        src,
        kit_dir,
        data_dir,
        profile_name=args.profile_name,
        overwrite_profile=args.overwrite_profile,
        include_client_only=not args.coop_only,
        overwrite_existing=args.overwrite_mods,
        import_configs=args.import_configs,
        selected_mod_ids=selected_mod_ids,
        game_dir=game_dir,
        profile_dir=profile_dir,
    )
    _print_pack_import_result(res)

    if args.apply:
        mods = discover_mods(kit_dir, data_dir)
        imported_profile = load_profiles(data_dir).get(res.profile_name)
        if imported_profile is None:
            raise ValueError(f"Imported profile is no longer available: {res.profile_name}")
        mods, expected_exe = resolve_profile_revisions(mods, imported_profile, data_dir, game_dir, LOADER_DIR)
        by_id = {m.id for m in mods}
        unavailable = [mid for mid in res.enabled_ids if mid not in by_id]
        if unavailable:
            raise ValueError(
                f"Cannot --apply profile '{res.profile_name}': missing mod(s) not installed locally: "
                f"{', '.join(unavailable)}"
            )
        chosen = select_mods(mods, list(res.enabled_ids))
        if args.ngx:
            providers["ngx"] = args.ngx
        if args.fsr:
            providers["fsr"] = args.fsr
        _print_cli_trust_warnings(
            collect_untrusted_dll_entries(
                game_dir=game_dir, enabled_mods=chosen, chainload_dlls=res.chainload_dlls,
                preserve_foreign_host=True, kit_dir=kit_dir, data_dir=data_dir, loader_dir=LOADER_DIR,
            ),
            "Apply",
        )
        state = deploy_to_steam(
            game_dir,
            chosen,
            kit_dir,
            data_dir,
            LOADER_DIR,
            provider_paths=providers,
            verify_depot=not args.skip_depot_verify,
            chainload_dlls=list(res.chainload_dlls),
            overlay_order=list(res.overlay_order) or None,
            profile_dir=profile_dir,
            expected_profile_exe_sha256=expected_exe,
        )
        print(
            f"Applied profile '{res.profile_name}' ({len(state['enabled_mods'])} mod(s) active) "
            f"to {game_dir.resolve()}"
        )
        for note in state.get("warnings", ()):
            print(f"Notice     : {note}")
    return 0


def _call_gui_runner(
    runner,
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    initial_paths: Sequence[Path] | None = None,
) -> int:
    paths = [Path(p).expanduser() for p in (initial_paths or ())]
    if paths:
        # Forward initial_paths only when the GUI runner declares it (or **kwargs)
        # so older 3-argument run(kit_dir, data_dir, loader_dir) signatures keep working.
        sig = inspect.signature(runner)
        accepts_initial = "initial_paths" in sig.parameters or any(
            param.kind == inspect.Parameter.VAR_KEYWORD for param in sig.parameters.values()
        )
        if accepts_initial:
            return runner(kit_dir, data_dir, loader_dir, initial_paths=paths)
    return runner(kit_dir, data_dir, loader_dir)


def run_gui(
    kit_dir: Path,
    data_dir: Path,
    backend: str,
    initial_paths: Sequence[Path] | None = None,
) -> int:
    if backend in ("auto", "qt"):
        try:
            from ui import run as run_qt

            return _call_gui_runner(run_qt, kit_dir, data_dir, LOADER_DIR, initial_paths=initial_paths)
        except ImportError:
            if backend == "qt":
                raise
    if backend in ("auto", "tk"):
        from ui_tk import run as run_tk

        return _call_gui_runner(run_tk, kit_dir, data_dir, LOADER_DIR, initial_paths=initial_paths)
    raise ValueError(f"Unsupported UI backend: {backend}")


def _add_common_pack_export_args(parser: argparse.ArgumentParser, *, require_name_note: bool) -> None:
    name_help = (
        "Pack name (required unless --profile is given, which defaults to the profile name)"
        if require_name_note
        else "Pack name (defaults to --profile name or 'Dirt Town Mod Pack')"
    )
    parser.add_argument("--name", help=name_help)
    parser.add_argument("--profile", help="Saved profile name to export (uses its mods, overlay order, and chainload DLLs)")
    parser.add_argument("--mod", action="append", default=[], help="Mod ID to include (repeatable)")
    parser.add_argument("--order", action="append", default=[], help="Overlay priority order mod ID (repeatable)")
    parser.add_argument("--chainload", action="append", default=[], help="Sibling DLL to chainload (repeatable)")
    parser.add_argument("--coop-only", action="store_true", help="Export only all_players mods plus transitive requires")
    parser.add_argument("--include-configs", action="store_true", help="Include privacy-scrubbed mod configs (opt-in)")
    parser.add_argument("--game", type=Path, help="Steam Dirt Town folder (optional; records build/branch and locates configs)")
    parser.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    parser.add_argument("--description", default="", help="Optional pack description")
    parser.add_argument("--author", default="", help="Optional pack author")


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, default=LOADER_DIR.parent, help="Loader root folder")
    parser.add_argument("--data", type=Path, default=default_data_dir(), help="Imported mods and settings folder")
    parser.add_argument("--ui", choices=("auto", "qt", "tk"), default="auto", help="GUI toolkit preference")
    parser.add_argument("--smoke-test", action="store_true", help="Verify runtime, manifest, and GUI startup then exit")
    parser.add_argument(
        "--open",
        action="extend",
        nargs="+",
        type=Path,
        default=[],
        metavar="PATH",
        help="Launch the GUI and queue mods, folders or packs for import (repeatable)",
    )
    sub = parser.add_subparsers(dest="command")

    sub.add_parser("discover", help="Find Dirt Town Steam installations")
    sub.add_parser("list", help="List available / imported mods across all supported kinds")

    p_imp = sub.add_parser("import", help="Import a mod archive, extracted folder, DLL, mod pack or preset")
    p_imp.add_argument("path", type=Path, help="Path to the mod, pack or preset")
    p_imp.add_argument("--load-dll-anyway", action="store_true",
                       help="Approve chainloading a loose DLL or unrecognized standalone DLL package")
    p_imp.add_argument("--profile-name", help="Profile name to save when importing a mod pack/preset")
    p_imp.add_argument("--overwrite-profile", action="store_true", help="Overwrite an existing saved profile when importing a pack")
    p_imp.add_argument("--coop-only", action="store_true", help="Exclude client-only mods when importing a pack")
    p_imp.add_argument("--overwrite", action="store_true", help="Overwrite existing local mods when importing a bundled pack")
    p_imp.add_argument("--import-configs", action="store_true", help="Apply included privacy-scrubbed configs when importing a pack")
    p_imp.add_argument("--game", type=Path, help="Steam Dirt Town folder (optional; used for pack build checks/configs)")
    p_imp.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (optional; used with --import-configs)")

    p_inbox = sub.add_parser("import-inbox", help="List the mod inbox or import one selected package")
    p_inbox.add_argument("entry", nargs="?", help="Exact filename or folder name in the mod inbox")
    p_inbox.add_argument("--create", action="store_true", help="Create the inbox before listing it")
    p_inbox.add_argument("--replace", action="store_true", help="Approve replacing a different package with the same ID")
    p_inbox.add_argument("--load-dll-anyway", action="store_true", help="Approve a loose or unclassified DLL for chainloading")

    p_carry = sub.add_parser("carry-archives", help="Copy bundled mod archives into the loader data directory")
    p_carry.add_argument("kit_folder", type=Path, help="Older loader kit folder containing archived-mods")

    p_check = sub.add_parser("check-package", help="Validate a mod package before publishing")
    p_check.add_argument("path", type=Path, help="Path to the mod archive, extracted folder or loose DLL")
    p_check.add_argument("--dependency", type=Path, action="append", default=[], metavar="PATH",
                         help="Supply a required mod package (repeatable)")
    p_check.add_argument("--build", choices=known_build_ids(), action="append", default=[],
                         help="Require compatibility with a known Steam build (repeatable)")
    p_check.add_argument("--json", action="store_true", help="Print the result as JSON")

    p_stat = sub.add_parser("status", help="Inspect Steam game runtime host and active mod status")
    p_stat.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_stat.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_stat.add_argument("--full-verify", action="store_true", help="Verify all stock depot files for the installed build")

    p_inventory = sub.add_parser("installed-mods", help="List installed mod files and the records for their owners")
    p_inventory.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_inventory.add_argument("--profile-dir", type=Path, help="Dirt Town profile to inspect")
    p_inventory.add_argument("--storage", action="store_true", help="Include local paths for mods, settings and saves")
    p_inventory.add_argument("--verify-dlls", action="store_true", help="Hash game mod DLLs and compare recorded hashes")
    p_inventory.add_argument("--json", action="store_true", help="Print the inventory as JSON")

    p_health = sub.add_parser("health", help="Show install health, Steam branch/build, and migration report")
    p_health.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_health.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_health.add_argument("--full-verify", action="store_true", help="Verify all stock depot files for the installed build")
    p_health.add_argument("--mod", action="append", default=[], help="Preview a selected mod's build compatibility (repeatable)")

    p_hooks = sub.add_parser(
        "native-hooks",
        help="Preview verified native hook overlaps",
        description="Inspect native hook overlaps for a game build. Without --profile or --mod, inspect the loader's default enabled mods.",
    )
    p_hooks.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    hook_selection = p_hooks.add_mutually_exclusive_group()
    hook_selection.add_argument("--profile", metavar="NAME", help="Inspect the selections in a named loader profile")
    hook_selection.add_argument("--mod", metavar="ID", action="append", default=[], help="Mod ID to inspect (repeatable)")
    p_hooks.add_argument("--from-build", metavar="ID", help="Compare audited host calls with a supported source build")
    p_hooks.add_argument("--json", action="store_true", help="Print the hook report as JSON")

    p_updates = sub.add_parser("updates", help="Preview a local bundle or mod update without installing it")
    p_updates.add_argument("source", type=Path, nargs="?", help="Bundle ZIP, mod ZIP, or folder (defaults to Downloads)")
    p_updates.add_argument("--game", type=Path, help="Optional Dirt Town folder for build compatibility")

    p_loadout = sub.add_parser("preview-loadout", help="Review the last applied loadout after a game update")
    p_loadout.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_loadout.add_argument("--profile-dir", type=Path, help="Dirt Town profile to inspect")
    p_loadout.add_argument("--json", action="store_true", help="Print the loadout preview as JSON")

    p_inst = sub.add_parser("apply", aliases=["install"], help="Deploy runtime host and selected mods to Steam")
    p_inst.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_inst.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    p_inst.add_argument("--mod", action="append", default=[], help="Mod ID to enable (repeatable for multiple mods)")
    p_inst.add_argument("--official-only", action="append", default=[], metavar="ID",
                        help="For a selected hybrid --mod ID, deploy only matching game-format content (repeatable)")
    p_inst.add_argument("--order", action="append", default=[], help="Overlay priority order mod ID (repeatable, later overrides earlier)")
    p_inst.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_inst.add_argument("--fsr", type=Path, help="Shortcut for --provider fsr=PATH (amd_fidelityfx_upscaler_dx12.dll)")
    p_inst.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")
    p_inst.add_argument("--chainload", action="append", default=[], help="Sibling DLL beside dirttown.exe to chainload via [chainload] (repeatable)")
    p_inst.add_argument(
        "--chainload-mods-dir",
        action="append",
        default=[],
        help="Opt-in per-DLL IAT mods/ isolation mapping DLL=REL_DIR (or DLL for dt_loader_mods/<slug>; repeatable)",
    )
    p_inst.add_argument("--no-preserve-foreign-host", action="store_true", help="Overwrite an existing third-party version.dll instead of preserving and chainloading it")
    p_inst.add_argument("--preserved-chainload", choices=("enable", "disable"),
                        help="Enable or disable loading the preserved version.dll while keeping its restore copy")
    p_inst.add_argument("--try-unknown-host", action="store_true", help="Try the runtime even without eligible mods on an unrecognized build. Pinned DLL restrictions still apply.")
    p_inst.add_argument("--no-survival", action="store_true", help="Fail instead of using update-safe survival mode on unrecognized builds")
    p_inst.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash")
    apply_saves = p_inst.add_mutually_exclusive_group()
    apply_saves.add_argument("--no-save-backup", action="store_true", help="Skip automatic save backup before deploying")
    apply_saves.add_argument("--switch-saves", action="store_true", help="Resume the matching save set after deployment")
    apply_mode = p_inst.add_mutually_exclusive_group()
    apply_mode.add_argument("--preview", action="store_true", help="Report build compatibility without deploying")
    apply_mode.add_argument("--compatible-only", action="store_true", help="Omit incompatible mods and their dependents from this Apply")
    p_inst.add_argument(
        "--without-recent", action="store_true",
        help="After a game update, use the recorded loadout without its recently added or incompatible mods",
    )

    p_recover = sub.add_parser(
        "recover-apply",
        help="Finish rolling back a failed Apply",
        description="Recover the selected game using its Apply journal in the loader data directory (--data).",
    )
    p_recover.add_argument("--game", type=Path, required=True, metavar="PATH", help="Dirt Town game folder to recover")
    p_recover.add_argument(
        "--profile-dir", type=Path, action="append", default=[], metavar="PATH",
        help="Dirt Town profile required for journaled writes outside the game folder (repeatable)",
    )

    p_foreign = sub.add_parser(
        "restore-foreign",
        help="Retry restoration of previously backed-up third-party DLLs",
        description="Restore recorded third-party DLL backups after Uninstall. Close Dirt Town first.",
    )
    p_foreign.add_argument("--game", type=Path, required=True, metavar="PATH", help="Steam Dirt Town folder")

    p_un = sub.add_parser("uninstall", aliases=["restore"], help="Remove runtime host and all managed mods (vanilla)")
    p_un.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_un.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory (<AppData>/Dirt Town/<account_id>)")
    uninstall_saves = p_un.add_mutually_exclusive_group()
    uninstall_saves.add_argument("--no-save-backup", action="store_true", help="Skip automatic save backup before uninstalling")
    uninstall_saves.add_argument("--switch-saves", action="store_true", help="Resume the latest tracked vanilla save set")
    uninstall_saves.add_argument(
        "--restore-vanilla-saves",
        action="store_true",
        help="Stash current modded saves and swap back to the pre-mod vanilla save baseline (game must be closed)",
    )

    p_saves = sub.add_parser("saves", help="Inspect Dirt Town saves, automatic backups, and refused-save recovery")
    saves_sub = p_saves.add_subparsers(dest="saves_action", required=True)

    p_sstat = saves_sub.add_parser("status", help="Show active saves, DIGSAVEG stamps, backups, and vanilla compatibility")
    p_sstat.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_sstat.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")

    p_sback = saves_sub.add_parser("backup", help="Create a pinned backup of saves, player progress, and vehicle sidecars")
    p_sback.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_sback.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_sback.add_argument("--reason", default="manual", help="Short label for the backup folder")

    p_srest = saves_sub.add_parser("restore", help="Restore a loader backup or a Dirt Town set-aside backup (Steam-Cloud-safe)")
    p_srest.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_srest.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    rest_grp = p_srest.add_mutually_exclusive_group(required=True)
    rest_grp.add_argument("--backup", help="Loader backup ID under dt_save_backups/ to restore")
    rest_grp.add_argument("--game-backup", help="Filename under profile backup/ (e.g. flower_hill-20261206-112645.save) to restore")
    sidecars = p_srest.add_mutually_exclusive_group()
    sidecars.add_argument("--with-vf-sidecars", action="store_true", help="Also restore Vehicle Framework primaries from loader backup")
    sidecars.add_argument("--with-vehicle-sidecars", action="store_true", help="Also restore vehicle sidecars and their recovery copies from loader backup")

    p_prof = sub.add_parser("profile", help="Manage named mod profiles")
    prof_sub = p_prof.add_subparsers(dest="profile_action", required=True)
    prof_sub.add_parser("list", help="List saved profiles")

    p_psave = prof_sub.add_parser("save", help="Save a named mod profile")
    p_psave.add_argument("name", help="Profile name")
    p_psave.add_argument("--mod", action="append", default=[], help="Mod ID to include (repeatable)")
    p_psave.add_argument("--order", action="append", default=[], help="Overlay mod ID in priority order (repeatable)")
    p_psave.add_argument("--chainload", action="append", default=[], help="Sibling DLL to chainload (repeatable)")
    p_psave.add_argument(
        "--chainload-mods-dir",
        action="append",
        default=[],
        help="Opt-in per-DLL IAT mods/ isolation mapping DLL=REL_DIR (or DLL for dt_loader_mods/<slug>; repeatable)",
    )

    p_pload = prof_sub.add_parser("load", help="Inspect or apply a saved mod profile")
    p_pload.add_argument("name", help="Profile name")
    p_pload.add_argument("--game", type=Path, help="Steam Dirt Town folder (when provided, deploys the profile)")
    p_pload.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_pload.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll)")
    p_pload.add_argument("--fsr", type=Path, help="Shortcut for --provider fsr=PATH (amd_fidelityfx_upscaler_dx12.dll)")
    p_pload.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH")
    p_pload.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash")
    p_pload.add_argument("--switch-saves", action="store_true", help="Resume the matching save set with --game")

    p_rev = prof_sub.add_parser("revisions", help="List retained revisions and archived sources for a mod")
    p_rev.add_argument("mod", help="Mod ID")

    p_retain = prof_sub.add_parser("retain", help="Retain the active or archived package as an exact revision")
    p_retain.add_argument("mod", help="Mod ID")
    p_retain.add_argument("--archive", type=Path, help="Exact archived package path shown by profile revisions")

    p_pin = prof_sub.add_parser("pin", help="Select a retained revision in a saved profile")
    p_pin.add_argument("name", help="Profile name")
    p_pin.add_argument("mod", help="Mod ID")
    p_pin.add_argument("sha256", help="Exact digest shown by profile revisions")
    p_pin.add_argument("--build", help="Use this revision on the specified verified Steam build")

    p_unpin = prof_sub.add_parser("unpin", help="Clear a saved revision selection")
    p_unpin.add_argument("name", help="Profile name")
    p_unpin.add_argument("mod", help="Mod ID")
    p_unpin.add_argument("--build", help="Clear only the revision for this Steam build")

    p_pdel = prof_sub.add_parser("delete", help="Delete a saved mod profile")
    p_pdel.add_argument("name", help="Profile name")

    p_pack = sub.add_parser("pack", help="Export, inspect, and import shareable mod packs, presets, and share codes")
    pack_sub = p_pack.add_subparsers(dest="pack_action", required=True)

    p_pexp = pack_sub.add_parser("export", help="Export mods or a saved profile as a pack ZIP, preset JSON, or share code")
    _add_common_pack_export_args(p_pexp, require_name_note=True)
    p_pexp.add_argument("--mode", choices=("zip", "preset", "code"), default="zip", help="Export format (default: zip)")
    p_pexp.add_argument("--out", type=Path, help="Output file path for zip/preset (defaults to current folder)")
    p_pexp.add_argument("--include-media", action="store_true", help="Include mod media/ assets in zip packs (omitted by default)")

    p_pinsp = pack_sub.add_parser("inspect", help="Inspect a mod pack ZIP, preset JSON, or DTPACK1 share code")
    p_pinsp.add_argument("source", type=str, help="Path to a .dtpack.zip / .dtpreset.json file, or a DTPACK1:... share code")
    p_pinsp.add_argument("--game", type=Path, help="Steam Dirt Town folder (optional; checks game build compatibility)")
    p_pinsp.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_pinsp.add_argument("--json", action="store_true", dest="as_json", help="Print machine-readable JSON inspection summary")

    p_pimp = pack_sub.add_parser("import", help="Import a mod pack ZIP, preset JSON, or DTPACK1 share code into a profile")
    p_pimp.add_argument("source", type=str, help="Path to a .dtpack.zip / .dtpreset.json file, or a DTPACK1:... share code")
    p_pimp.add_argument("--profile-name", help="Name for the saved profile (defaults to pack name)")
    p_pimp.add_argument("--overwrite-profile", action="store_true", help="Overwrite an existing saved profile with the same name")
    p_pimp.add_argument("--coop-only", action="store_true", help="Exclude client-only mods from the imported profile")
    p_pimp.add_argument("--overwrite-mods", action="store_true", help="Overwrite existing local mods with bundled pack copies")
    p_pimp.add_argument("--import-configs", action="store_true", help="Also write included privacy-scrubbed mod configs")
    p_pimp.add_argument("--mod", action="append", default=[], help="Subset filter: import only specified mod ID(s) (repeatable)")
    p_pimp.add_argument("--game", type=Path, help="Steam Dirt Town folder (required with --apply; optional with --import-configs)")
    p_pimp.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_pimp.add_argument("--apply", action="store_true", help="Immediately deploy the imported profile to --game after import")
    p_pimp.add_argument("--ngx", type=Path, help="Shortcut for --provider ngx=PATH (nvngx_dlss.dll) with --apply")
    p_pimp.add_argument("--fsr", type=Path, help="Shortcut for --provider fsr=PATH (amd_fidelityfx_upscaler_dx12.dll) with --apply")
    p_pimp.add_argument("--provider", action="append", help="Provider DLL mapping id=PATH with --apply")
    p_pimp.add_argument("--skip-depot-verify", action="store_true", help="Check only dirttown.exe hash with --apply")

    p_pcode = pack_sub.add_parser("code", help="Generate a DTPACK1 share code (shortcut for 'pack export --mode code')")
    _add_common_pack_export_args(p_pcode, require_name_note=False)
    p_pcode.add_argument("--raw", action="store_true", help="Print ONLY the DTPACK1:... share code to stdout")

    p_ord = sub.add_parser("order", help="View or set overlay load order and check for TOML/file collisions")
    p_ord.add_argument("mod_ids", nargs="*", help="Overlay mod IDs in ascending priority order (later overrides earlier)")
    p_ord.add_argument("--profile", help="Inspect or update overlay_order inside a named profile")
    p_ord.add_argument("--game", type=Path, help="Resolve build-specific revisions against this Dirt Town folder")
    p_ord.add_argument("--json", action="store_true", help="Report all conflicts and setting-key winners as JSON")

    p_diag = sub.add_parser(
        "export-diagnostics",
        aliases=["diagnostics"],
        help="Export a 100%% offline, privacy-scrubbed diagnostic support ZIP",
    )
    p_diag.add_argument("--game", type=Path, required=True, help="Steam Dirt Town folder")
    p_diag.add_argument("--profile-dir", type=Path, help="Override Dirt Town user profile directory")
    p_diag.add_argument("--out", type=Path, help="Output ZIP file path (defaults to current folder)")

    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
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
            src_path = args.path.expanduser()
            label = f"Import ({src_path.name})"
            if _PACKS_AVAILABLE and src_path.is_file() and is_pack_file(src_path):
                _print_cli_trust_warnings(collect_untrusted_dll_entries(archive_paths=[src_path]), label)
                current_build, _ = _detect_game_build_and_branch(
                    args.game,
                    kit_dir,
                    profile_dir=args.profile_dir,
                    require_exe=False,
                )
                insp = inspect_pack(src_path, kit_dir, data_dir, current_game_build=current_build)
                _print_pack_inspection(insp)
                res = apply_pack_import(
                    src_path,
                    kit_dir,
                    data_dir,
                    profile_name=args.profile_name,
                    overwrite_profile=args.overwrite_profile,
                    include_client_only=not args.coop_only,
                    overwrite_existing=args.overwrite,
                    import_configs=args.import_configs,
                    game_dir=args.game.expanduser() if args.game else None,
                    profile_dir=args.profile_dir.expanduser() if args.profile_dir else None,
                )
                _print_pack_import_result(res)
            else:
                def confirm_import(entries: list[UntrustedDllEntry], override: bool) -> bool:
                    return _confirm_cli_import(entries, override, label=label, allow_override=args.load_dll_anyway)

                pkg = import_mod_source(src_path, data_dir, confirm_dlls=confirm_import)
                kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
                print(f"Imported {pkg.name} v{pkg.version} ({pkg.id}) [{kind_lbl}] [{pkg.multiplayer.short_label}] into {pkg.root_dir}")
                print(f"  Co-op   : {pkg.multiplayer.label} — {pkg.multiplayer.effective_note}")
                if pkg.summary:
                    print(f"  Summary : {pkg.summary}")
                if pkg.requires:
                    print(f"  Requires: {', '.join(pkg.requires)}")
        elif args.command == "import-inbox":
            if args.entry is None:
                if args.replace or args.load_dll_anyway:
                    raise ValueError("Select an inbox entry before passing import options.")
                sources = list_inbox_entries(data_dir, create=args.create)
                _print_console_report(f"Mod inbox at {mod_inbox_path(data_dir)}")
                for source in sources:
                    _print_console_report(f"  {source.name}")
                if not sources:
                    print("No mod packages in the inbox.")
            else:
                if args.create:
                    raise ValueError("Use --create when listing the inbox.")

                def confirm_inbox(entries: list[UntrustedDllEntry], override: bool) -> bool:
                    return _confirm_cli_import(
                        entries, override, label=f"Import ({args.entry})", allow_override=args.load_dll_anyway,
                    )

                try:
                    result = import_inbox_entry(
                        kit_dir, data_dir, args.entry, confirm_dlls=confirm_inbox, replace_existing=args.replace,
                    )
                except InboxReplacementRequired as error:
                    raise ValueError(f"{error} Use --replace to approve the replacement.") from error
                package = result.package
                label = f"{package.name} v{package.version} ({package.id})"
                if result.status == "unchanged":
                    _print_console_report(f"{label} is already in the library.")
                elif result.status == "archived":
                    _print_console_report(f"{label} is already in Archived Mods.")
                else:
                    _print_console_report(f"Imported {label} into {package.root_dir}.")
        elif args.command == "carry-archives":
            result = copy_archives_from_kit(args.kit_folder, data_dir)
            if result.copied or result.already_present:
                print(f"Archived Mods: {result.copied} copied, {result.already_present} already present.")
            else:
                print("No archived mods found in that kit.")
        elif args.command == "check-package":
            report = check_package(args.path, args.dependency, args.build, LOADER_DIR)
            if args.json:
                print(json.dumps({"valid": report.valid, **asdict(report)}, indent=2))
            else:
                if report.mod_id:
                    print(f"{report.name} v{report.version} ({report.mod_id})")
                if report.requires:
                    floors = dict(report.requires_versions)
                    requirements = [f"{dep} >= {floors[dep]}" if dep in floors else dep for dep in report.requires]
                    print(f"Requires {', '.join(requirements)}.")
                for service, version in report.provides_services:
                    print(f"Advertises native service {service} v{version}.")
                for provider, service, minimum in report.requires_services:
                    print(f"Requires native service {service} v{minimum} or later from {provider}.")
                _print_cli_trust_warnings(report.untrusted_dlls, "Package check")
                for provider in report.providers:
                    print(f"External provider • {provider}")
                for build in report.builds:
                    for row in build.compatibility:
                        print(f"{build.label} · {row.mod_id} · {row.status}. {row.detail}")
                    for gap in build.missing_shader_patches:
                        print(f"  {gap}")
                for error in report.errors:
                    print(f"Error • {error}", file=sys.stderr)
                print("Package check passed." if report.valid else "Package check failed.")
            return 0 if report.valid else 1
        elif args.command == "installed-mods":
            storage_roots = (kit_dir, data_dir) if args.storage else None
            inventory = inspect_install_inventory(
                args.game, args.profile_dir, LOADER_DIR, storage_roots=storage_roots, verify_dlls=args.verify_dlls,
            )
            if args.json:
                payload = asdict(inventory)
                if not args.storage:
                    del payload["storage"]
                if not args.verify_dlls:
                    del payload["dlls"]
                print(json.dumps(payload, indent=2))
            else:
                for warning in inventory.warnings:
                    print(warning, file=sys.stderr)
                for folder in inventory.recorded_folders:
                    print(f"{ascii(f'{folder.location}/{folder.path}')}\tDeployment folder record")
                for item in inventory.workshop_items:
                    print(f"Workshop {item.item_id}\t{item.status.replace('_', ' ')}")
                for installed in inventory.files:
                    owner = installed.owner.replace("_", " ")
                    status = installed.status.replace("_", " ")
                    print(f"{ascii(f'{installed.location}/{installed.path}')}\t{owner} · {status}")
                if not (inventory.recorded_folders or inventory.workshop_items or inventory.files):
                    print("No local mod files or deployment records found.")
                if args.storage:
                    print("\nLocal storage paths")
                    for entry in inventory.storage:
                        role = entry.role.replace("_", " ")
                        print(f"{entry.location} · {role}\t{ascii(entry.path)}\t{entry.status}")
                if args.verify_dlls:
                    print("\nGame DLL verification")
                    for dll in inventory.dlls:
                        status = dll.status.replace("_", " ")
                        print(
                            f"{ascii(f'{dll.location}/{dll.path}')}\t{status}"
                            f"\tactual={dll.actual_sha256 or '-'}\texpected={dll.expected_sha256 or '-'}"
                        )
                    if not inventory.dlls:
                        print("No game mod DLLs found in the inventory.")
        elif args.command == "status":
            st = inspect_game(
                args.game, kit_dir, LOADER_DIR,
                check_all_files=args.full_verify,
                profile_dir=args.profile_dir,
                data_dir=data_dir,
            )
            print(f"Game folder : {st.game_dir}")
            exe_lbl = format_build_label(st.build_id, st.steam_branch)
            print(f"dirttown.exe: {'stock (' + exe_lbl + ')' if st.exe_is_stock else 'modified/other build'} ({st.exe_sha256[:16]}...)")
            if st.steam_branch or st.steam_manifest_build:
                print(
                    f"Steam branch: {st.steam_branch or 'unknown'} "
                    f"(manifest build {st.steam_manifest_build or 'unknown'} — {format_build_label(st.steam_manifest_build, st.steam_branch)})"
                )
            if st.profile_dir is not None:
                print(f"Profile dir : {st.profile_dir}")
            host_txt = (
                "installed (current)" if st.host_up_to_date
                else ("installed (update available)" if st.host_installed
                      else (f"third-party version.dll present ({st.foreign_host_kind or 'unknown'}, auto-chainloads on apply)" if st.foreign_host_dll
                            else "not installed"))
            )
            print(f"Runtime host: {host_txt}")
            print(f"Recorded mods: {', '.join(st.active_mods) if st.active_mods else 'none'}")
            print(f"Native manifests: {', '.join(st.native_mods_on_disk) if st.native_mods_on_disk else 'none found'}")
            print("Runtime activation: unverified (status reports files and recorded choices)")
            if st.active_non_native:
                print(f"Non-native  : {', '.join(st.active_non_native)}")
            if st.chainload_dlls:
                print(f"Chainload   : {', '.join(st.chainload_dlls)}")
            if st.chainload_mods_dirs:
                print(f"IAT mods/   : {', '.join(f'{d} -> {r}' for d, r in st.chainload_mods_dirs)}")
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
                data_dir=data_dir,
            )
            print(f"Game folder : {st.game_dir}")
            print(
                f"Steam branch: {st.steam_branch or 'unknown'} "
                f"(manifest build {st.steam_manifest_build or 'unknown'} — {format_build_label(st.steam_manifest_build, st.steam_branch)})"
            )
            exe_lbl = format_build_label(st.build_id, st.steam_branch)
            print(f"dirttown.exe: {'stock (' + exe_lbl + ')' if st.exe_is_stock else 'unrecognized/modified'} ({st.exe_sha256[:16]}...)")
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
            if args.mod:
                chosen = select_mods(discover_mods(kit_dir, data_dir), args.mod)
                detected_build = st.build_id if st.exe_is_stock else None
                report = mod_build_compatibility(chosen, st.exe_sha256, detected_build, st.steam_branch,
                                                 steam_build=st.steam_manifest_build, game_dir=args.game)
                print(format_mod_build_compatibility(exe_lbl if st.exe_is_stock else "Unrecognized executable", report))
        elif args.command == "native-hooks":
            from native_hooks import format_native_hooks, inspect_native_hooks

            mods = discover_mods(kit_dir, data_dir)
            explicit_chainloads = False
            if args.profile is not None:
                profile = load_profiles(data_dir).get(args.profile)
                if profile is None:
                    raise ValueError(f"Profile not found: {args.profile}")
                mods, _ = resolve_profile_revisions(mods, profile, data_dir, args.game, LOADER_DIR)
                enabled_ids, migration = migrate_tow_profile_selection(mods, profile["enabled_ids"])
                if migration:
                    print(migration, file=sys.stderr)
                chosen = select_mods(mods, enabled_ids)
                explicit_chainloads = bool(profile["chainload_dlls"])
            else:
                chosen = select_mods(mods, args.mod) if args.mod else _default_enabled_mods(mods, kit_dir)
            report = inspect_native_hooks(
                args.game, chosen, kit_dir, LOADER_DIR, explicit_chainloads=explicit_chainloads,
                **({"from_build": args.from_build} if args.from_build else {}),
            )
            if args.json:
                print(json.dumps(_serialize_json_item(report), indent=2))
            else:
                _print_console_report(format_native_hooks(report))
        elif args.command == "updates":
            from updates import default_downloads_dir, preview_updates

            report = preview_updates(args.source or default_downloads_dir(), kit_dir, data_dir, LOADER_DIR, args.game)
            _print_console_report(report)
        elif args.command == "preview-loadout":
            from core import format_loadout_recovery, inspect_loadout_recovery

            mods = discover_mods(kit_dir, data_dir)
            plan = inspect_loadout_recovery(args.game, mods, LOADER_DIR, data_dir=data_dir, profile_dir=args.profile_dir)
            if args.json:
                print(json.dumps({**_serialize_json_item(plan), "can_stage": plan.can_stage}, indent=2))
            else:
                _print_console_report(format_loadout_recovery(plan))
        elif args.command in ("apply", "install"):
            if args.preview and args.switch_saves:
                raise ValueError("Use --preview or --switch-saves.")
            if args.try_unknown_host and (args.no_survival or args.without_recent or args.switch_saves):
                raise ValueError("Use --try-unknown-host only with survival mode and without recovery or save switching.")
            if args.without_recent and (args.mod or args.official_only or args.order or args.chainload or args.chainload_mods_dir):
                raise ValueError("--without-recent uses the recorded selections. Omit --mod, --official-only, --order, --chainload, and --chainload-mods-dir.")
            mods = discover_mods(kit_dir, data_dir)
            profile_dir = args.profile_dir
            chainload_dlls = args.chainload
            chainload_mods_dirs = args.chainload_mods_dir or None
            omitted: set[str] = set()
            expected_exe = None
            if args.without_recent:
                from core import format_loadout_recovery, inspect_loadout_recovery

                plan = inspect_loadout_recovery(args.game, mods, LOADER_DIR, data_dir=data_dir, profile_dir=profile_dir)
                if args.preview:
                    _print_console_report(format_loadout_recovery(plan))
                    return 0
                if not plan.can_stage:
                    detail = " ".join(plan.blockers) or "No suitable recovery loadout was recorded for this game update."
                    raise ValueError(f"Cannot apply without recent mods. {detail}")
                _print_console_report(format_loadout_recovery(plan))
                expected_exe = plan.current_exe_sha256
                if plan.revision_pins:
                    recovery_profile = {"enabled_ids": plan.safe_ids, "revision_pins": {
                        mod_id: {"default": digest} for mod_id, digest in plan.revision_pins
                    }}
                    mods, revision_exe = resolve_profile_revisions(mods, recovery_profile, data_dir, args.game, LOADER_DIR)
                    if revision_exe != expected_exe:
                        raise ValueError("Dirt Town changed since the last loadout review. Review the loadout again.")
                chosen = select_mods(mods, list(plan.safe_ids))
                omitted = set(plan.omitted_ids)
                eff_order = list(plan.overlay_order)
                chainload_dlls = plan.chainload_dlls
                chainload_mods_dirs = dict(plan.chainload_mods_dirs)
                profile_dir = plan.profile_dir
            else:
                chosen = select_mods(mods, args.mod) if args.mod else _default_enabled_mods(mods, kit_dir)
                if args.preview or args.compatible_only:
                    label, report = inspect_mod_build_compatibility(args.game, chosen, LOADER_DIR)
                    print(format_mod_build_compatibility(label, report))
                    for key in args.official_only:
                        if not any(row.mod_id == key and row.status == "Official payload" for row in report):
                            raise ValueError(f"No matching independent official payload for {key}.")
                        print(f"{key}: only matching official content will be applied.")
                    if args.preview:
                        return 0
                    chosen, omitted = compatible_mod_subset(chosen, report, has_chainloads=bool(chainload_dlls) or args.try_unknown_host)
                eff_order = args.order if args.order else (load_overlay_order(data_dir) or None)
            providers = parse_provider_args(args.provider)
            if args.ngx:
                providers["ngx"] = args.ngx
            if args.fsr:
                providers["fsr"] = args.fsr
            _print_cli_trust_warnings(
                collect_untrusted_dll_entries(
                    game_dir=args.game,
                    enabled_mods=chosen,
                    chainload_dlls=chainload_dlls,
                    preserve_foreign_host=not args.no_preserve_foreign_host,
                    kit_dir=kit_dir,
                    data_dir=data_dir,
                    loader_dir=LOADER_DIR,
                    omitted_mod_ids=omitted,
                ),
                "Apply",
            )
            state = deploy_to_steam(
                args.game, chosen, kit_dir, data_dir, LOADER_DIR,
                provider_paths=providers, verify_depot=not args.skip_depot_verify,
                chainload_dlls=chainload_dlls,
                chainload_mods_dirs=chainload_mods_dirs,
                preserve_foreign_host=not args.no_preserve_foreign_host,
                overlay_order=eff_order,
                profile_dir=profile_dir,
                allow_unknown_build_survival=not args.no_survival,
                **({"try_unknown_host": True} if args.try_unknown_host else {}),
                backup_saves=not args.no_save_backup,
                omitted_mod_ids=omitted,
                switch_saves=args.switch_saves,
                **({"official_only": args.official_only} if args.official_only else {}),
                expected_profile_exe_sha256=expected_exe,
                **({"load_preserved_chainload": args.preserved_chainload == "enable"} if args.preserved_chainload else {}),
            )
            host_label = "version.dll host + " if state.get("host_dll") else ""
            print(f"Deployed {host_label}{len(state['enabled_mods'])} mod(s) into {args.game.expanduser().resolve()}")
            print(f"Active mods: {', '.join(state['enabled_mods']) or '(host only)'}")
            if state.get("save_backup_id"):
                print(f"Save backup: {state['save_backup_id']} (saves untouched)")
            if state.get("stashed_modded_backup_id"):
                print(f"Modded save: {state['stashed_modded_backup_id']} available via 'saves restore --backup ...'")
            _print_save_switch(state)
            if state.get("skipped_mods"):
                print(f"Skipped    : {', '.join(state['skipped_mods'])}")
            if state.get("chainload_dlls"):
                print(f"Chainload  : {', '.join(state['chainload_dlls'])}")
            if state.get("chainload_mods_dirs"):
                iso_str = ", ".join(f"{d} -> {r}" for d, r in sorted(state["chainload_mods_dirs"].items()))
                print(f"IAT mods/  : {iso_str}")
            for note in state.get("warnings", ()):
                print(f"Notice     : {note}")
            if sys.platform.startswith("linux") and state.get("host_dll"):
                if state.get("proton_override"):
                    print("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    print(state.get("proton_notice", steam.PROTON_MISSING))
        elif args.command == "recover-apply":
            from core import recover_failed_apply

            recovered = recover_failed_apply(args.game, data_dir, profile_dirs=args.profile_dir)
            noun = "path" if recovered == 1 else "paths"
            print(f"Recovered {recovered} {noun} from the failed Apply journal.")
        elif args.command == "restore-foreign":
            from core import restore_foreign_dlls

            try:
                result = restore_foreign_dlls(args.game, data_dir)
            except RuntimeError as error:
                raise ValueError(str(error)) from error
            if result["restored"]:
                print(f"Restored third-party DLLs: {', '.join(result['restored'])}.")
            for message in result["messages"]:
                _print_console_report(message)
            if result["pending"]:
                print(f"Foreign DLL restore still pending: {', '.join(result['pending'])}.", file=sys.stderr)
                return 1
            if not result["restored"] and not result["messages"]:
                print("No foreign DLL restore is pending.")
        elif args.command in ("uninstall", "restore"):
            res = uninstall_from_steam(
                args.game,
                data_dir,
                profile_dir=args.profile_dir,
                backup_saves=not args.no_save_backup,
                restore_vanilla_saves=args.restore_vanilla_saves,
                switch_saves=args.switch_saves,
            )
            if res.get("restored_foreign_host"):
                print(f"Removed our runtime host and managed mods from {args.game.expanduser().resolve()} and restored previous third-party version.dll.")
            else:
                print(f"Removed runtime host and managed mods from {args.game.expanduser().resolve()} (dirttown.exe untouched).")
            for warning in res.get("warnings", ()):
                print(warning)
            if res.get("restored_vanilla_saves"):
                print(
                    f"Restored pre-mod vanilla saves ({res.get('restored_vanilla_backup_id')}); "
                    f"modded saves stashed as {res.get('save_backup_id')}."
                )
            elif res.get("save_backup_id"):
                print(f"Saves untouched (safety backup saved as {res['save_backup_id']}).")
            _print_save_switch(res)
            if res.get("preserved_site_edits"):
                print(f"Backed up {len(res['preserved_site_edits'])} player-modified map file(s) before map removal.")
            for name in res.get("preserved_winmm_companions", ()):
                print(f"Preserved WinMM companion {name} because its ownership could not be verified.")
            for name in res.get("preserved_proxy_version_aliases", ()):
                print(f"Preserved version proxy alias {name!r} because its ownership could not be verified.")
            for name in res.get("preserved_chainload_companions", ()):
                print(f"Preserved chainload companion {name!r} because its ownership could not be verified.")
            if res.get("vf_sidecar_count"):
                print(f"Preserved {res['vf_sidecar_count']} Vehicle Framework .vfsave sidecar(s) for future mod reinstalls.")
        elif args.command == "saves":
            if args.saves_action == "status":
                st = inspect_game(args.game, kit_dir, LOADER_DIR, check_all_files=False, profile_dir=args.profile_dir)
                prof = st.profile_dir
                if prof is None:
                    raise ValueError(
                        "Dirt Town profile folder not found. Launch Dirt Town once to create it, or pass --profile-dir."
                    )
            else:
                game = args.game.expanduser().resolve()
                exe = game / "dirttown.exe"
                if not exe.is_file() or exe.is_symlink():
                    raise ValueError(f"dirttown.exe not found in {game}")
                try:
                    prof = resolve_save_operation_profile(game, args.profile_dir)
                except ValueError as error:
                    if args.profile_dir is not None:
                        raise
                    raise ValueError("Could not select a single Dirt Town profile. Pass --profile-dir PATH.") from error

            if args.saves_action == "status":
                ov = inspect_save_overview(prof, include_map_edit_backups=True)
                plan = inspect_uninstall_plan(args.game, profile_dir=prof)
                print(f"Profile dir     : {prof}")
                print(f"Active saves    : {len(ov.active_saves)}")
                for info in ov.active_saves:
                    stamp_txt = f"stamp={info.site_stamp_hex}" if info.site_stamp_hex else "non-DIGSAVEG"
                    site_txt = info.site_id or (info.site_path or "?")
                    print(f"  {info.filename}\t{site_txt}\t{stamp_txt}\t{format_bytes(info.size_bytes)}")
                print(f"VF sidecars     : {len(ov.vf_sidecars)}")
                print(f"Loader backups  : {len(ov.loader_backups)} (vanilla baseline: {ov.vanilla_baseline_id or 'none yet'})")
                for rec in ov.loader_backups[:10]:
                    pin_txt = " [pinned]" if rec.pinned else ""
                    print(
                        f"  {rec.backup_id}\t{rec.kind}{pin_txt}\t{rec.save_count} save(s)\t"
                        f"{rec.vehicle_sidecar_count} vehicle sidecar file(s)\t{format_bytes(rec.total_bytes)}"
                    )
                print(f"Edited map backups: {len(ov.map_edit_backups)}")
                map_backup_status = {
                    "verified": "verified", "legacy": "legacy, unverified", "invalid": "verification failed",
                }
                for rec in ov.map_edit_backups[:10]:
                    site = f"{rec.site_name}\t" if rec.site_name is not None else ""
                    print(f"  {rec.path}\t{site}{map_backup_status[rec.status]}\t{rec.file_count} file(s)")
                print(f"Game backups    : {len(ov.game_backups)} (in profile backup/)")
                for gb in ov.game_backups[:10]:
                    header_status = "" if gb.header.is_valid_digsaveg else "\tUnreadable save header"
                    print(f"  {gb.filename}\t-> {gb.target_save_name}\t{gb.timestamp_display}\t"
                          f"{format_bytes(gb.size_bytes)}{header_status}")
                if ov.refused_saves:
                    print(f"Refused saves   : {len(ov.refused_saves)} detected in latest Dirt Town run log!")
                    for rf in ov.refused_saves:
                        print(f"  {rf.raw_line}")
                print(f"Vanilla status  : {plan.summary}")
            elif args.saves_action == "backup":
                rec = create_save_backup(prof, reason=args.reason, kind="manual", pinned=True, dedupe=False)
                if rec is None:
                    print("No saves, player files, or vehicle sidecars found to back up.")
                else:
                    print(
                        f"Created manual save backup {rec.backup_id} "
                        f"({rec.save_count} save(s), {rec.player_file_count} player file(s), "
                        f"{rec.vehicle_sidecar_count} vehicle sidecar file(s), {format_bytes(rec.total_bytes)})."
                    )
            elif args.saves_action == "restore":
                if args.game_backup and (args.with_vehicle_sidecars or args.with_vf_sidecars):
                    raise ValueError("--with-vehicle-sidecars and --with-vf-sidecars require --backup.")
                if args.backup:
                    res = restore_loader_backup(
                        prof,
                        args.backup,
                        restore_player_files=True,
                        restore_vf_sidecars=args.with_vf_sidecars,
                        restore_vehicle_sidecars=args.with_vehicle_sidecars,
                    )
                    if res["restored_vehicle_sidecars"]:
                        print(f"Restored {len(res['restored_vehicle_sidecars'])} vehicle sidecar file(s).")
                    if res.get("restored_mod_settings"):
                        print(f"Restored {len(res['restored_mod_settings'])} mod control settings file(s).")
                    timestamp_note = " (mtime updated for Steam Cloud)" if res["restored_saves"] else ""
                    print(
                        f"Restored {len(res['restored_saves'])} save(s) and "
                        f"{len(res['restored_player_files'])} player file(s) from {res['backup_id']}{timestamp_note}."
                    )
                    if res.get("pre_restore_backup_id"):
                        print(f"Previous saves backed up as {res['pre_restore_backup_id']}.")
                else:
                    res = restore_game_backup(prof, args.game_backup)
                    print(
                        f"Restored {res['source_backup']} -> saves/{res['restored_save']} "
                        f"({format_bytes(res['bytes'])}, mtime updated for Steam Cloud)."
                    )
                    if res.get("pre_restore_backup_id"):
                        print(f"Previous saves backed up as {res['pre_restore_backup_id']}.")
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
                    chainload_mods_dirs=args.chainload_mods_dir or None,
                )
                print(f"Saved profile '{args.name}' ({len(rec['enabled_ids'])} mod(s)).")
            elif args.profile_action == "load":
                profiles = load_profiles(data_dir)
                if args.name not in profiles:
                    raise ValueError(f"Profile not found: {args.name}")
                rec = profiles[args.name]
                if args.game:
                    mods = discover_mods(kit_dir, data_dir)
                    mods, expected_exe = resolve_profile_revisions(mods, rec, data_dir, args.game, LOADER_DIR)
                    enabled_ids, migration = migrate_tow_profile_selection(mods, rec["enabled_ids"])
                    if migration:
                        print(migration, file=sys.stderr)
                    chosen = select_mods(mods, enabled_ids)
                    providers = parse_provider_args(args.provider)
                    if args.ngx:
                        providers["ngx"] = args.ngx
                    if args.fsr:
                        providers["fsr"] = args.fsr
                    _print_cli_trust_warnings(
                        collect_untrusted_dll_entries(
                            game_dir=args.game,
                            enabled_mods=chosen,
                            chainload_dlls=rec["chainload_dlls"],
                            preserve_foreign_host=True,
                            kit_dir=kit_dir,
                            data_dir=data_dir,
                            loader_dir=LOADER_DIR,
                        ),
                        f"Profile load ({args.name})",
                    )
                    state = deploy_to_steam(
                        args.game, chosen, kit_dir, data_dir, LOADER_DIR,
                        provider_paths=providers,
                        verify_depot=not args.skip_depot_verify,
                        chainload_dlls=rec["chainload_dlls"],
                        chainload_mods_dirs=rec.get("chainload_mods_dirs") or None,
                        overlay_order=rec["overlay_order"] or None,
                        profile_dir=args.profile_dir,
                        switch_saves=args.switch_saves,
                        expected_profile_exe_sha256=expected_exe,
                    )
                    print(f"Loaded and applied profile '{args.name}' ({len(state['enabled_mods'])} mod(s) active).")
                    _print_save_switch(state)
                else:
                    if args.switch_saves:
                        raise ValueError("Profile load requires --game when switching save sets.")
                    print(f"Profile     : {args.name}")
                    print(f"Enabled mods: {', '.join(rec['enabled_ids']) or 'none'}")
                    print(f"Overlay ord : {', '.join(rec['overlay_order']) or '(default)'}")
                    print(f"Chainload   : {', '.join(rec['chainload_dlls']) or 'none'}")
                    if rec.get("chainload_mods_dirs"):
                        iso_str = ", ".join(f"{d} -> {r}" for d, r in sorted(rec["chainload_mods_dirs"].items()))
                        print(f"IAT mods/   : {iso_str}")
                    if "revision_pins" in rec:
                        print("Revisions   : " + json.dumps(rec["revision_pins"], sort_keys=True))
            elif args.profile_action in ("revisions", "retain"):
                from library import list_archived
                from revisions import list_revisions, retain_revision

                if args.profile_action == "revisions" or args.archive is not None:
                    archived = [entry.mod for entry in list_archived(kit_dir, data_dir) if entry.mod.id == args.mod]
                if args.profile_action == "revisions":
                    for digest, package in list_revisions(data_dir, args.mod):
                        print(f"{digest}\t{package.version}")
                    for package in archived:
                        print(f"Archive\t{package.version}\t{package.root_dir}")
                else:
                    if args.archive is None:
                        package, = select_mods(discover_mods(kit_dir, data_dir), [args.mod])
                    else:
                        source = args.archive.expanduser().absolute()
                        package = next((mod for mod in archived if mod.root_dir == source), None)
                        if package is None:
                            raise ValueError(f"Archive does not contain {args.mod} at the supplied path.")
                    print(retain_revision(data_dir, package))
            elif args.profile_action in ("pin", "unpin"):
                digest = args.sha256 if args.profile_action == "pin" else None
                set_profile_revision(data_dir, args.name, args.mod, digest, build=args.build)
                scope = f"build {args.build}" if args.build is not None else "default selection"
                if digest is None:
                    print(f"Cleared {args.mod} in '{args.name}' for {scope}.")
                else:
                    print(f"Pinned {args.mod} to {digest} in '{args.name}' for {scope}.")
            elif args.profile_action == "delete":
                if not delete_profile(data_dir, args.name):
                    raise ValueError(f"Profile not found: {args.name}")
                print(f"Deleted profile '{args.name}'.")
        elif args.command == "pack":
            if args.pack_action == "export":
                return _handle_pack_export(args, kit_dir, data_dir)
            elif args.pack_action == "inspect":
                return _handle_pack_inspect(args, kit_dir, data_dir)
            elif args.pack_action == "import":
                return _handle_pack_import(args, kit_dir, data_dir)
            elif args.pack_action == "code":
                return _handle_pack_export(args, kit_dir, data_dir, force_mode="code", raw_code=args.raw)
            raise ValueError(f"Unsupported pack action: {args.pack_action}")
        elif args.command == "order":
            mods = discover_mods(kit_dir, data_dir)
            profile = None
            if args.profile:
                profile = load_profiles(data_dir).get(args.profile)
                if profile is None:
                    raise ValueError(f"Profile not found: {args.profile}")
                mods, _ = resolve_profile_revisions(mods, profile, data_dir, args.game, LOADER_DIR)
            overlay_mods = [m for m in mods if m.kind == "overlay"]
            overlay_ids = {m.id for m in overlay_mods}
            current_order = profile["overlay_order"] if profile is not None else load_overlay_order(data_dir)

            if args.mod_ids:
                unknown = [mid for mid in args.mod_ids if mid not in overlay_ids]
                if unknown:
                    raise ValueError(f"Not an imported overlay mod: {', '.join(unknown)}")
                if profile is not None:
                    saved = save_profile(
                        data_dir,
                        args.profile,
                        profile["enabled_ids"],
                        overlay_order=args.mod_ids,
                        chainload_dlls=profile["chainload_dlls"],
                        chainload_mods_dirs=profile.get("chainload_mods_dirs") or None,
                    )
                    current_order = saved["overlay_order"]
                else:
                    current_order = save_overlay_order(data_dir, args.mod_ids)

            if profile is not None:
                enabled_ids = set(profile["enabled_ids"])
                overlay_mods = [mod for mod in overlay_mods if mod.id in enabled_ids]
            ordered = _order_overlay_mods(overlay_mods, current_order)
            conflicts = detect_overlay_conflicts(ordered, {mod.id for mod in ordered}, overlay_order=current_order)
            if args.json:
                print(json.dumps({
                    "profile": args.profile,
                    "effective_order": [mod.id for mod in ordered],
                    "conflicts": conflicts,
                }, indent=2))
                return 0
            if args.mod_ids:
                print(f"Saved overlay load order: {', '.join(current_order)}")
            elif not ordered:
                print("No enabled overlays in this profile." if profile is not None else "No overlay mods imported.")
            else:
                for idx, mod in enumerate(ordered, start=1):
                    print(f"{idx * 10}\t{mod.id}\t{mod.name}")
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
            initial_paths = [p.expanduser() for p in args.open]
            return run_gui(kit_dir, data_dir, args.ui, initial_paths=initial_paths)
    except ImportError as error:
        print(
            f"GUI toolkit unavailable ({error}). Install PySide6 or tkinter, or use CLI commands (--help).",
            file=sys.stderr,
        )
        return 1
    except (OSError, ValueError, KeyError, BadZipFile) as error:
        print(f"Dirt Town Native Mod Loader • {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
