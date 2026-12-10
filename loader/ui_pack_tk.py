"""Stdlib tkinter Modpack Export, Share Code, and Import Trust Preview dialogs."""

from __future__ import annotations

import sys
import tkinter as tk
from typing import Any, Callable

from core import (
    MOD_KIND_LABELS,
    MULTIPLAYER_SHORT_LABELS,
    ModPackage,
)
from theme import MP_BADGE_COLORS

try:
    import packs as _packs_mod
except ImportError:  # pragma: no cover - optional while packs.py merges from sibling worktree
    _packs_mod = None  # type: ignore[assignment]


BG = "#181818"
HEADER = "#191919"
SURFACE = "#1e1e1e"
FIELD = "#141414"
BTN = "#252525"
BTN_ACTIVE = "#303030"
BORDER = "#2d2d2d"
FG = "#ececec"
MUTED = "#9e9e9e"
ACCENT = "#e6e6e6"
ACCENT_FG = "#181818"
ACCENT_ACTIVE = "#ffffff"
CHECK_BG = "#2c4a37"
GOOD = "#8fc29d"
WARN = "#dfba7c"
ERR = "#ee8f89"
INFO = "#8cb4d6"
UI_FONT = "Segoe UI" if sys.platform == "win32" else "TkDefaultFont"
MONO_FONT = "Consolas" if sys.platform == "win32" else "TkFixedFont"

PACK_ZIP_SUFFIX = getattr(_packs_mod, "PACK_ZIP_SUFFIX", ".dtpack.zip")
PRESET_FILE_SUFFIX = getattr(_packs_mod, "PRESET_FILE_SUFFIX", ".dtpreset.json")
SHARE_CODE_PREFIX = getattr(_packs_mod, "SHARE_CODE_PREFIX", "DTPACK1:")

_PACK_MP_LABELS: dict[str, str] = {
    **MULTIPLAYER_SHORT_LABELS,
    "solo_only": "Solo Only",
}
_PACK_MP_COLORS: dict[str, tuple[str, str, str]] = {
    **MP_BADGE_COLORS,
    "solo_only": MP_BADGE_COLORS.get("solo_only") or MP_BADGE_COLORS.get("unsynced", MP_BADGE_COLORS["all_players"]),
}

_STATUS_BADGE_META: dict[str, tuple[str, str, str]] = {
    "exact_match": ("Exact Match", "#1c2b23", GOOD),
    "new_bundled": ("Bundled (New)", "#1d2735", INFO),
    "version_mismatch": ("Version/Hash Diff", "#332a1b", WARN),
    "missing": ("Missing", "#382121", ERR),
}


def _get_packs_module():
    global _packs_mod
    if _packs_mod is None:
        try:
            import packs as loaded  # type: ignore[import-not-found]
            _packs_mod = loaded
        except ImportError:
            return None
    return _packs_mod


def _canonical_mp_scope(scope: str) -> str:
    mod = _get_packs_module()
    if mod is not None and hasattr(mod, "canonical_mp_scope"):
        return str(mod.canonical_mp_scope(scope))
    low = (scope or "").strip().lower()
    if low == "client_only":
        return "client_only"
    if low in ("unsynced", "solo_only"):
        return "solo_only"
    return "all_players"


def _is_share_code(text: str) -> bool:
    mod = _get_packs_module()
    if mod is not None and hasattr(mod, "is_share_code"):
        return bool(mod.is_share_code(text))
    raw = (text or "").strip()
    return (
        raw.startswith(SHARE_CODE_PREFIX)
        and len(raw) > len(SHARE_CODE_PREFIX)
        and not any(ch.isspace() for ch in raw)
    )


def _format_bytes(num_bytes: int) -> str:
    n = max(0, int(num_bytes))
    if n < 1024:
        return f"{n} B"
    if n < 1024 * 1024:
        return f"{n / 1024.0:.1f} KB"
    return f"{n / (1024.0 * 1024.0):.2f} MB"


def _sanitize_profile_default(raw: str) -> str:
    cleaned = "".join(ch if (ch.isalnum() or ch in " _.-") else " " for ch in (raw or "")).strip()
    cleaned = " ".join(cleaned.split())
    if not cleaned or cleaned.lower() == "default" or not cleaned[0].isalnum():
        return "Imported Pack"
    return cleaned[:64]


def _bind_canvas_mousewheel(canvas: tk.Canvas, *widgets: tk.Misc) -> None:
    def _on_wheel(event) -> str:
        top, bottom = canvas.yview()
        if top <= 0.0 and bottom >= 1.0:
            return "break"
        num = getattr(event, "num", None)
        if num == 4:
            delta = -2
        elif num == 5:
            delta = 2
        else:
            raw = getattr(event, "delta", 0)
            if raw == 0:
                return "break"
            delta = -1 if raw > 0 else 1
        canvas.yview_scroll(delta, "units")
        return "break"

    for w in widgets:
        w.bind("<MouseWheel>", _on_wheel, add="+")
        w.bind("<Button-4>", _on_wheel, add="+")
        w.bind("<Button-5>", _on_wheel, add="+")


