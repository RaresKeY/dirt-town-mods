"""Zero-dependency tkinter multi-mod desktop GUI for portable Windows and standard Python installs (v0.5.1)."""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog

try:
    import tomllib  # Python 3.11+
except ImportError:  # pragma: no cover - Python 3.10 fallback
    tomllib = None  # type: ignore[assignment]

from core import (
    HOST_DLL_NAME,
    INGAME_CONTROL_ID,
    MOD_KIND_LABELS,
    PRESERVED_FOREIGN_HOST_NAME,
    WINMM_DLL_NAME,
    GameHealthIssue,
    GameStatus,
    ModPackage,
    ProviderSpec,
    active_conflicts_for,
    cached_sha256_file,
    default_enabled_for_mod,
    delete_profile,
    deploy_to_steam,
    detect_overlay_conflicts,
    discover_mod_config_files,
    discover_mods,
    ensure_proton_dll_override,
    format_game_status,
    format_mod_summary,
    import_foreign_dll_from_game,
    import_mod_zip,
    inspect_game,
    load_overlay_order,
    load_profiles,
    parse_chainload_csv,
    read_config_text,
    reconcile_mod_selection,
    save_overlay_order,
    save_profile,
    saved_ingame_choices,
    uninstall_from_steam,
    write_config_text,
)
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle
import steam
from theme import KIND_BADGE_COLORS


BG = "#181818"
HEADER = "#191919"
SURFACE = "#1e1e1e"
FOOTER = "#1a1a1a"
FIELD = "#141414"
BORDER = "#2c2c2c"
FG = "#ececec"
MUTED = "#9a9a9a"
ACCENT = "#e6e6e6"
ACCENT_FG = "#181818"
ACCENT_ACTIVE = "#ffffff"
CHECK_BG = "#2c4a37"
GOOD = "#8fc29d"
WARN = "#dfba7c"
ERR = "#ee8f89"
INFO = "#8cb4d6"
BTN = "#252525"
BTN_ACTIVE = "#303030"
UI_FONT = "Segoe UI" if sys.platform == "win32" else "TkDefaultFont"
MONO_FONT = "Consolas" if sys.platform == "win32" else "TkFixedFont"
DEFAULT_PROFILE_LABEL = "Default"


def _enable_windows_dpi() -> None:
    if sys.platform != "win32":
        return
    try:
        import ctypes

        ctypes.windll.shcore.SetProcessDpiAwareness(1)  # type: ignore[attr-defined]
    except Exception:
        try:
            import ctypes

            ctypes.windll.user32.SetProcessDPIAware()  # type: ignore[attr-defined]
        except Exception:
            pass


def _open_folder_native(folder: Path) -> None:
    resolved = str(folder.expanduser().resolve())
    if sys.platform == "win32":
        os.startfile(resolved)  # type: ignore[attr-defined]
    elif sys.platform == "darwin":
        subprocess.Popen(["open", resolved], start_new_session=True)
    else:
        subprocess.Popen(["xdg-open", resolved], start_new_session=True)


def _validate_config_syntax(path: Path, text: str) -> str | None:
    ext = path.suffix.lower()
    cleaned = text.lstrip("\ufeff")
    if ext == ".toml" and tomllib is not None:
        try:
            tomllib.loads(cleaned)
        except Exception as err:
            return f"TOML syntax error: {err}"
    elif ext == ".json":
        try:
            json.loads(cleaned)
        except json.JSONDecodeError as err:
            return f"JSON syntax error: {err}"
    return None


def _short_config_label(path: Path, mod: ModPackage, game_dir: Path | None, profile_dir: Path | None) -> str:
    resolved = path.resolve()
    for prefix, base in (("", game_dir), ("<profile>/", profile_dir), (f"{mod.id}/", mod.root_dir)):
        if base is None:
            continue
        try:
            rel = resolved.relative_to(base.expanduser().resolve())
            return f"{prefix}{rel.as_posix()}"
        except (OSError, ValueError):
            continue
    return path.name


def _format_ui_status_line(st: GameStatus) -> str:
    branch_title = st.steam_branch.capitalize() if st.steam_branch else None
    has_modified = any(i.code == "modified_exe" for i in st.health_issues)
    if st.exe_is_stock:
        head = f"{branch_title} · Build {st.build_id}" if branch_title else f"Stock build {st.build_id}"
    elif has_modified:
        bid = st.steam_manifest_build or st.build_id
        head = (
            f"{branch_title} · Modified dirttown.exe (Build {bid})"
            if branch_title
            else f"Modified dirttown.exe (Build {bid})"
        )
    else:
        build_tag = f" (Build {st.steam_manifest_build})" if st.steam_manifest_build else ""
        head = (
            f"{branch_title} · Survival Mode{build_tag}"
            if branch_title
            else f"Unknown build · Survival Mode{build_tag}"
        )
    base = format_game_status(st)
    tail = base.split(" · ", 1)[1] if " · " in base else ""
    return f"{head} · {tail}" if tail else head


def _format_header_meta(st: GameStatus | None) -> str:
    if st is None:
        return f"Runtime Host ABI v1 · Build {steam.BUILD}"
    branch_title = st.steam_branch.capitalize() if st.steam_branch else None
    if st.exe_is_stock:
        if branch_title:
            return f"Runtime Host ABI v1 · {branch_title} · Build {st.build_id}"
        return f"Runtime Host ABI v1 · Build {st.build_id}"
    if any(i.code == "modified_exe" for i in st.health_issues):
        return f"Runtime Host ABI v1 · {branch_title or 'Steam'} · Modified EXE"
    return f"Runtime Host ABI v1 · {branch_title or 'Unknown'} · Survival Mode"


def _format_issue_copy(issue: GameHealthIssue, st: GameStatus) -> tuple[str, str]:
    if issue.code == "unknown_build":
        branch = st.steam_branch.capitalize() if st.steam_branch else "Unknown"
        build_part = f"build {st.steam_manifest_build}" if st.steam_manifest_build else "unknown build"
        title = f"{branch} / {build_part} — survival mode active"
        detail = (
            "Official 0.2.0 mods, maps, overlays, community mods, and chainloaded proxies remain deployable; "
            "pinned native DLLs wait safely for a build update."
        )
        return title, detail
    if issue.code == "modified_exe":
        title = "Modified dirttown.exe detected on disk"
        detail = (
            "Run Steam -> Dirt Town -> Properties -> Installed Files -> Verify integrity of game files "
            "before enabling pinned native DLLs (Official 0.2.0 & Map mods still deploy safely)."
        )
        return title, detail
    return issue.title, issue.detail


