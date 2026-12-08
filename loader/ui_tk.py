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
    PRESERVED_FOREIGN_HOST_NAME,
    ModPackage,
    ProviderSpec,
    default_enabled_for_mod,
    deploy_to_steam,
    discover_mods,
    ensure_proton_dll_override,
    format_game_status,
    format_mod_summary,
    import_mod_zip,
    inspect_game,
    parse_chainload_csv,
    reconcile_mod_selection,
    saved_ingame_choices,
    uninstall_from_steam,
)
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle
import steam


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
BTN = "#252525"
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
        root.geometry("1040x700")
        root.minsize(780, 580)
        root.configure(bg=BG)

        header = tk.Frame(root, bg=HEADER, padx=14, pady=10)
        header.pack(fill="x")
        tk.Label(header, text="Dirt Town Native Mod Loader", bg=HEADER, fg=FG, font=(UI_FONT, 11, "bold")).pack(side="left")
        tk.Label(header, text=f"Runtime Host ABI v1 · Build {steam.BUILD}", bg=HEADER, fg=MUTED, font=(UI_FONT, 9)).pack(side="right")
        tk.Frame(root, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(root, bg=BG)
        body.pack(fill="both", expand=True)

        left = tk.Frame(body, bg=BG, width=272, padx=10, pady=10)
        left.pack(side="left", fill="y")
        left.pack_propagate(False)
        mod_hdr = tk.Frame(left, bg=BG)
        mod_hdr.pack(fill="x", pady=(0, 6))
        tk.Label(mod_hdr, text="MODS", bg=BG, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(side="left")
        self.count_var = tk.StringVar(value="0 / 0 enabled")
        tk.Label(mod_hdr, textvariable=self.count_var, bg=BG, fg=GOOD, font=(UI_FONT, 8, "bold"), anchor="e").pack(side="right")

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

        tk.Frame(left, bg=BORDER, height=1).pack(fill="x", pady=(8, 8))
        tk.Button(
            left, text="Import Mod ZIP…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=6, cursor="hand2", command=self.on_import,
        ).pack(fill="x")

        tk.Frame(body, bg=BORDER, width=1).pack(side="left", fill="y")

        right = tk.Frame(body, bg=SURFACE, padx=16, pady=12)
        right.pack(side="left", fill="both", expand=True)

        self.summary_var = tk.StringVar(
            value="Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam."
        )
        self.summary_lbl = tk.Label(
            right, textvariable=self.summary_var, bg=SURFACE, fg="#cccccc", font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=540,
        )
        self.summary_lbl.pack(fill="x")
        tk.Frame(right, bg=BORDER, height=1).pack(fill="x", pady=(10, 10))

        games = steam.discover()
        default_game = self.prefs.get("game") or (str(games[0]) if games else "")
        self.game_var = tk.StringVar(value=default_game)
        self.game_var.trace_add("write", lambda *_: self.refresh_state())

        game_row = tk.Frame(right, bg=SURFACE)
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

        self.chainload_var = tk.StringVar(value=str(self.prefs.get("chainload", "")))
        chain_row = tk.Frame(right, bg=SURFACE)
        chain_row.pack(fill="x", pady=(2, 4))
        tk.Label(chain_row, text="Chainload", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            chain_row, textvariable=self.chainload_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 8), ipady=4)
        tk.Button(
            chain_row, text="Add DLL", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=10, pady=3, cursor="hand2", command=self.browse_chainload,
        ).pack(side="left")

        self.badge_var = tk.StringVar(value="Not checked")
        badge_row = tk.Frame(right, bg=SURFACE)
        badge_row.pack(fill="x", pady=(0, 8))
        tk.Label(badge_row, text="Status", bg=SURFACE, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="nw").pack(side="left")
        self.badge_lbl = tk.Label(
            badge_row, textvariable=self.badge_var, bg=SURFACE, fg=MUTED, font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=420,
        )
        self.badge_lbl.pack(side="left", fill="x", expand=True)

        self.provider_frame = tk.Frame(right, bg=SURFACE)
        self.provider_frame.pack(fill="x", pady=(0, 8))

        tk.Label(right, text="DEPLOYMENT LOG", bg=SURFACE, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(fill="x", pady=(2, 4))
        self.log = tk.Text(
            right, bg=FIELD, fg="#d2d2d2", insertbackground=FG, height=9,
            font=("Consolas" if sys.platform == "win32" else "TkFixedFont", 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", state="disabled", padx=8, pady=6,
        )
        self.log.pack(fill="both", expand=True)

        def _sync_wrap(event) -> None:
            w = max(220, event.width - 36)
            self.summary_lbl.configure(wraplength=w)
            self.badge_lbl.configure(wraplength=max(160, w - 115))

        right.bind("<Configure>", _sync_wrap)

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
        tk.Label(root, textvariable=self.status_var, bg="#161616", fg=MUTED, font=(UI_FONT, 9), anchor="w", padx=14, pady=6).pack(fill="x")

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
                bg=BG, fg=MUTED, font=(UI_FONT, 9), justify="left", anchor="w",
            ).pack(fill="x", pady=4)
            self.count_var.set("0 / 0 enabled")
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
                            self.status_var.set(tnotes[-1])
                        for other in self.mods:
                            ov = self.mod_check_vars.get(other.id)
                            en = other.id in new_enabled
                            if ov:
                                ov.set(en)
                            self.prefs[f"enabled:{other.id}"] = en
                        self._save_prefs()
                        self.count_var.set(f"{len(self.enabled_mods())} / {len(self.mods)} enabled")
                        enabled_ids = {mod.id for mod in self.mods if self.vars.get(mod.id) and self.vars[mod.id].get()}
                        self.summary_var.set(format_mod_summary(m, mods=self.mods, enabled_ids=enabled_ids))
                        self.rebuild_providers()
                    return _t

                cb = tk.Checkbutton(
                    self.mods_box, text=mod.name, variable=var,
                    bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground="#222222", activeforeground=FG,
                    font=(UI_FONT, 9), anchor="w", padx=4, pady=3, highlightthickness=0, command=make_toggle(mod, var),
                )
                cb.pack(fill="x", pady=1)
            self.count_var.set(f"{len(self.enabled_mods())} / {len(self.mods)} enabled")
            enabled_ids = {mod.id for mod in self.mods if self.vars.get(mod.id) and self.vars[mod.id].get()}
            self.summary_var.set(format_mod_summary(self.mods[0], mods=self.mods, enabled_ids=enabled_ids))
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

    def browse_game(self) -> None:
        chosen = filedialog.askdirectory(title="Select Steam Dirt Town Folder")
        if chosen:
            self.game_var.set(chosen)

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
            self.status_var.set("Place chainload DLLs directly beside dirttown.exe first.")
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

    def refresh_state(self) -> None:
        raw = self.game_var.get().strip()
        self.prefs["game"] = raw
        self._save_prefs()
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        self.apply_btn.configure(state="normal" if has_game else "disabled")
        if not has_game:
            self.badge_var.set("Select folder containing dirttown.exe")
            self.badge_lbl.configure(fg=WARN)
            self.uninstall_btn.configure(state="disabled")
            return
        try:
            st = inspect_game(Path(raw), self.kit_dir, self.loader_dir)
            self.badge_var.set(format_game_status(st))
            self.badge_lbl.configure(fg=(GOOD if st.exe_is_stock else WARN) if st.host_installed else (MUTED if st.exe_is_stock else WARN))
            if st.chainload_dlls and not self.chainload_var.get().strip():
                self.chainload_var.set(", ".join(st.chainload_dlls))
            self.uninstall_btn.configure(state="normal" if (st.host_installed or st.active_mods) else "disabled")
        except Exception as err:
            self.badge_var.set(str(err))
            self.badge_lbl.configure(fg=ERR)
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
            raw_chain = self.chainload_var.get().strip()
            self.prefs["chainload"] = raw_chain
            self._save_prefs()
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
            state = deploy_to_steam(
                game, selected, self.kit_dir, self.data_dir, self.loader_dir,
                provider_paths=self._provider_map(),
                chainload_dlls=chainloads,
            )
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            self.append_log(f"Applied version.dll host + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            if state.get("chainload_dlls"):
                chain_str = ", ".join(state["chainload_dlls"])
                self.chainload_var.set(chain_str)
                self.prefs["chainload"] = chain_str
                self._save_prefs()
                self.append_log(f"Chainload enabled via dt_mods.toml: {chain_str}")
            for note in state.get("warnings", ()):
                self.append_log(f"Notice: {note}")
            if sys.platform.startswith("linux"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log('Proton prefix not found yet: launch Dirt Town once and re-apply, or set Steam Launch Option -> WINEDLLOVERRIDES="version=n,b" %command%')
            extra = f" · {len(state['chainload_dlls'])} chainload DLL(s)" if state.get("chainload_dlls") else ""
            self.status_var.set(f"Applied ({len(state['enabled_mods'])} mod(s) active{extra}). Launch via Steam.")
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            messagebox.showerror("Apply Failed", str(err))
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            res = uninstall_from_steam(Path(self.game_var.get().strip()), self.data_dir)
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
                self.append_log("Removed our version.dll host and managed mods; restored previous third-party version.dll.")
                self.status_var.set("Uninstalled our mods (previous third-party version.dll restored).")
            else:
                self.append_log("Removed version.dll host and managed mods. Game is pure vanilla.")
                self.status_var.set("Uninstalled mods (vanilla).")
        except Exception as err:
            self.append_log(f"Uninstall failed: {err}")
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
            res = export_diagnostics_bundle(Path(raw), self.kit_dir, self.data_dir, self.loader_dir, Path(dest))
            self.append_log(
                f"Exported offline diagnostics ZIP ({len(res.files_included)} files, {res.redactions_total} redactions, self-audit PASS): {res.zip_path}"
            )
            self.status_var.set(f"Exported offline diagnostics ({res.redactions_total} sensitive items scrubbed).")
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