class TkPackExportDialog(tk.Toplevel):
    """Modal dark dialog for exporting a Modpack ZIP, Modlist Preset, or Share Code."""

    def __init__(
        self,
        parent: tk.Misc,
        mods: list[ModPackage],
        enabled_ids: set[str] | list[str],
        *,
        default_name: str = "",
        default_mode: str = "zip",
        game_build: str = "",
        steam_branch: str = "",
        on_copy_share_code: Callable[[dict[str, Any]], str | None] | None = None,
    ) -> None:
        super().__init__(parent)
        self.win = self
        self._mods = list(mods)
        self._enabled_ids = set(enabled_ids)
        self._game_build = game_build
        self._steam_branch = steam_branch
        self._on_copy_share_code = on_copy_share_code

        self.accepted: bool = False
        self.result: dict[str, Any] | None = None
        self.last_share_code: str = ""

        self.title("Export Modpack / Preset")
        self.geometry("600x500")
        self.minsize(520, 440)
        self.configure(bg=BG)
        self.transient(parent)

        # Header
        hdr = tk.Frame(self, bg=HEADER, padx=14, pady=10)
        hdr.pack(fill="x")
        tk.Label(
            hdr, text="Export Modpack / Preset", bg=HEADER, fg=FG,
            font=(UI_FONT, 11, "bold"), anchor="w",
        ).pack(side="left")
        meta_parts: list[str] = []
        if steam_branch:
            meta_parts.append(steam_branch.capitalize())
        if game_build:
            meta_parts.append(f"Build {game_build}")
        if meta_parts:
            tk.Label(
                hdr, text=" · ".join(meta_parts), bg=HEADER, fg=MUTED,
                font=(UI_FONT, 8), anchor="e",
            ).pack(side="right")
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(self, bg=BG, padx=14, pady=12)
        body.pack(fill="both", expand=True)

        # Format selection
        tk.Label(
            body, text="EXPORT FORMAT", bg=BG, fg=MUTED,
            font=(UI_FONT, 8, "bold"), anchor="w",
        ).pack(fill="x", pady=(0, 4))

        mode_box = tk.Frame(
            body, bg=SURFACE, highlightbackground=BORDER, highlightthickness=1, padx=10, pady=8,
        )
        mode_box.pack(fill="x", pady=(0, 10))

        init_mode = default_mode if default_mode in ("zip", "preset", "share_code") else "zip"
        self.mode_var = tk.StringVar(value=init_mode)
        self.mode_var.trace_add("write", lambda *_: self._sync_ui())

        mode_specs = (
            ("zip", f"Modpack ZIP ({PACK_ZIP_SUFFIX}) — bundles selected mods for offline sharing"),
            ("preset", f"Modlist Preset ({PRESET_FILE_SUFFIX}) — lightweight manifest, no bundled files"),
            ("share_code", f"Share Code ({SHARE_CODE_PREFIX}...) — compact text code copied to clipboard"),
        )
        self.mode_buttons: dict[str, tk.Radiobutton] = {}
        for key, label in mode_specs:
            rb = tk.Radiobutton(
                mode_box,
                text=label,
                variable=self.mode_var,
                value=key,
                bg=SURFACE,
                fg=FG,
                selectcolor=CHECK_BG,
                activebackground=SURFACE,
                activeforeground=FG,
                font=(UI_FONT, 9),
                anchor="w",
                highlightthickness=0,
                bd=0,
                cursor="hand2",
            )
            rb.pack(fill="x", pady=1)
            self.mode_buttons[key] = rb

        # Metadata fields
        form = tk.Frame(body, bg=BG)
        form.pack(fill="x", pady=(0, 8))

        name_row = tk.Frame(form, bg=BG)
        name_row.pack(fill="x", pady=(0, 6))
        tk.Label(name_row, text="Pack name", bg=BG, fg=MUTED, font=(UI_FONT, 9), width=12, anchor="w").pack(side="left")
        self.name_var = tk.StringVar(value=(default_name or "").strip() or "Dirt Town Modpack")
        self.name_entry = tk.Entry(
            name_row, textvariable=self.name_var, bg=FIELD, fg=FG, insertbackground=FG,
            font=(UI_FONT, 9), highlightbackground=BORDER, highlightthickness=1, relief="flat",
        )
        self.name_entry.pack(side="left", fill="x", expand=True, ipady=3)

        desc_row = tk.Frame(form, bg=BG)
        desc_row.pack(fill="x", pady=(0, 6))
        tk.Label(desc_row, text="Description", bg=BG, fg=MUTED, font=(UI_FONT, 9), width=12, anchor="w").pack(side="left")
        self.description_var = tk.StringVar(value="")
        self.description_entry = tk.Entry(
            desc_row, textvariable=self.description_var, bg=FIELD, fg=FG, insertbackground=FG,
            font=(UI_FONT, 9), highlightbackground=BORDER, highlightthickness=1, relief="flat",
        )
        self.description_entry.pack(side="left", fill="x", expand=True, ipady=3)

        author_row = tk.Frame(form, bg=BG)
        author_row.pack(fill="x")
        tk.Label(author_row, text="Author", bg=BG, fg=MUTED, font=(UI_FONT, 9), width=12, anchor="w").pack(side="left")
        self.author_var = tk.StringVar(value="")
        self.author_entry = tk.Entry(
            author_row, textvariable=self.author_var, bg=FIELD, fg=FG, insertbackground=FG,
            font=(UI_FONT, 9), highlightbackground=BORDER, highlightthickness=1, relief="flat",
        )
        self.author_entry.pack(side="left", fill="x", expand=True, ipady=3)

        tk.Frame(body, bg=BORDER, height=1).pack(fill="x", pady=(10, 8))

        # Options
        opts_box = tk.Frame(body, bg=BG)
        opts_box.pack(fill="x")

        self.coop_only_var = tk.BooleanVar(value=False)
        self.coop_only_var.trace_add("write", lambda *_: self._sync_ui())
        self.coop_only_cb = tk.Checkbutton(
            opts_box,
            text="Co-op Required Only (All Players + deps)",
            variable=self.coop_only_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0, cursor="hand2",
        )
        self.coop_only_cb.pack(fill="x", pady=1)

        self.omit_media_var = tk.BooleanVar(value=True)
        self.omit_media_cb = tk.Checkbutton(
            opts_box,
            text="Omit preview media (smaller ZIP)",
            variable=self.omit_media_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            disabledforeground="#666666",
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0, cursor="hand2",
        )
        self.omit_media_cb.pack(fill="x", pady=1)

        self.include_configs_var = tk.BooleanVar(value=False)
        self.include_configs_cb = tk.Checkbutton(
            opts_box,
            text="Include scrubbed configs",
            variable=self.include_configs_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0, cursor="hand2",
        )
        self.include_configs_cb.pack(fill="x", pady=1)

        # Live included-mod count preview
        self.preview_frame = tk.Frame(
            body, bg=SURFACE, highlightbackground=BORDER, highlightthickness=1, padx=10, pady=8,
        )
        self.preview_frame.pack(fill="x", pady=(10, 0))
        self.preview_var = tk.StringVar(value="")
        self.preview_lbl = tk.Label(
            self.preview_frame, textvariable=self.preview_var, bg=SURFACE, fg=GOOD,
            font=(UI_FONT, 9, "bold"), anchor="w", justify="left",
        )
        self.preview_lbl.pack(fill="x")
        self.preview_detail_var = tk.StringVar(value="")
        self.preview_detail_lbl = tk.Label(
            self.preview_frame, textvariable=self.preview_detail_var, bg=SURFACE, fg=MUTED,
            font=(UI_FONT, 8), anchor="w", justify="left", wraplength=540,
        )
        self.preview_detail_lbl.pack(fill="x", pady=(2, 0))
        tk.Label(
            self.preview_frame,
            text="Configs are privacy-scrubbed before export. Vendor DLLs (e.g. DLSS/FSR) are never bundled.",
            bg=SURFACE, fg="#7c7c7c", font=(UI_FONT, 8), anchor="w", justify="left", wraplength=540,
        ).pack(fill="x", pady=(4, 0))

        # Inline Share Code output strip (shown in share_code mode)
        self.share_code_frame = tk.Frame(body, bg=BG)
        code_bar = tk.Frame(self.share_code_frame, bg=BG)
        code_bar.pack(fill="x", pady=(8, 3))
        tk.Label(code_bar, text="SHARE CODE", bg=BG, fg=MUTED, font=(UI_FONT, 8, "bold")).pack(side="left")
        self.copy_code_btn = tk.Button(
            code_bar, text="Copy to Clipboard", bg=BTN, fg=FG,
            activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=8, pady=1, cursor="hand2", state="disabled", command=self.copy_last_share_code,
        )
        self.copy_code_btn.pack(side="right")
        self.share_code_var = tk.StringVar(value="")
        self.share_code_entry = tk.Entry(
            self.share_code_frame, textvariable=self.share_code_var, state="readonly",
            readonlybackground=FIELD, fg=FG, font=(MONO_FONT, 8),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        )
        self.share_code_entry.pack(fill="x", ipady=3)

        self.status_var = tk.StringVar(value="")
        self.status_lbl = tk.Label(body, textvariable=self.status_var, bg=BG, fg=MUTED, font=(UI_FONT, 8), anchor="w")
        self.status_lbl.pack(fill="x", pady=(6, 0))

        # Footer
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")
        footer = tk.Frame(self, bg=HEADER, padx=14, pady=10)
        footer.pack(fill="x")

        self.cancel_btn = tk.Button(
            footer, text="Cancel", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self._on_cancel,
        )
        self.cancel_btn.pack(side="right", padx=(6, 0))

        self.export_btn = tk.Button(
            footer, text="Export Modpack ZIP…", bg=ACCENT, fg=ACCENT_FG,
            activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=4, cursor="hand2",
            command=self.confirm,
        )
        self.export_btn.pack(side="right")

        self.bind("<Escape>", lambda _e: self._on_cancel())
        self._sync_ui()

    def included_mods(self) -> tuple[list[ModPackage], list[ModPackage]]:
        """Return (included, excluded) enabled mods under the current co-op filter setting."""
        selected = [m for m in self._mods if m.id in self._enabled_ids]
        if not self.coop_only_var.get():
            return selected, []
        by_id = {m.id: m for m in self._mods}
        keep_ids: set[str] = {
            m.id for m in selected if _canonical_mp_scope(m.multiplayer.scope) == "all_players"
        }
        queue = list(keep_ids)
        while queue:
            mid = queue.pop()
            mod = by_id.get(mid)
            if mod is None:
                continue
            for dep in getattr(mod, "requires", ()):
                if dep in by_id and dep not in keep_ids:
                    keep_ids.add(dep)
                    queue.append(dep)
        included = [m for m in self._mods if m.id in keep_ids]
        excluded = [m for m in selected if m.id not in keep_ids]
        return included, excluded

    def export_options(self) -> dict[str, Any]:
        """Return current export selections cleanly for callers and headless tests."""
        if self.result is not None and not self.winfo_exists():
            return dict(self.result)
        included, excluded = self.included_mods()
        mode = self.mode_var.get()
        return {
            "mode": mode,
            "name": self.name_var.get().strip() or "Dirt Town Modpack",
            "description": self.description_var.get().strip(),
            "author": self.author_var.get().strip(),
            "coop_only": bool(self.coop_only_var.get()),
            "omit_media": bool(self.omit_media_var.get()) if mode == "zip" else True,
            "include_configs": bool(self.include_configs_var.get()),
            "included_mod_ids": [m.id for m in included],
            "excluded_mod_ids": [m.id for m in excluded],
        }

    def copy_to_clipboard(self, text: str) -> bool:
        if not text:
            return False
        try:
            self.clipboard_clear()
            self.clipboard_append(text)
            self.update_idletasks()
            return True
        except tk.TclError:
            return False

    def copy_last_share_code(self) -> bool:
        if not self.last_share_code:
            return False
        copied = self.copy_to_clipboard(self.last_share_code)
        if copied:
            self.status_var.set(f"Copied share code to clipboard ({len(self.last_share_code)} chars).")
            self.status_lbl.configure(fg=GOOD)
        return copied

    def _sync_ui(self) -> None:
        mode = self.mode_var.get()
        is_zip = mode == "zip"
        self.omit_media_cb.configure(state="normal" if is_zip else "disabled")

        btn_labels = {
            "zip": "Export Modpack ZIP…",
            "preset": "Export Preset JSON…",
            "share_code": "Generate & Copy Share Code",
        }
        self.export_btn.configure(text=btn_labels.get(mode, "Export…"))

        self.share_code_frame.pack_forget()
        if mode == "share_code":
            self.share_code_frame.pack(fill="x", before=self.status_lbl)

        included, excluded = self.included_mods()
        total_enabled = len([m for m in self._mods if m.id in self._enabled_ids])
        if not included:
            if self.coop_only_var.get() and total_enabled > 0:
                self.preview_var.set(f"0 / {total_enabled} enabled mod(s) included — no All-Players mods enabled")
            else:
                self.preview_var.set("0 mods enabled — enable at least one mod to export")
            self.preview_lbl.configure(fg=WARN)
            self.preview_detail_var.set("")
            self.export_btn.configure(state="disabled")
            return

        self.export_btn.configure(state="normal")
        if self.coop_only_var.get() and excluded:
            self.preview_var.set(
                f"{len(included)} / {total_enabled} enabled mod(s) included ({len(excluded)} client/solo excluded)"
            )
        else:
            self.preview_var.set(f"{len(included)} mod(s) included")
        self.preview_lbl.configure(fg=GOOD)

        all_p = sum(1 for m in included if _canonical_mp_scope(m.multiplayer.scope) == "all_players")
        cli_p = sum(1 for m in included if _canonical_mp_scope(m.multiplayer.scope) == "client_only")
        solo_p = sum(1 for m in included if _canonical_mp_scope(m.multiplayer.scope) == "solo_only")
        counts_txt = f"Breakdown: {all_p} all-players, {cli_p} client-only"
        if solo_p:
            counts_txt += f", {solo_p} solo-only"
        names = [m.name for m in included[:6]]
        if len(included) > 6:
            names.append(f"+{len(included) - 6} more")
        self.preview_detail_var.set(f"{counts_txt}  ·  {', '.join(names)}")

    def confirm(self) -> bool:
        opts = self.export_options()
        if not opts["included_mod_ids"]:
            self.status_var.set("Enable at least one matching mod before exporting.")
            self.status_lbl.configure(fg=WARN)
            return False

        if opts["mode"] == "share_code" and self._on_copy_share_code is not None:
            try:
                code = self._on_copy_share_code(opts)
            except Exception as err:
                self.status_var.set(f"Share code export failed: {err}")
                self.status_lbl.configure(fg=ERR)
                return False
            if code:
                self.last_share_code = code
                self.share_code_var.set(code)
                self.copy_code_btn.configure(state="normal")
                copied = self.copy_to_clipboard(code)
                self.accepted = True
                self.result = opts
                self.status_var.set(
                    f"Share code copied to clipboard ({len(code)} chars)."
                    if copied
                    else f"Share code generated ({len(code)} chars)."
                )
                self.status_lbl.configure(fg=GOOD)
                self.cancel_btn.configure(text="Close")
                return True
            return False

        self.accepted = True
        self.result = opts
        self.destroy()
        return True

    def _on_cancel(self) -> None:
        self.accepted = False
        self.destroy()

    def show_modal(self) -> bool:
        self.grab_set()
        self.master.wait_window(self)
        return self.accepted