class TkConfigEditorDialog:
    """Modal dark-themed config file editor dialog backed by read_config_text / write_config_text."""

    def __init__(
        self,
        parent: tk.Tk,
        mod: ModPackage,
        config_files: list[Path],
        game_dir: Path | None,
        profile_dir: Path | None,
        on_saved=None,
    ) -> None:
        self.mod = mod
        self.config_files = list(config_files)
        self.game_dir = game_dir
        self.profile_dir = profile_dir
        self._on_saved = on_saved
        self.saved_paths: list[Path] = []
        self._label_to_path: dict[str, Path] = {}

        self.win = tk.Toplevel(parent)
        self.win.title(f"Edit Config — {mod.name}")
        self.win.geometry("680x460")
        self.win.minsize(480, 320)
        self.win.configure(bg=BG)
        self.win.transient(parent)

        body = tk.Frame(self.win, bg=BG, padx=14, pady=12)
        body.pack(fill="both", expand=True)

        hdr = tk.Frame(body, bg=BG)
        hdr.pack(fill="x", pady=(0, 6))
        tk.Label(hdr, text="Config file", bg=BG, fg=MUTED, font=(UI_FONT, 9)).pack(side="left", padx=(0, 8))

        labels: list[str] = []
        for cfg in self.config_files:
            lbl = _short_config_label(cfg, mod, game_dir, profile_dir)
            if lbl in self._label_to_path:
                lbl = str(cfg)
            self._label_to_path[lbl] = cfg
            labels.append(lbl)

        self.file_var = tk.StringVar(value=labels[0] if labels else "")
        self.file_menu = tk.OptionMenu(hdr, self.file_var, *(labels or [""]), command=lambda _v: self.load_current())
        self.file_menu.configure(
            bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            highlightbackground=BORDER, highlightthickness=1, relief="flat", font=(UI_FONT, 9), anchor="w",
        )
        self.file_menu["menu"].configure(bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG)
        self.file_menu.pack(side="left", fill="x", expand=True)

        self.path_var = tk.StringVar(value="")
        tk.Label(body, textvariable=self.path_var, bg=BG, fg=MUTED, font=(MONO_FONT, 8), anchor="w").pack(fill="x", pady=(0, 6))

        self.editor = tk.Text(
            body, bg=FIELD, fg="#e4e4e4", insertbackground=FG, font=(MONO_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", wrap="none", padx=8, pady=6,
        )
        self.editor.pack(fill="both", expand=True)

        self.status_var = tk.StringVar(value="Edit carefully and click Save for atomic write.")
        self.status_lbl = tk.Label(body, textvariable=self.status_var, bg=BG, fg=MUTED, font=(UI_FONT, 9), anchor="w")
        self.status_lbl.pack(fill="x", pady=(6, 8))

        btns = tk.Frame(body, bg=BG)
        btns.pack(fill="x")
        self.open_folder_btn = tk.Button(
            btns, text="Open Folder", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", command=self.open_current_folder,
        )
        self.open_folder_btn.pack(side="left")

        self.close_btn = tk.Button(
            btns, text="Close", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self.win.destroy,
        )
        self.close_btn.pack(side="right", padx=(6, 0))

        self.save_btn = tk.Button(
            btns, text="Save", bg=ACCENT, fg=ACCENT_FG, activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=4, cursor="hand2", command=self.save_current,
        )
        self.save_btn.pack(side="right")

        self.load_current()

    def current_path(self) -> Path | None:
        return self._label_to_path.get(self.file_var.get())

    def load_current(self) -> None:
        path = self.current_path()
        self.editor.delete("1.0", "end")
        if path is None:
            self.path_var.set("")
            self.save_btn.configure(state="disabled")
            self.open_folder_btn.configure(state="disabled")
            return
        self.path_var.set(str(path))
        self.open_folder_btn.configure(state="normal" if path.parent.is_dir() else "disabled")
        try:
            text = read_config_text(path)
            self.editor.insert("1.0", text)
            self.save_btn.configure(state="normal")
            self.status_var.set(f"Loaded {path.name} ({len(text.encode('utf-8'))} bytes).")
            self.status_lbl.configure(fg=MUTED)
        except Exception as err:
            self.save_btn.configure(state="disabled")
            self.status_var.set(f"Failed to read {path.name}: {err}")
            self.status_lbl.configure(fg=ERR)

    def save_current(self) -> bool:
        path = self.current_path()
        if path is None:
            return False
        text = self.editor.get("1.0", "end-1c")
        syntax_err = _validate_config_syntax(path, text)
        if syntax_err is not None:
            self.status_var.set(f"{syntax_err} — fix syntax before saving.")
            self.status_lbl.configure(fg=ERR)
            return False
        try:
            write_config_text(path, text)
            if path not in self.saved_paths:
                self.saved_paths.append(path)
            self.status_var.set(f"Saved {path.name} atomically.")
            self.status_lbl.configure(fg=GOOD)
            if self._on_saved is not None:
                self._on_saved(path)
            return True
        except Exception as err:
            self.status_var.set(f"Save failed: {err}")
            self.status_lbl.configure(fg=ERR)
            return False

    def open_current_folder(self) -> None:
        path = self.current_path()
        if path is not None and path.parent.is_dir():
            _open_folder_native(path.parent)


class TkLoaderApp:
    def __init__(self, root: tk.Tk, kit_dir: Path, data_dir: Path, loader_dir: Path):
        self.root = root
        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self.prefs_path = data_dir / "loader-prefs.json"
        self.prefs = self._load_prefs()
        self.mods: list[ModPackage] = []
        self.mod_check_vars: dict[str, tk.BooleanVar] = {}
        self.provider_vars: dict[str, tk.StringVar] = {}
        self.overlay_order: list[str] = load_overlay_order(self.data_dir)
        self._selected_mod_id: str | None = None
        self._last_status: GameStatus | None = None
        self._selected_mod_configs: list[Path] = []
        self._row_widgets: dict[str, tuple[tk.Frame, tk.Checkbutton, tk.Label, tk.Label]] = {}
        self.health_action_buttons: dict[str, tk.Button] = {}
        self._overlay_conflict_items: list[dict] = []

        root.title("Dirt Town Native Mod Loader")
        root.geometry("1060x720")
        root.minsize(780, 580)
        root.configure(bg=BG)

        header = tk.Frame(root, bg=HEADER, padx=14, pady=10)
        header.pack(fill="x")
        tk.Label(header, text="Dirt Town Native Mod Loader", bg=HEADER, fg=FG, font=(UI_FONT, 11, "bold")).pack(side="left")
        self.header_meta_var = tk.StringVar(value=f"Runtime Host ABI v1 · Build {steam.BUILD}")
        tk.Label(header, textvariable=self.header_meta_var, bg=HEADER, fg=MUTED, font=(UI_FONT, 9)).pack(side="right")
        tk.Frame(root, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(root, bg=BG)
        body.pack(fill="both", expand=True)

        # Left Sidebar
        left = tk.Frame(body, bg=BG, width=320, padx=10, pady=10)
        left.pack(side="left", fill="y")
        left.pack_propagate(False)
        mod_hdr = tk.Frame(left, bg=BG)
        mod_hdr.pack(fill="x", pady=(0, 6))
        tk.Label(mod_hdr, text="MODS", bg=BG, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(side="left")
        self.count_var = tk.StringVar(value="0 / 0 enabled")
        tk.Label(mod_hdr, textvariable=self.count_var, bg=BG, fg=GOOD, font=(UI_FONT, 8, "bold"), anchor="e").pack(side="right")

        # Named Profile Selector Strip
        prof_bar = tk.Frame(left, bg=BG)
        prof_bar.pack(fill="x", pady=(0, 6))
        self.profile_var = tk.StringVar(value=DEFAULT_PROFILE_LABEL)
        self.profile_menu = tk.OptionMenu(prof_bar, self.profile_var, DEFAULT_PROFILE_LABEL, command=self._on_profile_selected)
        self.profile_menu.configure(
            bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            highlightbackground=BORDER, highlightthickness=1, relief="flat", font=(UI_FONT, 8), anchor="w", padx=6, pady=2,
        )
        self.profile_menu["menu"].configure(bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG)
        self.profile_menu.pack(side="left", fill="x", expand=True, padx=(0, 4))

        self.save_profile_btn = tk.Button(
            prof_bar, text="Save…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=7, pady=2, cursor="hand2", command=self.on_save_profile,
        )
        self.save_profile_btn.pack(side="left", padx=(0, 4))

        self.delete_profile_btn = tk.Button(
            prof_bar, text="Delete", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=7, pady=2, cursor="hand2", state="disabled", command=self.on_delete_profile,
        )
        self.delete_profile_btn.pack(side="left")

        list_wrap = tk.Frame(left, bg=BG)
        list_wrap.pack(fill="both", expand=True)
        self._mods_canvas = tk.Canvas(list_wrap, bg=BG, highlightthickness=0, bd=0)
        self._mods_scroll = tk.Scrollbar(
            list_wrap, orient="vertical", command=self._mods_canvas.yview,
            bg=BG, troughcolor=BG, activebackground="#666666", width=8, relief="flat", bd=0,
        )
        self.mods_box = tk.Frame(self._mods_canvas, bg=BG)
        self._mods_window = self._mods_canvas.create_window((0, 0), window=self.mods_box, anchor="nw")
        self._mods_canvas.configure(yscrollcommand=self._mods_scroll.set)
        self._mods_canvas.pack(side="left", fill="both", expand=True)
        self._mods_scroll.pack(side="right", fill="y")
        self.mods_box.bind("<Configure>", lambda _e: self._mods_canvas.configure(scrollregion=self._mods_canvas.bbox("all")))
        self._mods_canvas.bind("<Configure>", lambda e: self._mods_canvas.itemconfigure(self._mods_window, width=e.width))
        self._bind_mods_mousewheel(self._mods_canvas, self.mods_box)

        tk.Frame(left, bg=BORDER, height=1).pack(fill="x", pady=(8, 8))
        tk.Button(
            left, text="Import Mod ZIP…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=6, cursor="hand2", command=self.on_import,
        ).pack(fill="x")

        tk.Frame(body, bg=BORDER, width=1).pack(side="left", fill="y")

        # Right Details Pane
        self._right = tk.Frame(body, bg=SURFACE, padx=16, pady=12)
        self._right.pack(side="left", fill="both", expand=True)

        # Mod Title Header + Kind Pill + Version Pill + Edit Config Button
        mod_hdr_row = tk.Frame(self._right, bg=SURFACE)
        mod_hdr_row.pack(fill="x", pady=(0, 4))
        self.mod_title_var = tk.StringVar(value="Dirt Town Native Mod Loader")
        self.mod_title_lbl = tk.Label(
            mod_hdr_row, textvariable=self.mod_title_var, bg=SURFACE, fg="#f2f2f2",
            font=(UI_FONT, 11, "bold"), anchor="w",
        )
        self.mod_title_lbl.pack(side="left", fill="x", expand=True)

        self.edit_config_btn = tk.Button(
            mod_hdr_row, text="Edit Config…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=8, pady=2, cursor="hand2", state="disabled", command=self.on_edit_config,
        )
        self.edit_config_btn.pack(side="right", padx=(6, 0))

        self.mod_state_pill = tk.Label(
            mod_hdr_row, text="", bg="#252525", fg=MUTED, font=(UI_FONT, 8, "bold"), padx=6, pady=1,
        )
        self.mod_kind_pill = tk.Label(
            mod_hdr_row, text="", bg="#232629", fg="#a6b0ba", font=(UI_FONT, 8, "bold"), padx=6, pady=1,
        )

        self.summary_var = tk.StringVar(
            value="Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam."
        )
        self.summary_lbl = tk.Label(
            self._right, textvariable=self.summary_var, bg=SURFACE, fg="#cccccc", font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=540,
        )
        self.summary_lbl.pack(fill="x")

        # Contextual Overlay Load Order & Conflict Frame (packed before _top_rule when visible)
        self.overlay_frame = tk.Frame(
            self._right, bg="#1a1a1a", highlightbackground="#2e2e2e", highlightthickness=1, padx=8, pady=6,
        )
        self.overlay_order_row = tk.Frame(self.overlay_frame, bg="#1a1a1a")
        self.overlay_order_var = tk.StringVar(value="")
        tk.Label(self.overlay_order_row, textvariable=self.overlay_order_var, bg="#1a1a1a", fg="#b5b5b5", font=(UI_FONT, 8), anchor="w").pack(side="left", fill="x", expand=True)
        self.overlay_down_btn = tk.Button(
            self.overlay_order_row, text="▼ Down", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=7, pady=1, cursor="hand2", command=lambda: self.move_selected_overlay(1),
        )
        self.overlay_down_btn.pack(side="right", padx=(4, 0))
        self.overlay_up_btn = tk.Button(
            self.overlay_order_row, text="▲ Up", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=7, pady=1, cursor="hand2", command=lambda: self.move_selected_overlay(-1),
        )
        self.overlay_up_btn.pack(side="right")
        self.overlay_conflicts_frame = tk.Frame(self.overlay_frame, bg="#1a1a1a")

        self._top_rule = tk.Frame(self._right, bg=BORDER, height=1)
        self._top_rule.pack(fill="x", pady=(8, 8))

        # Contextual Health & Migration Banner (packed before _form_frame when issues exist)
        self.health_frame = tk.Frame(
            self._right, bg="#252119", highlightbackground="#594a2e", highlightthickness=1, padx=10, pady=7,
        )

        # Steam Configuration Form
        self._form_frame = tk.Frame(self._right, bg=SURFACE)
        self._form_frame.pack(fill="x")

        games = steam.discover()
        default_game = self.prefs.get("game") or (str(games[0]) if games else "")
        self.game_var = tk.StringVar(value=default_game)
        self.game_var.trace_add("write", lambda *_: self.refresh_state())

        game_row = tk.Frame(self._form_frame, bg=SURFACE)
        game_row.pack(fill="x", pady=(0, 6))
        tk.Label(game_row, text="Steam game", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            game_row, textvariable=self.game_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=4)
        tk.Button(
            game_row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.browse_game,
        ).pack(side="left")

        # Optional Profile Folder Row (packed before _chain_row when relevant)
        self.profile_dir_var = tk.StringVar(value=str(self.prefs.get("profile_dir", "")))
        self.profile_dir_var.trace_add("write", lambda *_: self._on_profile_dir_changed())
        self.profile_row = tk.Frame(self._form_frame, bg=SURFACE)
        tk.Label(self.profile_row, text="Profile folder", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            self.profile_row, textvariable=self.profile_dir_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=4)
        tk.Button(
            self.profile_row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.browse_profile,
        ).pack(side="left")

        self.chainload_var = tk.StringVar(value=str(self.prefs.get("chainload", "")))
        self._chain_row = tk.Frame(self._form_frame, bg=SURFACE)
        self._chain_row.pack(fill="x", pady=(0, 6))
        tk.Label(self._chain_row, text="Chainload", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            self._chain_row, textvariable=self.chainload_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=4)
        tk.Button(
            self._chain_row, text="Add DLL", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.browse_chainload,
        ).pack(side="left")

        self.badge_var = tk.StringVar(value="Not checked")
        badge_row = tk.Frame(self._right, bg=SURFACE)
        badge_row.pack(fill="x", pady=(0, 8))
        tk.Label(badge_row, text="Status", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="nw").pack(side="left")
        self.badge_lbl = tk.Label(
            badge_row, textvariable=self.badge_var, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=420,
        )
        self.badge_lbl.pack(side="left", fill="x", expand=True)

        self.provider_frame = tk.Frame(self._right, bg=SURFACE)
        self.provider_frame.pack(fill="x", pady=(0, 6))

        tk.Label(self._right, text="DEPLOYMENT LOG", bg=SURFACE, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(fill="x", pady=(2, 4))
        self.log = tk.Text(
            self._right, bg=FIELD, fg="#d2d2d2", insertbackground=FG, height=9,
            font=(MONO_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", state="disabled", padx=8, pady=6,
        )
        self.log.pack(fill="both", expand=True)

        def _sync_wrap(event) -> None:
            w = max(220, event.width - 36)
            self.summary_lbl.configure(wraplength=w)
            self.badge_lbl.configure(wraplength=max(160, w - 115))

        self._right.bind("<Configure>", _sync_wrap)

        tk.Frame(root, bg=BORDER, height=1).pack(fill="x")
        footer = tk.Frame(root, bg=FOOTER, padx=12, pady=9)
        footer.pack(fill="x")
        self.uninstall_btn = tk.Button(
            footer, text="Uninstall (Vanilla)", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=5, cursor="hand2", command=self.on_uninstall,
        )
        self.uninstall_btn.pack(side="left")
        self.diag_btn = tk.Button(
            footer, text="Export diagnostics…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=5, cursor="hand2", command=self.on_export_diagnostics,
        )
        self.diag_btn.pack(side="left", padx=(6, 0))
        self.launch_btn = tk.Button(
            footer, text="Launch via Steam", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=5, cursor="hand2", command=self.on_launch,
        )
        self.launch_btn.pack(side="right", padx=(6, 0))
        self.apply_btn = tk.Button(
            footer, text="Apply to Steam", bg=ACCENT, fg=ACCENT_FG, activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=5, cursor="hand2", command=self.on_apply,
        )
        self.apply_btn.pack(side="right")

        tk.Frame(root, bg="#262626", height=1).pack(fill="x")
        self.status_var = tk.StringVar(value="Ready.")
        self.status_lbl = tk.Label(root, textvariable=self.status_var, bg="#161616", fg=MUTED, font=(UI_FONT, 9), anchor="w", padx=14, pady=6)
        self.status_lbl.pack(fill="x")

        self.refresh_profiles()
        self.reload_mods(restore_ingame=True)
        self.refresh_state()

    def _on_mods_mousewheel(self, event) -> str:
        top, bottom = self._mods_canvas.yview()
        if top <= 0.0 and bottom >= 1.0:
            return "break"
        num = getattr(event, "num", None)
        if num == 4:
            delta = -1
        elif num == 5:
            delta = 1
        else:
            raw = getattr(event, "delta", 0)
            if raw == 0:
                return "break"
            delta = -1 if raw > 0 else 1
        self._mods_canvas.yview_scroll(delta, "units")
        return "break"

    def _bind_mods_mousewheel(self, *widgets: tk.Misc) -> None:
        for w in widgets:
            w.bind("<MouseWheel>", self._on_mods_mousewheel, add="+")
            w.bind("<Button-4>", self._on_mods_mousewheel, add="+")
            w.bind("<Button-5>", self._on_mods_mousewheel, add="+")

    def _load_prefs(self) -> dict:
        if self.prefs_path.is_file():
            try:
                return json.loads(self.prefs_path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                pass
        return {}

    def _save_prefs(self) -> None:
        self.prefs_path.parent.mkdir(parents=True, exist_ok=True)
        self.prefs_path.write_text(json.dumps(self.prefs, indent=2) + "\n", encoding="utf-8")

    def _set_status_msg(self, text: str, severity: str = "info") -> None:
        self.status_var.set(text)
        col = {"ok": GOOD, "warning": WARN, "warn": WARN, "error": ERR}.get(severity, MUTED)
        self.status_lbl.configure(fg=col)

    def append_log(self, msg: str) -> None:
        self.log.configure(state="normal")
        self.log.insert("end", msg + "\n")
        self.log.see("end")
        self.log.configure(state="disabled")

    def enabled_mods(self) -> list[ModPackage]:
        return [m for m in self.mods if self.mod_check_vars.get(m.id) and self.mod_check_vars[m.id].get()]

    def _active_game_dir(self) -> Path | None:
        raw = self.game_var.get().strip()
        if not raw:
            return None
        cand = Path(raw).expanduser()
        return cand if (cand / "dirttown.exe").is_file() else None

    def _explicit_profile_dir(self) -> Path | None:
        raw = self.profile_dir_var.get().strip()
        if not raw:
            return None
        cand = Path(raw).expanduser()
        return cand if cand.is_dir() and not cand.is_symlink() else None

    def _active_profile_dir(self) -> Path | None:
        explicit = self._explicit_profile_dir()
        if explicit is not None:
            return explicit
        if self._last_status is not None and self._last_status.profile_dir is not None:
            return self._last_status.profile_dir
        return None

    def _on_profile_dir_changed(self) -> None:
        self.prefs["profile_dir"] = self.profile_dir_var.get().strip()
        self._save_prefs()
        self.refresh_state()

    def _selected_mod(self) -> ModPackage | None:
        if self._selected_mod_id is None:
            return self.mods[0] if self.mods else None
        for m in self.mods:
            if m.id == self._selected_mod_id:
                return m
        return self.mods[0] if self.mods else None

    def _effective_overlay_order(self) -> list[str]:
        overlays = [m for m in self.mods if m.kind == "overlay"]
        if not overlays:
            return []
        by_id = {m.id: m for m in overlays}
        ordered = [mid for mid in self.overlay_order if mid in by_id]
        seen = set(ordered)
        for m in sorted(overlays, key=lambda item: (-item.default_priority, item.id)):
            if m.id not in seen:
                ordered.append(m.id)
                seen.add(m.id)
        return ordered

    def select_mod(self, mod_id: str | None) -> None:
        self._selected_mod_id = mod_id
        self._refresh_selected_mod_ui()
        self._refresh_row_styles()

    def _refresh_row_styles(self) -> None:
        enabled_ids = {m.id for m in self.enabled_mods()}
        sel = self._selected_mod()
        sel_id = sel.id if sel else None
        for mod in self.mods:
            widgets = self._row_widgets.get(mod.id)
            if not widgets:
                continue
            row, cb, name_lbl, pill_lbl = widgets
            checked = mod.id in enabled_ids
            selected = mod.id == sel_id
            conflicts = active_conflicts_for(mod.id, self.mods, enabled_ids)
            incompatible = bool(conflicts) and not checked

            if selected:
                bg = "#2a2222" if incompatible else ("#2a362f" if checked else "#2c2c2c")
            elif checked:
                bg = "#1d231f"
            else:
                bg = BG
            row.configure(bg=bg)
            cb.configure(bg=bg, activebackground=bg)

            if incompatible:
                fg = "#968885" if selected else "#6c6463"
            elif selected:
                fg = "#f4f4f4"
            elif checked:
                fg = "#e6e6e6"
            else:
                fg = "#a8a8a8"
            name_lbl.configure(bg=bg, fg=fg)

            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            if incompatible:
                pill_lbl.configure(text="Conflict", bg="#332222", fg="#d49791")
            else:
                pbg, _pborder, pfg = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
                pill_lbl.configure(text=kind_lbl, bg=pbg, fg=pfg)

    def _refresh_config_button(self) -> None:
        mod = self._selected_mod()
        if mod is None:
            self._selected_mod_configs = []
            self.edit_config_btn.configure(state="disabled")
            return
        configs = discover_mod_config_files(mod, self._active_game_dir(), self._active_profile_dir())
        self._selected_mod_configs = configs
        self.edit_config_btn.configure(state="normal" if configs else "disabled")

    def _refresh_overlay_panel(self) -> None:
        mod = self._selected_mod()
        enabled_ids = {m.id for m in self.enabled_mods()}
        order = self._effective_overlay_order()
        conflicts = detect_overlay_conflicts(self.mods, enabled_ids, order or None)
        self._overlay_conflict_items = conflicts

        is_overlay = mod is not None and mod.kind == "overlay"
        self.overlay_order_row.pack_forget()
        self.overlay_conflicts_frame.pack_forget()
        for child in self.overlay_conflicts_frame.winfo_children():
            child.destroy()

        if is_overlay and mod is not None and mod.id in order:
            idx = order.index(mod.id)
            total = len(order)
            self.overlay_order_var.set(f"Overlay load order #{idx + 1} / {total} (later wins overrides)")
            self.overlay_up_btn.configure(state="normal" if idx > 0 else "disabled")
            self.overlay_down_btn.configure(state="normal" if idx + 1 < total else "disabled")
            self.overlay_order_row.pack(fill="x", pady=(0, 3 if conflicts else 0))

        shown = conflicts
        if is_overlay and mod is not None and conflicts:
            mine = [c for c in conflicts if mod.id in c.get("mods", ())]
            others = [c for c in conflicts if mod.id not in c.get("mods", ())]
            shown = mine + others

        if shown:
            for item in shown[:4]:
                res = str(item.get("resolution", "key-merged"))
                sev = str(item.get("severity", "info"))
                tag = {
                    "key-merged": "Key-merged",
                    "same-key override": "Same-key override",
                    "file-override": "File override",
                }.get(res, res)
                col = WARN if sev == "warn" else GOOD
                tk.Label(
                    self.overlay_conflicts_frame,
                    text=f"[{tag}] {item['summary']}",
                    bg="#1a1a1a",
                    fg=col,
                    font=(UI_FONT, 8),
                    justify="left",
                    anchor="w",
                    wraplength=540,
                ).pack(fill="x", pady=1)
            if len(shown) > 4:
                tk.Label(
                    self.overlay_conflicts_frame,
                    text=f"+{len(shown) - 4} more overlay overlap(s)",
                    bg="#1a1a1a",
                    fg=MUTED,
                    font=(UI_FONT, 8),
                    anchor="w",
                ).pack(fill="x")
            self.overlay_conflicts_frame.pack(fill="x")

        self.overlay_frame.pack_forget()
        if is_overlay or shown:
            self.overlay_frame.pack(fill="x", pady=(6, 0), before=self._top_rule)

    def move_selected_overlay(self, delta: int) -> bool:
        mod = self._selected_mod()
        if mod is None or mod.kind != "overlay":
            return False
        order = self._effective_overlay_order()
        if mod.id not in order:
            return False
        idx = order.index(mod.id)
        target = idx + delta
        if not (0 <= target < len(order)):
            return False
        order[idx], order[target] = order[target], order[idx]
        try:
            self.overlay_order = save_overlay_order(self.data_dir, order)
        except Exception as err:
            self.append_log(f"Failed to save overlay load order: {err}")
            self._set_status_msg(f"Failed to save overlay load order: {err}", "error")
            return False
        self.append_log(f"Overlay load order updated: {' -> '.join(self.overlay_order)}")
        self._set_status_msg(f"Moved {mod.name} to overlay position #{target + 1} / {len(order)}.", "ok")
        self._refresh_overlay_panel()
        return True

    def _refresh_selected_mod_ui(self) -> None:
        mod = self._selected_mod()
        self.mod_state_pill.pack_forget()
        self.mod_kind_pill.pack_forget()
        if mod is None:
            self.mod_title_var.set("No mods imported")
            self.summary_var.set("No mods imported yet. Click 'Import Mod ZIP…' to add Dirt Town mods.")
        else:
            enabled_ids = {m.id for m in self.enabled_mods()}
            checked = mod.id in enabled_ids
            incompatible = bool(active_conflicts_for(mod.id, self.mods, enabled_ids)) and not checked
            self.mod_title_var.set(mod.name)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            pbg, _pborder, pfg = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
            self.mod_kind_pill.configure(text=kind_lbl, bg=pbg, fg=pfg)
            state_txt = "Enabled" if checked else ("Conflict" if incompatible else "Disabled")
            self.mod_state_pill.configure(
                text=f"v{mod.version} · {state_txt}",
                bg="#1f2e24" if checked else "#252525",
                fg=GOOD if checked else MUTED,
            )
            self.mod_state_pill.pack(side="right", padx=(4, 0))
            self.mod_kind_pill.pack(side="right", padx=(4, 0))
            self.summary_var.set(format_mod_summary(mod, mods=self.mods, enabled_ids=enabled_ids))
        self._refresh_overlay_panel()
        self._refresh_config_button()

    def _foreign_dll_already_imported(self, game_dir: Path, dll_name: str, kind: str) -> bool:
        target = game_dir / dll_name
        if not target.is_file() or target.is_symlink():
            return False
        try:
            sha = cached_sha256_file(target)
        except OSError:
            return False
        return any(m.kind == kind and m.deploy_meta.get("dll_sha256") == sha for m in self.mods)

    def _rebuild_health_banner(self, st: GameStatus | None) -> None:
        for child in self.health_frame.winfo_children():
            child.destroy()
        self.health_action_buttons.clear()
        self.health_frame.pack_forget()
        if st is None or not st.health_issues:
            return

        severities = {i.severity for i in st.health_issues}
        if "error" in severities:
            banner_bg, banner_bd = "#271b1b", "#6b3b39"
        elif "warn" in severities:
            banner_bg, banner_bd = "#252119", "#594a2e"
        else:
            banner_bg, banner_bd = "#1c2227", "#303d47"
        self.health_frame.configure(bg=banner_bg, highlightbackground=banner_bd)

        primary_codes = {"modified_exe", "unknown_build", "foreign_version_dll", "coexisting_winmm"}
        primary_issues = [i for i in st.health_issues if i.code in primary_codes or i.severity in ("error", "warn")]
        minor_info = [i for i in st.health_issues if i not in primary_issues]

        for issue in primary_issues:
            row = tk.Frame(self.health_frame, bg=banner_bg)
            row.pack(fill="x", pady=2)
            sev_map = {
                "error": ("ERROR", "#382121", ERR),
                "warn": ("WARN", "#332a1b", WARN),
                "info": ("INFO", "#24303a", INFO),
            }
            sev_txt, tag_bg, tag_fg = sev_map.get(issue.severity, (issue.severity.upper(), "#24303a", INFO))
            tk.Label(row, text=sev_txt, bg=tag_bg, fg=tag_fg, font=(UI_FONT, 7, "bold"), padx=5, pady=1).pack(
                side="left", anchor="n", padx=(0, 8), pady=(2, 0),
            )

            if issue.code == "foreign_version_dll":
                imported = self._foreign_dll_already_imported(st.game_dir, HOST_DLL_NAME, "proxy_version")
                btn = tk.Button(
                    row,
                    text="Imported ✓" if imported else "Import & Chainload",
                    bg="#2c2c2c", fg=FG, activebackground="#383838", activeforeground=FG,
                    font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#525252", highlightthickness=1,
                    padx=8, pady=2, cursor="hand2",
                    state="disabled" if imported else "normal",
                    command=lambda: self.import_foreign_dll(HOST_DLL_NAME),
                )
                btn.pack(side="right", anchor="center", padx=(8, 0))
                self.health_action_buttons[issue.code] = btn
            elif issue.code == "coexisting_winmm":
                imported = self._foreign_dll_already_imported(st.game_dir, WINMM_DLL_NAME, "proxy_winmm")
                btn = tk.Button(
                    row,
                    text="Imported ✓" if imported else "Import winmm.dll",
                    bg="#2c2c2c", fg=FG, activebackground="#383838", activeforeground=FG,
                    font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#525252", highlightthickness=1,
                    padx=8, pady=2, cursor="hand2",
                    state="disabled" if imported else "normal",
                    command=lambda: self.import_foreign_dll(WINMM_DLL_NAME),
                )
                btn.pack(side="right", anchor="center", padx=(8, 0))
                self.health_action_buttons[issue.code] = btn

            text_col = tk.Frame(row, bg=banner_bg)
            text_col.pack(side="left", fill="x", expand=True)
            title_txt, detail_txt = _format_issue_copy(issue, st)
            tk.Label(text_col, text=title_txt, bg=banner_bg, fg="#ededed", font=(UI_FONT, 8, "bold"), anchor="w", justify="left").pack(fill="x")
            tk.Label(text_col, text=detail_txt, bg=banner_bg, fg="#b4b4b4", font=(UI_FONT, 8), anchor="w", justify="left", wraplength=440).pack(fill="x")

        if minor_info:
            row = tk.Frame(self.health_frame, bg=banner_bg)
            row.pack(fill="x", pady=(2, 0))
            tk.Label(row, text="INFO", bg="#24303a", fg=INFO, font=(UI_FONT, 7, "bold"), padx=5, pady=1).pack(side="left", padx=(0, 8))
            summary_txt = " · ".join(i.title for i in minor_info)
            tk.Label(row, text=summary_txt, bg=banner_bg, fg="#b4b4b4", font=(UI_FONT, 8), anchor="w", justify="left", wraplength=480).pack(side="left", fill="x", expand=True)

        self.health_frame.pack(fill="x", pady=(0, 8), before=self._form_frame)

    def import_foreign_dll(self, dll_name: str = HOST_DLL_NAME) -> ModPackage | None:
        game_dir = self._active_game_dir()
        if game_dir is None:
            self._set_status_msg("Select a valid Dirt Town folder first.", "warning")
            return None
        try:
            pkg = import_foreign_dll_from_game(game_dir, self.data_dir, dll_name)
            self._auto_enable_imported([pkg])
            kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
            self.append_log(f"Imported {dll_name} from game folder as {pkg.name} ({pkg.id}) [{kind_lbl}].")
            self._set_status_msg(f"Imported {pkg.name} [{kind_lbl}]. Click Apply to Steam to activate.", "ok")
            self.reload_mods(select_id=pkg.id)
            self.refresh_state()
            return pkg
        except Exception as err:
            self.append_log(f"Failed to import {dll_name}: {err}")
            self._set_status_msg(f"Failed to import {dll_name}: {err}", "error")
            return None

    def refresh_profiles(self, select_name: str | None = None) -> None:
        profiles = load_profiles(self.data_dir)
        names = [DEFAULT_PROFILE_LABEL] + sorted(profiles)
        target = select_name if select_name is not None else self.profile_var.get()
        if target not in names:
            target = DEFAULT_PROFILE_LABEL
        menu = self.profile_menu["menu"]
        menu.delete(0, "end")
        for pname in names:
            menu.add_command(
                label=pname,
                command=lambda v=pname: (self.profile_var.set(v), self._on_profile_selected(v)),
            )
        self.profile_var.set(target)
        self.delete_profile_btn.configure(state="normal" if target != DEFAULT_PROFILE_LABEL else "disabled")

    def _on_profile_selected(self, name: str) -> None:
        is_saved = bool(name and name != DEFAULT_PROFILE_LABEL)
        self.delete_profile_btn.configure(state="normal" if is_saved else "disabled")
        if is_saved:
            self.apply_profile_by_name(name)

    def apply_profile_by_name(self, name: str) -> bool:
        profiles = load_profiles(self.data_dir)
        rec = profiles.get(name)
        if rec is None:
            self._set_status_msg(f"Profile '{name}' not found.", "warning")
            return False

        saved_order = list(rec.get("overlay_order", ()))
        if saved_order:
            self.overlay_order = saved_order
            try:
                save_overlay_order(self.data_dir, saved_order)
            except ValueError:
                pass
        else:
            self.overlay_order = []

        chain_text = ", ".join(rec.get("chainload_dlls", ()))
        self.chainload_var.set(chain_text)
        self.prefs["chainload"] = chain_text

        known_ids = {m.id for m in self.mods}
        requested = list(rec.get("enabled_ids", ()))
        missing = [mid for mid in requested if mid not in known_ids]
        valid_enabled, notes = reconcile_mod_selection(self.mods, set(requested))
        for note in notes:
            self.append_log(note)
        if missing:
            self.append_log(f"Profile '{name}' skipped missing mod(s): {', '.join(missing)}")

        for mod in self.mods:
            en = mod.id in valid_enabled
            mv = self.mod_check_vars.get(mod.id)
            if mv is not None:
                mv.set(en)
            self.prefs[f"enabled:{mod.id}"] = en
        self._save_prefs()
        self.count_var.set(f"{len(self.enabled_mods())} / {len(self.mods)} enabled")
        self._refresh_row_styles()
        self._refresh_selected_mod_ui()
        self.rebuild_providers()
        self.append_log(f"Loaded profile '{name}' ({len(valid_enabled)} mod(s) enabled).")
        self._set_status_msg(f"Loaded profile '{name}' ({len(valid_enabled)} mod(s) enabled).", "ok")
        return True

    def save_current_profile(self, name: str) -> bool:
        clean = (name or "").strip()
        if not clean or clean == DEFAULT_PROFILE_LABEL:
            self._set_status_msg("Choose a valid profile name other than 'Default'.", "warning")
            return False
        raw_chain = self.chainload_var.get().strip()
        try:
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
        except ValueError as err:
            self._set_status_msg(f"Invalid chainload list: {err}", "error")
            return False
        enabled_ids = [m.id for m in self.enabled_mods()]
        order = self._effective_overlay_order()
        try:
            save_profile(
                self.data_dir,
                clean,
                enabled_ids,
                overlay_order=order,
                chainload_dlls=chainloads,
            )
        except Exception as err:
            self.append_log(f"Failed to save profile '{clean}': {err}")
            self._set_status_msg(f"Failed to save profile: {err}", "error")
            return False
        self.refresh_profiles(select_name=clean)
        self.append_log(f"Saved profile '{clean}' ({len(enabled_ids)} mod(s)).")
        self._set_status_msg(f"Saved profile '{clean}' ({len(enabled_ids)} mod(s)).", "ok")
        return True

    def on_save_profile(self) -> None:
        current = self.profile_var.get()
        init_val = current if current and current != DEFAULT_PROFILE_LABEL else ""
        name = simpledialog.askstring(
            "Save Mod Profile",
            "Profile name (letters, digits, spaces, ., _, -):",
            initialvalue=init_val,
            parent=self.root,
        )
        if name and name.strip():
            self.save_current_profile(name.strip())

    def delete_active_profile(self) -> bool:
        name = self.profile_var.get()
        if not name or name == DEFAULT_PROFILE_LABEL:
            return False
        removed = delete_profile(self.data_dir, name)
        self.refresh_profiles(select_name=DEFAULT_PROFILE_LABEL)
        if removed:
            self.append_log(f"Deleted profile '{name}'.")
            self._set_status_msg(f"Deleted profile '{name}'.", "info")
        return removed

    def on_delete_profile(self) -> None:
        self.delete_active_profile()

    def reload_mods(self, select_id: str | None = None, restore_ingame: bool = False) -> None:
        game = self.game_var.get().strip()
        saved = saved_ingame_choices(Path(game).expanduser()) if restore_ingame and game else {}
        self.mods = discover_mods(self.kit_dir, self.data_dir)
        self.overlay_order = self._effective_overlay_order()
        for child in self.mods_box.winfo_children():
            child.destroy()
        self.mod_check_vars.clear()
        self._row_widgets.clear()

        if not self.mods:
            empty_lbl = tk.Label(
                self.mods_box, text="No mods imported yet.\nClick 'Import Mod ZIP…'.",
                bg=BG, fg=MUTED, font=(UI_FONT, 9), justify="left", anchor="w",
            )
            empty_lbl.pack(fill="x", pady=4)
            self._bind_mods_mousewheel(empty_lbl)
            self.count_var.set("0 / 0 enabled")
            self._selected_mod_id = None
        else:
            enabled_so_far: list[ModPackage] = []
            raw_enabled: set[str] = set()
            for mod in self.mods:
                default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far)
                checked = saved.get(mod.id, bool(self.prefs.get(f"enabled:{mod.id}", default_en)))
                if checked:
                    raw_enabled.add(mod.id)
                    enabled_so_far.append(mod)

            valid_enabled, notes = reconcile_mod_selection(self.mods, raw_enabled)
            for note in notes:
                self.append_log(note)

            for mod in self.mods:
                checked = mod.id in valid_enabled
                if mod.id in saved or checked != (mod.id in raw_enabled):
                    self.prefs[f"enabled:{mod.id}"] = checked
                var = tk.BooleanVar(value=checked)
                self.mod_check_vars[mod.id] = var

                def make_toggle(m: ModPackage, v: tk.BooleanVar):
                    def _t():
                        cur_enabled = {mid for mid, mv in self.mod_check_vars.items() if mv.get()}
                        new_enabled, tnotes = reconcile_mod_selection(
                            self.mods, cur_enabled, toggled_id=m.id, toggled_state=bool(v.get())
                        )
                        for note in tnotes:
                            self.append_log(note)
                        if tnotes:
                            self._set_status_msg(tnotes[-1], "warning")
                        for other in self.mods:
                            ov = self.mod_check_vars.get(other.id)
                            en = other.id in new_enabled
                            if ov:
                                ov.set(en)
                            self.prefs[f"enabled:{other.id}"] = en
                        self._save_prefs()
                        self.count_var.set(f"{len(self.enabled_mods())} / {len(self.mods)} enabled")
                        self._selected_mod_id = m.id
                        self._refresh_row_styles()
                        self._refresh_selected_mod_ui()
                        self.rebuild_providers()
                    return _t

                row = tk.Frame(self.mods_box, bg=BG, padx=4, pady=3)
                row.pack(fill="x", pady=1)
                cb = tk.Checkbutton(
                    row, text="", variable=var,
                    bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground="#222222", activeforeground=FG,
                    highlightthickness=0, bd=0, padx=0, pady=0, command=make_toggle(mod, var),
                )
                cb.pack(side="left")

                kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
                pbg, _pborder, pfg = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
                pill = tk.Label(row, text=kind_lbl, bg=pbg, fg=pfg, font=(UI_FONT, 7, "bold"), padx=5, pady=1)
                pill.pack(side="right", padx=(4, 2))

                name_lbl = tk.Label(row, text=mod.name, bg=BG, fg=FG, font=(UI_FONT, 9), anchor="w")
                name_lbl.pack(side="left", fill="x", expand=True, padx=(4, 2))

                for w in (row, name_lbl, pill):
                    w.bind("<Button-1>", lambda _e, mid=mod.id: self.select_mod(mid))
                self._bind_mods_mousewheel(row, cb, name_lbl, pill)
                self._row_widgets[mod.id] = (row, cb, name_lbl, pill)

            self.count_var.set(f"{len(self.enabled_mods())} / {len(self.mods)} enabled")
            if select_id and any(m.id == select_id for m in self.mods):
                self._selected_mod_id = select_id
            elif self._selected_mod_id is None or not any(m.id == self._selected_mod_id for m in self.mods):
                self._selected_mod_id = self.mods[0].id
            self._refresh_row_styles()

        self._mods_canvas.configure(scrollregion=self._mods_canvas.bbox("all"))
        self._refresh_selected_mod_ui()
        self.rebuild_providers()

    def rebuild_providers(self) -> None:
        for child in self.provider_frame.winfo_children():
            child.destroy()
        self.provider_vars.clear()

        seen: dict[str, ProviderSpec] = {}
        for mod in self.enabled_mods():
            for spec in mod.providers:
                seen[spec.id] = spec
        for spec in seen.values():
            var = tk.StringVar(value=self.prefs.get(f"provider:{spec.id}", ""))
            row = tk.Frame(self.provider_frame, bg=SURFACE)
            row.pack(fill="x", pady=3)
            tk.Label(
                row, text=spec.filename, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9),
                width=14, anchor="w",
            ).pack(side="left")
            tk.Entry(
                row, textvariable=var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
                highlightbackground=BORDER, highlightthickness=1, relief="flat",
            ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=4)

            def make_pick(target_var: tk.StringVar, pid: str, fname: str):
                def _pick():
                    sel = filedialog.askopenfilename(title=f"Select {fname}", filetypes=[("DLL files", "*.dll")])
                    if sel:
                        target_var.set(sel)
                        self.prefs[f"provider:{pid}"] = sel
                        self._save_prefs()
                return _pick

            tk.Button(
                row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
                font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
                padx=10, pady=3, cursor="hand2",
                command=make_pick(var, spec.id, spec.filename),
            ).pack(side="left")
            self.provider_vars[spec.id] = var
        self.refresh_state()

    def create_config_dialog(self) -> TkConfigEditorDialog | None:
        mod = self._selected_mod()
        if mod is None:
            return None
        configs = discover_mod_config_files(mod, self._active_game_dir(), self._active_profile_dir())
        if not configs:
            return None

        def _after_save(path: Path) -> None:
            self.append_log(f"Saved config file: {path.name}")
            self._set_status_msg(f"Saved {path.name}.", "ok")
            self._refresh_overlay_panel()

        return TkConfigEditorDialog(
            self.root,
            mod,
            configs,
            self._active_game_dir(),
            self._active_profile_dir(),
            on_saved=_after_save,
        )

    def on_edit_config(self) -> None:
        dlg = self.create_config_dialog()
        if dlg is None:
            self._set_status_msg("No editable config files found for this mod.", "warning")
            return
        dlg.win.grab_set()
        self.root.wait_window(dlg.win)

    def browse_game(self) -> None:
        chosen = filedialog.askdirectory(title="Select Steam Dirt Town Folder")
        if chosen:
            self.game_var.set(chosen)
            self.reload_mods(restore_ingame=True)

    def browse_profile(self) -> None:
        chosen = filedialog.askdirectory(title="Select Dirt Town User Profile Folder")
        if chosen:
            self.profile_dir_var.set(chosen)

    def browse_chainload(self) -> None:
        raw_game = self.game_var.get().strip()
        sel = filedialog.askopenfilename(
            title="Select Sibling DLL to Chainload",
            initialdir=raw_game or None,
            filetypes=[("DLL files", "*.dll")],
        )
        if not sel:
            return
        dll_path = Path(sel).expanduser().resolve()
        if raw_game and dll_path.parent != Path(raw_game).expanduser().resolve():
            self._set_status_msg("Place chainload DLLs directly beside dirttown.exe first.", "warning")
            return
        try:
            existing = parse_chainload_csv(self.chainload_var.get())
        except ValueError:
            existing = []
        if not any(x.lower() == dll_path.name.lower() for x in existing):
            existing.append(dll_path.name)
        text = ", ".join(existing)
        self.chainload_var.set(text)
        self.prefs["chainload"] = text
        self._save_prefs()

    def _set_profile_row_visible(self, visible: bool) -> None:
        self.profile_row.pack_forget()
        if visible:
            self.profile_row.pack(fill="x", pady=(0, 6), before=self._chain_row)

    def refresh_state(self) -> None:
        raw = self.game_var.get().strip()
        self.prefs["game"] = raw
        self._save_prefs()
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        self.apply_btn.configure(state="normal" if has_game else "disabled")
        self.diag_btn.configure(state="normal" if has_game else "disabled")
        if not has_game:
            self._last_status = None
            self.header_meta_var.set(_format_header_meta(None))
            self.badge_var.set("Select folder containing dirttown.exe")
            self.badge_lbl.configure(fg=WARN)
            self._rebuild_health_banner(None)
            self._set_profile_row_visible(needs_profile or bool(self.profile_dir_var.get().strip()))
            self.uninstall_btn.configure(state="disabled")
            self._refresh_config_button()
            return
        try:
            st = inspect_game(
                Path(raw),
                self.kit_dir,
                self.loader_dir,
                profile_dir=self._explicit_profile_dir(),
            )
            self._last_status = st
            self.header_meta_var.set(_format_header_meta(st))
            self.badge_var.set(_format_ui_status_line(st))
            has_err = any(i.severity == "error" for i in st.health_issues)
            has_warn = any(i.severity == "warn" for i in st.health_issues)
            if has_err:
                badge_fg = ERR
            elif has_warn or not st.exe_is_stock:
                badge_fg = WARN
            elif st.host_installed or st.active_non_native:
                badge_fg = GOOD
            else:
                badge_fg = MUTED
            self.badge_lbl.configure(fg=badge_fg)

            if st.profile_dir is not None and not self.profile_dir_var.get().strip():
                self.profile_dir_var.set(str(st.profile_dir))
            self._set_profile_row_visible(st.profile_dir is not None or needs_profile or bool(self.profile_dir_var.get().strip()))

            if st.chainload_dlls and not self.chainload_var.get().strip():
                self.chainload_var.set(", ".join(st.chainload_dlls))
            self._rebuild_health_banner(st)
            self.uninstall_btn.configure(
                state="normal" if (st.host_installed or st.active_mods or st.active_non_native) else "disabled"
            )
        except Exception as err:
            self._last_status = None
            self.header_meta_var.set(_format_header_meta(None))
            self.badge_var.set(str(err))
            self.badge_lbl.configure(fg=ERR)
            self._rebuild_health_banner(None)
            self.uninstall_btn.configure(state="disabled")
        self._refresh_config_button()

    def _provider_map(self) -> dict[str, Path | None]:
        out: dict[str, Path | None] = {}
        for pid, var in self.provider_vars.items():
            val = var.get().strip()
            self.prefs[f"provider:{pid}"] = val
            out[pid] = Path(val) if val else None
        self._save_prefs()
        return out

    def _auto_enable_imported(self, imported: list[ModPackage]) -> None:
        all_mods = discover_mods(self.kit_dir, self.data_dir)
        cur_enabled = {m.id for m in self.enabled_mods()}
        for pkg in imported:
            if pkg.id == INGAME_CONTROL_ID:
                self.prefs[f"enabled:{pkg.id}"] = False
                continue
            cur_enabled.add(pkg.id)
            cur_enabled, notes = reconcile_mod_selection(
                all_mods, cur_enabled, toggled_id=pkg.id, toggled_state=True
            )
            for note in notes:
                self.append_log(note)
        for mod in all_mods:
            if mod.id in cur_enabled or any(p.id == mod.id for p in imported):
                self.prefs[f"enabled:{mod.id}"] = mod.id in cur_enabled
        self._save_prefs()

    def import_zip_paths(self, paths: list[Path]) -> tuple[list[ModPackage], list[tuple[str, str]]]:
        imported: list[ModPackage] = []
        errors: list[tuple[str, str]] = []
        for zip_path in paths:
            try:
                pkg = import_mod_zip(zip_path, self.data_dir)
                imported.append(pkg)
                kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
                self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}) [{kind_lbl}].")
            except Exception as err:
                errors.append((zip_path.name, str(err)))
                self.append_log(f"Import failed ({zip_path.name}): {err}")

        if imported:
            self._auto_enable_imported(imported)
            self.reload_mods(select_id=imported[-1].id)

        if imported and not errors:
            if len(imported) == 1:
                pkg = imported[0]
                kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
                self._set_status_msg(f"Imported {pkg.name} v{pkg.version} [{kind_lbl}].", "ok")
            else:
                counts: dict[str, int] = {}
                for pkg in imported:
                    lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
                    counts[lbl] = counts.get(lbl, 0) + 1
                breakdown = ", ".join(f"{cnt} {lbl}" for lbl, cnt in counts.items())
                self._set_status_msg(f"Imported {len(imported)} mod(s): {breakdown}.", "ok")
        elif imported and errors:
            first_name, first_err = errors[0]
            self._set_status_msg(
                f"Imported {len(imported)} mod(s); {len(errors)} failed ({first_name}: {first_err}).",
                "warning",
            )
        elif errors:
            if len(errors) == 1:
                self._set_status_msg(f"Import failed: {errors[0][1]}", "error")
            else:
                self._set_status_msg(
                    f"Import failed for {len(errors)} archive(s): {errors[0][0]} — {errors[0][1]}",
                    "error",
                )
        return imported, errors

    def on_import(self) -> None:
        chosen = filedialog.askopenfilenames(title="Import Dirt Town Mod ZIPs", filetypes=[("Mod ZIP", "*.zip")])
        if not chosen:
            return
        imported, errors = self.import_zip_paths([Path(p) for p in chosen])
        if errors and not imported:
            messagebox.showerror("Import Failed", "\n".join(f"{name}: {msg}" for name, msg in errors[:5]))

    def on_apply(self) -> None:
        try:
            game = Path(self.game_var.get().strip())
            selected = self.enabled_mods()
            raw_chain = self.chainload_var.get().strip()
            self.prefs["chainload"] = raw_chain
            self._save_prefs()
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
            eff_order = self._effective_overlay_order() or None
            state = deploy_to_steam(
                game,
                selected,
                self.kit_dir,
                self.data_dir,
                self.loader_dir,
                provider_paths=self._provider_map(),
                chainload_dlls=chainloads,
                overlay_order=eff_order,
                profile_dir=self._active_profile_dir(),
            )
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            if state.get("host_dll"):
                self.append_log(f"Applied version.dll host + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            else:
                self.append_log(f"Applied [{names}] in survival mode to {game} (without version.dll host).")
            if state.get("skipped_mods"):
                self.append_log(f"Skipped pinned native mod(s) on this build: {', '.join(state['skipped_mods'])}")
            if state.get("chainload_dlls"):
                chain_str = ", ".join(state["chainload_dlls"])
                self.chainload_var.set(chain_str)
                self.prefs["chainload"] = chain_str
                self._save_prefs()
                self.append_log(f"Chainload enabled via dt_mods.toml: {chain_str}")
            for note in state.get("warnings", ()):
                self.append_log(f"Notice: {note}")
            if sys.platform.startswith("linux") and state.get("host_dll"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log('Proton prefix not found yet: launch Dirt Town once and re-apply, or set Steam Launch Option -> WINEDLLOVERRIDES="version=n,b" %command%')
            extra_parts: list[str] = []
            if state.get("chainload_dlls"):
                extra_parts.append(f"{len(state['chainload_dlls'])} chainload DLL(s)")
            if state.get("skipped_mods"):
                extra_parts.append(f"{len(state['skipped_mods'])} pinned skipped")
            extra = f" · {' · '.join(extra_parts)}" if extra_parts else ""
            sev = "warning" if state.get("skipped_mods") else "ok"
            self._set_status_msg(f"Applied ({len(state['enabled_mods'])} mod(s) active{extra}). Launch via Steam.", sev)
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            self._set_status_msg(f"Apply failed: {err}", "error")
            messagebox.showerror("Apply Failed", str(err))
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            res = uninstall_from_steam(
                Path(self.game_var.get().strip()),
                self.data_dir,
                profile_dir=self._active_profile_dir(),
            )
            notes: list[str] = []
            if res.get("restored_foreign_host"):
                try:
                    rem = [x for x in parse_chainload_csv(self.chainload_var.get())
                           if x.lower() != PRESERVED_FOREIGN_HOST_NAME.lower()]
                except ValueError:
                    rem = []
                text = ", ".join(rem)
                self.chainload_var.set(text)
                self.prefs["chainload"] = text
                self._save_prefs()
                notes.append("restored previous third-party version.dll")
            if res.get("restored_foreign_winmm"):
                notes.append("restored previous third-party winmm.dll")
            if notes:
                detail = "; ".join(notes)
                self.append_log(f"Removed managed host and mods ({detail}).")
                self._set_status_msg(f"Uninstalled managed mods ({detail}).", "info")
            else:
                self.append_log("Removed version.dll host and managed mods. Game is pure vanilla.")
                self._set_status_msg("Uninstalled mods (vanilla).", "info")
        except Exception as err:
            self.append_log(f"Uninstall failed: {err}")
            self._set_status_msg(f"Uninstall failed: {err}", "error")
            messagebox.showerror("Uninstall Failed", str(err))
        self.refresh_state()

    def on_export_diagnostics(self) -> None:
        raw = self.game_var.get().strip()
        if not raw:
            messagebox.showwarning("Export Diagnostics", "Select the Dirt Town game folder first.")
            return
        dest = filedialog.asksaveasfilename(
            title="Save Offline Diagnostics Bundle",
            defaultextension=".zip",
            initialfile=default_diagnostics_filename(),
            filetypes=[("ZIP archives", "*.zip")],
        )
        if not dest:
            return
        try:
            res = export_diagnostics_bundle(
                Path(raw),
                self.kit_dir,
                self.data_dir,
                self.loader_dir,
                Path(dest),
                profile_dir=self._active_profile_dir(),
            )
            self.append_log(
                f"Exported offline diagnostics ZIP ({len(res.files_included)} files, {res.redactions_total} redactions, self-audit PASS): {res.zip_path}"
            )
            self._set_status_msg(f"Exported offline diagnostics ({res.redactions_total} sensitive items scrubbed).", "ok")
            findings_preview = "\n".join(f"• {f}" for f in res.findings[:6])
            messagebox.showinfo(
                "Offline Diagnostics Exported",
                f"Saved scrubbed support bundle (100% offline — nothing was uploaded):\n{res.zip_path}\n\n"
                f"Files included: {len(res.files_included)} | Sensitive items scrubbed: {res.redactions_total} (Self-audit: PASS)\n"
                f"Never included: save files, Steam login files, screenshots, vendor DLLs.\n\n"
                f"Quick findings:\n{findings_preview}",
            )
        except Exception as err:
            self.append_log(f"Diagnostics export failed: {err}")
            self._set_status_msg(f"Diagnostics export failed: {err}", "error")
            messagebox.showerror("Diagnostics Export Failed", str(err))

    def on_launch(self) -> None:
        try:
            raw = self.game_var.get().strip()
            if sys.platform.startswith("linux") and raw:
                game = Path(raw).expanduser()
                if (game / HOST_DLL_NAME).is_file():
                    try:
                        if ensure_proton_dll_override(game):
                            self.append_log("Verified Proton DLL override (version=native,builtin) for Steam launch.")
                    except (OSError, ValueError):
                        pass
            steam.launch_via_steam()
            self.append_log(f"Requested Steam launch (steam://rungameid/{steam.APP_ID}).")
            self._set_status_msg("Launched Dirt Town via Steam.", "ok")
        except Exception as err:
            self.append_log(f"Launch failed: {err}")
            self._set_status_msg(f"Launch failed: {err}", "error")
            messagebox.showerror("Launch Failed", str(err))


def smoke_test(kit_dir: Path, data_dir: Path, loader_dir: Path) -> int:
    """Create and destroy the tkinter window cleanly without blocking (for CI & packaging checks)."""
    _enable_windows_dpi()
    root = tk.Tk()
    root.withdraw()
    app = TkLoaderApp(root, kit_dir, data_dir, loader_dir)
    root.update_idletasks()
    assert app.status_var.get() == "Ready."
    root.destroy()
    return 0


def run(kit_dir: Path, data_dir: Path, loader_dir: Path) -> int:
    _enable_windows_dpi()
    root = tk.Tk()
    TkLoaderApp(root, kit_dir, data_dir, loader_dir)
    root.mainloop()
    return 0
