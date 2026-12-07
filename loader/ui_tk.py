"""Zero-dependency tkinter multi-mod desktop GUI for portable Windows and standard Python installs."""

from __future__ import annotations

import json
from pathlib import Path
import sys
import tkinter as tk
from tkinter import filedialog, messagebox

from core import (
    HOST_DLL_NAME,
    INGAME_CONTROL_ID,
    ModPackage,
    ProviderSpec,
    default_enabled_for_mod,
    deploy_to_steam,
    discover_mods,
    ensure_proton_dll_override,
    import_mod_zip,
    inspect_game,
    saved_ingame_choices,
    uninstall_from_steam,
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
        self.mod_check_vars: dict[str, tk.BooleanVar] = {}
        self.provider_vars: dict[str, tk.StringVar] = {}

        root.title("Dirt Town Native Mod Loader")
        root.geometry("880x580")
        root.minsize(660, 460)
        root.configure(bg=BG)

        header = tk.Frame(root, bg=SURFACE, padx=16, pady=12, highlightbackground=BORDER, highlightthickness=1)
        header.pack(fill="x")
        tk.Label(header, text="Dirt Town Native Mod Loader", bg=SURFACE, fg=FG, font=(UI_FONT, 12, "bold")).pack(side="left")
        tk.Label(header, text=f"Runtime Host ABI v1 · Build {steam.BUILD}", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9)).pack(side="right")

        body = tk.Frame(root, bg=BG)
        body.pack(fill="both", expand=True, padx=12, pady=12)

        left = tk.Frame(body, bg=BG, width=260)
        left.pack(side="left", fill="y", padx=(0, 12))
        left.pack_propagate(False)
        tk.Label(left, text="Mods (check to enable)", bg=BG, fg=MUTED, font=(UI_FONT, 9, "bold"), anchor="w").pack(fill="x", pady=(0, 4))
        self.mods_box = tk.Frame(left, bg=FIELD, highlightbackground=BORDER, highlightthickness=1, padx=6, pady=6)
        self.mods_box.pack(fill="both", expand=True)
        tk.Button(
            left, text="Import Mod ZIP…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=10, pady=6, cursor="hand2", command=self.on_import,
        ).pack(fill="x", pady=(8, 0))

        right = tk.Frame(body, bg=SURFACE, padx=16, pady=14, highlightbackground=BORDER, highlightthickness=1)
        right.pack(side="left", fill="both", expand=True)

        self.summary_var = tk.StringVar(
            value="Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam."
        )
        tk.Label(right, textvariable=self.summary_var, bg=SURFACE, fg=FG, font=(UI_FONT, 10),
                 justify="left", anchor="w", wraplength=560).pack(fill="x")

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
        tk.Label(badge_row, text="Status", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Label(badge_row, textvariable=self.badge_var, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), anchor="w").pack(side="left")

        self.provider_frame = tk.Frame(right, bg=SURFACE)
        self.provider_frame.pack(fill="x", pady=(2, 8))

        self.log = tk.Text(
            right, bg=FIELD, fg=FG, insertbackground=FG, height=10,
            font=("Consolas" if sys.platform == "win32" else "TkFixedFont", 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", state="disabled", padx=8, pady=6,
        )
        self.log.pack(fill="both", expand=True, pady=(4, 0))

        footer = tk.Frame(root, bg=SURFACE, padx=14, pady=10, highlightbackground=BORDER, highlightthickness=1)
        footer.pack(fill="x")
        self.uninstall_btn = tk.Button(
            footer, text="Uninstall (Vanilla)", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=6, cursor="hand2", command=self.on_uninstall,
        )
        self.uninstall_btn.pack(side="left")
        self.launch_btn = tk.Button(
            footer, text="Launch via Steam", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=6, cursor="hand2", command=self.on_launch,
        )
        self.launch_btn.pack(side="right", padx=(8, 0))
        self.apply_btn = tk.Button(
            footer, text="Apply to Steam", bg=ACCENT, fg="#ffffff", activebackground=ACCENT_ACTIVE, activeforeground="#ffffff",
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=6, cursor="hand2", command=self.on_apply,
        )
        self.apply_btn.pack(side="right")

        self.status_var = tk.StringVar(value="Ready.")
        tk.Label(root, textvariable=self.status_var, bg=BG, fg=MUTED, font=(UI_FONT, 9), anchor="w", padx=14, pady=6).pack(fill="x")

        self.reload_mods(restore_ingame=True)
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

    def enabled_mods(self) -> list[ModPackage]:
        return [m for m in self.mods if self.mod_check_vars.get(m.id) and self.mod_check_vars[m.id].get()]

    def reload_mods(self, restore_ingame: bool = False) -> None:
        game = self.game_var.get().strip()
        saved = saved_ingame_choices(Path(game).expanduser()) if restore_ingame and game else {}
        self.mods = discover_mods(self.kit_dir, self.data_dir)
        for child in self.mods_box.winfo_children():
            child.destroy()
        self.mod_check_vars.clear()

        if not self.mods:
            tk.Label(
                self.mods_box, text="No mods imported yet.\nClick 'Import Mod ZIP…'.",
                bg=FIELD, fg=MUTED, font=(UI_FONT, 9), justify="left", anchor="w",
            ).pack(fill="x", pady=4)
        else:
            enabled_so_far: list[ModPackage] = []
            for mod in self.mods:
                default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far)
                checked = saved.get(mod.id, bool(self.prefs.get(f"enabled:{mod.id}", default_en)))
                if checked and any(mod.id in m.conflicts or m.id in mod.conflicts for m in enabled_so_far):
                    checked = False
                    self.prefs[f"enabled:{mod.id}"] = False
                if mod.id in saved:
                    self.prefs[f"enabled:{mod.id}"] = checked
                if checked:
                    enabled_so_far.append(mod)
                var = tk.BooleanVar(value=checked)
                self.mod_check_vars[mod.id] = var

                def make_toggle(m: ModPackage, v: tk.BooleanVar):
                    def _t():
                        if v.get():
                            for other in self.mods:
                                if other.id != m.id and (other.id in m.conflicts or m.id in other.conflicts):
                                    ov = self.mod_check_vars.get(other.id)
                                    if ov and ov.get():
                                        ov.set(False)
                                        self.prefs[f"enabled:{other.id}"] = False
                                        self.append_log(f"Unchecked {other.name} (conflicts with {m.name}).")
                                if other.id in m.requires:
                                    ov = self.mod_check_vars.get(other.id)
                                    if ov and not ov.get():
                                        ov.set(True)
                                        self.prefs[f"enabled:{other.id}"] = True
                                        self.append_log(f"Auto-enabled {other.name} (required by {m.name}).")
                        self.prefs[f"enabled:{m.id}"] = bool(v.get())
                        self._save_prefs()
                        conflict_txt = f" · Exclusive with: {', '.join(m.conflicts)}" if m.conflicts else ""
                        req_txt = f" · Requires: {', '.join(m.requires)}" if m.requires else ""
                        if m.shader_pack:
                            atlas_txt = " + 1K GPU atlas" if m.shader_pack.atlas else ""
                            kind_txt = f"Shader pack: mods/{m.id}/ ({len(m.shader_pack.patch_files)} shaders{atlas_txt})"
                        else:
                            kind_txt = f"Plugin: mods/{m.id}/{m.plugin_dll_name}"
                        builds_txt = ", ".join(m.supported_builds) if m.supported_builds else m.steam_build_id
                        build_lbl = "Target builds" if len(m.supported_builds) > 1 else "Target build"
                        self.summary_var.set(
                            f"{m.summary}\n{kind_txt} · {build_lbl} {builds_txt}{req_txt}{conflict_txt}."
                        )
                        self.rebuild_providers()
                    return _t

                cb = tk.Checkbutton(
                    self.mods_box, text=mod.name, variable=var,
                    bg=FIELD, fg=FG, selectcolor=BTN, activebackground=FIELD, activeforeground=FG,
                    font=(UI_FONT, 9), anchor="w", command=make_toggle(mod, var),
                )
                cb.pack(fill="x", pady=2)
            first = self.mods[0]
            first_kind = (
                f"Shader pack: mods/{first.id}/ ({len(first.shader_pack.patch_files)} shaders)"
                if first.shader_pack else f"Plugin: mods/{first.id}/{first.plugin_dll_name}"
            )
            first_builds = ", ".join(first.supported_builds) if first.supported_builds else first.steam_build_id
            first_lbl = "Target builds" if len(first.supported_builds) > 1 else "Target build"
            self.summary_var.set(f"{first.summary}\n{first_kind} · {first_lbl} {first_builds}.")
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
                width=max(16, len(spec.filename) + 1), anchor="w",
            ).pack(side="left")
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
        self.apply_btn.configure(state="normal" if has_game else "disabled")
        if not has_game:
            self.badge_var.set("Select folder containing dirttown.exe")
            self.uninstall_btn.configure(state="disabled")
            return
        try:
            st = inspect_game(Path(raw), self.kit_dir, self.loader_dir)
            exe_txt = f"Stock build {st.build_id}" if st.exe_is_stock else "Different/modified exe"
            if st.host_installed:
                mods_txt = ", ".join(st.active_mods) if st.active_mods else "host only"
                self.badge_var.set(f"{exe_txt} · Host active ({mods_txt})")
            else:
                self.badge_var.set(f"{exe_txt} · Vanilla (host not installed)")
            self.uninstall_btn.configure(state="normal" if (st.host_installed or st.active_mods) else "disabled")
        except Exception as err:
            self.badge_var.set(str(err))
            self.uninstall_btn.configure(state="disabled")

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
            if pkg.id != INGAME_CONTROL_ID:
                self.prefs[f"enabled:{pkg.id}"] = True
            self._save_prefs()
            self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}).")
            self.status_var.set(f"Imported {pkg.name} v{pkg.version}.")
            self.reload_mods()
        except Exception as err:
            self.append_log(f"Import failed: {err}")
            messagebox.showerror("Import Failed", str(err))

    def on_apply(self) -> None:
        try:
            game = Path(self.game_var.get().strip())
            selected = self.enabled_mods()
            state = deploy_to_steam(
                game, selected, self.kit_dir, self.data_dir, self.loader_dir,
                provider_paths=self._provider_map(),
            )
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            self.append_log(f"Applied version.dll host + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            if sys.platform.startswith("linux"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log('Proton prefix not found yet: launch Dirt Town once and re-apply, or set Steam Launch Option -> WINEDLLOVERRIDES="version=n,b" %command%')
            self.status_var.set(f"Applied ({len(state['enabled_mods'])} mod(s) active). Launch via Steam.")
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            messagebox.showerror("Apply Failed", str(err))
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            uninstall_from_steam(Path(self.game_var.get().strip()), self.data_dir)
            self.append_log("Removed version.dll host and managed mods. Game is pure vanilla.")
            self.status_var.set("Uninstalled mods (vanilla).")
        except Exception as err:
            self.append_log(f"Uninstall failed: {err}")
            messagebox.showerror("Uninstall Failed", str(err))
        self.refresh_state()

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
