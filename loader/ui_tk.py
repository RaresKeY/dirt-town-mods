"""Zero-dependency tkinter multi-mod desktop GUI for portable Windows and standard Python installs (v0.6.3)."""

from __future__ import annotations

import json
import os
from pathlib import Path
import queue
import struct
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk
import zlib

try:
    import tomllib  # Python 3.11+
except ImportError:  # pragma: no cover - Python 3.10 fallback
    tomllib = None  # type: ignore[assignment]

try:
    from PIL import Image as _PILImage  # type: ignore[import-not-found]
except ImportError:  # pragma: no cover - Windows Portable stdlib fallback
    _PILImage = None  # type: ignore[assignment]

import core
from core import (
    HOST_DLL_NAME,
    INGAME_CONTROL_ID,
    MOD_KIND_LABELS,
    MULTIPLAYER_SHORT_LABELS,
    PRESERVED_FOREIGN_HOST_NAME,
    WINMM_DLL_NAME,
    ComparisonPair,
    GalleryImage,
    GameHealthIssue,
    GameStatus,
    ModMedia,
    ModPackage,
    ProviderSpec,
    ModImportCancelled,
    UntrustedDllEntry,
    active_conflicts_for,
    build_mp_filter_choices,
    cached_sha256_file,
    check_manual_chainload_aliases,
    collect_untrusted_dll_entries,
    compatible_mod_subset,
    HOST_TRIAL_PROMPT,
    offer_host_trial,
    create_save_backup,
    default_enabled_for_mod,
    delete_profile,
    deploy_to_steam,
    detect_overlay_conflicts,
    discover_mod_config_files,
    discover_mods,
    ensure_proton_dll_override,
    expected_official_format_for_build,
    filter_unacknowledged_dll_entries,
    format_build_label,
    format_chainload_mods_dir_csv,
    format_chainload_sources,
    format_game_status,
    format_mod_build_compatibility,
    format_mod_summary,
    format_untrusted_dll_lines,
    import_foreign_dll_from_game,
    import_mod_zip,
    inspect_game,
    inspect_mod_build_compatibility,
    inspect_save_overview,
    inspect_uninstall_plan,
    is_our_runtime_host_dll,
    load_loader_media,
    load_overlay_order,
    load_persistent_hash_cache,
    load_profiles,
    migrate_tow_profile_selection,
    load_trust_prefs,
    mod_matches_mp_filter,
    mod_matches_search_query,
    mod_matches_sidebar_filters,
    normalize_chainload_name,
    parse_chainload_csv,
    parse_chainload_mods_dir_csv,
    read_config_text,
    reconcile_mod_selection,
    record_acknowledged_dlls,
    require_steam_launch_ready,
    reset_trust_prefs,
    resolve_save_operation_profile,
    restore_game_backup,
    restore_loader_backup,
    save_overlay_order,
    save_profile,
    saved_ingame_choices,
    summarize_selection_multiplayer,
    uninstall_from_steam,
    write_config_text,
)
import library
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle
from provider_paths import load_provider_choices, save_provider_choices
import saves
from saves import SAVE_BACKUP_DIR_NAME, format_bytes
try:
    import packs
    from packs import apply_pack_import, is_pack_file

    _PACKS_AVAILABLE = True
except ImportError:  # pragma: no cover - optional while packs.py merges
    packs = None  # type: ignore[assignment]
    _PACKS_AVAILABLE = False
import steam
from verify import verify_win64_dll
from theme import UI_SCALES, load_ui_scale, save_ui_scale
from theme import KIND_BADGE_COLORS, MP_BADGE_COLORS, MP_SUMMARY_COLORS
from ui_pack_tk import (
    ALL_IN_ONE_BUNDLE_URL,
    TkPackExportDialog,
    TkPackImportPreviewDialog,
    TkShareCodeDialog,
    _open_external_url,
)
try:
    import win_dnd
except ImportError:  # pragma: no cover - optional while win_dnd.py merges
    win_dnd = None  # type: ignore[assignment]


BG = "#181818"
HEADER = "#191919"
SURFACE = "#1e1e1e"
INSTALL_BG = "#1b1b1b"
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


def _configure_scale(root: tk.Tk, percent: int) -> float:
    # Tk scales point fonts, but pixel dimensions need the same factor separately.
    if not hasattr(root, "_loader_native_dpi"):
        root._loader_native_dpi = float(root.tk.call("tk", "scaling"))
    native = root._loader_native_dpi
    factor = native * 72 / 96
    if abs(factor - 1.0) < 0.05:
        factor = 1.0
    max_width, max_height = root.maxsize()
    zoom = min(percent / 100, max(1.0, min(max_width / 970, max_height / 620) / factor))
    if zoom != 1.0 or hasattr(root, "_loader_scale"):
        root.tk.call("tk", "scaling", native * zoom)
    return factor * zoom


def _window_size(win: tk.Tk | tk.Toplevel, width: int, height: int) -> None:
    scale = getattr(win._root(), "_loader_scale", 1.0)
    max_width, max_height = win.maxsize()
    win.geometry(f"{min(round(width * scale), max_width)}x{min(round(height * scale), max_height)}")


def _open_folder_native(folder: Path) -> None:
    resolved = str(folder.expanduser().resolve())
    if sys.platform == "win32":
        os.startfile(resolved)  # type: ignore[attr-defined]
    elif sys.platform == "darwin":
        subprocess.Popen(["open", resolved], start_new_session=True)
    else:
        subprocess.Popen(["xdg-open", resolved], start_new_session=True)


def _direct_archive_globs() -> str:
    if not core.can_import_direct_archives():
        return ""
    return " ".join(f"*{suffix}" for suffix in sorted(core.DIRECT_ARCHIVE_SUFFIXES))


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
    has_modified = any(i.code == "modified_exe" for i in st.health_issues)
    if st.exe_is_stock:
        head = format_build_label(st.build_id, st.steam_branch)
    elif has_modified:
        bid = st.steam_manifest_build or st.build_id
        head = f"{format_build_label(bid, st.steam_branch)} · Modified dirttown.exe"
    else:
        head = f"{format_build_label(st.steam_manifest_build, st.steam_branch)} · Survival Mode"
    base = format_game_status(st)
    tail = base.split(" · ", 1)[1] if " · " in base else ""
    summary = f"{head} · {tail}" if tail else head
    chainload_sources = format_chainload_sources(st)
    return f"{summary}\n{chainload_sources}" if chainload_sources else summary


def _save_switch_detail(result: dict[str, object]) -> str:
    if not result["switched"]:
        return "kept the active save set"
    if snapshot := result.get("restored_snapshot"):
        return f"restored save set '{snapshot}'"
    return "restored the matching save set"


def _format_header_meta(st: GameStatus | None) -> str:
    if st is None:
        return f"Runtime Host ABI v1 · {format_build_label(steam.BUILD)}"
    if st.exe_is_stock:
        return f"Runtime Host ABI v1 · {format_build_label(st.build_id, st.steam_branch)}"
    if any(i.code == "modified_exe" for i in st.health_issues):
        return f"Runtime Host ABI v1 · {format_build_label(st.steam_manifest_build, st.steam_branch)} · Modified EXE"
    return f"Runtime Host ABI v1 · {format_build_label(st.steam_manifest_build, st.steam_branch)} · Survival Mode"