class TkPackImportPreviewDialog(tk.Toplevel):
    """Modal dark Trust & Diff Preview dialog shown before importing any modpack, preset, or share code."""

    def __init__(
        self,
        parent: tk.Misc,
        inspection: Any,
        *,
        existing_profiles: set[str] | list[str] | None = None,
    ) -> None:
        super().__init__(parent)
        self.win = self
        self.inspection = inspection
        self._existing_profiles = set(existing_profiles or ())

        self.accepted: bool = False
        self.result: dict[str, Any] | None = None
        self.mod_vars: dict[str, tk.BooleanVar] = {}
        self._mod_rows: dict[str, dict[str, Any]] = {}
        self._auto_unchecked_client_ids: set[str] = set()

        pack_name = getattr(inspection, "name", "") or "Modpack"
        self.title(f"Import Modpack — {pack_name}")
        self.geometry("760x620")
        self.minsize(620, 480)
        self.configure(bg=BG)
        self.transient(parent)

        # Header metadata
        hdr = tk.Frame(self, bg=HEADER, padx=14, pady=10)
        hdr.pack(fill="x")
        top_row = tk.Frame(hdr, bg=HEADER)
        top_row.pack(fill="x")
        self.title_lbl = tk.Label(
            top_row, text=pack_name, bg=HEADER, fg=FG,
            font=(UI_FONT, 11, "bold"), anchor="w",
        )
        self.title_lbl.pack(side="left", fill="x", expand=True)

        mode_raw = str(getattr(inspection, "mode", "") or "")
        src_kind = str(getattr(inspection, "source_kind", "") or "")
        mode_map = {
            "bundled": "Bundled Modpack",
            "zip": "Bundled Modpack",
            "preset": "Modlist Preset",
            "share_code": "Share Code",
        }
        mode_label = "Share Code" if src_kind == "share_code" else mode_map.get(mode_raw, mode_raw or "Modpack")
        mods_seq = tuple(getattr(inspection, "mods", ()) or ())
        configs_seq = tuple(getattr(inspection, "configs", ()) or ())
        meta_parts = [mode_label, f"{len(mods_seq)} mod(s)"]
        if configs_seq:
            meta_parts.append(f"{len(configs_seq)} config(s)")
        game_build = str(getattr(inspection, "game_build", "") or "")
        steam_branch = str(getattr(inspection, "steam_branch", "") or "")
        if steam_branch:
            meta_parts.append(steam_branch.capitalize())
        if game_build:
            meta_parts.append(f"Build {game_build}")
        author = str(getattr(inspection, "author", "") or "")
        if author:
            meta_parts.append(f"by {author}")

        self.meta_var = tk.StringVar(value=" · ".join(meta_parts))
        self.meta_lbl = tk.Label(
            hdr, textvariable=self.meta_var, bg=HEADER, fg=MUTED,
            font=(UI_FONT, 8), anchor="w",
        )
        self.meta_lbl.pack(fill="x", pady=(2, 0))

        description = str(getattr(inspection, "description", "") or "").strip()
        if description:
            tk.Label(
                hdr, text=description, bg=HEADER, fg="#bdbdbd",
                font=(UI_FONT, 8), anchor="w", justify="left", wraplength=720,
            ).pack(fill="x", pady=(4, 0))

        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(self, bg=BG, padx=14, pady=10)
        body.pack(fill="both", expand=True)

        # Prominent Amber Trust Warning Banner for Win64 .dll executables
        dll_ids = tuple(getattr(inspection, "untrusted_dll_mod_ids", getattr(inspection, "dll_mod_ids", ())) or ())
        self.dll_warning_frame = tk.Frame(
            body, bg="#2b2214", highlightbackground="#7d5d28", highlightthickness=1, padx=10, pady=8,
        )
        self.dll_warning_var = tk.StringVar(value="")
        if dll_ids:
            warn_hdr = tk.Frame(self.dll_warning_frame, bg="#2b2214")
            warn_hdr.pack(fill="x")
            tk.Label(
                warn_hdr, text="NATIVE DLL WARNING", bg="#3d2f18", fg=WARN,
                font=(UI_FONT, 7, "bold"), padx=6, pady=1,
            ).pack(side="left", padx=(0, 8))
            tk.Label(
                warn_hdr, text="This pack includes native Win64 .dll executables",
                bg="#2b2214", fg="#f3d6a4", font=(UI_FONT, 9, "bold"), anchor="w",
            ).pack(side="left", fill="x", expand=True)
            warn_detail = (
                f"Only import native plugins from authors you trust. "
                f"Native Win64 .dll mod(s): {', '.join(dll_ids)}."
            )
            self.dll_warning_var.set(warn_detail)
            self.dll_warning_lbl = tk.Label(
                self.dll_warning_frame, textvariable=self.dll_warning_var,
                bg="#2b2214", fg="#dec79b", font=(UI_FONT, 8),
                anchor="w", justify="left", wraplength=700,
            )
            self.dll_warning_lbl.pack(fill="x", pady=(4, 0))
            self.dll_warning_frame.pack(fill="x", pady=(0, 8))
        else:
            self.dll_warning_lbl = tk.Label(self.dll_warning_frame, textvariable=self.dll_warning_var)

        # Warnings summary block (missing, mismatches, solo_only, providers, build mismatch)
        self.warnings_lines = self._build_warning_lines(inspection)
        self.warnings_frame = tk.Frame(
            body, bg="#201d18", highlightbackground="#4a3e28", highlightthickness=1, padx=10, pady=6,
        )
        if self.warnings_lines:
            tk.Label(
                self.warnings_frame, text="NOTES & WARNINGS", bg="#201d18", fg=WARN,
                font=(UI_FONT, 7, "bold"), anchor="w",
            ).pack(fill="x", pady=(0, 2))
            for line in self.warnings_lines[:6]:
                tk.Label(
                    self.warnings_frame, text=f"• {line}", bg="#201d18", fg="#d6c5a3",
                    font=(UI_FONT, 8), anchor="w", justify="left", wraplength=700,
                ).pack(fill="x", pady=1)
            if len(self.warnings_lines) > 6:
                tk.Label(
                    self.warnings_frame, text=f"+{len(self.warnings_lines) - 6} more warning(s)",
                    bg="#201d18", fg=MUTED, font=(UI_FONT, 8), anchor="w",
                ).pack(fill="x")
            self.warnings_frame.pack(fill="x", pady=(0, 8))

        # Per-mod list header
        list_hdr = tk.Frame(body, bg=BG)
        list_hdr.pack(fill="x", pady=(0, 4))
        tk.Label(
            list_hdr, text=f"MODS IN PACK ({len(mods_seq)})", bg=BG, fg=MUTED,
            font=(UI_FONT, 8, "bold"), anchor="w",
        ).pack(side="left")
        self.selected_count_var = tk.StringVar(value="")
        tk.Label(
            list_hdr, textvariable=self.selected_count_var, bg=BG, fg=GOOD,
            font=(UI_FONT, 8, "bold"),
        ).pack(side="left", padx=(8, 0))

        self.select_none_btn = tk.Button(
            list_hdr, text="None", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 7), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=6, pady=1, cursor="hand2", command=self._select_none_mods,
        )
        self.select_none_btn.pack(side="right", padx=(4, 0))
        self.select_all_btn = tk.Button(
            list_hdr, text="All", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 7), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=6, pady=1, cursor="hand2", command=self._select_all_mods,
        )
        self.select_all_btn.pack(side="right")

        # Scrollable per-mod checkbox list
        list_outer = tk.Frame(body, bg=SURFACE, highlightbackground=BORDER, highlightthickness=1)
        list_outer.pack(fill="both", expand=True)
        self._mods_canvas = tk.Canvas(list_outer, bg=SURFACE, highlightthickness=0, bd=0)
        self._mods_scroll = tk.Scrollbar(
            list_outer, orient="vertical", command=self._mods_canvas.yview,
            bg=SURFACE, troughcolor=SURFACE, activebackground="#666666", width=8, relief="flat", bd=0,
        )
        self.mods_list_frame = tk.Frame(self._mods_canvas, bg=SURFACE, padx=6, pady=4)
        self._mods_win_id = self._mods_canvas.create_window((0, 0), window=self.mods_list_frame, anchor="nw")
        self._mods_canvas.configure(yscrollcommand=self._mods_scroll.set)
        self._mods_canvas.pack(side="left", fill="both", expand=True)
        self._mods_scroll.pack(side="right", fill="y")
        self.mods_list_frame.bind(
            "<Configure>",
            lambda _e: self._mods_canvas.configure(scrollregion=self._mods_canvas.bbox("all")),
        )
        self._mods_canvas.bind(
            "<Configure>",
            lambda e: self._mods_canvas.itemconfigure(self._mods_win_id, width=e.width),
        )
        _bind_canvas_mousewheel(self._mods_canvas, self._mods_canvas, self.mods_list_frame)

        self._populate_mod_rows(mods_seq)

        tk.Frame(body, bg=BORDER, height=1).pack(fill="x", pady=(10, 8))

        # Import options
        opts_frame = tk.Frame(body, bg=BG)
        opts_frame.pack(fill="x")

        prof_row = tk.Frame(opts_frame, bg=BG)
        prof_row.pack(fill="x", pady=(0, 6))
        tk.Label(
            prof_row, text="Target profile", bg=BG, fg=MUTED,
            font=(UI_FONT, 9), width=13, anchor="w",
        ).pack(side="left")
        self.profile_name_var = tk.StringVar(value=_sanitize_profile_default(pack_name))
        self.profile_name_var.trace_add("write", lambda *_: self._sync_profile_hint())
        self.profile_name_entry = tk.Entry(
            prof_row, textvariable=self.profile_name_var, bg=FIELD, fg=FG, insertbackground=FG,
            font=(UI_FONT, 9), highlightbackground=BORDER, highlightthickness=1, relief="flat",
        )
        self.profile_name_entry.pack(side="left", fill="x", expand=True, ipady=3)
        self.profile_hint_var = tk.StringVar(value="")
        self.profile_hint_lbl = tk.Label(
            prof_row, textvariable=self.profile_hint_var, bg=BG, fg=WARN, font=(UI_FONT, 8),
        )
        self.profile_hint_lbl.pack(side="left", padx=(6, 0))

        self.include_client_only_var = tk.BooleanVar(value=True)
        self.include_client_only_var.trace_add("write", lambda *_: self._on_include_client_only_changed())
        self.include_client_only_cb = tk.Checkbutton(
            opts_frame,
            text="Include Client-Only mods from pack (uncheck to keep your local client-only visuals/audio)",
            variable=self.include_client_only_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0, cursor="hand2",
        )
        self.include_client_only_cb.pack(fill="x", pady=1)

        self.overwrite_existing_var = tk.BooleanVar(value=False)
        self.overwrite_existing_cb = tk.Checkbutton(
            opts_frame,
            text="Overwrite existing mods when version/hash differs",
            variable=self.overwrite_existing_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0, cursor="hand2",
        )
        self.overwrite_existing_cb.pack(fill="x", pady=1)

        self.import_configs_var = tk.BooleanVar(value=False)
        has_configs = bool(configs_seq)
        cfg_label = (
            f"Apply bundled mod configs ({len(configs_seq)} file(s))"
            if has_configs
            else "Apply bundled mod configs (none in pack)"
        )
        self.import_configs_cb = tk.Checkbutton(
            opts_frame,
            text=cfg_label,
            variable=self.import_configs_var,
            bg=BG, fg=FG, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            disabledforeground="#666666",
            font=(UI_FONT, 9), anchor="w", highlightthickness=0, bd=0,
            cursor="hand2" if has_configs else "arrow",
            state="normal" if has_configs else "disabled",
        )
        self.import_configs_cb.pack(fill="x", pady=1)

        # Footer
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")
        footer = tk.Frame(self, bg=HEADER, padx=14, pady=10)
        footer.pack(fill="x")

        self.status_var = tk.StringVar(value="")
        self.status_lbl = tk.Label(footer, textvariable=self.status_var, bg=HEADER, fg=MUTED, font=(UI_FONT, 8), anchor="w")
        self.status_lbl.pack(side="left", fill="x", expand=True)

        self.cancel_btn = tk.Button(
            footer, text="Cancel", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self._on_cancel,
        )
        self.cancel_btn.pack(side="right", padx=(6, 0))

        self.import_btn = tk.Button(
            footer, text="Import Pack", bg=ACCENT, fg=ACCENT_FG,
            activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=4, cursor="hand2",
            command=self.confirm,
        )
        self.import_btn.pack(side="right")

        self.bind("<Escape>", lambda _e: self._on_cancel())
        self._sync_profile_hint()
        self._refresh_selected_count()

    @staticmethod
    def _build_warning_lines(inspection: Any) -> list[str]:
        lines: list[str] = []
        raw_warnings = tuple(getattr(inspection, "warnings", ()) or ())
        for w in raw_warnings:
            text = str(w).strip()
            if text and text not in lines:
                lines.append(text)
        joined_lower = " ".join(lines).lower()

        mods_seq = tuple(getattr(inspection, "mods", ()) or ())
        missing_ids = [mi.entry.id for mi in mods_seq if getattr(mi, "status", "") == "missing"]
        diff_ids = [mi.entry.id for mi in mods_seq if getattr(mi, "status", "") == "version_mismatch"]
        solo_ids = tuple(getattr(inspection, "solo_only_ids", ()) or ())
        provider_ids = tuple(getattr(inspection, "provider_mod_ids", ()) or ())

        if missing_ids and "missing" not in joined_lower:
            lines.append(
                f"Missing locally ({len(missing_ids)}): {', '.join(missing_ids)} — install separately to enable."
            )
        if diff_ids and "mismatch" not in joined_lower and "diff" not in joined_lower:
            lines.append(
                f"Version/hash differs ({len(diff_ids)}): {', '.join(diff_ids)} — local copy kept unless Overwrite is checked."
            )
        if solo_ids and "solo" not in joined_lower and "unsynced" not in joined_lower:
            lines.append(
                f"Solo-only / unsynced in co-op: {', '.join(solo_ids)}."
            )
        if provider_ids and "provider" not in joined_lower and "vendor" not in joined_lower:
            lines.append(
                f"Requires user-supplied vendor DLL(s): {', '.join(provider_ids)} (never bundled)."
            )
        return lines

    def _populate_mod_rows(self, mods_seq: tuple[Any, ...]) -> None:
        if not mods_seq:
            lbl = tk.Label(
                self.mods_list_frame, text="This pack contains no mods.", bg=SURFACE, fg=MUTED,
                font=(UI_FONT, 9), anchor="w", pady=8,
            )
            lbl.pack(fill="x")
            _bind_canvas_mousewheel(self._mods_canvas, lbl)
            return

        for idx, mod_insp in enumerate(mods_seq):
            entry = mod_insp.entry
            mod_id = str(entry.id)
            status = str(getattr(mod_insp, "status", "missing"))
            is_missing = status == "missing"
            has_dll = bool(getattr(mod_insp, "contains_dll", False) or getattr(entry, "contains_dll", False))
            mp_scope = str(getattr(entry, "multiplayer_scope", "unknown") or "unknown")
            canonical_scope = _canonical_mp_scope(mp_scope)

            var = tk.BooleanVar(value=not is_missing)
            self.mod_vars[mod_id] = var

            row_bg = "#212121" if idx % 2 == 0 else SURFACE
            row_outer = tk.Frame(self.mods_list_frame, bg=row_bg, padx=6, pady=4)
            row_outer.pack(fill="x", pady=1)

            top = tk.Frame(row_outer, bg=row_bg)
            top.pack(fill="x")

            cb = tk.Checkbutton(
                top, text="", variable=var,
                bg=row_bg, fg=FG, selectcolor=CHECK_BG,
                activebackground=row_bg, activeforeground=FG,
                highlightthickness=0, bd=0, padx=0, pady=0,
                state="disabled" if is_missing else "normal",
                command=self._refresh_selected_count,
            )
            cb.pack(side="left", anchor="center")

            # Pack right-side status, [DLL], and MP pills before expanding name so badges never clip.
            status_text, st_bg, st_fg = _STATUS_BADGE_META.get(status, (status, "#252525", MUTED))
            status_lbl = tk.Label(
                top, text=status_text, bg=st_bg, fg=st_fg,
                font=(UI_FONT, 7, "bold"), padx=6, pady=1,
            )
            status_lbl.pack(side="right", padx=(4, 0))

            dll_lbl: tk.Label | None = None
            if has_dll:
                dll_lbl = tk.Label(
                    top, text="[DLL]", bg="#3d2f18", fg=WARN,
                    font=(UI_FONT, 7, "bold"), padx=5, pady=1,
                )
                dll_lbl.pack(side="right", padx=(4, 0))

            mp_label = _PACK_MP_LABELS.get(mp_scope, mp_scope)
            mp_bg, _mp_bd, mp_fg = _PACK_MP_COLORS.get(mp_scope, _PACK_MP_COLORS["all_players"])
            mp_lbl = tk.Label(
                top, text=mp_label, bg=mp_bg, fg=mp_fg,
                font=(UI_FONT, 7, "bold"), padx=5, pady=1,
            )
            mp_lbl.pack(side="right", padx=(4, 0))

            kind_raw = str(getattr(entry, "kind", "plugin") or "plugin")
            kind_label = MOD_KIND_LABELS.get(kind_raw, kind_raw)
            ver = str(getattr(entry, "version", "") or "")
            ver_part = f" v{ver}" if ver else ""
            title_txt = f"{entry.name}{ver_part}  ·  {kind_label}"
            name_lbl = tk.Label(
                top, text=title_txt, bg=row_bg, fg=MUTED if is_missing else FG,
                font=(UI_FONT, 9), anchor="w",
            )
            name_lbl.pack(side="left", fill="x", expand=True, padx=(4, 6))

            sub_parts: list[str] = []
            local_ver = str(getattr(mod_insp, "local_version", "") or "")
            if status == "version_mismatch" and local_ver:
                sub_parts.append(f"Local: v{local_ver}")
            bundled_bytes = int(getattr(mod_insp, "bundled_bytes", 0) or 0)
            if bundled_bytes > 0:
                sub_parts.append(f"Bundled: {_format_bytes(bundled_bytes)}")
            needs_prov = getattr(entry, "needs_provider", False)
            if needs_prov:
                if isinstance(needs_prov, (list, tuple)):
                    sub_parts.append(f"Needs vendor DLL: {', '.join(str(x) for x in needs_prov)}")
                else:
                    sub_parts.append("Needs user-supplied vendor DLL")
            source_hint = str(getattr(entry, "source_hint", "") or "").strip()
            if is_missing and source_hint:
                sub_parts.append(f"Source: {source_hint}")

            wheel_widgets: list[tk.Misc] = [row_outer, top, cb, name_lbl, mp_lbl, status_lbl]
            if dll_lbl is not None:
                wheel_widgets.append(dll_lbl)
            if sub_parts:
                sub_lbl = tk.Label(
                    row_outer, text="  ·  ".join(sub_parts), bg=row_bg, fg="#8c8c8c",
                    font=(UI_FONT, 7), anchor="w", padx=22,
                )
                sub_lbl.pack(fill="x", pady=(1, 0))
                wheel_widgets.append(sub_lbl)

            _bind_canvas_mousewheel(self._mods_canvas, *wheel_widgets)
            self._mod_rows[mod_id] = {
                "row": row_outer,
                "checkbox": cb,
                "name_lbl": name_lbl,
                "mp_lbl": mp_lbl,
                "status_lbl": status_lbl,
                "dll_lbl": dll_lbl,
                "status": status,
                "canonical_scope": canonical_scope,
                "contains_dll": has_dll,
            }

    def _on_include_client_only_changed(self) -> None:
        include_client = bool(self.include_client_only_var.get())
        if not include_client:
            self._auto_unchecked_client_ids.clear()
            for mod_id, meta in self._mod_rows.items():
                if meta["canonical_scope"] == "client_only" and meta["status"] != "missing":
                    mv = self.mod_vars[mod_id]
                    if mv.get():
                        mv.set(False)
                        self._auto_unchecked_client_ids.add(mod_id)
        else:
            for mod_id in list(self._auto_unchecked_client_ids):
                mv = self.mod_vars.get(mod_id)
                if mv is not None and self._mod_rows[mod_id]["status"] != "missing":
                    mv.set(True)
            self._auto_unchecked_client_ids.clear()
        self._refresh_selected_count()

    def _select_all_mods(self) -> None:
        include_client = bool(self.include_client_only_var.get())
        for mod_id, meta in self._mod_rows.items():
            if meta["status"] == "missing":
                continue
            if not include_client and meta["canonical_scope"] == "client_only":
                continue
            self.mod_vars[mod_id].set(True)
        self._refresh_selected_count()

    def _select_none_mods(self) -> None:
        for mod_id, mv in self.mod_vars.items():
            if self._mod_rows[mod_id]["status"] != "missing":
                mv.set(False)
        self._refresh_selected_count()

    def _sync_profile_hint(self) -> None:
        name = self.profile_name_var.get().strip()
        if not name:
            self.profile_hint_var.set("Profile name required")
            self.profile_hint_lbl.configure(fg=ERR)
        elif name in self._existing_profiles:
            self.profile_hint_var.set("Exists — will create unique copy")
            self.profile_hint_lbl.configure(fg=WARN)
        else:
            self.profile_hint_var.set("")

    def _refresh_selected_count(self) -> None:
        total = len(self._mod_rows)
        available = sum(1 for m in self._mod_rows.values() if m["status"] != "missing")
        checked = sum(
            1 for mid, mv in self.mod_vars.items()
            if mv.get() and self._mod_rows[mid]["status"] != "missing"
        )
        self.selected_count_var.set(f"{checked} / {total} selected")
        if available == 0 and total > 0:
            self.status_var.set("No mods in this pack are installed or bundled locally.")
            self.status_lbl.configure(fg=WARN)
        else:
            self.status_var.set(f"{checked} mod(s) ready to import into profile.")
            self.status_lbl.configure(fg=MUTED)

    def import_options(self) -> dict[str, Any]:
        """Return chosen import options cleanly for callers and headless tests."""
        if self.result is not None and not self.winfo_exists():
            return dict(self.result)
        mods_seq = tuple(getattr(self.inspection, "mods", ()) or ())
        selected = [
            str(mi.entry.id)
            for mi in mods_seq
            if self.mod_vars.get(str(mi.entry.id)) is not None and self.mod_vars[str(mi.entry.id)].get()
        ]
        configs_seq = tuple(getattr(self.inspection, "configs", ()) or ())
        default_prof = _sanitize_profile_default(getattr(self.inspection, "name", "") or "Imported Pack")
        return {
            "profile_name": self.profile_name_var.get().strip() or default_prof,
            "include_client_only": bool(self.include_client_only_var.get()),
            "overwrite_existing": bool(self.overwrite_existing_var.get()),
            "import_configs": bool(self.import_configs_var.get()) and bool(configs_seq),
            "selected_mod_ids": selected,
        }

    def confirm(self) -> bool:
        self.accepted = True
        self.result = self.import_options()
        self.destroy()
        return True

    def _on_cancel(self) -> None:
        self.accepted = False
        self.destroy()

    def show_modal(self) -> bool:
        self.grab_set()
        self.master.wait_window(self)
        return self.accepted


