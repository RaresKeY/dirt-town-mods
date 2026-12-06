"""Zero-dependency tkinter desktop GUI for portable Windows and standard Python installs."""

from __future__ import annotations

import json
from pathlib import Path
import sys
import tkinter as tk
from tkinter import filedialog, messagebox

from core import (
    ModPackage,
    discover_mods,
    import_mod_zip,
    inspect_game,
    install_to_steam,
    restore_steam,
    stage_copy,
)
import steam


BG = "#141414"
SURFACE = "#1d1d1d"
FIELD = "#121212"
BORDER = "#2e2e2e"
FG = "#e8e8e8"
MUTED = "#a3a3a3"
ACCENT = "#43937e"
ACCENT_ACTIVE = "#3a816e"
BTN = "#242424"
BTN_ACTIVE = "#303030"
UI_FONT = "Segoe UI" if sys.platform == "win32" else "TkDefaultFont"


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


class TkLoaderApp:
    def __init__(self, root: tk.Tk, kit_dir: Path, data_dir: Path, loader_dir: Path):
        self.root = root
        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self.prefs_path = data_dir / "loader-prefs.json"
        self.prefs = self._load_prefs()
        self.mods: list[ModPackage] = []
        self.provider_vars: dict[str, tk.StringVar] = {}

        root.title("Dirt Town Native Mod Loader")
        root.geometry("880x580")
        root.minsize(660, 460)
        root.configure(bg=BG)

        header = tk.Frame(root, bg=SURFACE, padx=16, pady=12, highlightbackground=BORDER, highlightthickness=1)
        header.pack(fill="x")
        tk.Label(header, text="Dirt Town Native Mod Loader", bg=SURFACE, fg=FG, font=(UI_FONT, 12, "bold")).pack(side="left")
        tk.Label(header, text=f"Steam build {steam.BUILD}", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9)).pack(side="right")

        body = tk.Frame(root, bg=BG)
        body.pack(fill="both", expand=True, padx=12, pady=12)

        left = tk.Frame(body, bg=BG, width=220)
        left.pack(side="left", fill="y", padx=(0, 12))
        left.pack_propagate(False)
        tk.Label(left, text="Imported Mods", bg=BG, fg=MUTED, font=(UI_FONT, 9, "bold"), anchor="w").pack(fill="x", pady=(0, 4))
        self.mod_list = tk.Listbox(
            left, bg=FIELD, fg=FG, selectbackground="#353535", selectforeground=FG,
            font=(UI_FONT, 10), borderwidth=0, highlightbackground=BORDER, highlightthickness=1,
            relief="flat", activestyle="none",
        )
        self.mod_list.pack(fill="both", expand=True)
        self.mod_list.bind("<<ListboxSelect>>", lambda _e: self.on_select_mod())
        tk.Button(
            left, text="Import Mod ZIP…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=10, pady=6, cursor="hand2", command=self.on_import,
        ).pack(fill="x", pady=(8, 0))

        right = tk.Frame(body, bg=SURFACE, padx=16, pady=14, highlightbackground=BORDER, highlightthickness=1)
        right.pack(side="left", fill="both", expand=True)

        self.summary_var = tk.StringVar(value="Import a Dirt Town mod ZIP to get started.")
        tk.Label(right, textvariable=self.summary_var, bg=SURFACE, fg=FG, font=(UI_FONT, 10),
                 justify="left", anchor="w", wraplength=580).pack(fill="x")

        games = steam.discover()
        default_game = self.prefs.get("game") or (str(games[0]) if games else "")
        self.game_var = tk.StringVar(value=default_game)
        self.game_var.trace_add("write", lambda *_: self.refresh_state())

        game_row = tk.Frame(right, bg=SURFACE)
        game_row.pack(fill="x", pady=(12, 4))
        tk.Label(game_row, text="Steam game", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            game_row, textvariable=self.game_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 8), ipady=4)
        tk.Button(
            game_row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=10, pady=3, cursor="hand2", command=self.browse_game,
        ).pack(side="left")

        self.badge_var = tk.StringVar(value="Not checked")
        badge_row = tk.Frame(right, bg=SURFACE)
        badge_row.pack(fill="x", pady=(0, 8))
        tk.Label(badge_row, text="Game status", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Label(badge_row, textvariable=self.badge_var, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), anchor="w").pack(side="left")

        self.provider_frame = tk.Frame(right, bg=SURFACE)
        self.provider_frame.pack(fill="x", pady=(2, 8))

        self.log = tk.Text(
            right, bg=FIELD, fg=FG, insertbackground=FG, height=10, font=("Consolas" if sys.platform == "win32" else "TkFixedFont", 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", state="disabled", padx=8, pady=6,
        )
        self.log.pack(fill="both", expand=True, pady=(4, 0))

        footer = tk.Frame(root, bg=SURFACE, padx=14, pady=10, highlightbackground=BORDER, highlightthickness=1)
        footer.pack(fill="x")
        self.restore_btn = tk.Button(
            footer, text="Restore Stock", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=6, cursor="hand2", command=self.on_restore,
        )
        self.restore_btn.pack(side="left")
        self.launch_btn = tk.Button(
            footer, text="Launch via Steam", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=6, cursor="hand2", command=self.on_launch,
        )
        self.launch_btn.pack(side="right", padx=(8, 0))
        self.install_btn = tk.Button(
            footer, text="Install to Steam", bg=ACCENT, fg="#ffffff", activebackground=ACCENT_ACTIVE, activeforeground="#ffffff",
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=6, cursor="hand2", command=self.on_install,
        )
        self.install_btn.pack(side="right", padx=(8, 0))
        self.stage_btn = tk.Button(
            footer, text="Stage Copy…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=6, cursor="hand2", command=self.on_stage,
        )
        self.stage_btn.pack(side="right")

        self.status_var = tk.StringVar(value="Ready.")
        tk.Label(root, textvariable=self.status_var, bg=BG, fg=MUTED, font=(UI_FONT, 9), anchor="w", padx=14, pady=6).pack(fill="x")

        self.reload_mods()
        self.refresh_state()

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

    def append_log(self, msg: str) -> None:
        self.log.configure(state="normal")
        self.log.insert("end", msg + "\n")
        self.log.see("end")
        self.log.configure(state="disabled")

    def current_mod(self) -> ModPackage | None:
        sel = self.mod_list.curselection()
        if sel and 0 <= sel[0] < len(self.mods):
            return self.mods[sel[0]]
        return None

    def reload_mods(self, select_id: str | None = None) -> None:
        self.mods = discover_mods(self.kit_dir, self.data_dir)
        self.mod_list.delete(0, "end")
        for mod in self.mods:
            self.mod_list.insert("end", f"{mod.name} (v{mod.version})")
        if self.mods:
            idx = 0
            if select_id:
                for i, m in enumerate(self.mods):
                    if m.id == select_id:
                        idx = i
                        break
            self.mod_list.selection_set(idx)
        self.on_select_mod()

    def on_select_mod(self) -> None:
        for child in self.provider_frame.winfo_children():
            child.destroy()
        self.provider_vars.clear()
        mod = self.current_mod()
        if mod is None:
            self.summary_var.set("No mod packages imported yet. Click 'Import Mod ZIP…' to add a mod.")
            self.refresh_state()
            return
        self.summary_var.set(f"{mod.summary}\nTarget: Steam App {mod.steam_app_id}, Build {mod.steam_build_id}.")
        for spec in mod.providers:
            var = tk.StringVar(value=self.prefs.get(f"provider:{spec.id}", ""))
            row = tk.Frame(self.provider_frame, bg=SURFACE)
            row.pack(fill="x", pady=3)
            tk.Label(row, text=spec.filename, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
            tk.Entry(
                row, textvariable=var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
                highlightbackground=BORDER, highlightthickness=1, relief="flat",
            ).pack(side="left", fill="x", expand=True, padx=(0, 8), ipady=4)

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
                font=(UI_FONT, 9), relief="flat", padx=10, pady=3, cursor="hand2",
                command=make_pick(var, spec.id, spec.filename),
            ).pack(side="left")
            self.provider_vars[spec.id] = var
        self.refresh_state()

    def browse_game(self) -> None:
        chosen = filedialog.askdirectory(title="Select Steam Dirt Town Folder")
        if chosen:
            self.game_var.set(chosen)

    def refresh_state(self) -> None:
        raw = self.game_var.get().strip()
        self.prefs["game"] = raw
        self._save_prefs()
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        has_mod = self.current_mod() is not None
        self.install_btn.configure(state="normal" if (has_game and has_mod) else "disabled")
        self.stage_btn.configure(state="normal" if (has_game and has_mod) else "disabled")
        if not has_game:
            self.badge_var.set("Select folder containing dirttown.exe")
            self.restore_btn.configure(state="disabled")
            return
        try:
            st = inspect_game(Path(raw), self.data_dir, self.loader_dir)
            btxt = "verified backup ready" if st.backup_verified else "no backup yet"
            if st.state == "stock":
                self.badge_var.set(f"Stock build {steam.BUILD} ({btxt})")
            elif st.state == "modded":
                self.badge_var.set(f"Modded: {st.active_mod_name or st.active_mod_id} ({btxt})")
            else:
                self.badge_var.set(f"Modified / different build ({btxt})")
            self.restore_btn.configure(state="normal" if st.backup_verified else "disabled")
        except Exception as err:
            self.badge_var.set(str(err))
            self.restore_btn.configure(state="disabled")

    def _provider_map(self) -> dict[str, Path | None]:
        out: dict[str, Path | None] = {}
        for pid, var in self.provider_vars.items():
            val = var.get().strip()
            self.prefs[f"provider:{pid}"] = val
            out[pid] = Path(val) if val else None
        self._save_prefs()
        return out

    def on_import(self) -> None:
        chosen = filedialog.askopenfilename(title="Import Dirt Town Mod ZIP", filetypes=[("Mod ZIP", "*.zip")])
        if not chosen:
            return
        try:
            pkg = import_mod_zip(Path(chosen), self.data_dir)
            self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}).")
            self.status_var.set(f"Imported {pkg.name} v{pkg.version}.")
            self.reload_mods(select_id=pkg.id)
        except Exception as err:
            self.append_log(f"Import failed: {err}")
            messagebox.showerror("Import Failed", str(err))

    def on_install(self) -> None:
        mod = self.current_mod()
        if mod is None:
            return
        try:
            game = Path(self.game_var.get().strip())
            state = install_to_steam(game, mod, self.data_dir, self.loader_dir, provider_paths=self._provider_map())
            self.append_log(
                f"Installed {state['mod_name']} v{state['mod_version']} into {game}.\n"
                f"Verified stock backup saved at {state['backup_path']}.\n"
                "Launch Dirt Town through Steam to play."
            )
            self.status_var.set(f"Installed {state['mod_name']}. Launch via Steam.")
        except Exception as err:
            self.append_log(f"Install failed: {err}")
            messagebox.showerror("Install Failed", str(err))
        self.refresh_state()

    def on_restore(self) -> None:
        try:
            restored = restore_steam(Path(self.game_var.get().strip()), self.data_dir)
            self.append_log(f"Restored verified stock {restored}.")
            self.status_var.set("Restored stock Dirt Town executable.")
        except Exception as err:
            self.append_log(f"Restore failed: {err}")
            messagebox.showerror("Restore Failed", str(err))
        self.refresh_state()

    def on_stage(self) -> None:
        mod = self.current_mod()
        if mod is None:
            return
        parent = filedialog.askdirectory(title="Choose Parent Folder for Staged Copy")
        if not parent:
            return
        target = Path(parent) / f"dirt-town-{mod.id}-staged"
        try:
            out = stage_copy(Path(self.game_var.get().strip()), target, mod, self.data_dir, self._provider_map())
            self.append_log(f"Staged patched files to {out}.")
            self.status_var.set(f"Staged copy at {out}.")
        except Exception as err:
            self.append_log(f"Stage failed: {err}")
            messagebox.showerror("Stage Failed", str(err))

    def on_launch(self) -> None:
        try:
            steam.launch_via_steam()
            self.append_log(f"Requested Steam launch (steam://rungameid/{steam.APP_ID}).")
            self.status_var.set("Launched Dirt Town via Steam.")
        except Exception as err:
            self.append_log(f"Launch failed: {err}")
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