def _format_issue_copy(issue: GameHealthIssue, st: GameStatus) -> tuple[str, str]:
    if issue.code == "unknown_build":
        label = format_build_label(st.steam_manifest_build, st.steam_branch)
        exp_fmt = expected_official_format_for_build(st.steam_manifest_build, st.steam_branch)
        fmt_note = (
            f" Staging 0.2.0 ({st.steam_manifest_build}) reads format = 2 official packs and rejects format = 1."
            if exp_fmt == 2
            else ""
        )
        title = f"{label} — survival mode active"
        detail = (
            "Official 0.2.0 mods, maps, overlays, community mods, and chainloaded proxies remain deployable; "
            f"pinned native DLLs wait safely for a build update.{fmt_note}"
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


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _decode_png_rgb_stdlib(data: bytes) -> tuple[int, int, bytes]:
    """Zero-dependency stdlib PNG decoder (8-bit Palette/RGB/RGBA/Gray, non-interlaced) -> (w, h, rgb_bytes)."""
    if len(data) < 33 or not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("Not a valid PNG stream")
    pos = 8
    width = height = bit_depth = color_type = interlace = 0
    palette = b""
    idat_parts: list[bytes] = []
    while pos + 8 <= len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        chunk_start = pos + 8
        chunk_end = chunk_start + length
        if chunk_end + 4 > len(data):
            break
        chunk = data[chunk_start:chunk_end]
        pos = chunk_end + 4
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, _comp, _filt, interlace = struct.unpack(">IIBBBBB", chunk)
        elif ctype == b"PLTE":
            palette = chunk
        elif ctype == b"IDAT":
            idat_parts.append(chunk)
        elif ctype == b"IEND":
            break

    if width <= 0 or height <= 0 or bit_depth != 8 or interlace != 0:
        raise ValueError(f"Unsupported PNG format ({width}x{height} bd={bit_depth} interlace={interlace})")
    bpp_map = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
    bpp = bpp_map.get(color_type)
    if bpp is None:
        raise ValueError(f"Unsupported PNG color type {color_type}")
    raw = zlib.decompress(b"".join(idat_parts))
    stride = width * bpp
    expected = (stride + 1) * height
    if len(raw) < expected:
        raise ValueError("Truncated PNG scanline stream")

    prev = bytearray(stride)
    rows: list[bytes] = []
    idx = 0
    for _y in range(height):
        ftype = raw[idx]
        idx += 1
        scan = bytearray(raw[idx:idx + stride])
        idx += stride
        if ftype == 1:  # Sub
            for i in range(bpp, stride):
                scan[i] = (scan[i] + scan[i - bpp]) & 0xFF
        elif ftype == 2:  # Up
            for i in range(stride):
                scan[i] = (scan[i] + prev[i]) & 0xFF
        elif ftype == 3:  # Average
            for i in range(stride):
                left = scan[i - bpp] if i >= bpp else 0
                scan[i] = (scan[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:  # Paeth
            for i in range(stride):
                a = scan[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                scan[i] = (scan[i] + _paeth_predictor(a, b, c)) & 0xFF
        elif ftype != 0:
            raise ValueError(f"Unsupported PNG filter {ftype}")
        prev = scan

        if color_type == 2:  # RGB
            rows.append(bytes(scan))
        elif color_type == 3:  # Palette
            pal = palette
            out = bytearray(width * 3)
            oi = 0
            for pi in scan:
                p3 = pi * 3
                out[oi:oi + 3] = pal[p3:p3 + 3]
                oi += 3
            rows.append(bytes(out))
        elif color_type == 6:  # RGBA
            out = bytearray(width * 3)
            out[0::3] = scan[0::4]
            out[1::3] = scan[1::4]
            out[2::3] = scan[2::4]
            rows.append(bytes(out))
        elif color_type == 0:  # Gray
            out = bytearray(width * 3)
            out[0::3] = scan
            out[1::3] = scan
            out[2::3] = scan
            rows.append(bytes(out))
        else:  # Gray + Alpha
            g = scan[0::2]
            out = bytearray(width * 3)
            out[0::3] = g
            out[1::3] = g
            out[2::3] = g
            rows.append(bytes(out))

    return width, height, b"".join(rows)


def _parse_ppm_p6(data: bytes) -> tuple[int, int, bytes]:
    """Parse binary PPM (P6) bytes emitted by Tk PhotoImage `data -format ppm` into (w, h, rgb_bytes)."""
    n = len(data)
    if n < 11 or data[:2] != b"P6":
        raise ValueError("Not a binary P6 PPM stream")
    pos = 2
    tokens: list[bytes] = []
    while len(tokens) < 3 and pos < n:
        ch = data[pos]
        if ch in (9, 10, 11, 12, 13, 32):
            pos += 1
        elif ch == 35:  # '#' comment line
            nl = data.find(b"\n", pos)
            pos = n if nl < 0 else nl + 1
        else:
            start = pos
            while pos < n and data[pos] not in (9, 10, 11, 12, 13, 32, 35):
                pos += 1
            tokens.append(data[start:pos])
    if len(tokens) != 3 or pos >= n:
        raise ValueError("Truncated PPM header")
    w = int(tokens[0])
    h = int(tokens[1])
    maxval = int(tokens[2])
    if w <= 0 or h <= 0 or maxval != 255:
        raise ValueError(f"Unsupported PPM geometry ({w}x{h} maxval={maxval})")
    payload = data[pos + 1:]
    expected = w * h * 3
    if len(payload) < expected:
        raise ValueError("Truncated PPM pixel payload")
    return w, h, payload[:expected]


def _decode_image_rgb_via_tk(master: tk.Misc, path: Path) -> tuple[int, int, bytes]:
    """Decode PNG/GIF/PPM via Tk 8.6+ native C loader and extract raw RGB bytes (~20-50x faster than stdlib Paeth)."""
    photo = tk.PhotoImage(master=master, file=str(path))
    if photo.width() <= 0 or photo.height() <= 0:
        raise tk.TclError("Empty native PhotoImage")
    raw_ppm = photo.tk.call(photo.name, "data", "-format", "ppm")
    if isinstance(raw_ppm, str):
        raw_ppm = raw_ppm.encode("latin-1")
    elif not isinstance(raw_ppm, (bytes, bytearray)):
        raise ValueError("Unexpected PhotoImage PPM payload type")
    return _parse_ppm_p6(bytes(raw_ppm))


def _resize_rgb_to_ppm(
    src_w: int,
    src_h: int,
    rgb: bytes,
    dst_w: int,
    dst_h: int,
    *,
    cover: bool = False,
) -> bytes:
    """Fast stdlib RGB resize (with optional aspect-preserving center crop) into binary PPM (P6) bytes."""
    dst_w = max(1, int(dst_w))
    dst_h = max(1, int(dst_h))
    header = f"P6\n{dst_w} {dst_h}\n255\n".encode("ascii")
    if not cover and dst_w == src_w and dst_h == src_h:
        return header + rgb
    if cover:
        target_ratio = dst_w / float(dst_h)
        src_ratio = src_w / float(src_h)
        if src_ratio > target_ratio:
            cw = max(1, min(src_w, int(round(src_h * target_ratio))))
            x0 = (src_w - cw) // 2
            y0, ch = 0, src_h
        else:
            ch = max(1, min(src_h, int(round(src_w / target_ratio))))
            y0 = (src_h - ch) // 2
            x0, cw = 0, src_w
    else:
        x0, y0, cw, ch = 0, 0, src_w, src_h
    if x0 == 0 and y0 == 0 and cw == src_w and ch == src_h and dst_w == src_w and dst_h == src_h:
        return header + rgb
    row_stride = src_w * 3
    x_offs = [(x0 + (x * cw) // dst_w) * 3 for x in range(dst_w)]
    out = bytearray(dst_w * dst_h * 3)
    oi = 0
    for y in range(dst_h):
        sy = y0 + (y * ch) // dst_h
        row = rgb[sy * row_stride:(sy + 1) * row_stride]
        for xo in x_offs:
            out[oi] = row[xo]
            out[oi + 1] = row[xo + 1]
            out[oi + 2] = row[xo + 2]
            oi += 3
    return header + bytes(out)


class _TkImageCache:
    """Offline image loader/scaler returning native tk.PhotoImage (Pillow -> native Tk C PNG -> stdlib PNG fallback)."""

    def __init__(self, master: tk.Misc, *, max_raw: int = 48, max_scaled: int = 96, force_stdlib: bool = False) -> None:
        self._master = master
        self._max_raw = max_raw
        self._max_scaled = max_scaled
        self.force_stdlib = force_stdlib
        self._raw_cache: dict[tuple[str, int, int], tuple[str, object]] = {}
        self._scaled_cache: dict[tuple[str, int, int, int, int, bool], tk.PhotoImage] = {}

    def _load_raw(self, path: Path) -> tuple[str, object] | None:
        try:
            st = path.stat()
            key = (str(path.resolve()), st.st_mtime_ns, st.st_size)
        except OSError:
            return None
        cached = self._raw_cache.get(key)
        if cached is not None:
            return cached
        try:
            if _PILImage is not None and not self.force_stdlib:
                im = _PILImage.open(path).convert("RGB")
                val: tuple[str, object] = ("pil", im)
            elif not self.force_stdlib:
                # Tk 8.6+ decodes PNG/GIF/PPM natively in C (~20-50x faster than pure-Python Paeth).
                try:
                    val = ("rgb", _decode_image_rgb_via_tk(self._master, path))
                except (tk.TclError, ValueError):
                    raw = path.read_bytes()
                    val = ("rgb", _decode_png_rgb_stdlib(raw))
            else:
                raw = path.read_bytes()
                val = ("rgb", _decode_png_rgb_stdlib(raw))
        except Exception:
            return None
        if len(self._raw_cache) >= self._max_raw:
            self._raw_cache.pop(next(iter(self._raw_cache)))
        self._raw_cache[key] = val
        return val

    def get_fitted(
        self,
        path: Path | None,
        max_w: int,
        max_h: int,
        *,
        cover: bool = False,
    ) -> tk.PhotoImage | None:
        if path is None or max_w <= 2 or max_h <= 2:
            return None
        try:
            st = path.stat()
            skey = (str(path.resolve()), st.st_mtime_ns, st.st_size, int(max_w), int(max_h), bool(cover))
        except OSError:
            return None
        hit = self._scaled_cache.get(skey)
        if hit is not None:
            return hit

        loaded = self._load_raw(path)
        if loaded is None:
            return None
        kind, payload = loaded
        try:
            if kind == "pil":
                im = payload
                sw, sh = im.size  # type: ignore[attr-defined]
                if cover:
                    scale = max(max_w / float(sw), max_h / float(sh))
                    rw = max(1, int(round(sw * scale)))
                    rh = max(1, int(round(sh * scale)))
                    resized = im.resize((rw, rh), _PILImage.Resampling.LANCZOS)  # type: ignore[attr-defined]
                    left = max(0, (rw - max_w) // 2)
                    top = max(0, (rh - max_h) // 2)
                    resized = resized.crop((left, top, left + max_w, top + max_h))
                else:
                    scale = min(max_w / float(sw), max_h / float(sh))
                    rw = max(1, int(round(sw * scale)))
                    rh = max(1, int(round(sh * scale)))
                    resized = im.resize((rw, rh), _PILImage.Resampling.LANCZOS)  # type: ignore[attr-defined]
                tw, th = resized.size
                ppm = f"P6\n{tw} {th}\n255\n".encode("ascii") + resized.tobytes()
                photo = tk.PhotoImage(master=self._master, data=ppm)
            else:
                sw, sh, rgb = payload  # type: ignore[misc]
                if cover:
                    ppm = _resize_rgb_to_ppm(sw, sh, rgb, max_w, max_h, cover=True)
                else:
                    scale = min(max_w / float(sw), max_h / float(sh))
                    tw = max(1, int(round(sw * scale)))
                    th = max(1, int(round(sh * scale)))
                    ppm = _resize_rgb_to_ppm(sw, sh, rgb, tw, th, cover=False)
                photo = tk.PhotoImage(master=self._master, data=ppm)
        except Exception:
            return None

        if len(self._scaled_cache) >= self._max_scaled:
            self._scaled_cache.pop(next(iter(self._scaled_cache)))
        self._scaled_cache[skey] = photo
        return photo


class _TkComparisonSlider(tk.Canvas):
    """Nexus-style interactive before/after split comparison slider built on native tk.Canvas + PhotoImage copy."""

    def __init__(self, parent: tk.Misc, cache: _TkImageCache, *, height: int = 240) -> None:
        super().__init__(
            parent,
            bg="#111111",
            height=height,
            highlightbackground="#2b2b2b",
            highlightcolor=GOOD,
            highlightthickness=1,
            bd=0,
            cursor="sb_h_double_arrow",
            takefocus=1,
        )
        self._cache = cache
        self._pair: ComparisonPair | None = None
        self._ratio: float = 0.5
        self._dragging = False
        self._after_img: tk.PhotoImage | None = None
        self._before_img: tk.PhotoImage | None = None
        self._before_clip: tk.PhotoImage | None = None
        self._img_box: tuple[int, int, int, int] = (0, 0, 1, 1)
        self._last_size: tuple[int, int] = (0, 0)

        self.bind("<Configure>", self._on_configure)
        self.bind("<Button-1>", self._on_press)
        self.bind("<B1-Motion>", self._on_drag)
        self.bind("<ButtonRelease-1>", self._on_release)
        self.bind("<Left>", lambda _e: self.set_ratio(self._ratio - 0.05))
        self.bind("<Right>", lambda _e: self.set_ratio(self._ratio + 0.05))
        self.bind("<Shift-Left>", lambda _e: self.set_ratio(self._ratio - 0.01))
        self.bind("<Shift-Right>", lambda _e: self.set_ratio(self._ratio + 0.01))
        self.bind("<Home>", lambda _e: self.set_ratio(0.0))
        self.bind("<End>", lambda _e: self.set_ratio(1.0))
        self.bind("<space>", lambda _e: self.set_ratio(0.5))

    @property
    def ratio(self) -> float:
        return self._ratio

    def set_ratio(self, value: float) -> None:
        clamped = max(0.0, min(1.0, float(value)))
        if abs(clamped - self._ratio) < 1e-6:
            return
        self._ratio = clamped
        self._redraw()

    def set_pair(self, pair: ComparisonPair | None, *, reset_ratio: bool = True) -> None:
        self._pair = pair
        if reset_ratio:
            self._ratio = 0.5
        self._last_size = (0, 0)
        self._rebuild_images()
        self._redraw()

    def _on_configure(self, event) -> None:
        sz = (max(1, event.width), max(1, event.height))
        if sz != self._last_size:
            self._last_size = sz
            self._rebuild_images()
            self._redraw()

    def _rebuild_images(self) -> None:
        self._after_img = None
        self._before_img = None
        self._before_clip = None
        if self._pair is None:
            return
        w = max(240, self.winfo_width() if self.winfo_width() > 20 else 560)
        h = max(140, self.winfo_height() if self.winfo_height() > 20 else 240)
        self._after_img = self._cache.get_fitted(self._pair.after_path, w - 2, h - 2)
        if self._after_img is None:
            return
        iw = self._after_img.width()
        ih = self._after_img.height()
        self._before_img = self._cache.get_fitted(self._pair.before_path, iw, ih)
        if self._before_img is None:
            return
        ox = max(0, (w - iw) // 2)
        oy = max(0, (h - ih) // 2)
        self._img_box = (ox, oy, iw, ih)
        self._before_clip = tk.PhotoImage(master=self, width=iw, height=ih)

    def _update_from_x(self, x: int) -> None:
        ox, _oy, iw, _ih = self._img_box
        if iw <= 1:
            return
        self.set_ratio((x - ox) / float(iw))

    def _on_press(self, event) -> None:
        self._dragging = True
        self.focus_set()
        self._update_from_x(event.x)

    def _on_drag(self, event) -> None:
        if self._dragging:
            self._update_from_x(event.x)

    def _on_release(self, _event) -> None:
        self._dragging = False
        self._redraw()

    def _redraw(self) -> None:
        self.delete("all")
        if self._pair is None or self._after_img is None or self._before_img is None or self._before_clip is None:
            return
        ox, oy, iw, ih = self._img_box
        split_px = max(0, min(iw, int(round(iw * self._ratio))))
        split_x = ox + split_px

        # Base: full After image
        self.create_image(ox, oy, anchor="nw", image=self._after_img)

        # Left clip: native C PhotoImage copy of [0..split_px, 0..ih]
        self._before_clip.blank()
        if split_px > 0:
            bw = min(split_px, self._before_img.width())
            bh = min(ih, self._before_img.height())
            self._before_clip.tk.call(
                self._before_clip.name, "copy", self._before_img.name,
                "-from", 0, 0, bw, bh, "-to", 0, 0,
            )
            self.create_image(ox, oy, anchor="nw", image=self._before_clip)

        # Corner pills (auto-hidden when divider crosses over them)
        pill_y = oy + 8
        b_txt = self._pair.before_label
        b_w = max(54, len(b_txt) * 7 + 16)
        if split_px > b_w + 14:
            self.create_rectangle(ox + 8, pill_y, ox + 8 + b_w, pill_y + 20, fill="#141414", outline="#4a4a4a", width=1)
            self.create_text(ox + 8 + b_w // 2, pill_y + 10, text=b_txt, fill="#eaeaea", font=(UI_FONT, 8, "bold"))

        a_txt = self._pair.after_label
        a_w = max(54, len(a_txt) * 7 + 22)
        if (iw - split_px) > a_w + 14:
            ax1 = ox + iw - 8 - a_w
            ax2 = ox + iw - 8
            self.create_rectangle(ax1, pill_y, ax2, pill_y + 20, fill="#141d17", outline="#588a68", width=1)
            self.create_oval(ax1 + 6, pill_y + 7, ax1 + 12, pill_y + 13, fill=GOOD, outline="")
            self.create_text(ax1 + 15 + (a_w - 18) // 2, pill_y + 10, text=a_txt, fill="#eef7f0", font=(UI_FONT, 8, "bold"))

        # Vertical divider + circular < > handle
        line_col = GOOD if self._dragging else "#f2f2f2"
        self.create_line(split_x - 2, oy, split_x - 2, oy + ih, fill="#000000", width=1)
        self.create_line(split_x + 2, oy, split_x + 2, oy + ih, fill="#000000", width=1)
        self.create_line(split_x, oy, split_x, oy + ih, fill=line_col, width=2)

        cy = oy + ih // 2
        r = 14
        self.create_oval(split_x - r, cy - r, split_x + r, cy + r, fill="#181818", outline=line_col, width=2)
        self.create_text(split_x, cy, text="◀ ▶", fill=line_col, font=(UI_FONT, 7, "bold"))


class TkMediaLightbox:
    """Modal dark full-size viewer for gallery images (Prev/Next/Esc) and interactive comparison sliders."""

    def __init__(
        self,
        parent: tk.Tk,
        title: str,
        items: list[GalleryImage],
        comparisons: list[ComparisonPair],
        cache: _TkImageCache,
        *,
        start_mode: str = "gallery",
        start_index: int = 0,
        start_comparison: int = 0,
    ) -> None:
        self._title = title
        self._items = list(items)
        self._comparisons = list(comparisons)
        self._cache = cache
        self._mode = "compare" if (start_mode == "compare" and self._comparisons) else "gallery"
        self._index = max(0, min(start_index, len(self._items) - 1)) if self._items else 0
        self._cmp_index = max(0, min(start_comparison, len(self._comparisons) - 1)) if self._comparisons else 0
        self._current_photo: tk.PhotoImage | None = None

        self.win = tk.Toplevel(parent)
        self.win.title(f"{title} — Media Viewer")
        _window_size(self.win, 1000, 660)
        self.win.minsize(640, 440)
        self.win.configure(bg="#121212")
        self.win.transient(parent)

        bar = tk.Frame(self.win, bg="#181818", padx=14, pady=8)
        bar.pack(fill="x")
        tk.Label(bar, text=title, bg="#181818", fg="#f2f2f2", font=(UI_FONT, 10, "bold"), anchor="w").pack(side="left", fill="x", expand=True)
        self.counter_var = tk.StringVar(value="")
        tk.Label(bar, textvariable=self.counter_var, bg="#181818", fg=MUTED, font=(UI_FONT, 8)).pack(side="left", padx=(0, 10))

        self.img_mode_btn = tk.Button(
            bar, text="Images", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=8, pady=2, cursor="hand2", command=lambda: self.set_mode("gallery"),
        )
        self.cmp_mode_btn = tk.Button(
            bar, text="Compare", bg="#213227", fg="#dff2e4", activebackground="#2b4233", activeforeground="#ffffff",
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#4f7d5e", highlightthickness=1,
            padx=8, pady=2, cursor="hand2", command=lambda: self.set_mode("compare"),
        )
        if self._items and self._comparisons:
            self.img_mode_btn.pack(side="left", padx=(0, 4))
            self.cmp_mode_btn.pack(side="left", padx=(0, 8))

        tk.Button(
            bar, text="Close", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=2, cursor="hand2", command=self.win.destroy,
        ).pack(side="right")
        tk.Frame(self.win, bg=BORDER, height=1).pack(fill="x")

        self.stage = tk.Frame(self.win, bg="#121212", padx=14, pady=10)
        self.stage.pack(fill="both", expand=True)
        self.image_canvas = tk.Canvas(self.stage, bg="#111111", highlightthickness=1, highlightbackground="#2b2b2b", bd=0)
        self.image_canvas.bind("<Configure>", lambda _e: self._render_image())
        self.slider = _TkComparisonSlider(self.stage, cache, height=480)

        tk.Frame(self.win, bg=BORDER, height=1).pack(fill="x")
        footer = tk.Frame(self.win, bg="#181818", padx=14, pady=8)
        footer.pack(fill="x")
        self.prev_btn = tk.Button(
            footer, text="← Prev", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.prev_item,
        )
        self.prev_btn.pack(side="left")
        self.caption_var = tk.StringVar(value="")
        tk.Label(footer, textvariable=self.caption_var, bg="#181818", fg=MUTED, font=(UI_FONT, 9), anchor="center").pack(
            side="left", fill="x", expand=True, padx=10,
        )
        self.next_btn = tk.Button(
            footer, text="Next →", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.next_item,
        )
        self.next_btn.pack(side="right")

        self.win.bind("<Escape>", lambda _e: self.win.destroy())
        self.win.bind("<Left>", lambda _e: self.prev_item() if self._mode == "gallery" else None)
        self.win.bind("<Right>", lambda _e: self.next_item() if self._mode == "gallery" else None)
        self._sync_view()

    def set_mode(self, mode: str) -> None:
        if mode == "compare" and self._comparisons:
            self._mode = "compare"
        elif self._items:
            self._mode = "gallery"
        self._sync_view()

    def prev_item(self) -> None:
        if self._mode == "compare" and len(self._comparisons) > 1:
            self._cmp_index = (self._cmp_index - 1) % len(self._comparisons)
            self._sync_view()
        elif self._mode == "gallery" and len(self._items) > 1:
            self._index = (self._index - 1) % len(self._items)
            self._sync_view()

    def next_item(self) -> None:
        if self._mode == "compare" and len(self._comparisons) > 1:
            self._cmp_index = (self._cmp_index + 1) % len(self._comparisons)
            self._sync_view()
        elif self._mode == "gallery" and len(self._items) > 1:
            self._index = (self._index + 1) % len(self._items)
            self._sync_view()

    def _render_image(self) -> None:
        if self._mode != "gallery" or not self._items:
            return
        w = max(240, self.image_canvas.winfo_width() if self.image_canvas.winfo_width() > 20 else 920)
        h = max(160, self.image_canvas.winfo_height() if self.image_canvas.winfo_height() > 20 else 500)
        item = self._items[self._index]
        self._current_photo = self._cache.get_fitted(item.path, w - 4, h - 4)
        self.image_canvas.delete("all")
        if self._current_photo is not None:
            self.image_canvas.create_image(w // 2, h // 2, anchor="center", image=self._current_photo)

    def _sync_view(self) -> None:
        self.image_canvas.pack_forget()
        self.slider.pack_forget()
        if self._mode == "compare" and self._comparisons:
            pair = self._comparisons[self._cmp_index]
            self.slider.pack(fill="both", expand=True)
            self.slider.set_pair(pair, reset_ratio=False)
            self.counter_var.set(f"Comparison {self._cmp_index + 1} / {len(self._comparisons)}")
            self.caption_var.set(f"{pair.title}  ·  Drag divider or use ← / → ({pair.before_label} vs {pair.after_label})")
            multi = len(self._comparisons) > 1
        elif self._items:
            item = self._items[self._index]
            self.image_canvas.pack(fill="both", expand=True)
            self._render_image()
            self.counter_var.set(f"{self._index + 1} / {len(self._items)}")
            self.caption_var.set(item.caption or item.rel_path)
            multi = len(self._items) > 1
        else:
            multi = False
        st = "normal" if multi else "disabled"
        self.prev_btn.configure(state=st)
        self.next_btn.configure(state=st)


class _TkMediaShowcase(tk.Frame):
    """Compact integrated Tk mod media panel: 16:9 preview, Interactive Comparison Slider, and thumbnail strip."""

    def __init__(self, parent: tk.Misc, root_win: tk.Tk, cache: _TkImageCache) -> None:
        super().__init__(parent, bg=SURFACE, highlightthickness=0, bd=0)
        self._root_win = root_win
        self._cache = cache
        self._title = ""
        self._gallery_items: list[GalleryImage] = []
        self._comparisons: list[ComparisonPair] = []
        self._thumb_refs: list[tk.PhotoImage] = []
        self._thumb_widgets: list[tk.Label] = []
        self._pair_buttons: list[tk.Button] = []
        self._hero_photo: tk.PhotoImage | None = None
        self._last_hero_render_key: tuple[Path, int, int] | None = None
        self._hero_resize_after_id: str | None = None
        self.bind("<Destroy>", self._on_destroy, add="+")
        self._mode = "gallery"
        self._selected_index = 0
        self._selected_cmp = 0
        self._collapsed = False

        # Quiet Header Bar
        top = tk.Frame(self, bg=SURFACE)
        top.pack(fill="x", pady=(0, 5))
        self.cover_tab_btn = tk.Button(
            top, text="Images", bg="#2a2a2a", fg="#f2f2f2", activebackground=BTN_ACTIVE, activeforeground="#ffffff",
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#3f3f3f", highlightthickness=1,
            padx=7, pady=1, cursor="hand2", command=lambda: self.set_mode("gallery"),
        )
        self.cover_tab_btn.pack(side="left", padx=(0, 4))

        self.compare_tab_btn = tk.Button(
            top, text="Compare", bg=SURFACE, fg="#8fc29d", activebackground="#213027", activeforeground="#ffffff",
            font=(UI_FONT, 8, "bold"), relief="flat", highlightthickness=0,
            padx=7, pady=1, cursor="hand2", command=lambda: self.set_mode("compare"),
        )

        self.collapse_btn = tk.Button(
            top, text="Hide", bg=SURFACE, fg="#b0b0b0", activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightthickness=0,
            padx=6, pady=1, cursor="hand2", command=self.toggle_collapsed,
        )
        self.collapse_btn.pack(side="right")

        self.lightbox_btn = tk.Button(
            top, text="Lightbox", bg=SURFACE, fg="#b0b0b0", activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightthickness=0,
            padx=6, pady=1, cursor="hand2", command=self.open_lightbox,
        )
        self.lightbox_btn.pack(side="right", padx=(0, 4))

        self.body = tk.Frame(self, bg=SURFACE)
        self.body.pack(fill="x")

        self.pair_bar = tk.Frame(self.body, bg=SURFACE)

        # Compact 16:9 stage (176px height matching ~310px media column cleanly)
        self.stage_frame = tk.Frame(self.body, bg=SURFACE, height=round(176 * getattr(root_win, "_loader_scale", 1.0)))
        self.stage_frame.pack(fill="x")
        self.stage_frame.pack_propagate(False)

        self.hero_canvas = tk.Canvas(
            self.stage_frame, bg=SURFACE, height=176, highlightthickness=1, highlightbackground="#2d2d2d",
            bd=0, cursor="hand2",
        )
        self.hero_canvas.bind("<Configure>", lambda _e: self._schedule_hero_render())
        self.hero_canvas.bind("<Button-1>", lambda _e: self.open_lightbox())

        self.comparison_slider = _TkComparisonSlider(self.stage_frame, cache, height=176)

        self.caption_var = tk.StringVar(value="")
        tk.Label(
            self.body, textvariable=self.caption_var, bg=SURFACE, fg=MUTED, font=(UI_FONT, 8), anchor="w",
        ).pack(fill="x", pady=(4, 3))

        # Horizontal scrollable thumbnail strip
        self.thumb_wrap = tk.Frame(self.body, bg=SURFACE, height=52)
        self.thumb_canvas = tk.Canvas(self.thumb_wrap, bg=SURFACE, height=46, highlightthickness=0, bd=0)
        self.thumb_scroll = tk.Scrollbar(
            self.thumb_wrap, orient="horizontal", command=self.thumb_canvas.xview,
            bg=SURFACE, troughcolor=SURFACE, activebackground="#666666", width=7, relief="flat", bd=0,
        )
        self.thumb_inner = tk.Frame(self.thumb_canvas, bg=SURFACE)
        self.thumb_canvas.create_window((0, 0), window=self.thumb_inner, anchor="nw")
        self.thumb_canvas.configure(xscrollcommand=self.thumb_scroll.set)
        self.thumb_canvas.pack(fill="x")
        self.thumb_scroll.pack(fill="x")
        self.thumb_inner.bind("<Configure>", lambda _e: self.thumb_canvas.configure(scrollregion=self.thumb_canvas.bbox("all")))

    @property
    def mode(self) -> str:
        return self._mode

    def set_media(self, title: str, media: ModMedia | None) -> bool:
        self._title = title
        self._gallery_items = list(media.gallery_with_cover()) if media is not None else []
        self._comparisons = list(media.comparisons) if media is not None else []
        self._selected_index = 0
        self._selected_cmp = 0
        self._last_hero_render_key = None

        for child in self.thumb_inner.winfo_children():
            child.destroy()
        self._thumb_refs.clear()
        self._thumb_widgets.clear()

        for child in self.pair_bar.winfo_children():
            child.destroy()
        self._pair_buttons.clear()

        has_content = bool(self._gallery_items or self._comparisons)
        if not has_content:
            return False

        for idx, img in enumerate(self._gallery_items):
            ph = self._cache.get_fitted(img.path, 72, 40, cover=True)
            if ph is not None:
                self._thumb_refs.append(ph)
            lbl = tk.Label(
                self.thumb_inner,
                image=ph if ph is not None else "",
                text="" if ph is not None else img.rel_path[:10],
                bg="#141414",
                fg=MUTED,
                highlightthickness=2,
                highlightbackground="#2b2b2b",
                bd=0,
                cursor="hand2",
            )
            lbl.pack(side="left", padx=(0, 5), pady=2)
            lbl.bind("<Button-1>", lambda _e, i=idx: self.select_gallery_index(i))
            lbl.bind("<Double-Button-1>", lambda _e, i=idx: (self.select_gallery_index(i), self.open_lightbox()))
            self._thumb_widgets.append(lbl)

        self.thumb_wrap.pack_forget()
        if len(self._gallery_items) > 1:
            self.thumb_wrap.pack(fill="x")

        for idx, pair in enumerate(self._comparisons):
            btn = tk.Button(
                self.pair_bar, text=pair.title, bg="#1f1f1f", fg="#a8a8a8",
                activebackground=BTN_ACTIVE, activeforeground="#ffffff",
                font=(UI_FONT, 8), relief="flat", highlightbackground="#303030", highlightthickness=1,
                padx=7, pady=1, cursor="hand2", command=lambda i=idx: self.select_comparison_index(i),
            )
            btn.pack(side="left", padx=(0, 4))
            self._pair_buttons.append(btn)

        img_cnt = len(self._gallery_items)
        self.cover_tab_btn.configure(text=f"Images ({img_cnt})" if img_cnt > 1 else "Cover")
        self.cover_tab_btn.pack_forget()
        if img_cnt > 0:
            self.cover_tab_btn.pack(side="left", padx=(0, 5))

        cmp_cnt = len(self._comparisons)
        self.compare_tab_btn.pack_forget()
        if cmp_cnt > 0:
            self.compare_tab_btn.configure(text=f"Compare ({cmp_cnt})" if cmp_cnt > 1 else "Compare")
            self.compare_tab_btn.pack(side="left", padx=(0, 5))

        self._mode = "gallery" if self._gallery_items else "compare"
        self._sync_stage()
        return True

    def toggle_collapsed(self) -> None:
        self._collapsed = not self._collapsed
        if self._collapsed:
            self.body.pack_forget()
            self.collapse_btn.configure(text="Show")
        else:
            self.body.pack(fill="x")
            self.collapse_btn.configure(text="Hide")

    def set_mode(self, mode: str) -> None:
        if mode == "compare" and self._comparisons:
            self._mode = "compare"
        elif self._gallery_items:
            self._mode = "gallery"
        if self._collapsed:
            self.toggle_collapsed()
        self._sync_stage()

    def select_gallery_index(self, index: int) -> None:
        if 0 <= index < len(self._gallery_items):
            self._selected_index = index
            self._mode = "gallery"
            if self._collapsed:
                self.toggle_collapsed()
            self._sync_stage()

    def select_comparison_index(self, index: int) -> None:
        if 0 <= index < len(self._comparisons):
            self._selected_cmp = index
            self._mode = "compare"
            self._sync_stage()

    def _on_destroy(self, event) -> None:
        if getattr(event, "widget", None) is self:
            self.cancel_pending_renders()

    def cancel_pending_renders(self) -> None:
        if self._hero_resize_after_id is not None:
            try:
                self.after_cancel(self._hero_resize_after_id)
            except tk.TclError:
                pass
            self._hero_resize_after_id = None

    def _schedule_hero_render(self) -> None:
        if self._mode != "gallery" or not self._gallery_items:
            return
        w = max(200, self.hero_canvas.winfo_width() if self.hero_canvas.winfo_width() > 20 else 312)
        h = max(120, self.hero_canvas.winfo_height() if self.hero_canvas.winfo_height() > 20 else 176)
        img = self._gallery_items[self._selected_index]
        if (img.path, w, h) == self._last_hero_render_key and self._hero_photo is not None:
            return
        self.cancel_pending_renders()
        self._hero_resize_after_id = self.after(20, self._render_hero)

    def _render_hero(self) -> None:
        self._hero_resize_after_id = None
        if self._mode != "gallery" or not self._gallery_items:
            return
        try:
            if not self.hero_canvas.winfo_exists():
                return
        except tk.TclError:
            return
        w = max(200, self.hero_canvas.winfo_width() if self.hero_canvas.winfo_width() > 20 else 312)
        h = max(120, self.hero_canvas.winfo_height() if self.hero_canvas.winfo_height() > 20 else 176)
        img = self._gallery_items[self._selected_index]
        render_key = (img.path, w, h)
        if render_key == self._last_hero_render_key and self._hero_photo is not None:
            return
        self._hero_photo = self._cache.get_fitted(img.path, w - 2, h - 2)
        self._last_hero_render_key = render_key if self._hero_photo is not None else None
        self.hero_canvas.delete("all")
        if self._hero_photo is not None:
            self.hero_canvas.create_image(w // 2, h // 2, anchor="center", image=self._hero_photo)

    def _sync_stage(self) -> None:
        is_cmp = self._mode == "compare" and bool(self._comparisons)
        self.cover_tab_btn.configure(
            bg="#2b2b2b" if not is_cmp else SURFACE,
            fg="#f2f2f2" if not is_cmp else MUTED,
            highlightbackground="#454545" if not is_cmp else SURFACE,
        )
        self.compare_tab_btn.configure(
            bg="#1f2e24" if is_cmp else SURFACE,
            fg="#dff2e4" if is_cmp else "#92c49e",
            highlightbackground="#4b7559" if is_cmp else SURFACE,
        )

        self.pair_bar.pack_forget()
        if is_cmp and len(self._comparisons) > 1:
            self.pair_bar.pack(fill="x", pady=(0, 5), before=self.stage_frame)
        for idx, pbtn in enumerate(self._pair_buttons):
            active = idx == self._selected_cmp
            pbtn.configure(
                bg="#233328" if active else "#1f1f1f",
                fg="#d7eedd" if active else "#a8a8a8",
                highlightbackground="#4f7d5e" if active else "#303030",
            )

        self.thumb_wrap.pack_forget()
        if (not is_cmp) and len(self._gallery_items) > 1:
            self.thumb_wrap.pack(fill="x")
        for idx, tw in enumerate(self._thumb_widgets):
            active = (not is_cmp) and idx == self._selected_index
            tw.configure(highlightbackground=GOOD if active else "#303030")

        self.hero_canvas.pack_forget()
        self.comparison_slider.pack_forget()
        if is_cmp:
            pair = self._comparisons[self._selected_cmp]
            self.comparison_slider.pack(fill="both", expand=True)
            self.comparison_slider.set_pair(pair, reset_ratio=True)
            self.caption_var.set(f"{pair.title}  ·  Drag or ← / →")
        elif self._gallery_items:
            img = self._gallery_items[self._selected_index]
            self.hero_canvas.pack(fill="both", expand=True)
            self._render_hero()
            cap = img.caption or img.rel_path
            self.caption_var.set(f"{cap}  ({self._selected_index + 1} / {len(self._gallery_items)})")

    def create_lightbox(self, *, start_banner: Path | None = None) -> TkMediaLightbox | None:
        items = list(self._gallery_items)
        start_idx = self._selected_index
        mode = self._mode
        if start_banner is not None:
            banner_item = GalleryImage(path=start_banner, rel_path=start_banner.name, caption=f"{self._title} — Banner")
            items = [banner_item] + items
            start_idx = 0
            mode = "gallery"
        if not items and not self._comparisons:
            return None
        return TkMediaLightbox(
            self._root_win,
            self._title or "Media Viewer",
            items,
            self._comparisons,
            self._cache,
            start_mode=mode,
            start_index=start_idx,
            start_comparison=self._selected_cmp,
        )

    def open_lightbox(self) -> None:
        dlg = self.create_lightbox()
        if dlg is not None:
            dlg.win.grab_set()
            self._root_win.wait_window(dlg.win)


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
        _window_size(self.win, 680, 460)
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


class TkMapEditBackupsDialog:
    """Read-only chooser for edited-map backups in the selected profile."""

    def __init__(self, parent: tk.Misc, profile_dir: Path) -> None:
        self.profile_dir = profile_dir
        self._records: list[saves.MapEditBackupRecord] = []
        self._poll_id: str | None = None
        replies: queue.SimpleQueue[tuple[list[saves.MapEditBackupRecord], str]] = queue.SimpleQueue()
        self._replies = replies

        self.win = tk.Toplevel(parent)
        self.win.title("Map Edit Backups")
        self.win.transient(parent)
        self.win.configure(bg=BG, padx=14, pady=12)
        _window_size(self.win, 650, 390)
        self.win.minsize(410, 246)

        listing = tk.Frame(self.win, bg=BG)
        listing.pack(fill="both", expand=True)
        listing.grid_rowconfigure(0, weight=1)
        listing.grid_columnconfigure(0, weight=1)
        self.entries = tk.Listbox(
            listing, bg=FIELD, fg=FG, selectbackground="#323b45", selectforeground="#ffffff",
            font=(UI_FONT, 9), relief="flat", exportselection=False,
        )
        self.entries.grid(row=0, column=0, sticky="nsew")
        scroll_y = ttk.Scrollbar(listing, orient="vertical", command=self.entries.yview)
        scroll_y.grid(row=0, column=1, sticky="ns")
        scroll_x = ttk.Scrollbar(listing, orient="horizontal", command=self.entries.xview)
        scroll_x.grid(row=1, column=0, sticky="ew")
        self.entries.configure(yscrollcommand=scroll_y.set, xscrollcommand=scroll_x.set)
        self.status = tk.StringVar(master=self.win, value="Checking map edit backups…")
        tk.Label(
            self.win, textvariable=self.status, bg=BG, fg=MUTED, anchor="w", justify="left", wraplength=380,
        ).pack(fill="x", pady=(6, 0))

        footer = tk.Frame(self.win, bg=BG)
        footer.pack(fill="x", pady=(8, 0))
        ttk.Button(footer, text="Close", command=self.win.destroy).pack(side="right")
        self.open_btn = ttk.Button(footer, text="Open Folder", state="disabled", command=self.open_selected_folder)
        self.open_btn.pack(side="right", padx=(0, 8))
        self.entries.bind(
            "<<ListboxSelect>>",
            lambda _event: self.open_btn.configure(state="normal" if self.entries.curselection() else "disabled"),
        )
        self.win.bind("<Escape>", lambda _event: self.win.destroy())
        self.win.bind("<Destroy>", self._cancel_poll)

        def scan() -> None:
            try:
                replies.put((saves.list_map_edit_backups(profile_dir), ""))
            except Exception as error:
                replies.put(([], f"Could not list map edit backups. {error}"))

        threading.Thread(target=scan, name="dt-map-edit-backups-tk", daemon=True).start()
        self._poll_id = self.win.after(25, self._poll_records)

    def _poll_records(self) -> None:
        self._poll_id = None
        try:
            self._records, error = self._replies.get_nowait()
        except queue.Empty:
            self._poll_id = self.win.after(25, self._poll_records)
            return
        for record in self._records:
            name = f"{record.site_name} · " if record.site_name else ""
            files = f"{record.file_count} file{'s' if record.file_count != 1 else ''}"
            self.entries.insert("end", f"{name}{record.backup_id} · {record.status.title()} · {files}")
        self.status.set(error or ("" if self._records else "No map edit backups in this profile."))

    def _cancel_poll(self, event: tk.Event) -> None:
        if event.widget is self.win and self._poll_id is not None:
            self.win.after_cancel(self._poll_id)
            self._poll_id = None

    def open_selected_folder(self) -> None:
        selection = self.entries.curselection()
        if not selection:
            return
        record = self._records[selection[0]]
        try:
            folder = saves.map_edit_backup_folder(self.profile_dir, record.backup_id)
            _open_folder_native(folder)
        except (OSError, ValueError) as error:
            self.status.set(f"Could not open this map edit backup. {error}")
        else:
            self.status.set("")

    def show_modal(self) -> None:
        previous_grab = self.win.grab_current()
        self.win.grab_set()
        try:
            self.win.wait_window()
        finally:
            try:
                if previous_grab is not None and previous_grab.winfo_exists():
                    previous_grab.grab_set()
            except tk.TclError:
                pass


class TkSavesBackupsDialog:
    """Dark-themed Dirt Town saves, automatic backups, and refused-save recovery dialog (tkinter)."""

    _KIND_LABELS = saves.BACKUP_KIND_LABELS

    def __init__(
        self,
        parent: tk.Tk,
        game_dir: Path | None,
        profile_dir: Path,
        *,
        focus_game_backups: bool = False,
        on_action=None,
    ) -> None:
        self.game_dir = game_dir
        self.profile_dir = profile_dir.expanduser().resolve()
        self._on_action = on_action
        self.actions_taken: list[str] = []
        self._mode = "game" if focus_game_backups else "loader"
        self._loader_records: list = []
        self._game_records: list = []
        self._refused_names: set[str] = set()

        self.win = tk.Toplevel(parent)
        self.win.title("Dirt Town Saves & Backups")
        _window_size(self.win, 680, 470)
        self.win.minsize(520, 360)
        self.win.configure(bg=BG)
        self.win.transient(parent)

        body = tk.Frame(self.win, bg=BG, padx=14, pady=12)
        body.pack(fill="both", expand=True)

        tk.Label(
            body, text=f"Profile: {self.profile_dir}", bg=BG, fg=MUTED, font=(MONO_FONT, 8), anchor="w",
        ).pack(fill="x", pady=(0, 6))

        self.summary_var = tk.StringVar(value="")
        tk.Label(
            body, textvariable=self.summary_var, bg=BG, fg=FG, font=(UI_FONT, 9), anchor="w", justify="left", wraplength=640,
        ).pack(fill="x", pady=(0, 6))

        self.refused_var = tk.StringVar(value="")
        self.refused_lbl = tk.Label(
            body, textvariable=self.refused_var, bg=BG, fg=WARN, font=(UI_FONT, 8, "bold"), anchor="w", justify="left", wraplength=640,
        )

        tab_row = tk.Frame(body, bg=BG)
        tab_row.pack(fill="x", pady=(2, 6))
        self.loader_tab_btn = tk.Button(
            tab_row, text="Loader Backups", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=lambda: self.set_mode("loader"),
        )
        self.loader_tab_btn.pack(side="left", padx=(0, 6))
        self.game_tab_btn = tk.Button(
            tab_row, text="Dirt Town backup/", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=lambda: self.set_mode("game"),
        )
        self.game_tab_btn.pack(side="left")
        self.map_edit_backups_btn = tk.Button(
            tab_row, text="Map Edit Backups…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=3, cursor="hand2", command=self.on_map_edit_backups,
        )
        self.map_edit_backups_btn.pack(side="left", padx=(6, 0))
        self.backup_now_btn = tk.Button(
            tab_row, text="Back Up Now", bg=ACCENT, fg=ACCENT_FG, activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 8, "bold"), relief="flat", padx=10, pady=3, cursor="hand2", command=self.on_backup_now,
        )
        self.backup_now_btn.pack(side="right")

        list_frame = tk.Frame(body, bg=BG)
        list_frame.pack(fill="both", expand=True)
        self.listbox = tk.Listbox(
            list_frame, bg=FIELD, fg=FG, selectbackground="#323b45", selectforeground="#ffffff",
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1, activestyle="none",
        )
        self.listbox.pack(side="left", fill="both", expand=True)
        sb = tk.Scrollbar(list_frame, orient="vertical", command=self.listbox.yview, bg=BG, troughcolor=BG, width=8)
        sb.pack(side="right", fill="y")
        self.listbox.configure(yscrollcommand=sb.set)
        self.listbox.bind("<<ListboxSelect>>", lambda _e: self._sync_restore_enabled())

        self.include_vehicle_sidecars_var = tk.BooleanVar(value=False)
        self.include_vehicle_sidecars_chk = tk.Checkbutton(
            body,
            text="Also restore vehicle sidecars and recovery copies",
            variable=self.include_vehicle_sidecars_var,
            bg=BG, fg=MUTED, selectcolor=CHECK_BG, activebackground=BG, activeforeground=FG,
            font=(UI_FONT, 8), highlightthickness=0, bd=0, anchor="w",
        )
        self.include_vehicle_sidecars_chk.pack(fill="x", pady=(6, 2))

        self.status_var = tk.StringVar(
            value="Restoring brings back this backup's saves and player settings, including key bindings. Your current files are backed up first. Close Dirt Town before restoring."
        )
        self.status_lbl = tk.Label(
            body, textvariable=self.status_var, bg=BG, fg=MUTED, font=(UI_FONT, 8), anchor="w", justify="left", wraplength=640,
        )
        self.status_lbl.pack(fill="x", pady=(4, 8))

        btns = tk.Frame(body, bg=BG)
        btns.pack(fill="x")
        tk.Button(
            btns, text="Open Saves Folder", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", command=self.open_saves_folder,
        ).pack(side="left", padx=(0, 6))
        tk.Button(
            btns, text="Open Backups Folder", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", command=self.open_backups_folder,
        ).pack(side="left")

        tk.Button(
            btns, text="Close", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self.win.destroy,
        ).pack(side="right")
        self.restore_btn = tk.Button(
            btns, text="Restore Selected", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=4, cursor="hand2", command=self.on_restore_selected,
        )
        self.restore_btn.pack(side="right", padx=(0, 6))

        self.refresh()

    def set_mode(self, mode: str) -> None:
        self._mode = "game" if mode == "game" else "loader"
        self.refresh()

    def refresh(self) -> None:
        ov = inspect_save_overview(self.profile_dir)
        plan = inspect_uninstall_plan(self.game_dir, profile_dir=self.profile_dir) if self.game_dir else None
        self._loader_records = list(ov.loader_backups)
        self._game_records = list(ov.game_backups)
        self._refused_names = {r.backup_name for r in ov.refused_saves if r.backup_name}

        vf_txt = f" · {len(ov.vf_sidecars)} Vehicle Framework sidecar(s)" if ov.vf_sidecars else ""
        compat_txt = f" {plan.summary}" if plan else ""
        self.summary_var.set(
            f"Active saves: {len(ov.active_saves)}{vf_txt} · "
            f"Loader backups: {len(ov.loader_backups)} · Game backup/: {len(ov.game_backups)}.{compat_txt}"
        )

        self.refused_lbl.pack_forget()
        if ov.refused_saves:
            lines = [f"• {r.raw_line}" for r in ov.refused_saves[:3]]
            self.refused_var.set("Dirt Town set aside save(s) in backup/ (nothing was deleted):\n" + "\n".join(lines))
            self.refused_lbl.pack(fill="x", pady=(0, 6), before=self.loader_tab_btn.master)

        self.loader_tab_btn.configure(
            text=f"Loader Backups ({len(self._loader_records)})",
            bg="#2d343b" if self._mode == "loader" else BTN,
        )
        self.game_tab_btn.configure(
            text=f"Dirt Town backup/ ({len(self._game_records)})",
            bg="#2d343b" if self._mode == "game" else BTN,
        )
        if self._mode == "loader":
            self.include_vehicle_sidecars_chk.pack(fill="x", pady=(6, 2), before=self.status_lbl)
        else:
            self.include_vehicle_sidecars_chk.pack_forget()

        self.listbox.delete(0, "end")
        if self._mode == "loader":
            for rec in self._loader_records:
                sidecars = rec.vehicle_sidecar_count
                self.listbox.insert(
                    "end",
                    f"{saves.loader_backup_display_label(rec)} ({format_bytes(rec.total_bytes)})",
                )
            if not self._loader_records:
                self.listbox.insert("end", "No loader backups yet — click 'Back Up Now' or apply mods to create one.")
        else:
            for gb in self._game_records:
                refused_tag = "[SET ASIDE] " if gb.filename in self._refused_names else ""
                site_txt = gb.header.site_id or "?"
                stamp_txt = f" · stamp {gb.header.site_stamp_hex[:8]}" if gb.header.site_stamp_hex else ""
                header_txt = "" if gb.header.is_valid_digsaveg else " · Unreadable save header"
                self.listbox.insert(
                    "end",
                    f"{refused_tag}{gb.target_save_name}  ←  {gb.filename}  "
                    f"({gb.timestamp_display} · {site_txt}{stamp_txt} · {format_bytes(gb.size_bytes)}{header_txt})",
                )
            if not self._game_records:
                self.listbox.insert("end", "No saves found in Dirt Town's profile backup/ folder.")

        items = self._loader_records if self._mode == "loader" else self._game_records
        if items:
            self.listbox.selection_set(0)
        self._sync_restore_enabled()

    def _selected_index(self) -> int | None:
        sel = self.listbox.curselection()
        if not sel:
            return None
        return int(sel[0])

    def _sync_restore_enabled(self) -> None:
        idx = self._selected_index()
        items = self._loader_records if self._mode == "loader" else self._game_records
        can_restore = idx is not None and 0 <= idx < len(items) and (
            self._mode == "loader" or self._game_records[idx].header.is_valid_digsaveg
        )
        self.restore_btn.configure(state="normal" if can_restore else "disabled")

    def on_backup_now(self) -> None:
        try:
            rec = create_save_backup(self.profile_dir, reason="manual", kind="manual", pinned=True, dedupe=False)
            if rec is None:
                self.status_var.set("No active saves or player progression files found to back up.")
                self.status_lbl.configure(fg=WARN)
                return
            msg = f"Created pinned backup {rec.backup_id} ({rec.save_count} save(s), {format_bytes(rec.total_bytes)})."
            self.actions_taken.append(msg)
            self._mode = "loader"
            self.refresh()
            self.status_var.set(msg)
            self.status_lbl.configure(fg=GOOD)
            if self._on_action is not None:
                self._on_action(msg)
        except Exception as err:
            self.status_var.set(f"Backup failed: {err}")
            self.status_lbl.configure(fg=ERR)

    def on_restore_selected(self) -> None:
        idx = self._selected_index()
        if idx is None:
            return
        try:
            if self._mode == "loader":
                if not (0 <= idx < len(self._loader_records)):
                    return
                rec = self._loader_records[idx]
                res = restore_loader_backup(
                    self.profile_dir,
                    rec.backup_id,
                    restore_player_files=True,
                    restore_vehicle_sidecars=bool(self.include_vehicle_sidecars_var.get()),
                )
                save_count = len(res["restored_saves"])
                restored_files = (
                    (save_count, "save"),
                    (len(res["restored_player_files"]), "player file"),
                    (len(res.get("restored_mod_settings", ())), "mod settings file"),
                    (len(res["restored_vehicle_sidecars"]), "vehicle sidecar"),
                )
                summary = ", ".join(
                    f"{count} {label}{'s' if count != 1 else ''}"
                    for count, label in restored_files if count
                )
                msg = (f"Restored {summary} from {rec.backup_id}." if summary
                       else f"No files restored from {rec.backup_id}.")
                if save_count:
                    msg += " Save timestamps updated for Steam Cloud."
            else:
                if not (0 <= idx < len(self._game_records)):
                    return
                gb = self._game_records[idx]
                res = restore_game_backup(self.profile_dir, gb.filename)
                msg = (
                    f"Restored {gb.filename} -> saves/{res['restored_save']} "
                    "(previous save backed up; timestamp updated for Steam Cloud)."
                )
            self.actions_taken.append(msg)
            self.refresh()
            self.status_var.set(msg)
            self.status_lbl.configure(fg=GOOD)
            if self._on_action is not None:
                self._on_action(msg)
        except Exception as err:
            self.status_var.set(f"Restore failed: {err}")
            self.status_lbl.configure(fg=ERR)

    def on_map_edit_backups(self) -> None:
        TkMapEditBackupsDialog(self.win, self.profile_dir).show_modal()

    def open_saves_folder(self) -> None:
        target = self.profile_dir / "saves"
        if not target.is_dir():
            target = self.profile_dir
        _open_folder_native(target)

    def open_backups_folder(self) -> None:
        target = self.profile_dir / SAVE_BACKUP_DIR_NAME
        target.mkdir(parents=True, exist_ok=True)
        _open_folder_native(target)


class TkTrustWarningDialog:
    """Modal Tkinter dialog warning users before adding or running untrusted third-party DLLs."""

    def __init__(
        self,
        parent: tk.Tk,
        entries: list[UntrustedDllEntry],
        context_label: str,
        *,
        chainload_override: bool = False,
    ) -> None:
        self.entries = list(entries)
        self.context_label = context_label
        self.allowed = False
        self._summary_text = "\n".join(format_untrusted_dll_lines(self.entries))

        self.win = tk.Toplevel(parent)
        self.win.withdraw()
        self.win.title("Import as Chainload DLL" if chainload_override else "Untrusted Third-Party DLL Warning")
        self.win.minsize(480, 310)
        self.win.configure(bg=BG)
        self.win.transient(parent)
        self.win.protocol("WM_DELETE_WINDOW", self.confirm_cancel)
        self.win.bind("<Escape>", lambda _e: self.confirm_cancel())

        style = ttk.Style(self.win)
        try:
            style.configure("DarkTrust.TCheckbutton", background=BG, foreground=FG, font=(UI_FONT, 9))
            style.map("DarkTrust.TCheckbutton", background=[("active", BG)], foreground=[("active", "#ffffff")])
        except tk.TclError:
            pass

        body = tk.Frame(self.win, bg=BG, padx=16, pady=14)
        body.pack(fill="both", expand=True)

        footer = tk.Frame(body, bg=BG)
        footer.pack(side="bottom", fill="x", pady=(8, 0))

        viewport = tk.Frame(body, bg=BG)
        viewport.pack(fill="both", expand=True)
        canvas = tk.Canvas(viewport, bg=BG, highlightthickness=0, borderwidth=0, width=1, height=1)
        scrollbar = ttk.Scrollbar(viewport, orient="vertical", command=canvas.yview)
        scrollbar.pack(side="right", fill="y")
        canvas.pack(side="left", fill="both", expand=True)
        canvas.configure(yscrollcommand=scrollbar.set)
        content = tk.Frame(canvas, bg=BG)
        content_window = canvas.create_window(0, 0, window=content, anchor="nw")
        content.bind("<Configure>", lambda _event: canvas.configure(scrollregion=canvas.bbox("all")))
        self.win.bind("<MouseWheel>", lambda event: canvas.yview_scroll(-1 if event.delta > 0 else 1, "units"))
        self.win.bind("<Button-4>", lambda _event: canvas.yview_scroll(-1, "units"))
        self.win.bind("<Button-5>", lambda _event: canvas.yview_scroll(1, "units"))

        hdr = tk.Frame(content, bg=BG)
        hdr.pack(fill="x", pady=(0, 6))
        badge = tk.Label(
            hdr, text="WARNING", bg="#332a1b", fg=WARN, font=(UI_FONT, 8, "bold"), padx=6, pady=2,
        )
        badge.pack(side="left", padx=(0, 8))
        title = tk.Label(
            hdr,
            text="Confirm third-party DLL import" if chainload_override else "Only add or run third-party DLLs from trusted sources",
            bg=BG, fg="#f2f2f2", font=(UI_FONT, 10, "bold"), anchor="w", justify="left",
        )
        title.pack(side="left", fill="x", expand=True)

        context = tk.Label(
            content, text=f"Action: {context_label}", bg=BG, fg=MUTED, font=(UI_FONT, 9), anchor="w",
            justify="left",
        )
        context.pack(fill="x", pady=(0, 6))

        message = tk.Label(
            content,
            text=(
                "The loader will try this DLL at game startup if you enable it and apply your mods. "
                "Compatibility is unverified. DLLs run with your user permissions, so only continue if you trust it."
                if chainload_override else
                "Native Windows DLLs execute with full access to your computer and files. "
                "Only import, chainload, or run third-party DLLs from trusted sources you have verified yourself."
            ),
            bg=BG, fg="#cfcfcf", font=(UI_FONT, 9), anchor="w", justify="left",
        )
        message.pack(fill="x", pady=(0, 8))

        def fit_content(width: int) -> None:
            canvas.itemconfigure(content_window, width=width)
            title.configure(wraplength=max(1, width - badge.winfo_reqwidth() - 8))
            context.configure(wraplength=width)
            message.configure(wraplength=width)

        canvas.bind("<Configure>", lambda event: fit_content(event.width))

        tk.Label(
            content,
            text=f"DETECTED THIRD-PARTY DLL(S) ({len(self.entries)})",
            bg=BG, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w",
        ).pack(fill="x", pady=(0, 4))

        self.details_box = tk.Text(
            content,
            bg=FIELD, fg="#e4e4e4", font=(MONO_FONT, 9),
            width=1, height=6, relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=8, pady=6, wrap="word",
        )
        self.details_box.insert("1.0", self._summary_text)
        self.details_box.configure(state="disabled")
        self.details_box.pack(fill="x")

        self.dont_show_var = tk.BooleanVar(value=False)
        self.dont_show_checkbox = ttk.Checkbutton(
            footer,
            text="Don't show this warning again",
            variable=self.dont_show_var,
            style="DarkTrust.TCheckbutton",
        )
        if not chainload_override:
            self.dont_show_checkbox.pack(anchor="w", pady=(0, 10))

        btn_row = tk.Frame(footer, bg=BG)
        btn_row.pack(fill="x")
        self.allow_btn = tk.Button(
            btn_row,
            text="Load this DLL anyway" if chainload_override else "Allow & Continue",
            bg=ACCENT, fg=ACCENT_FG, activebackground=ACCENT_ACTIVE, activeforeground=ACCENT_FG,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=12, pady=5, cursor="hand2",
            command=self.confirm_allow,
        )
        self.allow_btn.pack(side="right", padx=(8, 0))
        self.cancel_btn = tk.Button(
            btn_row,
            text="Cancel",
            bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=12, pady=5, cursor="hand2",
            command=self.confirm_cancel,
        )
        self.cancel_btn.pack(side="right")

        # Measure wrapped copy at the opening width. The footer keeps its space
        # if the monitor or a manual resize makes the viewport shorter.
        width = min(round(560 * getattr(parent, "_loader_scale", 1.0)), self.win.maxsize()[0])
        self.win.update_idletasks()
        fit_content(width - 32 - scrollbar.winfo_reqwidth())
        self.win.update_idletasks()
        height = content.winfo_reqheight() + footer.winfo_reqheight() + 36
        self.win.geometry(f"{width}x{min(max(360, height), self.win.maxsize()[1])}")
        self.win.deiconify()
        self.cancel_btn.focus_set()

    @property
    def summary_text(self) -> str:
        return self._summary_text

    @property
    def dont_show_again(self) -> bool:
        return bool(self.dont_show_var.get())

    def set_dont_show_again(self, value: bool) -> None:
        self.dont_show_var.set(bool(value))

    def confirm_allow(self) -> None:
        self.allowed = True
        self.win.destroy()

    def confirm_cancel(self) -> None:
        self.allowed = False
        self.win.destroy()


class _TkTooltip:
    """Lightweight stdlib hover tooltip for Tk labels/frames."""

    def __init__(self, widget: tk.Misc, text: str = "") -> None:
        self._widget = widget
        self._text = text
        self._tip: tk.Toplevel | None = None
        widget.bind("<Enter>", self._show, add="+")
        widget.bind("<Leave>", self._hide, add="+")
        widget.bind("<Destroy>", self._hide, add="+")

    def set_text(self, text: str) -> None:
        self._text = text
        if self._tip is not None:
            self._hide()

    def _show(self, _event=None) -> None:
        if not self._text or self._tip is not None:
            return
        try:
            x = self._widget.winfo_rootx() + 14
            y = self._widget.winfo_rooty() + self._widget.winfo_height() + 4
            tip = tk.Toplevel(self._widget)
            tip.wm_overrideredirect(True)
            tip.wm_geometry(f"+{x}+{y}")
            lbl = tk.Label(
                tip,
                text=self._text,
                bg="#2a2a2a",
                fg=FG,
                font=(UI_FONT, 8),
                justify="left",
                padx=7,
                pady=5,
                highlightbackground="#484848",
                highlightthickness=1,
            )
            lbl.pack()
            self._tip = tip
        except tk.TclError:
            self._tip = None

    def _hide(self, _event=None) -> None:
        if self._tip is not None:
            try:
                self._tip.destroy()
            except tk.TclError:
                pass
            self._tip = None


class TkLoaderApp:
    def __init__(
        self,
        root: tk.Tk,
        kit_dir: Path,
        data_dir: Path,
        loader_dir: Path,
        initial_paths: list[Path] | None = None,
        *,
        defer_initial_refresh: bool = False,
    ):
        self.root = root
        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self._initial_paths: list[Path] = [Path(p) for p in (initial_paths or ())]
        self._dnd_uninstall = None
        self._initializing = True
        self._updating_profile_var = False
        self._closing = False
        self._update_preview_worker: threading.Thread | None = None
        self._refresh_generation = 0
        self._inspect_in_flight = False
        self._initial_refresh_pending = bool(defer_initial_refresh)
        self._deferred_media_pending = bool(defer_initial_refresh)
        self._deferred_media_after_id: str | None = None
        self._inspect_poll_after_id: str | None = None
        self._inspect_queue: queue.SimpleQueue[tuple[int, GameStatus | None, Exception | None]] = queue.SimpleQueue()
        load_persistent_hash_cache(self.data_dir)
        self.prefs_path = data_dir / "loader-prefs.json"
        self.prefs = self._load_prefs()
        self.mods: list[ModPackage] = []
        self._staged_profile: tuple[str | None, dict] | None = None
        self._profile_exe_sha256: str | None = None
        self._profile_revision_error: str | None = None
        self.mod_check_vars: dict[str, tk.BooleanVar] = {}
        self.provider_vars: dict[str, tk.StringVar] = {}
        self._provider_values: dict[str, str] = {}
        self._provider_drafts: dict[str, str] = {}
        self._provider_warnings: dict[str, tk.Label] = {}
        self.overlay_order: list[str] = load_overlay_order(self.data_dir)
        self._selected_mod_id: str | None = None
        self._last_status: GameStatus | None = None
        self._pending_preserved_chainloads: dict[Path, bool] = {}
        self._selected_mod_configs: list[Path] = []
        self._row_widgets: dict[str, tuple[tk.Frame, tk.Checkbutton, tk.Label, tk.Label]] = {}
        self._row_mp_widgets: dict[str, tuple[tk.Frame, tk.Frame, tk.Label]] = {}
        self._mp_filter: str = "all"
        self._search_query: str = ""
        self._mp_filter_label_to_key: dict[str, str] = {}
        self._mp_filter_key_to_label: dict[str, str] = {}
        self._mp_summary_tooltip_text: str = ""
        self.health_action_buttons: dict[str, tk.Button] = {}
        self._overlay_conflict_items: list[dict] = []
        self._img_cache = _TkImageCache(root)
        self._loader_media: ModMedia | None = load_loader_media(self.loader_dir)
        self._active_banner_path: Path | None = None
        self._banner_photo: tk.PhotoImage | None = None
        self._last_banner_render_key: tuple[Path, int, int] | None = None
        self._banner_resize_after_id: str | None = None
        self._active_media_key: tuple[str, int] | None = None

        root.title("Dirt Town Native Mod Loader")
        percent = load_ui_scale(data_dir)
        self.scale = root._loader_scale = _configure_scale(root, percent)
        _window_size(root, 1120, 780)
        root.minsize(min(round(780 * self.scale), root.maxsize()[0]),
                     min(round(580 * self.scale), root.maxsize()[1]))
        root.configure(bg=BG)

        header = tk.Frame(root, bg=HEADER, padx=14, pady=10)
        header.pack(fill="x")
        tk.Label(header, text="Dirt Town Native Mod Loader", bg=HEADER, fg=FG, font=(UI_FONT, 11, "bold")).pack(side="left")
        self.scale_var = tk.StringVar(value=f"UI scale {percent}%")
        self.scale_menu = tk.OptionMenu(
            header, self.scale_var, *(f"UI scale {value}%" for value in UI_SCALES), command=self._save_ui_scale,
        )
        self.scale_menu.configure(
            bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG, relief="flat",
            highlightthickness=0, font=(UI_FONT, 8), padx=6, pady=2,
        )
        self.scale_menu["menu"].configure(bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG)
        self.scale_menu.pack(side="right", padx=(12, 0))
        _TkTooltip(self.scale_menu, "Change the interface scale on the next loader start")
        self.header_meta_var = tk.StringVar(value=f"Runtime Host ABI v1 · Build {steam.BUILD}")
        tk.Label(header, textvariable=self.header_meta_var, bg=HEADER, fg=MUTED, font=(UI_FONT, 9)).pack(side="right")
        tk.Frame(root, bg=BORDER, height=1).pack(fill="x")

        body = tk.Frame(root, bg=BG)

        # Left Sidebar
        left = tk.Frame(body, bg=BG, width=round(320 * self.scale), padx=10, pady=10)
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

        self.share_pack_btn = tk.Menubutton(
            prof_bar, text="Share…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=6, pady=2, cursor="hand2", direction="below",
        )
        self.share_pack_menu = tk.Menu(
            self.share_pack_btn, tearoff=0, bg=BTN, fg=FG,
            activebackground=BTN_ACTIVE, activeforeground=FG, font=(UI_FONT, 8),
        )
        self.share_pack_menu.add_command(label="Export Modpack / Preset…", command=self.on_export_pack)
        self.share_pack_menu.add_command(label="Copy Share Code", command=self.on_copy_share_code)
        self.share_pack_menu.add_separator()
        self.share_pack_menu.add_command(label="Import Pack / Preset File…", command=self.on_import_pack_file)
        self.share_pack_menu.add_command(label="Paste Share Code…", command=self.on_paste_share_code)
        self.share_pack_btn.configure(menu=self.share_pack_menu)
        self.share_pack_btn.pack(side="left", padx=(4, 0))

        # Compact Multiplayer Scope Filter Strip
        mp_filter_bar = tk.Frame(left, bg=BG)
        mp_filter_bar.pack(fill="x", pady=(0, 6))
        self.mp_filter_var = tk.StringVar(value="Co-op: All mods (0)")
        self.mp_filter_menu = tk.OptionMenu(
            mp_filter_bar, self.mp_filter_var, "Co-op: All mods (0)", command=self._on_mp_filter_label_selected,
        )
        self.mp_filter_menu.configure(
            bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            highlightbackground=BORDER, highlightthickness=1, relief="flat", font=(UI_FONT, 8), anchor="w", padx=6, pady=2,
        )
        self.mp_filter_menu["menu"].configure(bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG)
        self.mp_filter_menu.pack(fill="x")

        # Compact Live Search Bar directly above the mod list
        search_bar = tk.Frame(left, bg=BG)
        search_bar.pack(fill="x", pady=(0, 6))
        self._search_box = tk.Frame(
            search_bar, bg=FIELD, highlightbackground=BORDER, highlightcolor=GOOD, highlightthickness=1,
        )
        self._search_box.pack(fill="x")
        self.search_var = tk.StringVar(value="")
        search_inner = tk.Frame(self._search_box, bg=FIELD)
        search_inner.pack(side="left", fill="both", expand=True, padx=(6, 2), pady=2)
        self.search_entry = tk.Entry(
            search_inner,
            textvariable=self.search_var,
            bg=FIELD,
            fg=FG,
            insertbackground=FG,
            font=(UI_FONT, 8),
            relief="flat",
            bd=0,
            highlightthickness=0,
        )
        self.search_entry.pack(fill="x", expand=True, ipady=1)
        self._search_placeholder_lbl = tk.Label(
            search_inner,
            text="Search mods…",
            bg=FIELD,
            fg=MUTED,
            font=(UI_FONT, 8),
            anchor="w",
            cursor="xterm",
        )
        self._search_placeholder_lbl.place(x=1, rely=0.5, anchor="w")
        self._search_placeholder_lbl.bind("<Button-1>", lambda _e: self.search_entry.focus_set())
        self.search_entry.bind("<FocusIn>", lambda _e: self._search_box.configure(highlightbackground=GOOD))
        self.search_entry.bind("<FocusOut>", lambda _e: self._search_box.configure(highlightbackground=BORDER))
        self.search_entry.bind("<Escape>", lambda _e: (self.clear_search(), "break")[1])
        self.search_clear_btn = tk.Button(
            self._search_box,
            text="×",
            bg=FIELD,
            fg=MUTED,
            activebackground=BTN_ACTIVE,
            activeforeground=FG,
            font=(UI_FONT, 9, "bold"),
            relief="flat",
            bd=0,
            highlightthickness=0,
            padx=5,
            pady=0,
            cursor="hand2",
            command=self.clear_search,
        )
        self.search_var.trace_add("write", lambda *_: self._on_search_changed())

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

        self._empty_filter_frame = tk.Frame(list_wrap, bg=BG, padx=6, pady=10)
        self._empty_filter_var = tk.StringVar(value="")
        self._empty_filter_lbl = tk.Label(
            self._empty_filter_frame,
            textvariable=self._empty_filter_var,
            bg=BG,
            fg=MUTED,
            font=(UI_FONT, 9),
            justify="left",
            anchor="w",
            wraplength=round(280 * self.scale),
        )
        self._empty_filter_lbl.pack(fill="x", pady=(0, 6))
        self._clear_filters_btn = tk.Button(
            self._empty_filter_frame,
            text="Clear search",
            bg=BTN,
            fg=FG,
            activebackground=BTN_ACTIVE,
            activeforeground=FG,
            font=(UI_FONT, 8),
            relief="flat",
            highlightbackground=BORDER,
            highlightthickness=1,
            padx=8,
            pady=2,
            cursor="hand2",
            command=self.clear_sidebar_filters,
        )
        self._clear_filters_btn.pack(anchor="w")

        # Quiet Active-Selection Co-op Readiness Line (packed below _sb_rule when mods exist)
        self._sb_rule = tk.Frame(left, bg=BORDER, height=1)
        self._sb_rule.pack(fill="x", pady=(6, 6))

        self.mp_summary_frame = tk.Frame(left, bg=BG, highlightthickness=0, padx=2, pady=2)
        self.mp_summary_var = tk.StringVar(value="")
        self.mp_summary_lbl = tk.Label(
            self.mp_summary_frame, textvariable=self.mp_summary_var, bg=BG, fg=MUTED,
            font=(UI_FONT, 8), justify="left", anchor="w", wraplength=round(286 * self.scale),
        )
        self.mp_summary_lbl.pack(fill="x")
        self._mp_summary_tip = _TkTooltip(self.mp_summary_frame)
        self._mp_summary_lbl_tip = _TkTooltip(self.mp_summary_lbl)

        self._import_row = tk.Frame(left, bg=BG)
        self._import_row.pack(fill="x")
        self._import_btn = tk.Button(
            self._import_row, text="Import Mod / Pack…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=5, cursor="hand2", command=self.on_import,
        )
        self._import_btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
        self._import_folder_btn = tk.Button(
            self._import_row, text="Import Folder…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=5, cursor="hand2", command=self.on_import_folder,
        )
        self._import_folder_btn.pack(side="left", fill="x", expand=True)

        library_row = tk.Frame(left, bg=BG)
        library_row.pack(fill="x", pady=(4, 0))
        self._library_btn = tk.Menubutton(
            library_row, text="Library…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", direction="below",
        )
        self._library_menu = tk.Menu(
            self._library_btn, tearoff=0, bg=BTN, fg=FG,
            activebackground=BTN_ACTIVE, activeforeground=FG, font=(UI_FONT, 9),
        )
        self._library_menu.add_command(
            label="Remove from Library", state="disabled", command=self.on_remove_from_library,
        )
        self._library_menu.add_command(label="Archived Mods…", command=self.on_archived_mods)
        self._library_menu.add_command(label="Mod Inbox…", command=self.on_mod_inbox)
        self._library_menu.add_command(
            label="Copy Archives from Kit…", command=self.on_copy_kit_archives,
        )
        self._library_btn.configure(menu=self._library_menu)
        self._library_btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
        self._update_btn = tk.Button(
            library_row, text="Update…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=4, cursor="hand2", command=self.on_update_preview,
        )
        self._update_btn.pack(side="right", fill="x", expand=True)

        tk.Frame(body, bg=BORDER, width=1).pack(side="left", fill="y")

        # Right Pane: Clean 2-Zone Vertical Split (Top = Mod Inspector, Bottom = Always-Visible Steam Setup & Log)
        right_paned = tk.PanedWindow(
            body, orient="vertical", bg=BORDER, sashwidth=4, sashpad=0, bd=0, relief="flat",
        )
        right_paned.pack(side="left", fill="both", expand=True)

        # Top Zone: Mod Details & Media (scrollable)
        right_wrap = tk.Frame(right_paned, bg=SURFACE)
        self._right_canvas = tk.Canvas(right_wrap, bg=SURFACE, highlightthickness=0, bd=0)
        self._right_scroll = tk.Scrollbar(
            right_wrap, orient="vertical", command=self._right_canvas.yview,
            bg=SURFACE, troughcolor=SURFACE, activebackground="#666666", width=8, relief="flat", bd=0,
        )
        self._right = tk.Frame(self._right_canvas, bg=SURFACE, padx=16, pady=12)
        self._right_window = self._right_canvas.create_window((0, 0), window=self._right, anchor="nw")
        self._right_canvas.configure(yscrollcommand=self._right_scroll.set)
        self._right_canvas.pack(side="left", fill="both", expand=True)
        self._right_scroll.pack(side="right", fill="y")
        self._right.bind("<Configure>", lambda _e: self._sync_right_scrollregion(), add="+")
        self._right_canvas.bind(
            "<Configure>",
            lambda e: (self._right_canvas.itemconfigure(self._right_window, width=e.width), self._sync_right_scrollregion()),
            add="+",
        )
        self._bind_right_mousewheel(self._right_canvas, self._right)

        # 2-Column Hero: Left = Banner + Title + MP + Summary, Right = Media Showcase (auto-hidden when empty)
        self._hero_frame = tk.Frame(self._right, bg=SURFACE)
        self._hero_frame.pack(fill="x")
        self._info_col = tk.Frame(self._hero_frame, bg=SURFACE)
        self._info_col.pack(side="left", fill="both", expand=True)
        self._hero_vrule = tk.Frame(self._hero_frame, bg=BORDER, width=1)
        self.media_showcase = _TkMediaShowcase(self._hero_frame, self.root, self._img_cache)

        # Compact Banner Canvas inside left info column (packed before _mod_hdr_row when banner exists)
        self.banner_canvas = tk.Canvas(
            self._info_col, bg=SURFACE, height=104, highlightthickness=1, highlightbackground="#2d2d2d",
            bd=0, cursor="hand2",
        )
        self.banner_canvas.bind("<Configure>", lambda _e: self._schedule_banner_render())
        self.banner_canvas.bind("<Button-1>", lambda _e: self._on_banner_clicked())

        # Mod Title Header + Edit Config (shown only when editable configs exist)
        self._mod_hdr_row = tk.Frame(self._info_col, bg=SURFACE)
        self._mod_hdr_row.pack(fill="x", pady=(0, 2))
        mod_hdr_row = self._mod_hdr_row
        self.mod_title_var = tk.StringVar(value="Dirt Town Native Mod Loader")
        self.mod_title_lbl = tk.Label(
            mod_hdr_row, textvariable=self.mod_title_var, bg=SURFACE, fg="#f2f2f2",
            font=(UI_FONT, 11, "bold"), anchor="w",
        )
        self.mod_title_lbl.pack(side="left", fill="x", expand=True)

        self.edit_config_btn = tk.Button(
            mod_hdr_row, text="Edit Config…", bg=SURFACE, fg="#b0b0b0", activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightthickness=0,
            padx=6, pady=1, cursor="hand2", state="disabled", command=self.on_edit_config,
        )

        # Quiet inline metadata row: Kind · Version · State (zero boxed pills)
        self._meta_row = tk.Frame(self._info_col, bg=SURFACE)
        self._meta_row.pack(fill="x", pady=(0, 5))
        self.mod_kind_pill = tk.Label(
            self._meta_row, text="", bg=SURFACE, fg="#8c96a0", font=(UI_FONT, 8, "bold"),
        )
        self._meta_dot = tk.Label(self._meta_row, text="·", bg=SURFACE, fg=MUTED, font=(UI_FONT, 8))
        self.mod_state_pill = tk.Label(
            self._meta_row, text="", bg=SURFACE, fg=MUTED, font=(UI_FONT, 8),
        )

        # Quiet borderless Multiplayer Compatibility line (compact badge + concise note)
        self.mp_strip = tk.Frame(self._info_col, bg=SURFACE, highlightthickness=0, pady=2)
        self.mp_pill = tk.Label(
            self.mp_strip, text="", bg="#1d2735", fg="#8eb9e8", font=(UI_FONT, 8, "bold"), padx=6, pady=1,
        )
        self.mp_pill.pack(side="left", anchor="n", padx=(0, 7), pady=(1, 0))
        self.mp_note_var = tk.StringVar(value="")
        self.mp_note_lbl = tk.Label(
            self.mp_strip, textvariable=self.mp_note_var, bg=SURFACE, fg="#b4b4b4", font=(UI_FONT, 8),
            justify="left", anchor="w", wraplength=340,
        )
        self.mp_note_lbl.pack(side="left", fill="x", expand=True)

        self.summary_var = tk.StringVar(
            value="Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam."
        )
        self.summary_lbl = tk.Label(
            self._info_col, textvariable=self.summary_var, bg=SURFACE, fg="#bdbdbd", font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=380,
        )
        self.summary_lbl.pack(fill="x", pady=(4, 0))

        # Contextual Overlay Load Order & Conflict Frame (packed below hero when visible)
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

        self._top_rule = tk.Frame(self._right, bg=SURFACE, height=1)
        self._bind_right_mousewheel(
            self._hero_frame,
            self._info_col,
            self._hero_vrule,
            self._mod_hdr_row,
            self.mod_title_lbl,
            self._meta_row,
            self.mod_kind_pill,
            self._meta_dot,
            self.mod_state_pill,
            self.mp_strip,
            self.mp_pill,
            self.mp_note_lbl,
            self.summary_lbl,
            self.overlay_frame,
            self.overlay_order_row,
            self.overlay_conflicts_frame,
            self.media_showcase,
        )

        install_view = tk.Frame(right_paned, bg=INSTALL_BG)
        install_view.columnconfigure(0, weight=1)
        install_view.rowconfigure(0, weight=1)
        canvas = self._install_canvas = tk.Canvas(install_view, bg=INSTALL_BG, highlightthickness=0, bd=0)
        canvas.grid(row=0, column=0, sticky="nsew")
        scroll_style = {
            "bg": "#656565", "activebackground": "#929292", "troughcolor": INSTALL_BG,
            "width": round(12 * self.scale), "relief": "flat", "bd": 0, "highlightthickness": 0,
        }
        vbar = tk.Scrollbar(install_view, command=canvas.yview, **scroll_style)
        vbar.grid(row=0, column=1, sticky="ns")
        hbar = tk.Scrollbar(install_view, orient="horizontal", command=canvas.xview, **scroll_style)

        def _sync_horizontal_bar(first, last) -> None:
            hbar.set(first, last)
            if float(first) > 0.0 or float(last) < 1.0:
                hbar.grid(row=1, column=0, sticky="ew")
            else:
                hbar.grid_remove()

        canvas.configure(yscrollcommand=vbar.set, xscrollcommand=_sync_horizontal_bar)

        # A grid minimum fills a tall viewport without capping the natural size
        # when Advanced, health warnings or provider fields appear later.
        content = tk.Frame(canvas, bg=INSTALL_BG)
        canvas.create_window(0, 0, window=content, anchor="nw")
        install_wrap = tk.Frame(content, bg=INSTALL_BG, padx=16, pady=10)
        install_wrap.grid(row=0, column=0, sticky="nsew")
        self._install_pane = install_wrap

        install_hdr = tk.Frame(install_wrap, bg=INSTALL_BG)
        install_hdr.pack(fill="x", pady=(0, 6))
        tk.Label(install_hdr, text="STEAM INSTALLATION", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(side="left")
        self._advanced_expanded = bool(
            str(self.prefs.get("chainload", "")).strip()
            or str(self.prefs.get("chainload_mods_dirs", "")).strip()
        )
        self.advanced_toggle_btn = tk.Button(
            install_hdr, text="▾ Advanced" if self._advanced_expanded else "▸ Advanced",
            bg=INSTALL_BG, fg=MUTED, activebackground="#242424", activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightthickness=0, padx=4, pady=1,
            cursor="hand2", command=self._toggle_advanced_section,
        )
        self.advanced_toggle_btn.pack(side="right")
        self.compatibility_btn = tk.Button(
            install_hdr, text="Compatibility", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=6, pady=1, cursor="hand2", command=self.on_check_compatibility,
        )
        self.compatibility_btn.pack(side="right", padx=(0, 6))
        _TkTooltip(self.compatibility_btn, "Check build support and native hook overlap evidence for selected mods.")
        self.loadout_btn = tk.Button(
            install_hdr, text="Loadout…", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=6, pady=1, cursor="hand2", command=self.on_review_loadout,
        )
        self.loadout_btn.pack(side="right", padx=(0, 6))

        # Contextual Health & Migration Banner (packed before _form_frame when issues exist)
        self.health_frame = tk.Frame(
            install_wrap, bg="#252119", highlightbackground="#594a2e", highlightthickness=1, padx=10, pady=7,
        )

        # Steam Configuration Form
        self._form_frame = tk.Frame(install_wrap, bg=INSTALL_BG)
        self._form_frame.pack(fill="x")

        games = steam.discover()
        default_game = self.prefs.get("game") or (str(games[0]) if games else "")
        self.game_var = tk.StringVar(value=default_game)
        self.game_var.trace_add("write", lambda *_: self._on_game_dir_changed())

        game_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        game_row.pack(fill="x", pady=(0, 5))
        tk.Label(game_row, text="Steam game", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            game_row, textvariable=self.game_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=3)
        tk.Button(
            game_row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=2, cursor="hand2", command=self.browse_game,
        ).pack(side="left")

        # Optional Profile Folder Row (shown when official/map mods need it or Advanced is expanded)
        self.profile_dir_var = tk.StringVar(value=str(self.prefs.get("profile_dir", "")))
        self.profile_dir_var.trace_add("write", lambda *_: self._on_profile_dir_changed())
        self.profile_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        tk.Label(self.profile_row, text="Profile folder", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            self.profile_row, textvariable=self.profile_dir_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=3)
        tk.Button(
            self.profile_row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=2, cursor="hand2", command=self.browse_profile,
        ).pack(side="left")

        self.badge_var = tk.StringVar(value="Not checked")
        self._status_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        self._status_row.pack(fill="x", pady=(0, 5))
        status_label = tk.Label(self._status_row, text="Status", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="nw")
        status_label.pack(side="left")
        self.badge_lbl = tk.Label(
            self._status_row, textvariable=self.badge_var, bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9),
            justify="left", anchor="w", wraplength=420,
        )
        self.badge_lbl.pack(side="left", fill="x", expand=True)

        self.provider_frame = tk.Frame(install_wrap, bg=INSTALL_BG)
        self.provider_frame.pack(fill="x", pady=(0, 4))

        # Collapsible Chainload Row (auto-expands if populated)
        self.chainload_var = tk.StringVar(value=str(self.prefs.get("chainload", "")))
        self._chain_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        tk.Label(self._chain_row, text="Manual chainload", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Entry(
            self._chain_row, textvariable=self.chainload_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=3)
        tk.Button(
            self._chain_row, text="Add DLL", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=10, pady=2, cursor="hand2", command=self.browse_chainload,
        ).pack(side="left")

        self.chainload_iso_var = tk.StringVar(value=str(self.prefs.get("chainload_mods_dirs", "")))
        self._chain_iso_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        tk.Label(
            self._chain_iso_row, text="Isolated mods/", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w"
        ).pack(side="left")
        tk.Entry(
            self._chain_iso_row, textvariable=self.chainload_iso_var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat",
        ).pack(side="left", fill="x", expand=True, ipady=3)

        self.preserved_chainload_var = tk.BooleanVar(value=True)
        self.preserved_chainload_check = tk.Checkbutton(
            self._form_frame, text="Load preserved version.dll", variable=self.preserved_chainload_var,
            command=self._stage_preserved_chainload, bg=INSTALL_BG, fg=FG, selectcolor=CHECK_BG,
            activebackground=INSTALL_BG, activeforeground=FG, font=(UI_FONT, 9), anchor="w",
            bd=0, highlightthickness=0, cursor="hand2",
        )
        _TkTooltip(
            self.preserved_chainload_check,
            "Clear the checkbox before Apply to keep the original DLL for Uninstall. The backup stays unloaded.",
        )

        self.trust_status_var = tk.StringVar(value="")
        self._trust_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        tk.Label(self._trust_row, text="Trust warnings", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w").pack(side="left")
        tk.Label(
            self._trust_row, textvariable=self.trust_status_var, bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 8), anchor="w",
        ).pack(side="left", fill="x", expand=True, padx=(0, 6))
        self.reset_trust_btn = tk.Button(
            self._trust_row, text="Reset trust warnings", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 8), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            padx=8, pady=2, cursor="hand2", command=self.on_reset_trust_warnings,
        )
        self.reset_trust_btn.pack(side="left")
        self._refresh_trust_status()

        self._save_set_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        tk.Label(
            self._save_set_row, text="Save sets", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9), width=14, anchor="w",
        ).pack(side="left")
        save_set_button_style = {
            "bg": BTN, "fg": FG, "activebackground": BTN_ACTIVE, "activeforeground": FG,
            "font": (UI_FONT, 9), "relief": "flat", "highlightbackground": BORDER, "highlightthickness": 1,
            "padx": 8, "pady": 2, "cursor": "hand2",
        }
        self.apply_switch_saves_btn = tk.Button(
            self._save_set_row, text="Apply and Switch…", command=lambda: self.on_apply(switch_saves=True),
            **save_set_button_style,
        )
        self.uninstall_switch_saves_btn = tk.Button(
            self._save_set_row, text="Uninstall and Switch…", command=lambda: self.on_uninstall(switch_saves=True),
            **save_set_button_style,
        )
        self.apply_switch_saves_btn.pack(side="left", padx=(0, 6))
        self.uninstall_switch_saves_btn.pack(side="left")

        self._storage_locations_row = tk.Frame(self._form_frame, bg=INSTALL_BG)
        self.storage_locations_btn = tk.Button(
            self._storage_locations_row, text="Storage Locations…", command=self.on_storage_locations,
            **save_set_button_style,
        )
        self.storage_locations_btn.pack(side="left")

        if self._advanced_expanded:
            self._chain_row.pack(fill="x", pady=(0, 5))
            self._chain_iso_row.pack(fill="x", pady=(0, 5))
            self._trust_row.pack(fill="x", pady=(0, 5))
            self._save_set_row.pack(fill="x", pady=(0, 5))
            self._storage_locations_row.pack(fill="x", pady=(0, 5))

        tk.Frame(install_wrap, bg=BORDER, height=1).pack(fill="x", pady=(4, 5))
        tk.Label(install_wrap, text="DEPLOYMENT LOG", bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 8, "bold"), anchor="w").pack(fill="x", pady=(0, 4))
        self.log = tk.Text(
            install_wrap, bg=FIELD, fg="#d2d2d2", insertbackground=FG, height=5, width=1,
            font=(MONO_FONT, 9),
            highlightbackground=BORDER, highlightthickness=1, relief="flat", state="disabled", padx=8, pady=5,
        )
        self.log.pack(fill="both", expand=True)

        def _resize_install_view(event) -> None:
            content.columnconfigure(0, minsize=event.width)
            content.rowconfigure(0, minsize=event.height)
            self.badge_lbl.configure(wraplength=max(160, event.width - status_label.winfo_reqwidth() - 36))

        canvas.bind("<Configure>", _resize_install_view)
        content.bind("<Configure>", lambda e: canvas.configure(scrollregion=(0, 0, e.width, e.height)))
        for sequence in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            root.bind(sequence, self._on_install_mousewheel, add="+")
        root.bind("<FocusIn>", self._reveal_install_focus, add="+")
        right_paned.add(right_wrap, minsize=round(145 * self.scale), height=round(355 * self.scale), stretch="always")
        right_paned.add(install_view, minsize=round(145 * self.scale), height=round(300 * self.scale), stretch="always")

        def _sync_wrap(event) -> None:
            total_w = max(240, event.width - 36)
            has_media = bool(self.media_showcase.winfo_manager())
            col_w = max(200, total_w - 332) if has_media else total_w
            self.summary_lbl.configure(wraplength=col_w)
            self.mp_note_lbl.configure(wraplength=max(140, col_w - 96))
            self._sync_right_scrollregion()

        self._right.bind("<Configure>", _sync_wrap, add="+")

        footer = tk.Frame(root, bg=FOOTER, padx=12, pady=8)
        self.uninstall_btn = tk.Button(
            footer, text="Uninstall (Vanilla)", bg=FOOTER, fg="#b5b5b5", activebackground="#342121", activeforeground="#f0a19c",
            font=(UI_FONT, 9), relief="flat", highlightthickness=0,
            padx=10, pady=5, cursor="hand2", command=self.on_uninstall,
        )
        self.uninstall_btn.pack(side="left")
        self.saves_btn = tk.Button(
            footer, text="Saves & Backups…", bg=FOOTER, fg="#b5b5b5", activebackground="#272727", activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightthickness=0,
            padx=10, pady=5, cursor="hand2", command=lambda: self.on_manage_saves(focus_game_backups=False),
        )
        self.saves_btn.pack(side="left", padx=(4, 0))
        self.diag_btn = tk.Button(
            footer, text="Export diagnostics…", bg=FOOTER, fg="#b5b5b5", activebackground="#272727", activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", highlightthickness=0,
            padx=10, pady=5, cursor="hand2", command=self.on_export_diagnostics,
        )
        self.diag_btn.pack(side="left", padx=(4, 0))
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

        self.status_var = tk.StringVar(value="Ready.")
        self.status_lbl = tk.Label(root, textvariable=self.status_var, bg="#161616", fg=MUTED, font=(UI_FONT, 9), anchor="w", padx=14, pady=6)
        # Allocate the actions first so a tall inspector cannot push them off screen.
        self.status_lbl.pack(side="bottom", fill="x")
        tk.Frame(root, bg="#262626", height=1).pack(side="bottom", fill="x")
        footer.pack(side="bottom", fill="x")
        tk.Frame(root, bg=BORDER, height=1).pack(side="bottom", fill="x")
        body.pack(fill="both", expand=True)

        self.refresh_profiles()
        self.reload_mods(restore_ingame=True)
        self._initializing = False

        dnd_mod = win_dnd
        if dnd_mod is None:
            try:
                import win_dnd as dnd_mod  # type: ignore[import-not-found]
            except ImportError:
                dnd_mod = None
        self._dnd_uninstall = (
            dnd_mod.install_tk_file_drop(self.root, self.on_dropped_files)
            if dnd_mod is not None
            else None
        )
        self.root.bind("<Destroy>", self._on_root_destroy, add="+")

        if defer_initial_refresh:
            self.refresh_state(async_inspect=True)
            self._deferred_media_after_id = self.root.after(1, self._run_deferred_media_panel)
        else:
            self.refresh_state()

        if self._initial_paths:
            self.root.after(0, lambda paths=list(self._initial_paths): self.on_dropped_files(paths))

    def _sync_right_scrollregion(self) -> None:
        """Clamp top-right details canvas scrollregion strictly to actual content height."""
        req_w = max(1, self._right.winfo_reqwidth(), self._right_canvas.winfo_width())
        req_h = max(1, self._right.winfo_reqheight())
        self._right_canvas.configure(scrollregion=(0, 0, req_w, req_h))
        canvas_h = self._right_canvas.winfo_height()
        if canvas_h > 1 and req_h <= canvas_h:
            self._right_canvas.yview_moveto(0.0)

    def _reveal_install_focus(self, event) -> None:
        canvas = self._install_canvas
        widget = event.widget
        if not str(widget).startswith(f"{self._install_pane}."):
            return
        x = widget.winfo_rootx() - canvas.winfo_rootx()
        y = widget.winfo_rooty() - canvas.winfo_rooty()
        space_x = canvas.winfo_width() - widget.winfo_width()
        space_y = canvas.winfo_height() - widget.winfo_height()
        if x < 0 or x > space_x:
            canvas.xview_moveto((canvas.canvasx(0) + x - max(0, space_x // 2)) / self._install_pane.winfo_width())
        if y < 0 or y > space_y:
            canvas.yview_moveto((canvas.canvasy(0) + y - max(0, space_y // 2)) / self._install_pane.winfo_height())

    def _on_install_mousewheel(self, event) -> str | None:
        if event.widget is self.log:
            return None
        if event.widget is self._install_canvas or str(event.widget).startswith(f"{self._install_canvas}."):
            return self._scroll_canvas(self._install_canvas, event)
        return None

    def _on_right_mousewheel(self, event) -> str:
        return self._scroll_canvas(self._right_canvas, event)

    @staticmethod
    def _scroll_canvas(canvas: tk.Canvas, event) -> str:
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

    def _bind_right_mousewheel(self, *widgets: tk.Misc) -> None:
        for w in widgets:
            w.bind("<MouseWheel>", self._on_right_mousewheel, add="+")
            w.bind("<Button-4>", self._on_right_mousewheel, add="+")
            w.bind("<Button-5>", self._on_right_mousewheel, add="+")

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

    def _save_ui_scale(self, label: str) -> None:
        percent = int(label.removeprefix("UI scale ").removesuffix("%"))
        try:
            save_ui_scale(self.data_dir, percent)
        except OSError as error:
            self.scale_var.set(f"UI scale {load_ui_scale(self.data_dir)}%")
            self._set_status_msg(f"Could not save UI scale. {error}", "error")
            return
        self._set_status_msg(f"Reopen the loader to use {percent}% UI scale.", "ok")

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

    def _typed_profile_dir(self) -> Path | None:
        raw = self.profile_dir_var.get().strip()
        return Path(raw) if raw else None

    def _explicit_profile_dir(self) -> Path | None:
        typed = self._typed_profile_dir()
        if typed is None:
            return None
        cand = typed.expanduser()
        return cand if cand.is_dir() and not cand.is_symlink() else None

    def _active_profile_dir(self) -> Path | None:
        explicit = self._explicit_profile_dir()
        if explicit is not None:
            return explicit
        if self._last_status is not None and self._last_status.profile_dir is not None:
            return self._last_status.profile_dir
        return None

    def _on_game_dir_changed(self) -> None:
        if self._initializing:
            return
        if self._staged_profile is not None:
            had_error = self._profile_revision_error is not None
            self.reload_mods(if_changed=True)
            if self._profile_revision_error is not None:
                self._set_status_msg(self._profile_revision_error, "error")
            elif had_error:
                self._set_status_msg("Profile revisions resolved.", "info")
        self.refresh_state()

    def _on_profile_dir_changed(self) -> None:
        if self._initializing or self._updating_profile_var:
            return
        val = self.profile_dir_var.get().strip()
        if self.prefs.get("profile_dir") != val:
            self.prefs["profile_dir"] = val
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
        if not self._initializing and self._deferred_media_pending:
            self._deferred_media_pending = False
        changed = mod_id != self._selected_mod_id
        self._selected_mod_id = mod_id
        self._refresh_selected_mod_ui()
        self._refresh_row_styles()
        if changed:
            self._right_canvas.yview_moveto(0.0)

    def _on_search_changed(self) -> None:
        raw = self.search_var.get()
        self._search_query = raw.strip()
        if raw:
            self._search_placeholder_lbl.place_forget()
            if not self.search_clear_btn.winfo_manager():
                self.search_clear_btn.pack(side="right", padx=(0, 2), pady=1)
        else:
            self._search_placeholder_lbl.place(x=1, rely=0.5, anchor="w")
            self.search_clear_btn.pack_forget()
        if not self._initializing:
            self._apply_sidebar_filters()

    def set_search_query(self, query: str) -> None:
        """Set the sidebar search bar query and immediately filter visible mod rows."""
        self.search_var.set(query or "")

    def clear_search(self) -> None:
        """Clear the sidebar search query without affecting enabled mod checkboxes."""
        if self.search_var.get():
            self.search_var.set("")

    def clear_sidebar_filters(self) -> None:
        """Clear both the search query and active multiplayer scope filter."""
        if self.search_var.get():
            self.search_var.set("")
        if self._mp_filter != "all":
            self.set_mp_filter("all")

    def _refresh_mp_filter_choices(self) -> None:
        choices = build_mp_filter_choices(self.mods)
        self._mp_filter_label_to_key = {lbl: key for key, lbl in choices}
        self._mp_filter_key_to_label = {key: lbl for key, lbl in choices}
        if self._mp_filter not in self._mp_filter_key_to_label:
            self._mp_filter = "all"
        menu = self.mp_filter_menu["menu"]
        menu.delete(0, "end")
        for key, lbl in choices:
            menu.add_command(
                label=lbl,
                command=lambda k=key, text=lbl: (self.mp_filter_var.set(text), self.set_mp_filter(k)),
            )
        self.mp_filter_var.set(self._mp_filter_key_to_label[self._mp_filter])

    def _on_mp_filter_label_selected(self, label: str) -> None:
        key = self._mp_filter_label_to_key.get(label, "all")
        self.set_mp_filter(key)

    def set_mp_filter(self, filter_key: str) -> bool:
        """Select a sidebar multiplayer filter by key (e.g. 'all', 'client_only', 'all_players', 'solo_only')."""
        if filter_key not in self._mp_filter_key_to_label:
            return False
        self._mp_filter = filter_key
        self.mp_filter_var.set(self._mp_filter_key_to_label[filter_key])
        self._apply_sidebar_filters()
        return True

    def _apply_mp_filter(self) -> None:
        self._apply_sidebar_filters()

    def _apply_sidebar_filters(self) -> None:
        visible_ids: list[str] = []
        for mod in self.mods:
            widgets = self._row_widgets.get(mod.id)
            if not widgets:
                continue
            row = widgets[0]
            row.pack_forget()
            if mod_matches_sidebar_filters(mod, self._mp_filter, self._search_query):
                row.pack(fill="x", pady=1)
                visible_ids.append(mod.id)

        if self.mods and not visible_ids:
            self._mods_canvas.pack_forget()
            self._mods_scroll.pack_forget()
            mp_lbl = MULTIPLAYER_SHORT_LABELS.get(self._mp_filter, self._mp_filter)
            if self._search_query and self._mp_filter != "all":
                self._empty_filter_var.set(f"No mods match '{self._search_query}' in {mp_lbl}.")
                self._clear_filters_btn.configure(text="Reset filters")
            elif self._search_query:
                self._empty_filter_var.set(f"No mods match '{self._search_query}'.")
                self._clear_filters_btn.configure(text="Clear search")
            else:
                self._empty_filter_var.set(f"No {mp_lbl} mods found.")
                self._clear_filters_btn.configure(text="Show all mods")
            if not self._empty_filter_frame.winfo_manager():
                self._empty_filter_frame.pack(fill="both", expand=True)
        else:
            self._empty_filter_frame.pack_forget()
            if not self._mods_canvas.winfo_manager():
                self._mods_canvas.pack(side="left", fill="both", expand=True)
                self._mods_scroll.pack(side="right", fill="y")

        if visible_ids and (self._selected_mod_id not in visible_ids):
            self._selected_mod_id = visible_ids[0]
        self._mods_canvas.configure(scrollregion=self._mods_canvas.bbox("all"))
        self._refresh_counts_and_mp_summary()
        self._refresh_row_styles()
        self._refresh_selected_mod_ui()

    def _refresh_counts_and_mp_summary(self) -> None:
        total = len(self.mods)
        enabled = self.enabled_mods()
        enabled_cnt = len(enabled)
        visible_cnt = sum(
            1 for m in self.mods if mod_matches_sidebar_filters(m, self._mp_filter, self._search_query)
        )
        is_filtered = self._mp_filter != "all" or bool(self._search_query)
        if is_filtered and total > 0:
            self.count_var.set(f"{visible_cnt} shown · {enabled_cnt} / {total} enabled")
        else:
            self.count_var.set(f"{enabled_cnt} / {total} enabled")

        self.mp_summary_frame.pack_forget()
        if total > 0:
            mp_sum = summarize_selection_multiplayer(enabled)
            _s_bg, _s_border, s_fg = MP_SUMMARY_COLORS.get(mp_sum["level"], MP_SUMMARY_COLORS["vanilla"])
            self.mp_summary_frame.configure(bg=BG)
            self.mp_summary_lbl.configure(bg=BG, fg=s_fg)
            self.mp_summary_var.set(f"● {mp_sum['headline']}")
            self._mp_summary_tooltip_text = mp_sum["tooltip"]
            self._mp_summary_tip.set_text(mp_sum["tooltip"])
            self._mp_summary_lbl_tip.set_text(mp_sum["tooltip"])
            self.mp_summary_frame.pack(fill="x", pady=(0, 6), before=self._import_row)
        else:
            self._mp_summary_tooltip_text = ""

    def _toggle_advanced_section(self) -> None:
        self._advanced_expanded = not self._advanced_expanded
        self.advanced_toggle_btn.configure(text="▾ Advanced" if self._advanced_expanded else "▸ Advanced")
        self._chain_row.pack_forget()
        self._chain_iso_row.pack_forget()
        self._trust_row.pack_forget()
        self._save_set_row.pack_forget()
        self._storage_locations_row.pack_forget()
        if self._advanced_expanded:
            self._chain_row.pack(fill="x", pady=(0, 5))
            self._chain_iso_row.pack(fill="x", pady=(0, 5))
            self._trust_row.pack(fill="x", pady=(0, 5))
            self._save_set_row.pack(fill="x", pady=(0, 5))
            self._storage_locations_row.pack(fill="x", pady=(0, 5))
        self._sync_preserved_chainload_control()
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        self._set_profile_row_visible(needs_profile or self._advanced_expanded)

    def _sync_preserved_chainload_control(self) -> None:
        status = self._last_status
        if (not self._advanced_expanded or self._inspect_in_flight or status is None
                or not (status.foreign_host_dll or status.preserved_foreign_host == PRESERVED_FOREIGN_HOST_NAME)):
            self.preserved_chainload_check.pack_forget()
            return
        self.preserved_chainload_var.set(
            self._pending_preserved_chainloads.get(status.game_dir, status.load_preserved_chainload)
        )
        if not self.preserved_chainload_check.winfo_manager():
            self.preserved_chainload_check.pack(fill="x", pady=(0, 5), before=self._trust_row)

    def _stage_preserved_chainload(self) -> None:
        status = self._last_status
        if status is None or not self.preserved_chainload_check.winfo_manager():
            return
        game = self._active_game_dir()
        if game is None or game.resolve() != status.game_dir:
            return
        checked = self.preserved_chainload_var.get()
        if checked == status.load_preserved_chainload:
            self._pending_preserved_chainloads.pop(status.game_dir, None)
        else:
            self._pending_preserved_chainloads[status.game_dir] = checked

    def _refresh_row_styles(self) -> None:
        enabled_ids = {m.id for m in self.enabled_mods()}
        sel = self._selected_mod()
        sel_id = sel.id if sel else None
        for mod in self.mods:
            widgets = self._row_widgets.get(mod.id)
            if not widgets:
                continue
            row, cb, name_lbl, pill_lbl = widgets
            mp_widgets = self._row_mp_widgets.get(mod.id)
            checked = mod.id in enabled_ids
            selected = mod.id == sel_id
            conflicts = active_conflicts_for(mod.id, self.mods, enabled_ids)
            incompatible = bool(conflicts) and not checked

            if selected:
                bg = "#27231a" if incompatible else ("#242d27" if checked else "#272727")
            else:
                bg = BG
            row.configure(bg=bg)
            cb.configure(bg=bg, activebackground=bg)

            if incompatible:
                fg = "#9a917e" if selected else "#6b665c"
            elif selected:
                fg = "#f4f4f4"
            elif checked:
                fg = "#e4e4e4"
            else:
                fg = "#969696"
            name_lbl.configure(bg=bg, fg=fg)

            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            mp_pill = mp_widgets[2] if mp_widgets is not None else None
            mp_lbl = MULTIPLAYER_SHORT_LABELS.get(mod.multiplayer.scope, mod.multiplayer.scope)
            if incompatible:
                if mp_pill is not None:
                    mp_pill.pack_forget()
                    mp_pill.configure(text=mp_lbl, bg=bg, fg="#8c8370")
                pill_lbl.configure(text="Conflict", bg=bg, fg=WARN)
                if not pill_lbl.winfo_manager():
                    pill_lbl.pack(side="right", padx=(4, 2))
            else:
                _mbg, _mbd, mfg = MP_BADGE_COLORS.get(mod.multiplayer.scope, MP_BADGE_COLORS["all_players"])
                if mp_pill is not None:
                    mp_pill.configure(text=mp_lbl, bg=bg, fg=mfg)
                    if not mp_pill.winfo_manager():
                        mp_pill.pack(side="right", padx=(4, 2))
                pill_lbl.configure(text=kind_lbl, bg=bg, fg="#747b82")
                if mod.kind not in ("plugin", "shader_pack"):
                    if not pill_lbl.winfo_manager():
                        pill_lbl.pack(side="right", padx=(4, 0))
                else:
                    pill_lbl.pack_forget()

    def _refresh_config_button(self) -> None:
        mod = self._selected_mod()
        if mod is None:
            self._selected_mod_configs = []
            self.edit_config_btn.configure(state="disabled")
            self.edit_config_btn.pack_forget()
            return
        configs = discover_mod_config_files(mod, self._active_game_dir(), self._active_profile_dir())
        self._selected_mod_configs = configs
        if configs:
            self.edit_config_btn.configure(state="normal")
            if not self.edit_config_btn.winfo_manager():
                self.edit_config_btn.pack(side="right", padx=(6, 0))
        else:
            self.edit_config_btn.configure(state="disabled")
            self.edit_config_btn.pack_forget()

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
            self.overlay_frame.pack(fill="x", pady=(8, 0))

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

    def _schedule_banner_render(self) -> None:
        if self._active_banner_path is None or self._closing or self._deferred_media_pending:
            return
        cur_w = self.banner_canvas.winfo_width()
        w = max(240, cur_w if cur_w > 20 else 380)
        target_h = max(76, min(round(114 * self.scale), int(round(w * 372.0 / 1300.0))))
        if (self._active_banner_path, w, target_h) == self._last_banner_render_key and self._banner_photo is not None:
            return
        if self._banner_resize_after_id is not None:
            try:
                self.root.after_cancel(self._banner_resize_after_id)
            except tk.TclError:
                pass
        self._banner_resize_after_id = self.root.after(20, self._render_banner)

    def _render_banner(self) -> None:
        self._banner_resize_after_id = None
        if self._active_banner_path is None or self._closing:
            return
        cur_w = self.banner_canvas.winfo_width()
        w = max(240, cur_w if cur_w > 20 else 380)
        target_h = max(76, min(round(114 * self.scale), int(round(w * 372.0 / 1300.0))))
        render_key = (self._active_banner_path, w, target_h)
        if render_key == self._last_banner_render_key and self._banner_photo is not None:
            return
        if int(self.banner_canvas.cget("height")) != target_h:
            self.banner_canvas.configure(height=target_h)
        self._banner_photo = self._img_cache.get_fitted(self._active_banner_path, w - 2, target_h - 2, cover=False)
        self._last_banner_render_key = render_key if self._banner_photo is not None else None
        self.banner_canvas.delete("all")
        if self._banner_photo is not None:
            self.banner_canvas.create_image(1, target_h // 2, anchor="w", image=self._banner_photo)

    def _on_banner_clicked(self) -> None:
        if self._active_banner_path is None:
            return
        dlg = self.media_showcase.create_lightbox(start_banner=self._active_banner_path)
        if dlg is not None:
            dlg.win.grab_set()
            self.root.wait_window(dlg.win)

    def _run_deferred_media_panel(self) -> None:
        self._deferred_media_after_id = None
        self._deferred_media_pending = False
        if self._closing:
            return
        try:
            if not self.root.winfo_exists():
                return
        except tk.TclError:
            return
        self._refresh_media_panel()
        self._sync_right_scrollregion()

    def _refresh_media_panel(self) -> None:
        if self._deferred_media_pending:
            return
        mod = self._selected_mod()
        if mod is not None:
            title = mod.name
            media = mod.media
            key = (mod.id, id(media))
        else:
            title = "Dirt Town Native Mod Loader"
            media = self._loader_media
            key = ("__loader__", id(media))

        if key == self._active_media_key:
            return
        self._active_media_key = key

        self._hero_vrule.pack_forget()
        self.media_showcase.pack_forget()
        if self.media_showcase.set_media(title, media):
            self._hero_vrule.pack(side="left", fill="y", padx=(12, 12))
            self.media_showcase.configure(width=round(310 * self.scale))
            self.media_showcase.pack(side="left", fill="y", anchor="n")

        banner_path = media.banner if media is not None else None
        self._active_banner_path = banner_path
        self._last_banner_render_key = None
        if self._banner_resize_after_id is not None:
            try:
                self.root.after_cancel(self._banner_resize_after_id)
            except tk.TclError:
                pass
            self._banner_resize_after_id = None
        self.banner_canvas.pack_forget()
        if banner_path is not None:
            self.banner_canvas.pack(fill="x", pady=(0, 6), before=self._mod_hdr_row)
            self._render_banner()

    def _refresh_selected_mod_ui(self) -> None:
        mod = self._selected_mod()
        self._library_menu.entryconfigure("Remove from Library", state="normal" if mod is not None else "disabled")
        self.mod_state_pill.pack_forget()
        self._meta_dot.pack_forget()
        self.mod_kind_pill.pack_forget()
        self.mp_strip.pack_forget()
        if mod is None:
            self.mod_title_var.set("No mods imported")
            self.summary_var.set("Use Import Mod / Pack… or Import Folder… to add mods.")
        else:
            enabled_ids = {m.id for m in self.enabled_mods()}
            checked = mod.id in enabled_ids
            incompatible = bool(active_conflicts_for(mod.id, self.mods, enabled_ids)) and not checked
            self.mod_title_var.set(mod.name)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            _pbg, _pborder, pfg = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
            self.mod_kind_pill.configure(text=kind_lbl, bg=SURFACE, fg=pfg)
            state_txt = "Enabled" if checked else ("Conflict" if incompatible else "Disabled")
            self.mod_state_pill.configure(
                text=f"v{mod.version} · {state_txt}",
                bg=SURFACE,
                fg=WARN if incompatible else (GOOD if checked else MUTED),
            )
            self.mod_kind_pill.pack(side="left")
            self._meta_dot.pack(side="left", padx=(5, 5))
            self.mod_state_pill.pack(side="left")

            mp = mod.multiplayer
            mbg, _mbd, mfg = MP_BADGE_COLORS.get(mp.scope, MP_BADGE_COLORS["all_players"])
            self.mp_pill.configure(text=mp.short_label, bg=mbg, fg=mfg)
            self.mp_note_var.set(mp.effective_note)
            self.mp_strip.pack(fill="x", pady=(0, 4), before=self.summary_lbl)

            self.summary_var.set(format_mod_summary(mod, mods=self.mods, enabled_ids=enabled_ids))
        self._refresh_overlay_panel()
        self._refresh_media_panel()
        self._refresh_config_button()
        self._sync_right_scrollregion()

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

        primary_codes = {"modified_exe", "unknown_build", "foreign_version_dll", "coexisting_winmm", "refused_saves", "game_build_changed"}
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
            elif issue.code == "refused_saves":
                btn = tk.Button(
                    row,
                    text="Restore Save…",
                    bg="#2c2c2c", fg=FG, activebackground="#383838", activeforeground=FG,
                    font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#525252", highlightthickness=1,
                    padx=8, pady=2, cursor="hand2",
                    command=lambda: self.on_manage_saves(focus_game_backups=True),
                )
                btn.pack(side="right", anchor="center", padx=(8, 0))
                self.health_action_buttons[issue.code] = btn
            elif issue.code == "game_build_changed":
                btn = tk.Button(
                    row, text="Review Loadout…", bg="#2c2c2c", fg=FG, activebackground="#383838", activeforeground=FG,
                    font=(UI_FONT, 8, "bold"), relief="flat", highlightbackground="#525252", highlightthickness=1,
                    padx=8, pady=2, cursor="hand2", command=self.on_review_loadout,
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

    def _refresh_trust_status(self) -> None:
        try:
            prefs = load_trust_prefs(self.data_dir)
        except Exception:
            prefs = {"suppress_unknown_dll_warning": False, "acknowledged_dll_hashes": []}
        suppressed = bool(prefs.get("suppress_unknown_dll_warning"))
        n_acked = len(prefs.get("acknowledged_dll_hashes") or ())
        if suppressed:
            self.trust_status_var.set("Suppressed (warnings disabled)")
        elif n_acked:
            self.trust_status_var.set(f"Active ({n_acked} DLL hash(es) acknowledged)")
        else:
            self.trust_status_var.set("Active (prompts before untrusted DLLs)")
        self.reset_trust_btn.configure(state="normal" if (suppressed or n_acked > 0) else "disabled")

    def on_reset_trust_warnings(self) -> None:
        try:
            reset_trust_prefs(self.data_dir, clear_hashes=True)
            self._refresh_trust_status()
            self.append_log("Reset trust warnings — third-party DLL confirmation prompts are active again.")
            self._set_status_msg("Reset third-party DLL trust warnings.", "info")
        except Exception as err:
            self.append_log(f"Failed to reset trust warnings: {err}")
            self._set_status_msg(f"Failed to reset trust warnings: {err}", "error")

    def create_trust_warning_dialog(
        self,
        entries: list[UntrustedDllEntry],
        context_label: str,
        *,
        chainload_override: bool = False,
    ) -> TkTrustWarningDialog:
        return TkTrustWarningDialog(self.root, entries, context_label, chainload_override=chainload_override)

    def confirm_untrusted_dlls(
        self,
        entries: list[UntrustedDllEntry],
        context_label: str,
        *,
        chainload_override: bool = False,
    ) -> bool:
        if not entries:
            return True
        prefs = load_trust_prefs(self.data_dir)
        if chainload_override:
            pending = entries
            dlg = self.create_trust_warning_dialog(pending, context_label, chainload_override=True)
        else:
            pending = filter_unacknowledged_dll_entries(entries, prefs)
            if not pending:
                return True
            dlg = self.create_trust_warning_dialog(pending, context_label)
        dlg.win.grab_set()
        self.root.wait_window(dlg.win)
        if not dlg.allowed:
            self.append_log(f"Cancelled {context_label}: untrusted third-party DLL not confirmed.")
            self._set_status_msg(f"Cancelled {context_label}.", "warning")
            return False
        record_acknowledged_dlls(
            self.data_dir,
            pending,
            suppress=False if chainload_override else dlg.dont_show_again,
        )
        self._refresh_trust_status()
        return True

    def import_foreign_dll(self, dll_name: str = HOST_DLL_NAME) -> ModPackage | None:
        game_dir = self._active_game_dir()
        if game_dir is None:
            self._set_status_msg("Select a valid Dirt Town folder first.", "warning")
            return None
        entries = collect_untrusted_dll_entries(game_dir=game_dir, foreign_dll_names=[dll_name])
        if not self.confirm_untrusted_dlls(entries, f"Import {dll_name} from game folder"):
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
        else:
            self._set_staged_profile(None)

    def _set_staged_profile(self, name: str | None, record: dict | None = None) -> None:
        previous = self._staged_profile
        had_error = self._profile_revision_error is not None
        self._staged_profile = (name, record) if record and record.get("revision_pins") else None
        if previous is not None or self._staged_profile is not None:
            requested = set(record["enabled_ids"]) if self._staged_profile is not None else None
            self.reload_mods(if_changed=True, profile_ids=requested)
        if had_error and self._staged_profile is None:
            self._set_status_msg("Using current library versions.", "info")

    def _require_profile_revisions(self) -> None:
        if self._staged_profile is not None:
            resolved_ids = self.reload_mods(if_changed=True) or set()
            if self._profile_revision_error is not None:
                raise ValueError(self._profile_revision_error)
            checked_ids = {mod.id for mod in self.enabled_mods()}
            pinned_ids = self._staged_profile[1]["revision_pins"].keys()
            if (checked_ids & pinned_ids) - resolved_ids:
                raise ValueError("The selection added a pinned dependency. Review the checked mods and try again.")

    def apply_profile_by_name(self, name: str) -> bool:
        profiles = load_profiles(self.data_dir)
        rec = profiles.get(name)
        if rec is None:
            self._set_status_msg(f"Profile '{name}' not found.", "warning")
            return False

        if self.profile_var.get() != name:
            self.refresh_profiles(select_name=name)
        self._set_staged_profile(name, rec)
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
        iso_text = format_chainload_mods_dir_csv(rec.get("chainload_mods_dirs"))
        self.chainload_iso_var.set(iso_text)
        self.prefs["chainload_mods_dirs"] = iso_text
        if (chain_text.strip() or iso_text.strip()) and not self._advanced_expanded:
            self._toggle_advanced_section()

        known_ids = {m.id for m in self.mods}
        requested, migration = migrate_tow_profile_selection(self.mods, rec["enabled_ids"])
        if migration:
            self.append_log(migration)
        missing = [mid for mid in requested if mid not in known_ids]
        valid_enabled, notes = reconcile_mod_selection(self.mods, set(requested))
        for note in notes:
            self.append_log(note)
        if missing:
            self.append_log(f"Profile '{name}' skipped missing mod(s): {', '.join(missing)}")
            if self._staged_profile is not None:
                for mod_id in missing:
                    self.prefs[f"enabled:{mod_id}"] = True

        for mod in self.mods:
            en = mod.id in valid_enabled
            mv = self.mod_check_vars.get(mod.id)
            if mv is not None:
                mv.set(en)
            self.prefs[f"enabled:{mod.id}"] = en
        self._save_prefs()
        self._refresh_counts_and_mp_summary()
        self._refresh_row_styles()
        self._refresh_selected_mod_ui()
        self.rebuild_providers()
        status = f"Loaded profile '{name}' ({len(valid_enabled)} mod(s) enabled)."
        self.append_log(status)
        if self._profile_revision_error is not None:
            self.append_log(self._profile_revision_error)
            self._set_status_msg(self._profile_revision_error, "error")
        elif missing:
            self._set_status_msg(f"Profile '{name}' is missing {len(missing)} mod(s).", "warning")
        elif migration:
            self._set_status_msg(migration, "info")
        else:
            self._set_status_msg(status, "ok")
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
        raw_iso = self.chainload_iso_var.get().strip()
        try:
            iso_dirs = parse_chainload_mods_dir_csv(raw_iso) if raw_iso else {}
        except ValueError as err:
            self._set_status_msg(f"Invalid isolated mods/ mapping: {err}", "error")
            return False
        try:
            self._require_profile_revisions()
            order = self._effective_overlay_order()
            enabled_ids = [m.id for m in self.enabled_mods()]
            revision_pins = None
            if self._staged_profile is not None and self._staged_profile[0] != clean:
                revision_pins = self._staged_profile[1]["revision_pins"]
            record = save_profile(
                self.data_dir,
                clean,
                enabled_ids,
                overlay_order=order,
                chainload_dlls=chainloads,
                chainload_mods_dirs=iso_dirs or None,
                revision_pins=revision_pins,
            )
        except Exception as err:
            self.append_log(f"Failed to save profile '{clean}': {err}")
            self._set_status_msg(f"Failed to save profile: {err}", "error")
            return False
        self.refresh_profiles(select_name=clean)
        self._set_staged_profile(clean, record)
        if self._profile_revision_error is not None:
            self._set_status_msg(self._profile_revision_error, "error")
        else:
            self._set_status_msg(f"Saved profile '{clean}' ({len(enabled_ids)} mod(s)).", "ok")
        self.append_log(f"Saved profile '{clean}' ({len(enabled_ids)} mod(s)).")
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
        self._set_staged_profile(None)
        if removed:
            self.append_log(f"Deleted profile '{name}'.")
            self._set_status_msg(f"Deleted profile '{name}'.", "info")
        return removed

    def on_delete_profile(self) -> None:
        self.delete_active_profile()

    def reload_mods(
        self, select_id: str | None = None, restore_ingame: bool = False, *,
        if_changed: bool = False, profile_ids: set[str] | None = None,
    ) -> set[str] | None:
        if self._staged_profile is not None:
            restore_ingame = False
        game = self.game_var.get().strip()
        game_dir = Path(game).expanduser() if restore_ingame and game else None
        saved = saved_ingame_choices(game_dir) if game_dir else {}
        if saved:
            stamp = library.deployment_selection_stamp(game_dir)
            if stamp:
                saved = {
                    mod_id: enabled for mod_id, enabled in saved.items()
                    if self.prefs.get(f"library_restore_stamp:{mod_id}") != stamp
                }
        mods = discover_mods(self.kit_dir, self.data_dir)
        self._profile_exe_sha256 = None
        self._profile_revision_error = None
        if self._staged_profile is not None:
            name, record = self._staged_profile
            if profile_ids is None:
                profile_ids = {mod.id for mod in self.enabled_mods()}
                visible_ids = {mod.id for mod in self.mods}
                for mod_id in record["revision_pins"].keys() - visible_ids:
                    if self.prefs.get(f"enabled:{mod_id}", False):
                        profile_ids.add(mod_id)
            try:
                mods, self._profile_exe_sha256 = core.resolve_profile_revisions(
                    mods, {**record, "enabled_ids": profile_ids}, self.data_dir,
                    self._active_game_dir(), self.loader_dir,
                )
            except ValueError as err:
                label = f"Profile '{name}'" if name else "Last applied loadout"
                self._profile_revision_error = f"{label} revisions: {err}"
        if if_changed:
            if mods == self.mods:
                return profile_ids
            current = self._selected_mod()
            select_id = current.id if current is not None else None
        self.mods = mods
        self.overlay_order = self._effective_overlay_order()
        for child in self.mods_box.winfo_children():
            child.destroy()
        self.mod_check_vars.clear()
        self._row_widgets.clear()
        self._row_mp_widgets.clear()

        if not self.mods:
            self._empty_filter_frame.pack_forget()
            if not self._mods_canvas.winfo_manager():
                self._mods_canvas.pack(side="left", fill="both", expand=True)
                self._mods_scroll.pack(side="right", fill="y")
            empty_lbl = tk.Label(
                self.mods_box, text="No mods imported yet.",
                bg=BG, fg=MUTED, font=(UI_FONT, 9), justify="left", anchor="w",
            )
            empty_lbl.pack(fill="x", pady=4)
            self._bind_mods_mousewheel(empty_lbl)
            self._selected_mod_id = None
            self._refresh_mp_filter_choices()
            self._refresh_counts_and_mp_summary()
        else:
            enabled_so_far: list[ModPackage] = []
            raw_enabled: set[str] = set()
            for mod in self.mods:
                default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far, available_mods=self.mods)
                if profile_ids is None:
                    checked = saved.get(mod.id, bool(self.prefs.get(f"enabled:{mod.id}", default_en)))
                else:
                    checked = mod.id in profile_ids
                if checked:
                    raw_enabled.add(mod.id)
                    enabled_so_far.append(mod)

            valid_enabled, notes = reconcile_mod_selection(self.mods, raw_enabled)
            for note in notes:
                self.append_log(note)

            for mod in self.mods:
                checked = mod.id in valid_enabled
                if profile_ids is not None or mod.id in saved or checked != (mod.id in raw_enabled):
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
                        self._selected_mod_id = m.id
                        self._refresh_counts_and_mp_summary()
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
                cb.pack(side="left", anchor="center")

                mp_lbl = MULTIPLAYER_SHORT_LABELS.get(mod.multiplayer.scope, mod.multiplayer.scope)
                _mbg, _mbd, mfg = MP_BADGE_COLORS.get(mod.multiplayer.scope, MP_BADGE_COLORS["all_players"])
                mp_pill = tk.Label(row, text=mp_lbl, bg=BG, fg=mfg, font=(UI_FONT, 7, "bold"), padx=3, pady=0)
                mp_pill.pack(side="right", padx=(4, 2))

                kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
                pill = tk.Label(row, text=kind_lbl, bg=BG, fg="#747b82", font=(UI_FONT, 7), padx=3, pady=0)
                if mod.kind not in ("plugin", "shader_pack"):
                    pill.pack(side="right", padx=(4, 0))

                name_lbl = tk.Label(row, text=mod.name, bg=BG, fg=FG, font=(UI_FONT, 9), anchor="w")
                name_lbl.pack(side="left", fill="x", expand=True, padx=(4, 2))

                for w in (row, name_lbl, mp_pill, pill):
                    w.bind("<Button-1>", lambda _e, mid=mod.id: self.select_mod(mid))
                self._bind_mods_mousewheel(row, cb, name_lbl, mp_pill, pill)
                self._row_widgets[mod.id] = (row, cb, name_lbl, pill)
                self._row_mp_widgets[mod.id] = (row, row, mp_pill)

            if select_id and any(m.id == select_id for m in self.mods):
                self._selected_mod_id = select_id
            elif self._selected_mod_id is None or not any(m.id == self._selected_mod_id for m in self.mods):
                self._selected_mod_id = self.mods[0].id
            self._refresh_mp_filter_choices()
            self._apply_mp_filter()

        self._mods_canvas.configure(scrollregion=self._mods_canvas.bbox("all"))
        if not self.mods:
            self._refresh_selected_mod_ui()
        self.rebuild_providers()
        return profile_ids

    def rebuild_providers(self) -> None:
        for provider_id, var in self.provider_vars.items():
            value = var.get().strip()
            if value != self._provider_values.get(provider_id):
                self._provider_drafts[provider_id] = value
            else:
                self._provider_drafts.pop(provider_id, None)
        self.provider_vars.clear()
        self._provider_values.clear()
        self._provider_warnings.clear()
        for child in self.provider_frame.winfo_children():
            child.destroy()

        seen: dict[str, ProviderSpec] = {}
        for mod in self.enabled_mods():
            for spec in mod.providers:
                seen[spec.id] = spec
        choices = load_provider_choices(self.data_dir, seen) if seen else {}
        for provider_id, spec in seen.items():
            choice = choices[provider_id]
            value = self._provider_drafts.get(provider_id, choice.value)
            var = tk.StringVar(master=self.root, value=value)
            self.provider_vars[provider_id] = var
            self._provider_values[provider_id] = choice.value

            group = tk.Frame(self.provider_frame, bg=INSTALL_BG)
            group.pack(fill="x", pady=2)
            row = tk.Frame(group, bg=INSTALL_BG)
            row.pack(fill="x")
            tk.Label(
                row, text=spec.filename, bg=INSTALL_BG, fg=MUTED, font=(UI_FONT, 9),
                width=14, anchor="w",
            ).pack(side="left")
            entry = tk.Entry(
                row, textvariable=var, bg=FIELD, fg=FG, insertbackground=FG, font=(UI_FONT, 9),
                highlightbackground=BORDER, highlightthickness=1, relief="flat",
            )
            entry.pack(side="left", fill="x", expand=True, padx=(0, 6), ipady=4)
            entry.bind("<FocusOut>", lambda _event, pid=provider_id, field=var: self._commit_provider_field(pid, field))
            entry.bind("<Return>", lambda _event, pid=provider_id, field=var: self._commit_provider_field(pid, field))
            tk.Button(
                row, text="Browse", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
                font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
                padx=10, pady=3, cursor="hand2",
                command=lambda provider=spec: self._browse_provider(provider),
            ).pack(side="left")
            self._provider_warnings[provider_id] = tk.Label(
                group, bg=INSTALL_BG, fg=WARN, font=(UI_FONT, 8), anchor="w", justify="left", wraplength=380,
            )
            self._show_provider_warning(provider_id, choice.warning)
        if not self._initializing:
            self.refresh_state()

    def _show_provider_warning(self, provider_id: str, warning: str) -> None:
        label = self._provider_warnings[provider_id]
        label.configure(text=warning)
        if warning:
            label.pack(fill="x", pady=(2, 0))
        else:
            label.pack_forget()

    def _browse_provider(self, spec: ProviderSpec) -> None:
        selected = filedialog.askopenfilename(
            parent=self.root, title=f"Select {spec.filename}", filetypes=[("DLL files", "*.dll")],
        )
        if selected and (var := self.provider_vars.get(spec.id)) is not None:
            var.set(selected)
            # Browsing is explicit even when the chosen file matches stale text in this window.
            self._provider_values.pop(spec.id, None)
            self._commit_provider_field(spec.id, var)

    def _commit_provider_field(self, provider_id: str, var: tk.StringVar) -> None:
        if self._closing or self.provider_vars.get(provider_id) is not var:
            return
        value = var.get().strip()
        if value != self._provider_values.get(provider_id) and self._persist_provider_choices({provider_id: value}):
            self._show_provider_warning(provider_id, "")

    def _persist_provider_choices(self, changes: dict[str, str], *, legacy: dict[str, str] | None = None) -> bool:
        if not (changes or legacy):
            return True
        try:
            save_provider_choices(self.data_dir, changes, legacy=legacy or {})
        except (OSError, ValueError) as error:
            message = f"Could not save provider selections. {error}"
            self.append_log(message)
            self._set_status_msg(message, "warning")
            return False
        self._provider_values.update(changes)
        for provider_id in changes:
            self._provider_drafts.pop(provider_id, None)
        return True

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
            if self._staged_profile is None:
                self.reload_mods(restore_ingame=True)

    def browse_profile(self) -> None:
        chosen = filedialog.askdirectory(title="Select Dirt Town User Profile Folder")
        if chosen:
            self.profile_dir_var.set(chosen)

    def add_chainload_dll(self, dll_path: Path) -> bool:
        raw_game = self.game_var.get().strip()
        dll_path = dll_path.expanduser().resolve()
        if raw_game and dll_path.parent != Path(raw_game).expanduser().resolve():
            self._set_status_msg("Place chainload DLLs directly beside dirttown.exe first.", "warning")
            return False
        if is_our_runtime_host_dll(dll_path):
            self._set_status_msg(
                f"Skipping {dll_path.name}: it is Dirt Town Native Mod Loader's own runtime host.",
                "warning",
            )
            return False
        try:
            norm_name = normalize_chainload_name(dll_path.name)
            verify_win64_dll(dll_path)
        except (OSError, ValueError) as err:
            self._set_status_msg(f"Cannot chainload {dll_path.name}: {err}", "warning")
            return False
        entries = collect_untrusted_dll_entries(
            game_dir=dll_path.parent,
            foreign_dll_names=[norm_name],
        )
        if not self.confirm_untrusted_dlls(entries, f"Add chainload DLL ({norm_name})"):
            return False
        try:
            existing = parse_chainload_csv(self.chainload_var.get())
        except ValueError:
            existing = []
        if not any(x.lower() == norm_name.lower() for x in existing):
            existing.append(norm_name)
        text = ", ".join(existing)
        self.chainload_var.set(text)
        self.prefs["chainload"] = text
        self._save_prefs()
        return True

    def browse_chainload(self) -> None:
        raw_game = self.game_var.get().strip()
        sel = filedialog.askopenfilename(
            title="Select Sibling DLL to Chainload",
            initialdir=raw_game or None,
            filetypes=[("DLL files", "*.dll")],
        )
        if not sel:
            return
        self.add_chainload_dll(Path(sel))

    def _set_profile_row_visible(self, visible: bool) -> None:
        self.profile_row.pack_forget()
        if visible:
            self.profile_row.pack(fill="x", pady=(0, 5), before=self._status_row)

    def _set_uninstall_enabled(self, enabled: bool) -> None:
        state = "normal" if enabled else "disabled"
        self.uninstall_btn.configure(state=state)
        self.uninstall_switch_saves_btn.configure(state=state)

    def _apply_game_status(self, st: GameStatus | None, err: Exception | None = None) -> None:
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        if err is not None or st is None:
            self._last_status = None
            self._sync_preserved_chainload_control()
            self.header_meta_var.set(_format_header_meta(None))
            self.badge_var.set(str(err) if err is not None else "Select folder containing dirttown.exe")
            self.badge_lbl.configure(fg=ERR if err is not None else WARN)
            self._rebuild_health_banner(None)
            self._set_uninstall_enabled(False)
            self._refresh_config_button()
            return

        self._last_status = st
        self._sync_preserved_chainload_control()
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

        self._set_profile_row_visible(needs_profile or self._advanced_expanded)

        self._rebuild_health_banner(st)
        self._set_uninstall_enabled(st.host_installed or bool(st.active_mods) or bool(st.active_non_native))
        self._refresh_config_button()

    def _poll_async_inspect(self) -> None:
        self._inspect_poll_after_id = None
        if self._closing:
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            return
        try:
            if not self.root.winfo_exists():
                self._inspect_in_flight = False
                self._initial_refresh_pending = False
                return
        except tk.TclError:
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            return

        latest: tuple[int, GameStatus | None, Exception | None] | None = None
        while True:
            try:
                item = self._inspect_queue.get_nowait()
            except queue.Empty:
                break
            if item[0] == self._refresh_generation:
                latest = item

        if latest is not None:
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            self._apply_game_status(latest[1], latest[2])
            return

        if self._inspect_in_flight:
            self._inspect_poll_after_id = self.root.after(15, self._poll_async_inspect)

    def refresh_state(self, *, async_inspect: bool = False) -> None:
        self._refresh_generation += 1
        gen = self._refresh_generation
        raw = self.game_var.get().strip()
        if self.prefs.get("game") != raw:
            self.prefs["game"] = raw
            self._save_prefs()
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        self.apply_btn.configure(state="normal" if has_game else "disabled")
        self.apply_switch_saves_btn.configure(state="normal" if has_game else "disabled")
        self.diag_btn.configure(state="normal" if has_game else "disabled")
        self.compatibility_btn.configure(state="normal" if has_game else "disabled")
        self.loadout_btn.configure(state="normal" if has_game else "disabled")
        if not has_game:
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            self._last_status = None
            self._sync_preserved_chainload_control()
            self.header_meta_var.set(_format_header_meta(None))
            self.badge_var.set("Select folder containing dirttown.exe")
            self.badge_lbl.configure(fg=WARN)
            self._rebuild_health_banner(None)
            self._set_profile_row_visible(needs_profile or bool(self.profile_dir_var.get().strip()))
            self._set_uninstall_enabled(False)
            self._refresh_config_button()
            return

        if async_inspect:
            self._inspect_in_flight = True
            self._sync_preserved_chainload_control()
            self.badge_var.set("Checking Dirt Town install…")
            self.badge_lbl.configure(fg=MUTED)
            self._set_uninstall_enabled(False)
            self._set_profile_row_visible(needs_profile or self._advanced_expanded)
            game_path = Path(raw)
            kit_dir = self.kit_dir
            loader_dir = self.loader_dir
            data_dir = self.data_dir
            explicit_profile = self._explicit_profile_dir()

            def _worker() -> None:
                try:
                    st = inspect_game(
                        game_path,
                        kit_dir,
                        loader_dir,
                        profile_dir=explicit_profile,
                        data_dir=data_dir,
                    )
                    self._inspect_queue.put((gen, st, None))
                except Exception as err:
                    self._inspect_queue.put((gen, None, err))

            threading.Thread(target=_worker, name="dt-inspect-game-tk", daemon=True).start()
            if self._inspect_poll_after_id is not None:
                try:
                    self.root.after_cancel(self._inspect_poll_after_id)
                except tk.TclError:
                    pass
            self._inspect_poll_after_id = self.root.after(15, self._poll_async_inspect)
            return

        self._inspect_in_flight = False
        self._initial_refresh_pending = False
        try:
            st = inspect_game(
                Path(raw),
                self.kit_dir,
                self.loader_dir,
                profile_dir=self._explicit_profile_dir(),
                data_dir=self.data_dir,
            )
            self._apply_game_status(st, None)
        except Exception as err:
            self._apply_game_status(None, err)

    def _provider_map(self) -> dict[str, Path | None]:
        if not self.provider_vars:
            return {}
        changes = {
            provider_id: var.get().strip() for provider_id, var in self.provider_vars.items()
            if var.get().strip() != self._provider_values.get(provider_id)
        }
        choices = load_provider_choices(self.data_dir, self.provider_vars)
        legacy = {
            provider_id: choice.value for provider_id, choice in choices.items()
            if provider_id not in changes and choice.legacy and choice.value
        }
        if changes or legacy:
            self._persist_provider_choices(changes, legacy=legacy)
            # Another frontend may have saved a canonical value while this window showed a legacy choice.
            choices = load_provider_choices(self.data_dir, self.provider_vars)

        out: dict[str, Path | None] = {}
        for provider_id, choice in choices.items():
            if provider_id in changes:
                value = changes[provider_id]
            else:
                value = choice.value
                self.provider_vars[provider_id].set(value)
                self._provider_values[provider_id] = value
                self._provider_drafts.pop(provider_id, None)
            self._show_provider_warning(provider_id, choice.warning)
            out[provider_id] = Path(value) if value else None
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
        auto_enable: list[ModPackage] = []
        staged_ids: set[str] = set()
        staged_suffixes = core.DIRECT_ARCHIVE_SUFFIXES | {".dll"}
        errors: list[tuple[str, str]] = []
        cancelled_count = 0
        pack_imported = False
        for source in paths:
            try:
                if _PACKS_AVAILABLE and is_pack_file(source):
                    entries = collect_untrusted_dll_entries(archive_paths=[source])
                    if entries and not self.confirm_untrusted_dlls(entries, f"Import {source.name}"):
                        cancelled_count += 1
                        continue
                    pack_res = apply_pack_import(
                        source,
                        self.kit_dir,
                        self.data_dir,
                        overwrite_profile=True,
                        game_dir=self._active_game_dir(),
                        profile_dir=self._active_profile_dir(),
                    )
                    pack_imported = True
                    imported.extend(pack_res.imported_mods)
                    auto_enable.extend(pack_res.imported_mods)
                    self.append_log(
                        f"Imported mod pack '{pack_res.profile_name}' "
                        f"({len(pack_res.imported_mods)} bundled mod(s) added)."
                    )
                    self.refresh_profiles(select_name=pack_res.profile_name)
                else:
                    stage_only = source.suffix.lower() in staged_suffixes or source.is_dir()
                    import_package = core.import_mod_source if stage_only else import_mod_zip
                    pkg = import_package(
                        source, self.data_dir,
                        confirm_dlls=lambda entries, override: self.confirm_untrusted_dlls(
                            entries, f"Import {source.name}", chainload_override=override,
                        ),
                    )
                    imported.append(pkg)
                    if stage_only:
                        staged_ids.add(pkg.id)
                    else:
                        auto_enable.append(pkg)
                    kind_lbl = MOD_KIND_LABELS.get(pkg.kind, pkg.kind)
                    self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}) [{kind_lbl}].")
            except ModImportCancelled:
                cancelled_count += 1
            except Exception as err:
                errors.append((source.name, str(err)))
                self.append_log(f"Import failed ({source.name}): {err}")

        if imported:
            if auto_enable:
                self._auto_enable_imported(auto_enable)
            if staged_ids:
                stamp = library.deployment_selection_stamp(self._active_game_dir())
                for mod_id in staged_ids:
                    self.prefs[f"enabled:{mod_id}"] = False
                    self.prefs[f"library_restore_stamp:{mod_id}"] = stamp
                self._save_prefs()
            self.reload_mods(select_id=imported[-1].id)
        elif pack_imported:
            self.reload_mods()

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
                    f"Import failed for {len(errors)} item(s): {errors[0][0]} — {errors[0][1]}",
                    "error",
                )
        elif cancelled_count and not pack_imported:
            self._set_status_msg(f"Cancelled import for {cancelled_count} item(s).", "warning")
        return imported, errors

    def _on_root_destroy(self, event) -> None:
        if getattr(event, "widget", None) is self.root:
            self._closing = True
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            self._deferred_media_pending = False
            for attr in ("_banner_resize_after_id", "_deferred_media_after_id", "_inspect_poll_after_id"):
                aid = getattr(self, attr, None)
                if aid is not None:
                    setattr(self, attr, None)
                    try:
                        self.root.after_cancel(aid)
                    except tk.TclError:
                        pass
            if hasattr(self, "media_showcase"):
                self.media_showcase.cancel_pending_renders()
            if self._dnd_uninstall is not None:
                uninstall = self._dnd_uninstall
                self._dnd_uninstall = None
                try:
                    uninstall()
                except Exception:
                    pass

    @staticmethod
    def _packs_module():
        global packs
        if packs is None:
            try:
                import packs as loaded  # type: ignore[import-not-found]
                packs = loaded
            except ImportError:
                return None
        return packs

    def _require_packs(self):
        mod = self._packs_module()
        if mod is None:
            raise RuntimeError("Modpack support (packs.py) is not available.")
        return mod

    def _is_pack_file_path(self, path: Path) -> bool:
        mod = self._packs_module()
        if mod is not None and hasattr(mod, "is_pack_file"):
            try:
                return bool(mod.is_pack_file(path))
            except Exception:
                return False
        low = path.name.lower()
        return low.endswith(".dtpack.zip") or low.endswith(".dtpreset.json")

    def _current_game_build(self) -> str:
        if self._profile_exe_sha256 is not None:
            build, _ = core.detect_stock_build(self._profile_exe_sha256, self.loader_dir)
            return build or ""
        if self._last_status is not None:
            return str(self._last_status.steam_manifest_build or self._last_status.build_id or steam.BUILD)
        return str(steam.BUILD)

    def _current_steam_branch(self) -> str:
        if self._profile_exe_sha256 is not None:
            game = self._active_game_dir()
            branch, _ = steam.detect_steam_branch(game) if game is not None else (None, None)
            return branch or ""
        if self._last_status is not None and self._last_status.steam_branch:
            return str(self._last_status.steam_branch)
        return ""

    def _parsed_chainload_list(self) -> list[str]:
        raw_chain = self.chainload_var.get().strip()
        return parse_chainload_csv(raw_chain) if raw_chain else []

    def _handle_incoming_files(self, paths: list[Path], *, show_error_dialog: bool = False) -> None:
        candidates = [Path(p) for p in paths]
        supported_suffixes = core.DIRECT_ARCHIVE_SUFFIXES | {".zip", ".json", ".dll"}
        candidates = [p for p in candidates if p.suffix.lower() in supported_suffixes or p.is_dir()]
        if not candidates:
            if paths:
                self._set_status_msg(
                    "Choose a supported mod archive, extracted folder, loose DLL, modpack, or preset.",
                    "warning",
                )
            return

        pack_paths: list[Path] = []
        mod_paths: list[Path] = []
        other_jsons: list[Path] = []
        for path in candidates:
            if self._is_pack_file_path(path):
                pack_paths.append(path)
            elif path.suffix.lower() == ".json" and not path.is_dir():
                other_jsons.append(path)
            else:
                mod_paths.append(path)

        if mod_paths:
            imported, errors = self.import_zip_paths(mod_paths)
            if show_error_dialog and errors and not imported:
                messagebox.showerror("Import Failed", "\n".join(f"{name}: {msg}" for name, msg in errors[:5]))

        for pack_path in pack_paths:
            self.open_pack_import(pack_path)

        if other_jsons and not pack_paths and not mod_paths:
            msg = f"Not a Dirt Town modpack or preset: {other_jsons[0].name}"
            self.append_log(msg)
            self._set_status_msg(msg, "warning")
            if show_error_dialog:
                messagebox.showwarning("Unrecognized File", msg, parent=self.root)

    def on_dropped_files(self, paths: list[Path]) -> None:
        self._handle_incoming_files(paths, show_error_dialog=False)

    def on_import(self) -> None:
        mod_globs = "*.zip *.dll *.json"
        filters = [("ZIP Archives", "*.zip"), ("DLLs", "*.dll"), ("Modlist Presets", "*.dtpreset.json *.json")]
        if direct_globs := _direct_archive_globs():
            mod_globs = f"{mod_globs} {direct_globs}"
            filters.insert(1, ("7z and RAR archives", direct_globs))
        chosen = filedialog.askopenfilenames(
            parent=self.root,
            title="Import Dirt Town Mods & Packs",
            filetypes=[("Mods & Packs", mod_globs), *filters],
        )
        if not chosen:
            return
        self._handle_incoming_files([Path(p) for p in chosen], show_error_dialog=True)

    def on_import_folder(self) -> None:
        chosen = filedialog.askdirectory(parent=self.root, title="Import Extracted Dirt Town Mod Folder")
        if chosen:
            self._handle_incoming_files([Path(chosen)], show_error_dialog=True)

    def on_remove_from_library(self) -> None:
        mod = self._selected_mod()
        if mod is None:
            return
        try:
            impact = library.inspect_removal(
                self.kit_dir, self.data_dir, mod.id, {m.id for m in self.enabled_mods()}, self._active_game_dir(),
            )
            if not messagebox.askokcancel(
                "Remove from Library", library.removal_message(mod.name, impact), default="cancel", parent=self.root,
            ):
                return
            library.archive_mod(self.kit_dir, self.data_dir, mod.id)
        except (OSError, ValueError) as err:
            messagebox.showerror("Could Not Remove Mod", str(err), parent=self.root)
            return
        status = f"Moved {mod.name} to Archived Mods."
        if impact.is_deployed:
            status += " Close Dirt Town and use Apply to Steam."
        self._finish_library_change(mod.id, status)

    def on_archived_mods(self) -> None:
        try:
            archived = library.list_archived(self.kit_dir, self.data_dir)
        except (OSError, ValueError) as err:
            messagebox.showerror("Could Not Open Archived Mods", str(err), parent=self.root)
            return
        if not archived:
            messagebox.showinfo("Archived Mods", "There are no archived mods.", parent=self.root)
            return

        win = tk.Toplevel(self.root)
        win.title("Archived Mods")
        _window_size(win, 590, 320)
        win.minsize(390, 220)
        win.transient(self.root)
        win.configure(bg=BG)

        body = tk.Frame(win, bg=BG, padx=14, pady=12)
        body.pack(fill="both", expand=True)
        footer = tk.Frame(body, bg=BG)
        footer.pack(side="bottom", fill="x", pady=(8, 0))
        list_frame = tk.Frame(body, bg=BG)
        list_frame.pack(fill="both", expand=True)
        list_frame.grid_rowconfigure(0, weight=1)
        list_frame.grid_columnconfigure(0, weight=1)
        entries = tk.Listbox(
            list_frame, bg=FIELD, fg=FG, selectbackground="#323b45", selectforeground="#ffffff",
            font=(UI_FONT, 9), relief="flat", highlightbackground=BORDER, highlightthickness=1,
            activestyle="none", exportselection=False,
        )
        entries.grid(row=0, column=0, sticky="nsew")
        scrollbar = tk.Scrollbar(list_frame, orient="vertical", command=entries.yview)
        scrollbar.grid(row=0, column=1, sticky="ns")
        horizontal = tk.Scrollbar(list_frame, orient="horizontal", command=entries.xview)
        horizontal.grid(row=1, column=0, sticky="ew")
        entries.configure(yscrollcommand=scrollbar.set, xscrollcommand=horizontal.set)
        entries.insert("end", *(entry.label for entry in archived))
        entries.selection_set(0)

        def restore() -> None:
            selection = entries.curselection()
            if selection and self._restore_archived_mod(archived[selection[0]], win):
                win.destroy()

        tk.Button(
            footer, text="Restore", bg=ACCENT, fg=ACCENT_FG, activebackground=ACCENT_ACTIVE,
            font=(UI_FONT, 9, "bold"), relief="flat", padx=12, pady=4, command=restore,
        ).pack(side="right")
        tk.Button(
            footer, text="Close", bg=BTN, fg=FG, activebackground=BTN_ACTIVE, activeforeground=FG,
            font=(UI_FONT, 9), relief="flat", padx=12, pady=4, command=win.destroy,
        ).pack(side="right", padx=(0, 6))
        win.bind("<Escape>", lambda _e: win.destroy())
        entries.focus_set()
        win.grab_set()
        self.root.wait_window(win)

    def on_copy_kit_archives(self) -> None:
        chosen = filedialog.askdirectory(
            parent=self.root, title="Choose the kit folder containing archived-mods", initialdir=str(self.kit_dir),
        )
        if not chosen:
            return
        previous_cursor = self.root.cget("cursor")
        self.root.configure(cursor="watch")
        try:
            result = library.copy_archives_from_kit(Path(chosen), self.data_dir)
        except (OSError, ValueError) as error:
            message = f"Could not copy kit archives. {error}"
            self.append_log(message)
            self._set_status_msg(message, "error")
            return
        finally:
            self.root.configure(cursor=previous_cursor)

        if result.copied or result.already_present:
            message = (
                f"Copied {result.copied} archived mod{'s' if result.copied != 1 else ''}. "
                f"{result.already_present} already present. See Library → Archived Mods."
            )
        else:
            message = "No archived mods were found in the chosen kit."
        self.append_log(message)
        self._set_status_msg(message, "ok")

    def create_mod_inbox_dialog(self) -> tuple[tk.Toplevel, tk.StringVar]:
        picker = tk.Toplevel(self.root)
        picker.title("Mod Inbox")
        _window_size(picker, 590, 350)
        picker.minsize(390, 220)
        picker.transient(self.root)
        picker.configure(bg=BG, padx=14, pady=12)
        folder = tk.Entry(picker, fg=FG, readonlybackground=FIELD)
        folder.insert(0, str(library.mod_inbox_path(self.data_dir)))
        folder.configure(state="readonly")
        folder.pack(fill="x", pady=(0, 8))
        entries_panel = tk.Frame(picker, bg=BG)
        entries_panel.pack(fill="both", expand=True)
        entries = tk.Listbox(
            entries_panel, name="packages", bg=FIELD, fg=FG, selectbackground="#323b45",
            selectforeground="#ffffff", font=(UI_FONT, 9), relief="flat", exportselection=False,
        )
        scroll = ttk.Scrollbar(entries_panel, orient="vertical", command=entries.yview)
        entries.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        entries.pack(side="left", fill="both", expand=True)
        notice = tk.Label(picker, bg=BG, fg=MUTED, anchor="w", justify="left", wraplength=355)
        notice.pack(fill="x", pady=(4, 0))

        footer = tk.Frame(picker, bg=BG)
        footer.pack(fill="x", pady=(8, 0))
        selected_name = tk.StringVar(master=self.root)

        def accept() -> None:
            selection = entries.curselection()
            if selection:
                selected_name.set(entries.get(selection[0]))
                picker.destroy()

        import_button = ttk.Button(footer, text="Import Selected", command=accept, state="disabled")
        entries.bind(
            "<<ListboxSelect>>",
            lambda _event: import_button.configure(state="normal" if entries.curselection() else "disabled"),
        )

        def refresh_entries(*, create: bool = False) -> None:
            entries.delete(0, "end")
            import_button.configure(state="disabled")
            try:
                paths = library.list_inbox_entries(self.data_dir, create=create)
            except (OSError, ValueError) as error:
                notice.configure(text=f"Could not read the Mod Inbox. {error}")
                return
            if paths:
                entries.insert("end", *(path.name for path in paths))
            notice.configure(text="" if paths else "Place a supported mod package in this folder, then select Refresh.")

        ttk.Button(footer, text="Refresh", command=refresh_entries).pack(side="left")
        ttk.Button(footer, text="Close", command=picker.destroy).pack(side="right")
        import_button.pack(side="right", padx=(0, 6))
        picker.bind("<Escape>", lambda _event: picker.destroy())
        refresh_entries(create=True)
        return picker, selected_name

    def on_mod_inbox(self) -> None:
        picker, selection = self.create_mod_inbox_dialog()
        picker.grab_set()
        self.root.wait_window(picker)
        if name := selection.get():
            self._import_mod_inbox_entry(name)

    def _import_mod_inbox_entry(self, name: str) -> None:
        def confirm_dlls(entries: list[UntrustedDllEntry], override: bool) -> bool:
            return self.confirm_untrusted_dlls(entries, f"Import {name}", chainload_override=override)

        try:
            try:
                result = library.import_inbox_entry(self.kit_dir, self.data_dir, name, confirm_dlls=confirm_dlls)
            except library.InboxReplacementRequired as error:
                if not messagebox.askokcancel(
                    "Replace Library Copy", f"{error}\n\nThe imported copy starts unchecked.",
                    default="cancel", parent=self.root,
                ):
                    return
                result = library.import_inbox_entry(
                    self.kit_dir, self.data_dir, name, confirm_dlls=confirm_dlls,
                    expected_replacement=error.replacement_token,
                )
        except library.InboxReplacementRequired:
            self._set_status_msg("The inbox or library copy changed. Reopen Mod Inbox to review it again.", "warning")
            return
        except ModImportCancelled:
            self._set_status_msg("Mod Inbox import canceled.", "info")
            return
        except Exception as error:
            message = f"Could not import {name}. {error}"
            self.append_log(message)
            self._set_status_msg(message, "error")
            return

        mod = result.package
        if result.status == "imported":
            if check := self.mod_check_vars.get(mod.id):
                check.set(False)
            self.prefs[f"library_restore_stamp:{mod.id}"] = library.deployment_selection_stamp(self._active_game_dir())
            self._finish_library_change(mod.id, f"Imported {mod.name} v{mod.version} unchecked.", select_id=mod.id)
            return
        if result.status == "unchanged":
            message = f"{mod.name} v{mod.version} already matches the library copy."
        else:
            message = f"An exact copy of {mod.name} v{mod.version} is in Archived Mods."
        self.append_log(message)
        self._set_status_msg(message, "ok")

    def _restore_archived_mod(self, entry: library.ArchivedMod, parent: tk.Misc) -> bool:
        try:
            current, approval = library.preview_archive_restore(self.kit_dir, self.data_dir, entry)
            if current is not None and not messagebox.askokcancel(
                "Replace Library Copy", library.replacement_message(current, entry),
                default="cancel", parent=parent,
            ):
                return False
            mod = library.restore_archived(
                self.kit_dir, self.data_dir, entry, replace=current is not None, expected_replacement=approval,
            )
        except (OSError, ValueError) as err:
            messagebox.showerror("Could Not Restore Mod", str(err), parent=parent)
            return False
        self.prefs[f"library_restore_stamp:{mod.id}"] = library.deployment_selection_stamp(self._active_game_dir())
        self._finish_library_change(mod.id, f"Restored {mod.name} v{mod.version} unchecked.", select_id=mod.id)
        return True

    def _finish_library_change(self, mod_id: str, status: str, *, select_id: str | None = None) -> None:
        self.prefs[f"enabled:{mod_id}"] = False
        self.reload_mods(select_id=select_id)
        self.append_log(status)
        try:
            self._save_prefs()
        except OSError as err:
            self.append_log(f"Could not save the current selection ({err}).")
            self._set_status_msg("Library updated. Could not save the current selection.", "warning")
        else:
            self._set_status_msg(status, "ok")

    def export_pack_to_file(
        self,
        out_path: Path | str,
        name: str,
        *,
        mode: str = "zip",
        coop_only: bool = False,
        omit_media: bool = True,
        include_configs: bool = False,
        description: str = "",
        author: str = "",
    ):
        self._require_profile_revisions()
        packs_mod = self._require_packs()
        dest = Path(out_path)
        enabled_ids = [m.id for m in self.enabled_mods()]
        eff_order = self._effective_overlay_order() or None
        chainloads = self._parsed_chainload_list()
        common_kwargs = {
            "overlay_order": eff_order,
            "chainload_dlls": chainloads,
            "coop_only": coop_only,
            "include_configs": include_configs,
            "game_dir": self._active_game_dir(),
            "profile_dir": self._active_profile_dir(),
            "kit_dir": self.kit_dir,
            "data_dir": self.data_dir,
            "game_build": self._current_game_build(),
            "steam_branch": self._current_steam_branch(),
            "description": description,
            "author": author,
        }
        mode_norm = (mode or "zip").strip().lower()
        if mode_norm in ("zip", "bundled", "pack"):
            res = packs_mod.export_pack_zip(
                dest, name, self.mods, enabled_ids, omit_media=omit_media, **common_kwargs,
            )
        elif mode_norm in ("preset", "json"):
            res = packs_mod.export_preset_json(dest, name, self.mods, enabled_ids, **common_kwargs)
        else:
            raise ValueError(f"Unsupported pack export mode: {mode!r}")

        self.append_log(
            f"Exported {res.mode} pack '{res.name}' ({res.mod_count} mod(s), {res.total_bytes} bytes): {res.out_path}"
        )
        for note in res.warnings:
            self.append_log(f"Pack export notice: {note}")
        self._set_status_msg(f"Exported '{res.name}' ({res.mod_count} mod(s)).", "ok")
        return res

    def export_current_share_code(
        self,
        name: str | None = None,
        *,
        coop_only: bool = False,
        include_configs: bool = False,
        description: str = "",
        author: str = "",
    ):
        self._require_profile_revisions()
        packs_mod = self._require_packs()
        active_prof = self.profile_var.get().strip()
        pack_name = (name or "").strip() or (
            active_prof if active_prof and active_prof != DEFAULT_PROFILE_LABEL else "Dirt Town Modlist"
        )
        enabled_ids = [m.id for m in self.enabled_mods()]
        return packs_mod.export_share_code(
            pack_name,
            self.mods,
            enabled_ids,
            overlay_order=self._effective_overlay_order() or None,
            chainload_dlls=self._parsed_chainload_list(),
            coop_only=coop_only,
            include_configs=include_configs,
            game_dir=self._active_game_dir(),
            profile_dir=self._active_profile_dir(),
            kit_dir=self.kit_dir,
            data_dir=self.data_dir,
            game_build=self._current_game_build(),
            steam_branch=self._current_steam_branch(),
            description=description,
            author=author,
        )

    def import_pack_source(
        self,
        source: Path | str,
        *,
        profile_name: str | None = None,
        overwrite_profile: bool = False,
        include_client_only: bool = True,
        overwrite_existing: bool = False,
        import_configs: bool = False,
        selected_mod_ids=None,
    ):
        packs_mod = self._require_packs()
        preserve_local: list[str] | None = None
        if not include_client_only:
            preserve_local = [
                m.id
                for m in self.enabled_mods()
                if packs_mod.canonical_mp_scope(m.multiplayer.scope) == "client_only"
            ]

        res = packs_mod.apply_pack_import(
            source,
            self.kit_dir,
            self.data_dir,
            profile_name=profile_name,
            overwrite_profile=overwrite_profile,
            include_client_only=include_client_only,
            preserve_local_client_only=preserve_local,
            overwrite_existing=overwrite_existing,
            import_configs=import_configs,
            selected_mod_ids=selected_mod_ids,
            game_dir=self._active_game_dir(),
            profile_dir=self._active_profile_dir(),
        )

        first_select_id: str | None = None
        if res.imported_mods:
            last_imp = res.imported_mods[-1]
            first_select_id = last_imp.id if hasattr(last_imp, "id") else str(last_imp)
        elif res.enabled_ids:
            first_select_id = str(res.enabled_ids[0])

        self.reload_mods(select_id=first_select_id)
        self.refresh_profiles(select_name=res.profile_name)
        if res.profile_name:
            self.apply_profile_by_name(res.profile_name)

        self.append_log(
            f"Imported pack profile '{res.profile_name}' "
            f"({len(res.enabled_ids)} enabled, {len(res.imported_mods)} bundled imported, "
            f"{len(res.exact_match_ids)} matched, {len(res.missing_ids)} missing)."
        )
        for note in res.warnings:
            self.append_log(f"Pack import notice: {note}")
        sev = "warning" if (res.missing_ids or res.warnings) else "ok"
        self._set_status_msg(
            f"Imported pack profile '{res.profile_name}' ({len(res.enabled_ids)} mod(s) enabled).",
            sev,
        )
        return res

    def open_pack_import(self, source: Path | str):
        packs_mod = self._require_packs()
        try:
            inspection = packs_mod.inspect_pack(
                source,
                self.kit_dir,
                self.data_dir,
                current_game_build=self._current_game_build(),
            )
        except Exception as err:
            label = source.name if isinstance(source, Path) else "share code"
            self.append_log(f"Pack inspection failed ({label}): {err}")
            self._set_status_msg(f"Pack import failed: {err}", "error")
            messagebox.showerror("Modpack Import Failed", str(err), parent=self.root)
            return None

        existing_profiles = set(load_profiles(self.data_dir).keys())
        dlg = TkPackImportPreviewDialog(
            self.root,
            inspection,
            existing_profiles=existing_profiles,
        )
        if not dlg.show_modal():
            return None

        opts = dlg.result or dlg.import_options()
        try:
            return self.import_pack_source(
                source,
                profile_name=opts["profile_name"],
                include_client_only=opts["include_client_only"],
                overwrite_existing=opts["overwrite_existing"],
                import_configs=opts["import_configs"],
                selected_mod_ids=opts["selected_mod_ids"],
            )
        except Exception as err:
            self.append_log(f"Pack import failed: {err}")
            self._set_status_msg(f"Pack import failed: {err}", "error")
            messagebox.showerror("Modpack Import Failed", str(err), parent=self.root)
            return None

    def _generate_share_code_from_dialog(self, opts: dict) -> str:
        res = self.export_current_share_code(
            opts["name"],
            coop_only=opts["coop_only"],
            include_configs=opts["include_configs"],
            description=opts["description"],
            author=opts["author"],
        )
        self.append_log(
            f"Generated share code for '{res.name}' ({res.mod_count} mod(s), {len(res.share_code)} chars)."
        )
        self._set_status_msg(
            f"Copied Share Code ({res.mod_count} mod(s), {len(res.share_code)} chars).",
            "ok",
        )
        return res.share_code

    def on_export_pack(self) -> None:
        try:
            self._require_profile_revisions()
        except ValueError as err:
            self._set_status_msg(str(err), "error")
            return
        if not self.enabled_mods():
            msg = "Enable at least one mod before exporting a modpack or preset."
            self._set_status_msg(msg, "warning")
            messagebox.showwarning("Export Modpack", msg, parent=self.root)
            return
        active_prof = self.profile_var.get().strip()
        default_name = active_prof if active_prof and active_prof != DEFAULT_PROFILE_LABEL else "Dirt Town Modpack"
        dlg = TkPackExportDialog(
            self.root,
            self.mods,
            {m.id for m in self.enabled_mods()},
            default_name=default_name,
            game_build=self._current_game_build(),
            steam_branch=self._current_steam_branch(),
            on_copy_share_code=self._generate_share_code_from_dialog,
        )
        if not dlg.show_modal():
            return
        opts = dlg.result or dlg.export_options()
        if opts["mode"] == "share_code":
            if not dlg.last_share_code:
                try:
                    code = self._generate_share_code_from_dialog(opts)
                    self.root.clipboard_clear()
                    self.root.clipboard_append(code)
                    self.root.update_idletasks()
                except Exception as err:
                    self.append_log(f"Share code export failed: {err}")
                    self._set_status_msg(f"Share code export failed: {err}", "error")
                    messagebox.showerror("Share Code Export Failed", str(err), parent=self.root)
            return

        try:
            packs_mod = self._require_packs()
            is_zip = opts["mode"] == "zip"
            suggested = packs_mod.default_pack_filename(opts["name"], bundled=is_zip)
            if is_zip:
                dest = filedialog.asksaveasfilename(
                    title="Export Dirt Town Modpack ZIP",
                    initialfile=suggested,
                    defaultextension=".dtpack.zip",
                    filetypes=[("Dirt Town Modpack ZIP", "*.dtpack.zip"), ("ZIP Archives", "*.zip")],
                )
            else:
                dest = filedialog.asksaveasfilename(
                    title="Export Dirt Town Modlist Preset",
                    initialfile=suggested,
                    defaultextension=".dtpreset.json",
                    filetypes=[("Dirt Town Modlist Preset", "*.dtpreset.json"), ("JSON Files", "*.json")],
                )
            if not dest:
                return
            out_path = Path(dest)
            if is_zip and not out_path.name.lower().endswith(".zip"):
                out_path = out_path.with_name(out_path.name + packs_mod.PACK_ZIP_SUFFIX)
            elif not is_zip and not out_path.name.lower().endswith(".json"):
                out_path = out_path.with_name(out_path.name + packs_mod.PRESET_FILE_SUFFIX)

            res = self.export_pack_to_file(
                out_path,
                opts["name"],
                mode=opts["mode"],
                coop_only=opts["coop_only"],
                omit_media=opts["omit_media"],
                include_configs=opts["include_configs"],
                description=opts["description"],
                author=opts["author"],
            )
            warn_block = "\n\nNotices:\n" + "\n".join(f"• {w}" for w in res.warnings[:6]) if res.warnings else ""
            messagebox.showinfo(
                "Modpack Exported",
                f"Saved '{res.name}' to:\n{res.out_path}\n\n"
                f"Mods included: {res.mod_count} | Bundled: {res.bundled_mod_count} | Configs: {res.config_count}"
                f"{warn_block}",
                parent=self.root,
            )
        except Exception as err:
            self.append_log(f"Pack export failed: {err}")
            self._set_status_msg(f"Pack export failed: {err}", "error")
            messagebox.showerror("Modpack Export Failed", str(err), parent=self.root)

    def on_copy_share_code(self) -> None:
        if not self.enabled_mods():
            self._set_status_msg("Enable at least one mod before copying a share code.", "warning")
            return
        try:
            res = self.export_current_share_code()
            self.root.clipboard_clear()
            self.root.clipboard_append(res.share_code)
            self.root.update_idletasks()
            self.append_log(
                f"Copied share code for '{res.name}' ({res.mod_count} mod(s), {len(res.share_code)} chars) to clipboard."
            )
            self._set_status_msg(
                f"Copied Share Code ({res.mod_count} mod(s), {len(res.share_code)} chars) to clipboard.",
                "ok",
            )
        except Exception as err:
            self.append_log(f"Share code export failed: {err}")
            self._set_status_msg(f"Share code export failed: {err}", "error")
            messagebox.showerror("Copy Share Code Failed", str(err), parent=self.root)

    def on_import_pack_file(self) -> None:
        chosen = filedialog.askopenfilename(
            title="Import Dirt Town Modpack or Preset",
            filetypes=[
                ("Modpacks & Presets", "*.dtpack.zip *.dtpreset.json *.zip *.json"),
                ("Modpack ZIP", "*.dtpack.zip *.zip"),
                ("Modlist Preset", "*.dtpreset.json *.json"),
            ],
        )
        if not chosen:
            return
        self.open_pack_import(Path(chosen))

    def on_paste_share_code(self) -> None:
        dlg = TkShareCodeDialog(self.root)
        code = dlg.show_modal()
        if not code:
            return
        self.open_pack_import(code)

    def on_update_preview(self) -> None:
        if self._update_preview_worker is not None and self._update_preview_worker.is_alive():
            self._set_status_msg("The previous update scan is still finishing.", "info")
            return
        from updates import default_downloads_dir, preview_updates

        downloads = default_downloads_dir()
        initial_dir = str(downloads if downloads.is_dir() else Path.home())
        game_dir = self._active_game_dir()
        direct_globs = _direct_archive_globs()
        dialog = tk.Toplevel(self.root)
        dialog.title("Update Preview")
        dialog.transient(self.root)
        dialog.configure(bg=BG, padx=14, pady=12)
        _window_size(dialog, 700, 460)
        dialog.minsize(420, 300)
        tk.Label(
            dialog, text="Read-only comparison of available updates.",
            bg=BG, fg=FG, font=(UI_FONT, 9), anchor="w",
        ).pack(fill="x")
        source_row = tk.Frame(dialog, bg=BG)
        source_row.pack(fill="x", pady=(8, 8))

        report_frame = tk.Frame(dialog, bg=BG)
        report_frame.pack(fill="both", expand=True)
        report_box = tk.Text(
            report_frame, name="update_preview_report", wrap="word", padx=8, pady=6,
            font=(MONO_FONT, 9), bg=FIELD, fg=FG, relief="flat", highlightthickness=1, highlightbackground=BORDER,
        )
        scroll = ttk.Scrollbar(report_frame, orient="vertical", command=report_box.yview)
        report_box.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        report_box.pack(side="left", fill="both", expand=True)

        def show_report(text: str) -> None:
            report_box.configure(state="normal")
            report_box.delete("1.0", "end")
            report_box.insert("1.0", text)
            report_box.configure(state="disabled")
            report_box.see("1.0")

        source_label = "an archive" if direct_globs else "a ZIP"
        show_report(f"Choose {source_label} or folder, or scan Downloads.")
        replies: queue.SimpleQueue[str] = queue.SimpleQueue()
        choices: list[ttk.Button] = []
        poll_id: str | None = None

        def finish_preview() -> None:
            nonlocal poll_id
            poll_id = None
            try:
                report = replies.get_nowait()
            except queue.Empty:
                poll_id = self.root.after(30, finish_preview)
                return
            show_report(report)
            for button in choices:
                button.configure(state="normal")

        def start_preview(source: Path) -> None:
            nonlocal poll_id
            for button in choices:
                button.configure(state="disabled")
            show_report("Checking update source…")

            def worker() -> None:
                try:
                    report = preview_updates(source, self.kit_dir, self.data_dir, self.loader_dir, game_dir)
                except Exception as err:
                    report = f"Update preview failed.\n\n{err}"
                replies.put(report)

            self._update_preview_worker = threading.Thread(target=worker, name="dt-update-preview-tk", daemon=True)
            self._update_preview_worker.start()
            poll_id = self.root.after(30, finish_preview)

        def choose_archive() -> None:
            title = "Choose an Update Archive" if direct_globs else "Choose an Update ZIP"
            filetypes = [("ZIP archives", "*.zip")]
            if direct_globs:
                filetypes.insert(0, ("Update archives", f"*.zip {direct_globs}"))
            path = filedialog.askopenfilename(
                parent=dialog, title=title, initialdir=initial_dir, filetypes=filetypes,
            )
            if path:
                start_preview(Path(path))

        def choose_folder() -> None:
            path = filedialog.askdirectory(parent=dialog, title="Choose an Update Folder", initialdir=initial_dir)
            if path:
                start_preview(Path(path))

        for label, action in (
            ("Choose Archive…" if direct_globs else "Choose ZIP…", choose_archive),
            ("Choose Folder…", choose_folder),
            ("Scan Downloads", lambda: start_preview(downloads)),
        ):
            button = ttk.Button(source_row, text=label, command=action)
            button.pack(side="left", padx=(0, 6))
            choices.append(button)

        footer = tk.Frame(dialog, bg=BG)
        footer.pack(fill="x", pady=(8, 0))
        ttk.Button(
            footer, text="Official All-in-One Bundle…", command=lambda: _open_external_url(ALL_IN_ONE_BUNDLE_URL),
        ).pack(side="left")
        ttk.Button(footer, text="Close", command=dialog.destroy).pack(side="right")
        dialog.bind("<Escape>", lambda _event: dialog.destroy())
        dialog.grab_set()
        try:
            self.root.wait_window(dialog)
        finally:
            if poll_id is not None and not self._closing:
                self.root.after_cancel(poll_id)

    def _confirm_loadout_recovery(self, report: str, can_stage: bool) -> bool:
        dialog = tk.Toplevel(self.root)
        dialog.title("Review Last Applied Loadout")
        _window_size(dialog, 660, 440)
        dialog.minsize(420, 260)
        dialog.transient(self.root)
        dialog.configure(bg=BG, padx=14, pady=12)
        content = tk.Frame(dialog, bg=BG)
        content.pack(fill="both", expand=True)
        details = tk.Text(
            content, name="loadout_report", wrap="word", bg=FIELD, fg=FG, font=(UI_FONT, 9),
            highlightthickness=1, highlightbackground=BORDER, relief="flat", padx=8, pady=6,
        )
        scroll = ttk.Scrollbar(content, orient="vertical", command=details.yview)
        details.configure(yscrollcommand=scroll.set)
        details.insert("1.0", report)
        details.configure(state="disabled")
        scroll.pack(side="right", fill="y")
        details.pack(side="left", fill="both", expand=True)

        confirmed = False

        def confirm() -> None:
            nonlocal confirmed
            confirmed = True
            dialog.destroy()

        footer = tk.Frame(dialog, bg=BG)
        footer.pack(fill="x", pady=(8, 0))
        stage = ttk.Button(footer, text="Stage Without Recent Mods", command=confirm)
        if not can_stage:
            stage.configure(state="disabled")
        stage.pack(side="right")
        close = ttk.Button(footer, text="Close", command=dialog.destroy)
        close.pack(side="right", padx=(0, 8))
        dialog.bind("<Escape>", lambda _event: dialog.destroy())
        dialog.grab_set()
        close.focus_set()
        self.root.wait_window(dialog)
        return confirmed

    def on_review_loadout(self) -> None:
        game = self._active_game_dir()
        if game is None:
            return
        try:
            game = game.resolve()

            def inspect() -> tuple[core.LoadoutRecoveryPreview, list[ModPackage]]:
                mods = discover_mods(self.kit_dir, self.data_dir)
                preview = core.inspect_loadout_recovery(
                    game, mods, self.loader_dir, data_dir=self.data_dir,
                    profile_dir=self._typed_profile_dir(),
                )
                return preview, mods

            preview, _ = inspect()
            if not self._confirm_loadout_recovery(core.format_loadout_recovery(preview), preview.can_stage):
                return
            active_game = self._active_game_dir()
            current, mods = inspect()
            if active_game is None or active_game.resolve() != game or not current.can_stage or current != preview:
                self._set_status_msg("The loadout changed. Reopen Loadout to review the updated plan.", "warning")
                return

            self.overlay_order = save_overlay_order(self.data_dir, current.overlay_order)
            kept = set(current.safe_ids)
            stamp = library.deployment_selection_stamp(game)
            for mod in mods:
                self.prefs[f"enabled:{mod.id}"] = mod.id in kept
                self.prefs[f"library_restore_stamp:{mod.id}"] = stamp
            chain_text = ", ".join(current.chainload_dlls)
            iso_text = format_chainload_mods_dir_csv(current.chainload_mods_dirs)
            self.chainload_var.set(chain_text)
            self.chainload_iso_var.set(iso_text)
            self.prefs["chainload"] = chain_text
            self.prefs["chainload_mods_dirs"] = iso_text
            offline_profile = game / "out" / "home" / "local"
            if (self._typed_profile_dir() is None and current.profile_dir is not None
                    and core.expand_windows_short_path(current.profile_dir) != offline_profile):
                profile_text = str(current.profile_dir)
                self._updating_profile_var = True
                try:
                    self.profile_dir_var.set(profile_text)
                finally:
                    self._updating_profile_var = False
                self.prefs["profile_dir"] = profile_text
            if (chain_text or iso_text) and not self._advanced_expanded:
                self._toggle_advanced_section()
            self._save_prefs()
            revision_pins = {
                mod_id: {"default": digest} for mod_id, digest in getattr(current, "revision_pins", ())
            }
            self._staged_profile = None
            if revision_pins:
                self._staged_profile = (None, {"enabled_ids": current.safe_ids, "revision_pins": revision_pins})
            self.profile_var.set(DEFAULT_PROFILE_LABEL)
            self.delete_profile_btn.configure(state="disabled")
            self.reload_mods(select_id=self._selected_mod_id, profile_ids=kept if revision_pins else None)
            if self._profile_revision_error is not None:
                self._set_status_msg(self._profile_revision_error, "error")
            else:
                self._set_status_msg(f"Staged {len(kept)} mod(s). Use Apply to Steam when ready.", "ok")
        except (OSError, ValueError) as err:
            self._set_status_msg(f"Loadout review failed: {err}", "error")

    def on_check_compatibility(self) -> None:
        import native_hooks

        try:
            self._require_profile_revisions()
            game = Path(self.game_var.get().strip())
            selected = self.enabled_mods()
            label, report = inspect_mod_build_compatibility(game, selected, self.loader_dir)
            self.append_log(format_mod_build_compatibility(label, report))
            hooks = native_hooks.inspect_native_hooks(
                game, selected, self.kit_dir, self.loader_dir,
                explicit_chainloads=bool(self.chainload_var.get().strip()),
            )
            self.append_log(native_hooks.format_native_hooks(hooks))
            self._set_status_msg("Build compatibility and native hook evidence are in the deployment log.", "info")
        except (OSError, ValueError) as err:
            self._set_status_msg(str(err), "error")

    def on_apply(self, *, switch_saves: bool = False) -> None:
        try:
            self._require_profile_revisions()
            game = Path(self.game_var.get().strip()).expanduser().resolve()
            load_preserved = self._pending_preserved_chainloads.get(game)
            selected = self.enabled_mods()
            raw_chain = self.chainload_var.get().strip()
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
            omitted: set[str] = set()
            label, report = inspect_mod_build_compatibility(game, selected, self.loader_dir)
            trial = not switch_saves and offer_host_trial(label, report, chainloads)
            if trial:
                self.append_log(format_mod_build_compatibility(label, report))
                if not messagebox.askyesno(label, HOST_TRIAL_PROMPT, default=messagebox.NO, parent=self.root):
                    return
                omitted = {mod.id for mod in selected}
                selected = []
            elif any(result.excluded for result in report):
                self.append_log(format_mod_build_compatibility(label, report))
                selected, omitted = compatible_mod_subset(selected, report, has_chainloads=bool(chainloads))
                question = (f"Apply with {len(selected)} eligible mod(s)?" if selected
                            else "Apply only the selected chainload DLLs?")
                if not messagebox.askyesno(
                    "Apply Compatible Mods",
                    f"{question} See the deployment log for omissions. "
                    "Your checked mods stay selected.",
                    default=messagebox.NO, parent=self.root,
                ):
                    return
            if switch_saves and not messagebox.askyesno(
                "Apply and Switch Saves",
                "Apply these mods and resume their matching saves? The loader will back up the active saves "
                "before restoring a matching set.",
                default=messagebox.NO, parent=self.root,
            ):
                return
            check_manual_chainload_aliases(game, selected, chainloads)
            self.prefs["chainload"] = raw_chain
            raw_iso = self.chainload_iso_var.get().strip()
            self.prefs["chainload_mods_dirs"] = raw_iso
            self._save_prefs()
            iso_dirs = parse_chainload_mods_dir_csv(raw_iso) if raw_iso else {}
            entries = collect_untrusted_dll_entries(
                game_dir=game,
                enabled_mods=selected,
                chainload_dlls=chainloads,
                preserve_foreign_host=True,
                kit_dir=self.kit_dir,
                data_dir=self.data_dir,
                loader_dir=self.loader_dir,
                omitted_mod_ids=omitted,
            )
            if not self.confirm_untrusted_dlls(entries, "Apply to Steam"):
                return
            eff_order = self._effective_overlay_order() or None
            state = deploy_to_steam(
                game,
                selected,
                self.kit_dir,
                self.data_dir,
                self.loader_dir,
                provider_paths=self._provider_map(),
                chainload_dlls=chainloads,
                chainload_mods_dirs=iso_dirs or None,
                overlay_order=eff_order,
                profile_dir=self._typed_profile_dir(),
                omitted_mod_ids=omitted,
                **({"try_unknown_host": True} if trial else {}),
                expected_profile_exe_sha256=self._profile_exe_sha256,
                load_preserved_chainload=load_preserved,
                **({"switch_saves": True} if switch_saves else {}),
            )
            if load_preserved is not None and self._pending_preserved_chainloads.get(game) == load_preserved:
                self._pending_preserved_chainloads.pop(game, None)
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            if state.get("host_dll"):
                self.append_log(f"Applied version.dll host + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            else:
                self.append_log(f"Applied [{names}] in survival mode to {game} (without version.dll host).")
            if state.get("skipped_mods"):
                self.append_log(f"Skipped mod(s) on this build: {', '.join(state['skipped_mods'])}")
            if chain_list := state.get("chainload_dlls"):
                self.append_log(f"Chainload enabled via dt_mods.toml: {', '.join(chain_list)}")
            if iso_applied := state.get("chainload_mods_dirs"):
                iso_str = format_chainload_mods_dir_csv(iso_applied)
                self.append_log(f"Opt-in IAT mods/ isolation active via [chainload_mods_dir]: {iso_str}")
            if state.get("save_backup_id"):
                suffix = "" if state.get("save_switch") else " (saves untouched)"
                self.append_log(f"Automatic save safety backup ready: {state['save_backup_id']}{suffix}.")
            if save_switch := state.get("save_switch"):
                self.append_log(f"Apply {_save_switch_detail(save_switch)}.")
            if state.get("stashed_modded_backup_id"):
                self.append_log(
                    f"Previous modded save snapshot '{state['stashed_modded_backup_id']}' is available in Saves & Backups."
                )
            for note in state.get("warnings", ()):
                self.append_log(f"Notice: {note}")
            if sys.platform.startswith("linux") and state.get("host_dll"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log(state.get("proton_notice", steam.PROTON_MISSING))
            extra_parts: list[str] = []
            if state.get("chainload_dlls"):
                extra_parts.append(f"{len(state['chainload_dlls'])} chainload DLL(s)")
            if state.get("skipped_mods"):
                extra_parts.append(f"{len(state['skipped_mods'])} skipped")
            extra = f" · {' · '.join(extra_parts)}" if extra_parts else ""
            sev = "warning" if state.get("proton_notice") or state.get("skipped_mods") else "ok"
            self._set_status_msg(f"Applied ({len(state['enabled_mods'])} mod(s) active{extra}). Launch via Steam.", sev)
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            self._set_status_msg(f"Apply failed: {err}", "error")
            messagebox.showerror("Apply Failed", str(err))
        self.refresh_state()

    def create_storage_locations_dialog(self) -> tk.Toplevel:
        from install_inventory import format_storage_locations, inspect_storage_locations

        game_text = self.game_var.get().strip()
        profile_text = self.profile_dir_var.get().strip()
        report = inspect_storage_locations(
            Path(game_text) if game_text else None,
            Path(profile_text) if profile_text else None,
            self.kit_dir,
            self.data_dir,
        )

        dialog = tk.Toplevel(self.root)
        dialog.title("Storage Locations")
        _window_size(dialog, 680, 460)
        dialog.minsize(380, 240)
        dialog.transient(self.root)
        dialog.configure(bg=BG, padx=14, pady=12)
        content = tk.Frame(dialog, bg=BG)
        content.pack(fill="both", expand=True)
        details = tk.Text(
            content, name="storage_locations", wrap="char", bg=FIELD, fg=FG, font=(UI_FONT, 9),
            highlightthickness=1, highlightbackground=BORDER, relief="flat", padx=8, pady=6,
        )
        scroll = ttk.Scrollbar(content, orient="vertical", command=details.yview)
        details.configure(yscrollcommand=scroll.set)
        details.insert("1.0", format_storage_locations(report))
        details.configure(state="disabled")
        scroll.pack(side="right", fill="y")
        details.pack(side="left", fill="both", expand=True)

        close = ttk.Button(dialog, text="Close", command=dialog.destroy)
        close.pack(side="right", pady=(8, 0))
        dialog.bind("<Escape>", lambda _event: dialog.destroy())
        return dialog

    def on_storage_locations(self) -> None:
        dialog = self.create_storage_locations_dialog()
        dialog.grab_set()
        self.root.wait_window(dialog)

    def create_saves_dialog(self, *, focus_game_backups: bool = False) -> TkSavesBackupsDialog:
        game = self._active_game_dir()
        profile = resolve_save_operation_profile(game, self._typed_profile_dir())

        def _after_action(msg: str) -> None:
            self.append_log(msg)
            self._set_status_msg(msg, "ok")
            self.refresh_state()

        return TkSavesBackupsDialog(
            self.root,
            game,
            profile,
            focus_game_backups=focus_game_backups,
            on_action=_after_action,
        )

    def on_manage_saves(self, *, focus_game_backups: bool = False) -> None:
        try:
            dlg = self.create_saves_dialog(focus_game_backups=focus_game_backups)
        except (OSError, ValueError) as error:
            self._set_status_msg(str(error), "warning")
            return
        dlg.win.grab_set()
        self.root.wait_window(dlg.win)
        self.refresh_state()

    def on_uninstall(self, *, interactive: bool = True, switch_saves: bool = False) -> None:
        try:
            game = Path(self.game_var.get().strip())
            prof = self._typed_profile_dir()
            restore_vanilla = False
            if switch_saves:
                if not messagebox.askyesno(
                    "Uninstall and Switch Saves",
                    "Uninstall these mods and resume your vanilla saves? The loader will back up the active "
                    "saves before restoring the vanilla set.",
                    default=messagebox.NO, parent=self.root,
                ):
                    return
            elif interactive:
                plan = inspect_uninstall_plan(game, profile_dir=prof)
                if plan.mismatched_saves and plan.vanilla_baseline_id:
                    choice = messagebox.askyesnocancel(
                        "Uninstall (Vanilla) — Save Transfer",
                        f"{plan.summary}\n\n"
                        "Your current modded saves will be safely backed up either way.\n\n"
                        "• Yes = Swap to pre-mod vanilla saves (modded saves are stashed so they return if you re-apply mods).\n"
                        "• No = Keep current saves as-is (backed up first).\n"
                        "• Cancel = Abort uninstall.",
                    )
                    if choice is None:
                        return
                    restore_vanilla = bool(choice)

            uninstall_kwargs: dict[str, object] = {"profile_dir": prof}
            if restore_vanilla:
                uninstall_kwargs["restore_vanilla_saves"] = True
            if switch_saves:
                uninstall_kwargs["switch_saves"] = True
            res = uninstall_from_steam(
                game,
                self.data_dir,
                **uninstall_kwargs,
            )
            notes: list[str] = []
            if res.get("restored_foreign_host"):
                notes.append("restored previous third-party version.dll")
            if res.get("removed_self_chainload_host"):
                notes.append("removed duplicate self-host chainload backup")
            if res.get("restored_foreign_winmm"):
                notes.append("restored previous third-party winmm.dll")
            for warning in res.get("warnings", ()):
                self.append_log(warning)
            if preserved := res.get("preserved_winmm_companions"):
                notes.append(f"kept {len(preserved)} WinMM companion file(s)")
                for name in preserved:
                    self.append_log(f"Preserved WinMM companion {name} because its ownership could not be verified.")
            if preserved := res.get("preserved_proxy_version_aliases"):
                notes.append(f"kept {len(preserved)} version proxy alias(es)")
                for name in preserved:
                    self.append_log(f"Preserved version proxy alias {name!r} because its ownership could not be verified.")
            if preserved := res.get("preserved_chainload_companions"):
                notes.append(f"kept {len(preserved)} chainload companion file(s)")
                for name in preserved:
                    self.append_log(f"Preserved chainload companion {name!r} because its ownership could not be verified.")
            if save_switch := res.get("save_switch"):
                notes.append(_save_switch_detail(save_switch))
                if res.get("save_backup_id"):
                    notes.append(f"saves backed up ({res['save_backup_id']})")
            elif res.get("restored_vanilla_saves"):
                notes.append(f"swapped to vanilla saves (modded stashed as {res.get('save_backup_id')})")
            elif res.get("save_backup_id"):
                notes.append(f"saves backed up ({res['save_backup_id']}) & untouched")
            if res.get("preserved_site_edits"):
                self.append_log(
                    f"Backed up {len(res['preserved_site_edits'])} player-modified map file(s) before map removal."
                )
            if res.get("vf_sidecar_count"):
                self.append_log(
                    f"Preserved {res['vf_sidecar_count']} Vehicle Framework .vfsave sidecar(s) — custom vehicles will return if you reinstall mods."
                )
            if notes:
                detail = "; ".join(notes)
                self.append_log(f"Removed managed host and mods ({detail}).")
                self._set_status_msg(f"Uninstalled managed mods ({detail}).", "info")
            else:
                self.append_log("Removed version.dll host and managed mods. Game is pure vanilla (saves untouched).")
                self._set_status_msg("Uninstalled mods (vanilla — saves untouched).", "info")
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
            game = self._active_game_dir()
            require_steam_launch_ready(game, self.data_dir, self._typed_profile_dir())
            notice = None
            if sys.platform.startswith("linux") and game is not None and (game / HOST_DLL_NAME).is_file():
                try:
                    if ensure_proton_dll_override(game):
                        self.append_log("Verified Proton DLL override (version=native,builtin) for Steam launch.")
                    else:
                        notice = steam.PROTON_MISSING
                except (OSError, ValueError):
                    notice = steam.PROTON_WRITE_FAILED
                if notice:
                    self.append_log(notice)
            request = steam.launch_via_steam()
            self.append_log(f"Requested Steam launch (steam://rungameid/{steam.APP_ID}).")
            self._set_status_msg(notice or "Steam launch requested.", "warning" if notice else "info")
            if request is not None:
                def failed(message: str) -> None:
                    self.append_log(message)
                    self._set_status_msg(message, "error")

                steam.monitor_launch(request, self.root.after, failed)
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


def run(
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    initial_paths: list[Path] | None = None,
) -> int:
    _enable_windows_dpi()
    root = tk.Tk()
    TkLoaderApp(
        root,
        kit_dir,
        data_dir,
        loader_dir,
        initial_paths=initial_paths,
        defer_initial_refresh=True,
    )
    root.mainloop()
    return 0