class TkShareCodeDialog(tk.Toplevel):
    """Compact modal dark dialog to paste and validate a DTPACK1:... share code."""

    def __init__(self, parent: tk.Misc) -> None:
        super().__init__(parent)
        self.win = self
        self.accepted: bool = False
        self.share_code: str = ""

        self.title("Paste Dirt Town Share Code")
        self.geometry("540x250")
        self.minsize(440, 210)
        self.configure(bg=BG)
        self.transient(parent)

        hdr = tk.Frame(self, bg=HEADER, padx=14, pady=9)
        hdr.pack(fill="x")
        tk.Label(
            hdr, text="Import from Share Code", bg=HEADER, fg=FG,
            font=(UI_FONT, 10, "bold"), anchor="w",
        ).pack(side="left")
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(self, bg=BG, padx=14, pady=10)
        body.pack(fill="both", expand=True)

        tk.Label(
            body, text=f"Paste a Dirt Town share code ({SHARE_CODE_PREFIX}...) to preview before importing:",
            bg=BG, fg=MUTED, font=(UI_FONT, 9), anchor="w",
        ).pack(fill="x", pady=(0, 6))

        self.code_text = tk.Text(
            body, bg=FIELD, fg=FG, insertbackground=FG, height=4,
            font=(MONO_FONT, 9), highlightbackground=BORDER, highlightthickness=1,
            relief="flat", wrap="char", padx=8, pady=6,
        )
        self.code_text.pack(fill="both", expand=True)
        self.code_text.bind("<KeyRelease>", lambda _e: self._validate())
        self.code_text.bind("<<Paste>>", lambda _e: self.after(1, self._validate))

        self.validation_var = tk.StringVar(value=f"Paste a {SHARE_CODE_PREFIX}... code above.")
        self.validation_lbl = tk.Label(
            body, textvariable=self.validation_var, bg=BG, fg=MUTED, font=(UI_FONT, 8), anchor="w",
        )
        self.validation_lbl.pack(fill="x", pady=(6, 0))

        tk.Frame(self, bg=BORDER, height=1).pack(fill="x")
        footer = tk.Frame(self, bg=HEADER, padx=14, pady=9)
        footer.pack(fill="x")

        self.paste_btn = tk.Button(
            footer, text="Paste from Clipboard", bg=BTN, fg=FG,
            activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", command=self.paste_from_clipboard,
        )
        self.paste_btn.pack(side="left")

        self.cancel_btn = tk.Button(
            footer, text="Cancel", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self._on_cancel,
        )
        self.cancel_btn.pack(side="right", padx=(6, 0))

        self.confirm_btn = tk.Button(
            footer, text="Inspect…", bg=ACCENT, fg=ACCENT_FG,
            activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=14, pady=4,
            cursor="hand2", state="disabled", command=self.confirm,
        )
        self.confirm_btn.pack(side="right")

        self.bind("<Escape>", lambda _e: self._on_cancel())
        self._validate()

    def get_code(self) -> str:
        raw = self.code_text.get("1.0", "end-1c").strip()
        if not raw:
            return ""
        # Collapse line breaks from chat-wrapped pastes (share-code payloads contain no whitespace).
        compact = "".join(raw.split())
        if compact.startswith(SHARE_CODE_PREFIX):
            return compact
        return raw

    def set_code(self, text: str) -> bool:
        self.code_text.delete("1.0", "end")
        if text:
            self.code_text.insert("1.0", text)
        return self._validate()

    def is_valid(self) -> bool:
        code = self.get_code()
        return bool(code) and _is_share_code(code)

    def paste_from_clipboard(self) -> bool:
        try:
            clip = self.clipboard_get()
        except tk.TclError:
            self.validation_var.set("Clipboard is empty or does not contain text.")
            self.validation_lbl.configure(fg=WARN)
            return False
        return self.set_code(str(clip))

    def _validate(self) -> bool:
        code = self.get_code()
        if not code:
            self.validation_var.set(f"Paste a {SHARE_CODE_PREFIX}... code above.")
            self.validation_lbl.configure(fg=MUTED)
            self.confirm_btn.configure(state="disabled")
            return False
        if _is_share_code(code):
            self.validation_var.set(f"Valid Dirt Town share code ({len(code)} chars).")
            self.validation_lbl.configure(fg=GOOD)
            self.confirm_btn.configure(state="normal")
            return True
        self.validation_var.set(f"Invalid share code (must start with {SHARE_CODE_PREFIX}).")
        self.validation_lbl.configure(fg=ERR)
        self.confirm_btn.configure(state="disabled")
        return False

    def confirm(self) -> bool:
        if not self._validate():
            return False
        self.share_code = self.get_code()
        self.accepted = True
        self.destroy()
        return True

    def _on_cancel(self) -> None:
        self.accepted = False
        self.destroy()

    def show_modal(self) -> str | None:
        self.grab_set()
        self.master.wait_window(self)
        return self.share_code if self.accepted else None
