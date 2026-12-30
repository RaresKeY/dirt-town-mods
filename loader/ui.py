"""PySide6 multi-mod desktop GUI for Dirt Town Native Mod Loader (v0.6.3)."""

from __future__ import annotations

from collections.abc import Collection
import json
import os
from pathlib import Path
import queue
import sys
import threading

try:
    import tomllib  # Python 3.11+
except ImportError:  # pragma: no cover - Python 3.10 fallback
    tomllib = None  # type: ignore[assignment]

from PySide6.QtCore import QEvent, QObject, QRect, QRectF, QSettings, QSignalBlocker, QSize, QTimer, QUrl, Qt, Signal
from PySide6.QtGui import (
    QColor,
    QDesktopServices,
    QDragEnterEvent,
    QDragLeaveEvent,
    QDropEvent,
    QFont,
    QFontDatabase,
    QFontMetrics,
    QKeyEvent,
    QLinearGradient,
    QMouseEvent,
    QPainter,
    QPainterPath,
    QPalette,
    QPen,
    QPixmap,
)
from PySide6.QtWidgets import (
    QApplication,
    QBoxLayout,
    QCheckBox,
    QComboBox,
    QDialog,
    QFileDialog,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QInputDialog,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QMainWindow,
    QMenu,
    QMessageBox,
    QPlainTextEdit,
    QProxyStyle,
    QPushButton,
    QScrollArea,
    QSizePolicy,
    QSplitter,
    QSplitterHandle,
    QStackedWidget,
    QStyle,
    QStyleOption,
    QStyleOptionViewItem,
    QStyledItemDelegate,
    QVBoxLayout,
    QWidget,
)

import core
from core import (
    HOST_DLL_NAME,
    INGAME_CONTROL_ID,
    LOG_FILENAME,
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
from diagnostics import default_diagnostics_filename, export_diagnostics_bundle
from provider_paths import ProviderChoice, load_provider_choices, save_provider_choices
import saves
from saves import SAVE_BACKUP_DIR_NAME, format_bytes
import library
import steam
from verify import verify_win64_dll
from theme import UI_SCALES, load_ui_scale, save_ui_scale
from theme import KIND_BADGE_COLORS, MP_BADGE_COLORS, MP_SUMMARY_COLORS, STYLE
from ui_pack_qt import (
    ALL_IN_ONE_BUNDLE_URL,
    PACK_ZIP_SUFFIX,
    PRESET_FILE_SUFFIX,
    SHARE_CODE_PREFIX,
    PackExportDialog,
    PackExportResult,
    PackImportPreviewDialog,
    PackImportResult,
    PackInspection,
    ShareCodeInputDialog,
    _open_external_url,
    apply_pack_import,
    canonical_mp_scope,
    default_pack_filename,
    export_pack_zip,
    export_preset_json,
    export_share_code,
    inspect_pack,
    is_pack_file,
    is_share_code,
    style_pack_menu,
)

LABEL_COL_WIDTH = 104
DEFAULT_PROFILE_LABEL = "Default"
ROLE_INCOMPATIBLE = Qt.ItemDataRole.UserRole + 1
ROLE_CONFLICT_NAMES = Qt.ItemDataRole.UserRole + 2
ROLE_MOD_KIND = Qt.ItemDataRole.UserRole + 3
ROLE_MP_SCOPE = Qt.ItemDataRole.UserRole + 4


def _fixed_font(base: QFont, point_size: float = 8.8) -> QFont:
    font = QFont(base)
    fixed = QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont)
    if fixed.family():
        font.setFamily(fixed.family())
    font.setPointSizeF(point_size)
    return font


def _direct_archive_globs() -> str:
    if not core.can_import_direct_archives():
        return ""
    return " ".join(f"*{suffix}" for suffix in sorted(core.DIRECT_ARCHIVE_SUFFIXES))


def _validate_config_syntax(path: Path, text: str) -> str | None:
    """Return a concise syntax error message for TOML/JSON config files, or None if valid."""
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
    """Format a compact, readable config filename relative to game_dir, profile_dir, or mod root."""
    resolved = path.resolve()
    bases: list[tuple[str, Path | None]] = [
        ("", game_dir),
        ("<profile>/", profile_dir),
        (f"{mod.id}/", mod.root_dir),
    ]
    for prefix, base in bases:
        if base is None:
            continue
        try:
            rel = resolved.relative_to(base.expanduser().resolve())
            return f"{prefix}{rel.as_posix()}"
        except (OSError, ValueError):
            continue
    return path.name


def _format_ui_status_line(st: GameStatus) -> str:
    """Format the Status row with explicit Steam branch + build / survival mode at the front."""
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
    return f"{head} · {tail}" if tail else head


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
    has_modified = any(i.code == "modified_exe" for i in st.health_issues)
    if has_modified:
        return f"Runtime Host ABI v1 · {format_build_label(st.steam_manifest_build, st.steam_branch)} · Modified EXE"
    return f"Runtime Host ABI v1 · {format_build_label(st.steam_manifest_build, st.steam_branch)} · Survival Mode"


def _format_issue_copy(issue: GameHealthIssue, st: GameStatus) -> tuple[str, str]:
    """Return concise player-facing (title, detail) for contextual health banner rows."""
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


class _ChevronComboBox(QComboBox):
    """QComboBox with a crisp vector downward chevron painted cleanly over QSS dark surfaces."""

    def paintEvent(self, event) -> None:  # noqa: N802
        super().paintEvent(event)
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        cx = float(self.width() - 12)
        cy = float(self.height()) / 2.0
        pen = QPen(
            QColor("#a8a8a8" if self.isEnabled() else "#555555"),
            1.5,
            Qt.PenStyle.SolidLine,
            Qt.PenCapStyle.RoundCap,
            Qt.PenJoinStyle.RoundJoin,
        )
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        path = QPainterPath()
        path.moveTo(cx - 3.6, cy - 1.5)
        path.lineTo(cx, cy + 2.2)
        path.lineTo(cx + 3.6, cy - 1.5)
        painter.drawPath(path)


class _LoaderStyle(QProxyStyle):
    """Consistent Fusion base without dotted focus frames on custom-painted list rows."""

    def __init__(self) -> None:
        super().__init__("Fusion")

    def pixelMetric(self, metric, option=None, widget=None) -> int:  # noqa: N802
        if metric in (QStyle.PixelMetric.PM_IndicatorWidth, QStyle.PixelMetric.PM_IndicatorHeight):
            return 24
        return super().pixelMetric(metric, option, widget)

    def drawPrimitive(self, element, option, painter, widget=None) -> None:
        if element == QStyle.PrimitiveElement.PE_FrameFocusRect:
            return
        super().drawPrimitive(element, option, painter, widget)


class _QuietScrollFilter(QObject):
    """Reveal thin arrowless scrollbars only on hover, drag, or focus without shifting layout."""

    def __init__(self, container: QWidget, scrollbar: QWidget) -> None:
        super().__init__(container)
        self._container = container
        self._scrollbar = scrollbar
        self._hovered = False
        self._focused = False
        self._dragging = False
        self._set_active(False)
        container.installEventFilter(self)
        scrollbar.installEventFilter(self)
        if hasattr(container, "viewport") and container.viewport() is not None:
            container.viewport().installEventFilter(self)

    def _set_active(self, active: bool) -> None:
        if self._scrollbar.property("scrollActive") == active:
            return
        self._scrollbar.setProperty("scrollActive", active)
        self._scrollbar.style().unpolish(self._scrollbar)
        self._scrollbar.style().polish(self._scrollbar)
        self._scrollbar.update()

    def _sync(self) -> None:
        self._set_active(self._hovered or self._focused or self._dragging)

    def eventFilter(self, obj: QObject, event: QEvent) -> bool:  # noqa: N802
        et = event.type()
        if et in (QEvent.Type.Enter, QEvent.Type.HoverEnter):
            self._hovered = True
            self._sync()
        elif et in (QEvent.Type.Leave, QEvent.Type.HoverLeave):
            if not self._container.underMouse() and not self._scrollbar.underMouse():
                self._hovered = False
                self._sync()
        elif et == QEvent.Type.FocusIn:
            self._focused = True
            self._sync()
        elif et == QEvent.Type.FocusOut:
            self._focused = False
            self._sync()
        elif obj is self._scrollbar and et == QEvent.Type.MouseButtonPress:
            self._dragging = True
            self._sync()
        elif obj is self._scrollbar and et == QEvent.Type.MouseButtonRelease:
            self._dragging = False
            self._hovered = self._container.underMouse() or self._scrollbar.underMouse()
            self._sync()
        return False


class _ThinSplitterHandle(QSplitterHandle):
    """5px resize hit zone painted as a crisp 1px neutral divider."""

    def __init__(self, orientation: Qt.Orientation, parent: QSplitter) -> None:
        super().__init__(orientation, parent)
        self._hovered = False
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)

    def enterEvent(self, event) -> None:  # noqa: N802
        self._hovered = True
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:  # noqa: N802
        self._hovered = False
        self.update()
        super().leaveEvent(event)

    def paintEvent(self, _event) -> None:  # noqa: N802
        p = QPainter(self)
        w = self.width()
        h = self.height()
        line_col = QColor("#585858") if self._hovered else QColor("#2c2c2c")
        if self.orientation() == Qt.Orientation.Vertical:
            mid = h // 2
            p.fillRect(0, 0, w, mid, QColor("#1e1e1e"))
            p.fillRect(0, mid, w, h - mid, QColor("#1b1b1b"))
            p.fillRect(0, mid, w, 1, line_col)
        else:
            mid = w // 2
            p.fillRect(0, 0, mid, h, QColor("#181818"))
            p.fillRect(mid, 0, w - mid, h, QColor("#1e1e1e"))
            p.fillRect(mid, 0, 1, h, line_col)


class _ThinSplitter(QSplitter):
    def __init__(self, orientation: Qt.Orientation, parent: QWidget | None = None) -> None:
        super().__init__(orientation, parent)
        self.setHandleWidth(5)
        self.setChildrenCollapsible(False)

    def createHandle(self) -> QSplitterHandle:  # noqa: N802
        return _ThinSplitterHandle(self.orientation(), self)


class _ElidedLabel(QLabel):
    """Single-line label that elides cleanly with full-text tooltip."""

    def __init__(self, text: str = "", objectName: str | None = None, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        if objectName:
            self.setObjectName(objectName)
        self._full_text = ""
        self.setText(text)

    def setText(self, text: str) -> None:  # noqa: N802
        self._full_text = text
        self.setToolTip(text)
        super().setText(text)
        self.update()

    def minimumSizeHint(self) -> QSize:  # noqa: N802
        sh = super().minimumSizeHint()
        return QSize(0, sh.height())

    def paintEvent(self, _event) -> None:  # noqa: N802
        p = QPainter(self)
        opt = QStyleOption()
        opt.initFrom(self)
        rect = self.contentsRect()
        fm = QFontMetrics(self.font())
        elided = fm.elidedText(self._full_text, Qt.TextElideMode.ElideRight, max(0, rect.width()))
        p.setFont(self.font())
        p.setPen(self.palette().color(self.foregroundRole()))
        align = self.alignment()
        if not (align & (Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignBottom | Qt.AlignmentFlag.AlignVCenter)):
            align = align | Qt.AlignmentFlag.AlignVCenter
        p.drawText(rect, int(align), elided)


class _ModItemDelegate(QStyledItemDelegate):
    """Draws clean single-line mod rows with crisp checkboxes and one quiet right-aligned semantic status tag."""

    def sizeHint(self, option, index) -> QSize:  # noqa: N802
        return QSize(option.rect.width(), 34)

    def paint(self, painter: QPainter, option: QStyleOptionViewItem, index) -> None:  # noqa: N802
        opt = QStyleOptionViewItem(option)
        self.initStyleOption(opt, index)
        widget = opt.widget
        style = widget.style() if widget is not None else QApplication.style()

        checked = opt.checkState == Qt.CheckState.Checked
        selected = bool(opt.state & QStyle.StateFlag.State_Selected)
        hovered = bool(opt.state & QStyle.StateFlag.State_MouseOver)
        focused = bool(opt.state & QStyle.StateFlag.State_HasFocus)
        incompatible = bool(index.data(ROLE_INCOMPATIBLE)) and not checked
        mod_kind = str(index.data(ROLE_MOD_KIND) or "plugin")
        kind_label = MOD_KIND_LABELS.get(mod_kind, mod_kind)
        mp_scope = str(index.data(ROLE_MP_SCOPE) or "all_players")
        mp_label = MULTIPLAYER_SHORT_LABELS.get(mp_scope, mp_scope)

        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        row_rect = opt.rect.adjusted(2, 1, -2, -1)

        # Quiet row highlight: flat at rest, crisp surface only on hover/selection.
        bg: QColor | None = None
        accent: QColor | None = None
        if selected:
            if incompatible:
                bg = QColor("#27231a")
                accent = QColor("#dfba7c")
            else:
                bg = QColor("#242d27") if checked else QColor("#272727")
                accent = QColor("#8fc29d") if checked else QColor("#808080")
        elif hovered:
            bg = QColor("#211f19") if incompatible else QColor("#202020")

        if bg is not None:
            border_pen = QPen(QColor("#525f57" if checked else "#505050"), 1.0) if (selected and focused) else Qt.PenStyle.NoPen
            painter.setPen(border_pen)
            painter.setBrush(bg)
            painter.drawRoundedRect(QRectF(row_rect), 4.0, 4.0)

        if accent is not None:
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(accent)
            painter.drawRoundedRect(QRectF(row_rect.left() + 1.0, row_rect.top() + 6, 2.5, row_rect.height() - 12), 1.25, 1.25)

        # Crisp 18x18 checkbox centered over Qt's native hit-test indicator rect
        chk_rect = style.subElementRect(QStyle.SubElement.SE_ItemViewItemCheckIndicator, opt, widget)
        if not chk_rect.isValid() or chk_rect.width() < 8:
            cx, cy = row_rect.left() + 18.0, float(row_rect.center().y())
        else:
            cx = max(float(chk_rect.center().x()), row_rect.left() + 17.0)
            cy = float(row_rect.center().y())
        box = QRectF(cx - 9.0, cy - 9.0, 18.0, 18.0)

        if checked:
            painter.setPen(QPen(QColor("#78ab87"), 1.2))
            painter.setBrush(QColor("#274030"))
            painter.drawRoundedRect(box, 3.5, 3.5)
            check_pen = QPen(QColor("#e8f4eb"), 2.1, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
            painter.setPen(check_pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            path = QPainterPath()
            path.moveTo(box.left() + 4.0, box.top() + 9.4)
            path.lineTo(box.left() + 7.6, box.top() + 13.0)
            path.lineTo(box.left() + 14.0, box.top() + 5.2)
            painter.drawPath(path)
        else:
            if incompatible:
                border_col = QColor("#5c523c") if hovered else QColor("#3e392d")
                fill_col = QColor("#141311")
            else:
                border_col = QColor("#808080") if hovered else QColor("#525252")
                fill_col = QColor("#151515")
            painter.setPen(QPen(border_col, 1.15))
            painter.setBrush(fill_col)
            painter.drawRoundedRect(box, 3.5, 3.5)

        text_left = int(box.right()) + 9
        right_edge = row_rect.right() - 7

        # Right-aligned quiet borderless semantic tag (MP scope, or yellow Conflict when incompatible).
        # Avoid repeating "Native" on every row; show non-native kind only as subtle muted prefix.
        tag_font = QFont(opt.font)
        tag_font.setPointSizeF(7.6)
        tag_font.setWeight(QFont.Weight.DemiBold)
        tfm = QFontMetrics(tag_font)
        if incompatible:
            tag_text = "Conflict"
            tag_col = QColor("#dfba7c")
        else:
            tag_text = mp_label
            _mbg, _mbd, mfg = MP_BADGE_COLORS.get(mp_scope, MP_BADGE_COLORS["all_players"])
            tag_col = QColor(mfg)
            if not checked and not selected:
                tag_col.setAlpha(185)

        tag_w = tfm.horizontalAdvance(tag_text)
        tag_rect = QRect(right_edge - tag_w, row_rect.top(), tag_w, row_rect.height())
        painter.setFont(tag_font)
        painter.setPen(tag_col)
        painter.drawText(tag_rect, Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter, tag_text)
        name_right = tag_rect.left() - 8

        if mod_kind not in ("plugin", "shader_pack") and not incompatible:
            kind_font = QFont(opt.font)
            kind_font.setPointSizeF(7.2)
            kfm = QFontMetrics(kind_font)
            kw = kfm.horizontalAdvance(kind_label)
            if name_right - kw - 12 - text_left >= 88:
                krect = QRect(name_right - kw, row_rect.top(), kw, row_rect.height())
                painter.setFont(kind_font)
                painter.setPen(QColor("#747b82"))
                painter.drawText(krect, Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter, kind_label)
                name_right = krect.left() - 8

        # Mod name
        name_rect = QRect(
            text_left,
            row_rect.top(),
            max(16, name_right - text_left),
            row_rect.height(),
        )
        font = QFont(opt.font)
        font.setPointSizeF(9.3)
        font.setWeight(QFont.Weight.DemiBold if selected else QFont.Weight.Normal)
        painter.setFont(font)
        if incompatible:
            text_col = QColor("#9a917e") if selected else QColor("#6b665c")
        elif selected:
            text_col = QColor("#f4f4f4")
        elif checked:
            text_col = QColor("#e4e4e4")
        else:
            text_col = QColor("#969696")
        painter.setPen(text_col)
        fm = QFontMetrics(font)
        label = str(index.data(Qt.ItemDataRole.DisplayRole) or "")
        painter.drawText(
            name_rect,
            Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter,
            fm.elidedText(label, Qt.TextElideMode.ElideRight, name_rect.width()),
        )
        painter.restore()


class _PixmapCache:
    """Bounded in-memory cache of loaded QPixmaps keyed by (path, mtime_ns, size)."""

    def __init__(self, max_entries: int = 96) -> None:
        self._max = max_entries
        self._raw: dict[tuple[str, int, int], QPixmap] = {}

    def get(self, path: Path | None) -> QPixmap:
        if path is None:
            return QPixmap()
        try:
            st = path.stat()
            key = (str(path.resolve()), st.st_mtime_ns, st.st_size)
        except OSError:
            return QPixmap()
        cached = self._raw.get(key)
        if cached is not None:
            return cached
        pm = QPixmap(str(path))
        if pm.isNull():
            return pm
        if len(self._raw) >= self._max:
            self._raw.pop(next(iter(self._raw)))
        self._raw[key] = pm
        return pm


def _fit_rect(bounds: QRectF, img_w: int, img_h: int) -> QRectF:
    if img_w <= 0 or img_h <= 0 or bounds.width() <= 0 or bounds.height() <= 0:
        return bounds
    scale = min(bounds.width() / float(img_w), bounds.height() / float(img_h))
    w = img_w * scale
    h = img_h * scale
    x = bounds.left() + (bounds.width() - w) / 2.0
    y = bounds.top() + (bounds.height() - h) / 2.0
    return QRectF(x, y, w, h)


class _BannerHeaderWidget(QWidget):
    """Aspect-true compact mod banner framed tightly around the artwork (zero black pillarboxes)."""

    clicked = Signal()

    def __init__(self, cache: _PixmapCache, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._cache = cache
        self._path: Path | None = None
        self._pixmap = QPixmap()
        self._hovered = False
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
        self.setMinimumWidth(0)
        self.setMinimumHeight(76)
        self.setMaximumHeight(114)
        self.setToolTip("Click to view banner full size")

    def set_banner(self, path: Path | None) -> None:
        self._path = path
        self._pixmap = self._cache.get(path)
        self._sync_height()
        self.update()

    def has_banner(self) -> bool:
        return not self._pixmap.isNull()

    def _sync_height(self) -> None:
        w = max(240, self.width())
        ratio = (
            float(self._pixmap.height()) / float(self._pixmap.width())
            if (not self._pixmap.isNull() and self._pixmap.width() > 0)
            else (372.0 / 1300.0)
        )
        target = int(round(w * ratio))
        clamped = max(76, min(114, target))
        if self.height() != clamped or self.minimumHeight() != clamped or self.maximumHeight() != clamped:
            self.setFixedHeight(clamped)
            self.updateGeometry()

    def sizeHint(self) -> QSize:  # noqa: N802
        return QSize(max(240, self.width()), self.minimumHeight())

    def minimumSizeHint(self) -> QSize:  # noqa: N802
        return QSize(0, self.minimumHeight())

    def resizeEvent(self, event) -> None:  # noqa: N802
        super().resizeEvent(event)
        self._sync_height()

    def enterEvent(self, event) -> None:  # noqa: N802
        self._hovered = True
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:  # noqa: N802
        self._hovered = False
        self.update()
        super().leaveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if event.button() == Qt.MouseButton.LeftButton and not self._pixmap.isNull():
            self.clicked.emit()
        super().mouseReleaseEvent(event)

    def paintEvent(self, _event) -> None:  # noqa: N802
        if self._pixmap.isNull():
            return
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)

        outer = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        target = _fit_rect(outer, self._pixmap.width(), self._pixmap.height())
        # Left-align banner flush with the title/text column and frame tightly (zero black pillarboxes).
        frame = QRectF(
            outer.left(),
            round(target.top()) + 0.5,
            max(1.0, round(target.width()) - 1.0),
            max(1.0, round(target.height()) - 1.0),
        )
        clip = QPainterPath()
        clip.addRoundedRect(frame, 4.0, 4.0)
        painter.setClipPath(clip)
        painter.drawPixmap(frame, self._pixmap, QRectF(self._pixmap.rect()))

        if self._hovered:
            badge = QRectF(frame.right() - 72.0, frame.top() + 6.0, 66.0, 20.0)
            painter.setPen(QPen(QColor(180, 180, 180, 150), 1.0))
            painter.setBrush(QColor(18, 18, 18, 200))
            painter.drawRoundedRect(badge, 3.0, 3.0)
            f = QFont(self.font())
            f.setPointSizeF(7.8)
            f.setWeight(QFont.Weight.DemiBold)
            painter.setFont(f)
            painter.setPen(QColor("#f0f0f0"))
            painter.drawText(badge, Qt.AlignmentFlag.AlignCenter, "Expand")

        painter.setClipping(False)
        painter.setPen(QPen(QColor("#4c4c4c" if self._hovered else "#2d2d2d"), 1.0))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(frame, 4.0, 4.0)


class _HeroPreviewWidget(QWidget):
    """Aspect-ratio-preserving main image preview stage; click to open full-size Lightbox."""

    clicked = Signal()
    heightChanged = Signal(int)

    def __init__(
        self,
        cache: _PixmapCache,
        *,
        min_height: int = 190,
        max_height: int = 310,
        fill_available: bool = False,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._cache = cache
        self._pixmap = QPixmap()
        self._hovered = False
        self._min_h = min_height
        self._max_h = max_height
        self._fill_available = fill_available
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        if not fill_available:
            self.setCursor(Qt.CursorShape.PointingHandCursor)
            self.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
            self.setMinimumWidth(0)
            self.setMinimumHeight(min_height)
            self.setMaximumHeight(max_height)
            self.setToolTip("Click to open full-size Lightbox viewer")
        else:
            self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)

    def set_image(self, path: Path | None) -> None:
        self._pixmap = self._cache.get(path)
        self._sync_height()
        self.update()

    def _sync_height(self) -> None:
        if self._fill_available:
            return
        w = max(240, self.width())
        ratio = (
            float(self._pixmap.height()) / float(self._pixmap.width())
            if (not self._pixmap.isNull() and self._pixmap.width() > 0)
            else (9.0 / 16.0)
        )
        target = int(round(w * min(ratio, 0.72)))
        clamped = max(self._min_h, min(self._max_h, target))
        if self.height() != clamped or self.minimumHeight() != clamped or self.maximumHeight() != clamped:
            self.setFixedHeight(clamped)
            self.updateGeometry()
            self.heightChanged.emit(clamped)

    def resizeEvent(self, event) -> None:  # noqa: N802
        super().resizeEvent(event)
        self._sync_height()

    def enterEvent(self, event) -> None:  # noqa: N802
        self._hovered = True
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:  # noqa: N802
        self._hovered = False
        self.update()
        super().leaveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if not self._fill_available and event.button() == Qt.MouseButton.LeftButton and not self._pixmap.isNull():
            self.clicked.emit()
        super().mouseReleaseEvent(event)

    def paintEvent(self, _event) -> None:  # noqa: N802
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)

        outer = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        if not self._pixmap.isNull():
            target = _fit_rect(outer, self._pixmap.width(), self._pixmap.height())
            frame = outer if self._fill_available else QRectF(
                round(target.left()) + 0.5,
                round(target.top()) + 0.5,
                max(1.0, round(target.width()) - 1.0),
                max(1.0, round(target.height()) - 1.0),
            )
            clip = QPainterPath()
            clip.addRoundedRect(frame, 4.0, 4.0)
            painter.setClipPath(clip)
            if self._fill_available:
                painter.fillRect(frame, QColor("#111111"))
                painter.drawPixmap(target, self._pixmap, QRectF(self._pixmap.rect()))
            else:
                painter.drawPixmap(frame, self._pixmap, QRectF(self._pixmap.rect()))

            if self._hovered and not self._fill_available:
                badge = QRectF(frame.right() - 88.0, frame.bottom() - 26.0, 82.0, 20.0)
                painter.setPen(QPen(QColor(180, 180, 180, 150), 1.0))
                painter.setBrush(QColor(16, 16, 16, 210))
                painter.drawRoundedRect(badge, 3.0, 3.0)
                f = QFont(self.font())
                f.setPointSizeF(7.8)
                f.setWeight(QFont.Weight.DemiBold)
                painter.setFont(f)
                painter.setPen(QColor("#f0f0f0"))
                painter.drawText(badge, Qt.AlignmentFlag.AlignCenter, "Full size")

            painter.setClipping(False)
            painter.setPen(QPen(QColor("#484848" if (self._hovered and not self._fill_available) else "#2d2d2d"), 1.0))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawRoundedRect(frame, 4.0, 4.0)
        else:
            painter.setPen(QPen(QColor("#2b2b2b"), 1.0))
            painter.setBrush(QColor("#141414"))
            painter.drawRoundedRect(outer, 4.0, 4.0)


class _ComparisonSliderWidget(QWidget):
    """Nexus-style interactive before/after split comparison slider (drag, click, Left/Right keys)."""

    ratioChanged = Signal(float)
    heightChanged = Signal(int)

    def __init__(
        self,
        cache: _PixmapCache,
        *,
        min_height: int = 210,
        max_height: int = 330,
        fill_available: bool = False,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._cache = cache
        self._pair: ComparisonPair | None = None
        self._before_pm = QPixmap()
        self._after_pm = QPixmap()
        self._ratio: float = 0.5
        self._dragging = False
        self._hovered = False
        self._min_h = min_height
        self._max_h = max_height
        self._fill_available = fill_available
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setCursor(Qt.CursorShape.SplitHCursor)
        self.setAccessibleName("Before and after image comparison slider")
        self.setToolTip("Drag or click to compare Before vs After · Left/Right arrow keys adjust split")
        if not fill_available:
            self.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
            self.setMinimumWidth(0)
            self.setMinimumHeight(min_height)
            self.setMaximumHeight(max_height)
        else:
            self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)

    @property
    def ratio(self) -> float:
        return self._ratio

    def set_ratio(self, value: float) -> None:
        clamped = max(0.0, min(1.0, float(value)))
        if abs(clamped - self._ratio) < 1e-6:
            return
        self._ratio = clamped
        self.ratioChanged.emit(self._ratio)
        self.update()

    def set_pair(self, pair: ComparisonPair | None, *, reset_ratio: bool = True) -> None:
        self._pair = pair
        if pair is None:
            self._before_pm = QPixmap()
            self._after_pm = QPixmap()
        else:
            self._before_pm = self._cache.get(pair.before_path)
            self._after_pm = self._cache.get(pair.after_path)
        if reset_ratio:
            self._ratio = 0.5
        self._sync_height()
        self.update()

    def _sync_height(self) -> None:
        if self._fill_available:
            return
        w = max(240, self.width())
        pm = self._before_pm if not self._before_pm.isNull() else self._after_pm
        ratio = (
            float(pm.height()) / float(pm.width())
            if (not pm.isNull() and pm.width() > 0)
            else (9.0 / 16.0)
        )
        target = int(round(w * min(ratio, 0.72)))
        clamped = max(self._min_h, min(self._max_h, target))
        if self.height() != clamped or self.minimumHeight() != clamped or self.maximumHeight() != clamped:
            self.setFixedHeight(clamped)
            self.updateGeometry()
            self.heightChanged.emit(clamped)
            self.heightChanged.emit(clamped)

    def _image_rect(self) -> QRectF:
        outer = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        ref = self._after_pm if not self._after_pm.isNull() else self._before_pm
        if ref.isNull():
            return outer
        return _fit_rect(outer, ref.width(), ref.height())

    def _update_ratio_from_x(self, x: float) -> None:
        img_rect = self._image_rect()
        if img_rect.width() <= 1.0:
            return
        self.set_ratio((x - img_rect.left()) / img_rect.width())

    def resizeEvent(self, event) -> None:  # noqa: N802
        super().resizeEvent(event)
        self._sync_height()

    def enterEvent(self, event) -> None:  # noqa: N802
        self._hovered = True
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:  # noqa: N802
        self._hovered = False
        self.update()
        super().leaveEvent(event)

    def mousePressEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if event.button() == Qt.MouseButton.LeftButton:
            self._dragging = True
            self.setFocus(Qt.FocusReason.MouseFocusReason)
            self._update_ratio_from_x(event.position().x())
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if self._dragging:
            self._update_ratio_from_x(event.position().x())
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if event.button() == Qt.MouseButton.LeftButton and self._dragging:
            self._dragging = False
            self.update()
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def keyPressEvent(self, event: QKeyEvent) -> None:  # noqa: N802
        step = 0.01 if (event.modifiers() & Qt.KeyboardModifier.ShiftModifier) else 0.05
        key = event.key()
        if key == Qt.Key.Key_Left:
            self.set_ratio(self._ratio - step)
            event.accept()
        elif key == Qt.Key.Key_Right:
            self.set_ratio(self._ratio + step)
            event.accept()
        elif key == Qt.Key.Key_Home:
            self.set_ratio(0.0)
            event.accept()
        elif key == Qt.Key.Key_End:
            self.set_ratio(1.0)
            event.accept()
        elif key == Qt.Key.Key_Space:
            self.set_ratio(0.5)
            event.accept()
        else:
            super().keyPressEvent(event)

    def paintEvent(self, _event) -> None:  # noqa: N802
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)

        outer = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        clip = QPainterPath()
        clip.addRoundedRect(outer, 4.0, 4.0)
        painter.setClipPath(clip)
        painter.fillRect(outer, QColor("#111111"))

        if self._before_pm.isNull() or self._after_pm.isNull() or self._pair is None:
            painter.setClipping(False)
            painter.setPen(QPen(QColor("#2b2b2b"), 1.0))
            painter.drawRoundedRect(outer, 4.0, 4.0)
            return

        img_rect = self._image_rect()
        split_x = img_rect.left() + img_rect.width() * self._ratio

        # Full After image on right/base
        painter.drawPixmap(img_rect, self._after_pm, QRectF(self._after_pm.rect()))

        # Clipped Before image on left [img_rect.left(), split_x]
        painter.save()
        left_clip = QRectF(img_rect.left(), img_rect.top(), max(0.0, split_x - img_rect.left()), img_rect.height())
        painter.setClipRect(left_clip, Qt.ClipOperation.IntersectClip)
        painter.drawPixmap(img_rect, self._before_pm, QRectF(self._before_pm.rect()))
        painter.restore()

        # Crisp Before / After corner pills (auto-hide if divider crosses over them)
        pill_font = QFont(self.font())
        pill_font.setPointSizeF(8.0)
        pill_font.setWeight(QFont.Weight.DemiBold)
        fm = QFontMetrics(pill_font)
        pad_x = 9.0
        pill_h = 22.0
        pill_y = img_rect.top() + 8.0

        before_txt = self._pair.before_label
        bw = float(fm.horizontalAdvance(before_txt)) + pad_x * 2.0
        before_pill = QRectF(img_rect.left() + 8.0, pill_y, bw, pill_h)
        if split_x > before_pill.right() + 6.0:
            painter.setPen(QPen(QColor(255, 255, 255, 65), 1.0))
            painter.setBrush(QColor(16, 16, 16, 205))
            painter.drawRoundedRect(before_pill, 4.0, 4.0)
            painter.setFont(pill_font)
            painter.setPen(QColor("#eaeaea"))
            painter.drawText(before_pill, Qt.AlignmentFlag.AlignCenter, before_txt)

        after_txt = self._pair.after_label
        aw = float(fm.horizontalAdvance(after_txt)) + pad_x * 2.0 + 10.0
        after_pill = QRectF(img_rect.right() - aw - 8.0, pill_y, aw, pill_h)
        if split_x < after_pill.left() - 6.0:
            painter.setPen(QPen(QColor(143, 194, 157, 130), 1.0))
            painter.setBrush(QColor(16, 22, 18, 215))
            painter.drawRoundedRect(after_pill, 4.0, 4.0)
            # Subtle green indicator dot for After
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#8fc29d"))
            painter.drawEllipse(QRectF(after_pill.left() + 7.0, after_pill.center().y() - 3.0, 6.0, 6.0))
            painter.setFont(pill_font)
            painter.setPen(QColor("#eef7f0"))
            txt_rect = QRectF(after_pill.left() + 14.0, after_pill.top(), after_pill.width() - 18.0, after_pill.height())
            painter.drawText(txt_rect, Qt.AlignmentFlag.AlignCenter, after_txt)

        # Divider shadow + crisp vertical rule
        active_col = QColor("#8fc29d") if (self._dragging or self.hasFocus()) else QColor("#f2f2f2")
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(0, 0, 0, 140))
        painter.drawRect(QRectF(split_x - 2.0, img_rect.top(), 4.0, img_rect.height()))
        painter.setBrush(active_col)
        painter.drawRect(QRectF(split_x - 1.0, img_rect.top(), 2.0, img_rect.height()))

        # Circular centered < > grab handle
        cy = img_rect.center().y()
        hr = 15.0
        handle = QRectF(split_x - hr, cy - hr, hr * 2.0, hr * 2.0)
        painter.setPen(QPen(QColor(0, 0, 0, 150), 2.5))
        painter.setBrush(QColor(22, 22, 22, 232))
        painter.drawEllipse(handle)
        painter.setPen(QPen(active_col, 1.6))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawEllipse(handle)

        # Left & right chevrons inside handle
        chev_pen = QPen(active_col, 1.8, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
        painter.setPen(chev_pen)
        left_ch = QPainterPath()
        left_ch.moveTo(split_x - 4.0, cy - 4.5)
        left_ch.lineTo(split_x - 8.5, cy)
        left_ch.lineTo(split_x - 4.0, cy + 4.5)
        painter.drawPath(left_ch)
        right_ch = QPainterPath()
        right_ch.moveTo(split_x + 4.0, cy - 4.5)
        right_ch.lineTo(split_x + 8.5, cy)
        right_ch.lineTo(split_x + 4.0, cy + 4.5)
        painter.drawPath(right_ch)

        painter.setClipping(False)
        border_col = QColor("#8fc29d") if self.hasFocus() else (QColor("#4a4a4a") if self._hovered else QColor("#2b2b2b"))
        painter.setPen(QPen(border_col, 1.0))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(outer, 4.0, 4.0)


class _ThumbnailButton(QWidget):
    """Compact 96x54 gallery thumbnail tile with active border and hover state."""

    clicked = Signal(int)
    doubleClicked = Signal(int)

    def __init__(self, index: int, img: GalleryImage, cache: _PixmapCache, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.index = index
        self.image = img
        self._pixmap = cache.get(img.path)
        self._active = False
        self._hovered = False
        self.setFixedSize(72, 42)
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setToolTip(img.caption or img.rel_path)

    def set_active(self, active: bool) -> None:
        if self._active != active:
            self._active = active
            self.update()

    def enterEvent(self, event) -> None:  # noqa: N802
        self._hovered = True
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:  # noqa: N802
        self._hovered = False
        self.update()
        super().leaveEvent(event)

    def mousePressEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if event.button() == Qt.MouseButton.LeftButton:
            self.clicked.emit(self.index)
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseDoubleClickEvent(self, event: QMouseEvent) -> None:  # noqa: N802
        if event.button() == Qt.MouseButton.LeftButton:
            self.doubleClicked.emit(self.index)
            event.accept()
            return
        super().mouseDoubleClickEvent(event)

    def paintEvent(self, _event) -> None:  # noqa: N802
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)

        rect = QRectF(1.0, 1.0, self.width() - 2.0, self.height() - 2.0)
        clip = QPainterPath()
        clip.addRoundedRect(rect, 3.5, 3.5)
        painter.setClipPath(clip)
        painter.fillRect(rect, QColor("#111111"))

        if not self._pixmap.isNull():
            scale = max(rect.width() / float(self._pixmap.width()), rect.height() / float(self._pixmap.height()))
            dw = self._pixmap.width() * scale
            dh = self._pixmap.height() * scale
            dx = rect.left() + (rect.width() - dw) / 2.0
            dy = rect.top() + (rect.height() - dh) / 2.0
            painter.drawPixmap(QRectF(dx, dy, dw, dh), self._pixmap, QRectF(self._pixmap.rect()))

        painter.setClipping(False)
        if self._active:
            painter.setPen(QPen(QColor("#8fc29d"), 2.0))
        elif self._hovered:
            painter.setPen(QPen(QColor("#787878"), 1.25))
        else:
            painter.setPen(QPen(QColor("#303030"), 1.0))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(rect, 3.5, 3.5)


class MediaLightboxDialog(QDialog):
    """Full-size dark modal viewer for gallery images (Prev/Next/Esc) and interactive comparisons."""

    def __init__(
        self,
        title: str,
        items: list[GalleryImage],
        comparisons: list[ComparisonPair],
        cache: _PixmapCache,
        *,
        start_mode: str = "gallery",
        start_index: int = 0,
        start_comparison: int = 0,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("lightboxDialog")
        self.setWindowTitle(f"{title} — Media Viewer")
        self.setModal(True)
        self.resize(1040, 680)
        self.setMinimumSize(680, 460)
        self.setStyleSheet(STYLE)

        self._title = title
        self._items = list(items)
        self._comparisons = list(comparisons)
        self._cache = cache
        self._mode = "compare" if (start_mode == "compare" and self._comparisons) else "gallery"
        self._index = max(0, min(start_index, len(self._items) - 1)) if self._items else 0
        self._cmp_index = max(0, min(start_comparison, len(self._comparisons) - 1)) if self._comparisons else 0

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        bar = QFrame(objectName="lightboxBar")
        bl = QHBoxLayout(bar)
        bl.setContentsMargins(14, 8, 14, 8)
        bl.setSpacing(8)
        self.title_lbl = _ElidedLabel(title, objectName="modTitle")
        bl.addWidget(self.title_lbl, 1)

        self.counter_lbl = QLabel("", objectName="headerMeta")
        bl.addWidget(self.counter_lbl)

        self.gallery_mode_btn = QPushButton("Images", objectName="mediaTabBtn")
        self.gallery_mode_btn.clicked.connect(lambda: self.set_mode("gallery"))
        self.compare_mode_btn = QPushButton("Compare", objectName="mediaTabBtn")
        self.compare_mode_btn.setProperty("compareAccent", True)
        self.compare_mode_btn.clicked.connect(lambda: self.set_mode("compare"))
        if self._items and self._comparisons:
            bl.addWidget(self.gallery_mode_btn)
            bl.addWidget(self.compare_mode_btn)

        close_btn = QPushButton("Close", objectName="compactBtn")
        close_btn.setFixedHeight(26)
        close_btn.clicked.connect(self.accept)
        bl.addWidget(close_btn)
        root.addWidget(bar)

        stage_wrap = QWidget(objectName="transparent")
        swl = QVBoxLayout(stage_wrap)
        swl.setContentsMargins(14, 12, 14, 12)
        swl.setSpacing(0)
        self.stack = QStackedWidget()
        self.image_view = _HeroPreviewWidget(cache, fill_available=True)
        self.slider_view = _ComparisonSliderWidget(cache, fill_available=True)
        self.stack.addWidget(self.image_view)
        self.stack.addWidget(self.slider_view)
        swl.addWidget(self.stack, 1)
        root.addWidget(stage_wrap, 1)

        footer = QFrame(objectName="lightboxFooter")
        fl = QHBoxLayout(footer)
        fl.setContentsMargins(14, 8, 14, 8)
        fl.setSpacing(10)
        self.prev_btn = QPushButton("← Prev", objectName="compactBtn")
        self.prev_btn.setFixedHeight(28)
        self.prev_btn.clicked.connect(self.prev_item)
        fl.addWidget(self.prev_btn)

        self.caption_lbl = _ElidedLabel("", objectName="mediaCaption")
        self.caption_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
        fl.addWidget(self.caption_lbl, 1)

        self.next_btn = QPushButton("Next →", objectName="compactBtn")
        self.next_btn.setFixedHeight(28)
        self.next_btn.clicked.connect(self.next_item)
        fl.addWidget(self.next_btn)
        root.addWidget(footer)

        self._sync_view()

    def _repolish(self, w: QWidget) -> None:
        w.style().unpolish(w)
        w.style().polish(w)
        w.update()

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

    def _sync_view(self) -> None:
        self.gallery_mode_btn.setProperty("active", self._mode == "gallery")
        self.compare_mode_btn.setProperty("active", self._mode == "compare")
        self._repolish(self.gallery_mode_btn)
        self._repolish(self.compare_mode_btn)

        if self._mode == "compare" and self._comparisons:
            pair = self._comparisons[self._cmp_index]
            self.stack.setCurrentWidget(self.slider_view)
            self.slider_view.set_pair(pair, reset_ratio=False)
            self.counter_lbl.setText(f"Comparison {self._cmp_index + 1} / {len(self._comparisons)}")
            self.caption_lbl.setText(
                f"{pair.title}  ·  Drag divider or use Left / Right keys ({pair.before_label} vs {pair.after_label})"
            )
            multi = len(self._comparisons) > 1
            self.prev_btn.setEnabled(multi)
            self.next_btn.setEnabled(multi)
        elif self._items:
            item = self._items[self._index]
            self.stack.setCurrentWidget(self.image_view)
            self.image_view.set_image(item.path)
            self.counter_lbl.setText(f"{self._index + 1} / {len(self._items)}")
            self.caption_lbl.setText(item.caption or item.rel_path)
            multi = len(self._items) > 1
            self.prev_btn.setEnabled(multi)
            self.next_btn.setEnabled(multi)
        else:
            self.counter_lbl.setText("")
            self.caption_lbl.setText("")
            self.prev_btn.setEnabled(False)
            self.next_btn.setEnabled(False)

    def keyPressEvent(self, event: QKeyEvent) -> None:  # noqa: N802
        if event.key() == Qt.Key.Key_Escape:
            self.accept()
            return
        if self._mode == "gallery":
            if event.key() == Qt.Key.Key_Left:
                self.prev_item()
                return
            if event.key() == Qt.Key.Key_Right:
                self.next_item()
                return
        super().keyPressEvent(event)


class _MediaShowcaseWidget(QFrame):
    """Compact integrated mod showcase: Cover preview, Interactive Comparison Slider, and thumbnail strip."""

    collapsedChanged = Signal(bool)

    def __init__(self, cache: _PixmapCache, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("mediaBox")
        self.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        self.setMinimumWidth(0)
        self._cache = cache
        self._title = ""
        self._media: ModMedia | None = None
        self._gallery_items: list[GalleryImage] = []
        self._comparisons: list[ComparisonPair] = []
        self._thumb_buttons: list[_ThumbnailButton] = []
        self._pair_buttons: list[QPushButton] = []
        self._mode = "gallery"
        self._selected_index = 0
        self._selected_cmp = 0
        self._collapsed = False
        self._scroll_filters: list[_QuietScrollFilter] = []

        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(5)

        # Compact Header Row: Images / Compare tabs + Lightbox + Hide toggle
        top = QHBoxLayout()
        top.setContentsMargins(0, 0, 0, 0)
        top.setSpacing(4)

        self.cover_tab_btn = QPushButton("Images", objectName="mediaTabBtn")
        self.cover_tab_btn.setFixedHeight(22)
        self.cover_tab_btn.clicked.connect(lambda: self.set_mode("gallery"))
        top.addWidget(self.cover_tab_btn)

        self.compare_tab_btn = QPushButton("Compare", objectName="mediaTabBtn")
        self.compare_tab_btn.setProperty("compareAccent", True)
        self.compare_tab_btn.setFixedHeight(22)
        self.compare_tab_btn.clicked.connect(lambda: self.set_mode("compare"))
        top.addWidget(self.compare_tab_btn)

        top.addStretch(1)

        self.lightbox_btn = QPushButton("Lightbox", objectName="compactBtn")
        self.lightbox_btn.setFixedHeight(22)
        self.lightbox_btn.setToolTip("Open current image or comparison in full-size viewer")
        self.lightbox_btn.clicked.connect(self.open_lightbox)
        top.addWidget(self.lightbox_btn)

        self.collapse_btn = QPushButton("Hide", objectName="compactBtn")
        self.collapse_btn.setFixedHeight(22)
        self.collapse_btn.setToolTip("Collapse or expand the media gallery")
        self.collapse_btn.clicked.connect(self.toggle_collapsed)
        top.addWidget(self.collapse_btn)
        lay.addLayout(top)

        self.body_widget = QWidget(objectName="transparent")
        bl = QVBoxLayout(self.body_widget)
        bl.setContentsMargins(0, 0, 0, 0)
        bl.setSpacing(5)

        # Pair Switcher Row (shown only when mode == compare and > 1 comparison pair)
        self.pair_bar = QWidget(objectName="transparent")
        self.pair_bar.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
        self.pair_bar.setMinimumWidth(0)
        self.pair_layout = QHBoxLayout(self.pair_bar)
        self.pair_layout.setContentsMargins(0, 0, 0, 0)
        self.pair_layout.setSpacing(0)
        self.pair_combo = QComboBox()
        self.pair_combo.setFixedHeight(26)
        self.pair_combo.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.pair_combo.setMinimumContentsLength(10)
        self.pair_combo.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.pair_combo.currentIndexChanged.connect(self._on_pair_combo_changed)
        self.pair_layout.addWidget(self.pair_combo, 1)
        self.pair_bar.setVisible(False)
        bl.addWidget(self.pair_bar)

        # Stage Stack: 16:9 Gallery Preview or Interactive Before/After Comparison Slider
        self.stage_stack = QStackedWidget()
        self.stage_stack.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
        self.stage_stack.setMinimumWidth(0)
        self.hero_preview = _HeroPreviewWidget(cache, min_height=140, max_height=182)
        self.hero_preview.clicked.connect(self.open_lightbox)
        self.hero_preview.heightChanged.connect(lambda _h: self._sync_stage_height())
        self.comparison_slider = _ComparisonSliderWidget(cache, min_height=144, max_height=186)
        self.comparison_slider.heightChanged.connect(lambda _h: self._sync_stage_height())
        self.stage_stack.addWidget(self.hero_preview)
        self.stage_stack.addWidget(self.comparison_slider)
        self.stage_stack.setFixedHeight(176)
        bl.addWidget(self.stage_stack)

        # Caption / interaction hint (fixed height so it never expands into empty space)
        self.caption_lbl = _ElidedLabel("", objectName="mediaCaption")
        self.caption_lbl.setMinimumWidth(0)
        self.caption_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.caption_lbl.setFixedHeight(18)
        bl.addWidget(self.caption_lbl)

        # Horizontal Scrollable Thumbnail Strip
        self.thumb_scroll = QScrollArea(objectName="thumbScroll")
        self.thumb_scroll.setFrameShape(QFrame.Shape.NoFrame)
        self.thumb_scroll.setWidgetResizable(True)
        self.thumb_scroll.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.thumb_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAsNeeded)
        self.thumb_scroll.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
        self.thumb_scroll.setMinimumWidth(0)
        self.thumb_scroll.setFixedHeight(50)
        self._scroll_filters.append(_QuietScrollFilter(self.thumb_scroll, self.thumb_scroll.horizontalScrollBar()))

        self.thumb_container = QWidget(objectName="thumbStrip")
        self.thumb_layout = QHBoxLayout(self.thumb_container)
        self.thumb_layout.setContentsMargins(0, 2, 0, 2)
        self.thumb_layout.setSpacing(5)
        self.thumb_layout.addStretch(1)
        self.thumb_scroll.setWidget(self.thumb_container)
        bl.addWidget(self.thumb_scroll)
        bl.addStretch(1)

        lay.addWidget(self.body_widget)
        lay.addStretch(1)

    def _repolish(self, w: QWidget) -> None:
        w.style().unpolish(w)
        w.style().polish(w)
        w.update()

    @property
    def mode(self) -> str:
        return self._mode

    def set_media(self, title: str, media: ModMedia | None) -> bool:
        """Bind a ModMedia payload; returns True if showcase has displayable content."""
        self._title = title
        self._media = media
        self._gallery_items = list(media.gallery_with_cover()) if media is not None else []
        self._comparisons = list(media.comparisons) if media is not None else []
        self._selected_index = 0
        self._selected_cmp = 0

        has_content = bool(self._gallery_items or self._comparisons)
        if not has_content:
            self._clear_thumbs()
            self._clear_pair_buttons()
            return False

        # Rebuild thumbnails
        self._clear_thumbs()
        for idx, img in enumerate(self._gallery_items):
            btn = _ThumbnailButton(idx, img, self._cache, self.thumb_container)
            btn.clicked.connect(self.select_gallery_index)
            btn.doubleClicked.connect(self._on_thumb_double_clicked)
            self.thumb_layout.insertWidget(self.thumb_layout.count() - 1, btn)
            self._thumb_buttons.append(btn)
        self.thumb_scroll.setVisible(len(self._gallery_items) > 1)

        # Rebuild comparison pair selector
        self._clear_pair_buttons()
        self.pair_combo.blockSignals(True)
        try:
            for pair in self._comparisons:
                self.pair_combo.addItem(pair.title)
            if self._comparisons:
                self.pair_combo.setCurrentIndex(0)
        finally:
            self.pair_combo.blockSignals(False)

        # Update tab labels & visibility
        img_cnt = len(self._gallery_items)
        self.cover_tab_btn.setText(f"Images ({img_cnt})" if img_cnt > 1 else "Cover")
        self.cover_tab_btn.setVisible(bool(self._gallery_items))

        cmp_cnt = len(self._comparisons)
        self.compare_tab_btn.setText(f"Compare ({cmp_cnt})" if cmp_cnt > 1 else "Compare")
        self.compare_tab_btn.setVisible(cmp_cnt > 0)

        self._mode = "gallery" if self._gallery_items else "compare"
        self._sync_stage()
        return True

    def _clear_thumbs(self) -> None:
        for btn in self._thumb_buttons:
            btn.hide()
            btn.setParent(None)
            btn.deleteLater()
        self._thumb_buttons.clear()

    def _clear_pair_buttons(self) -> None:
        self.pair_combo.blockSignals(True)
        try:
            self.pair_combo.clear()
        finally:
            self.pair_combo.blockSignals(False)
        self._pair_buttons.clear()

    def _on_pair_combo_changed(self, index: int) -> None:
        if 0 <= index < len(self._comparisons):
            self.select_comparison_index(index)

    def toggle_collapsed(self) -> None:
        self._collapsed = not self._collapsed
        self.body_widget.setVisible(not self._collapsed)
        self.collapse_btn.setText("Show" if self._collapsed else "Hide")
        self.collapsedChanged.emit(self._collapsed)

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

    def _on_thumb_double_clicked(self, index: int) -> None:
        self.select_gallery_index(index)
        self.open_lightbox()

    def select_comparison_index(self, index: int) -> None:
        if 0 <= index < len(self._comparisons):
            self._selected_cmp = index
            self._mode = "compare"
            self._sync_stage()

    def _sync_stage_height(self) -> None:
        cur = self.stage_stack.currentWidget()
        if cur is not None and cur.height() > 0:
            h = cur.height()
            if self.stage_stack.height() != h:
                self.stage_stack.setFixedHeight(h)
                self.stage_stack.updateGeometry()

    def _sync_stage(self) -> None:
        is_cmp = self._mode == "compare" and bool(self._comparisons)
        self.cover_tab_btn.setProperty("active", not is_cmp)
        self.compare_tab_btn.setProperty("active", is_cmp)
        self._repolish(self.cover_tab_btn)
        self._repolish(self.compare_tab_btn)

        self.pair_bar.setVisible(is_cmp and len(self._comparisons) > 1)
        if is_cmp and 0 <= self._selected_cmp < self.pair_combo.count():
            self.pair_combo.blockSignals(True)
            try:
                self.pair_combo.setCurrentIndex(self._selected_cmp)
            finally:
                self.pair_combo.blockSignals(False)

        self.thumb_scroll.setVisible((not is_cmp) and len(self._gallery_items) > 1)
        for idx, btn in enumerate(self._thumb_buttons):
            btn.set_active((not is_cmp) and idx == self._selected_index)

        if is_cmp:
            pair = self._comparisons[self._selected_cmp]
            self.stage_stack.setCurrentWidget(self.comparison_slider)
            self.comparison_slider.set_pair(pair, reset_ratio=True)
            self.caption_lbl.setText(f"{pair.title}  ·  Drag or ← / →")
            self.caption_lbl.setToolTip(
                f"{pair.title} — Drag divider or press Left / Right keys ({pair.before_label} vs {pair.after_label})"
            )
        elif self._gallery_items:
            img = self._gallery_items[self._selected_index]
            self.stage_stack.setCurrentWidget(self.hero_preview)
            self.hero_preview.set_image(img.path)
            cap = img.caption or img.rel_path
            self.caption_lbl.setText(f"{cap}  ({self._selected_index + 1} / {len(self._gallery_items)})")
            self.caption_lbl.setToolTip(cap)
        self._sync_stage_height()

    def create_lightbox(self, *, start_banner: Path | None = None) -> MediaLightboxDialog | None:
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
        return MediaLightboxDialog(
            self._title or "Media Viewer",
            items,
            self._comparisons,
            self._cache,
            start_mode=mode,
            start_index=start_idx,
            start_comparison=self._selected_cmp,
            parent=self.window(),
        )

    def open_lightbox(self) -> None:
        dlg = self.create_lightbox()
        if dlg is not None:
            dlg.exec()


class ConfigEditorDialog(QDialog):
    """Modal dark-themed text editor for mod .toml / .ini / .cfg files with atomic save."""

    def __init__(
        self,
        mod: ModPackage,
        config_files: list[Path],
        game_dir: Path | None,
        profile_dir: Path | None,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("configDialog")
        self.setWindowTitle(f"Edit Config — {mod.name}")
        self.setModal(True)
        self.resize(700, 480)
        self.setMinimumSize(500, 340)
        self.setStyleSheet(STYLE)

        self.mod = mod
        self.config_files = list(config_files)
        self.game_dir = game_dir
        self.profile_dir = profile_dir
        self.saved_paths: list[Path] = []
        self._scroll_filters: list[_QuietScrollFilter] = []

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        hdr = QHBoxLayout()
        hdr.setSpacing(8)
        hdr.addWidget(QLabel("Config file", objectName="formLabel"))
        self.file_combo = _ChevronComboBox()
        self.file_combo.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        for cfg in self.config_files:
            label = _short_config_label(cfg, mod, game_dir, profile_dir)
            self.file_combo.addItem(label, str(cfg))
            self.file_combo.setItemData(self.file_combo.count() - 1, str(cfg), Qt.ItemDataRole.ToolTipRole)
        hdr.addWidget(self.file_combo, 1)
        root.addLayout(hdr)

        self.path_lbl = _ElidedLabel("", objectName="muted")
        self.path_lbl.setFont(_fixed_font(self.font(), 8.2))
        root.addWidget(self.path_lbl)

        self.editor = QPlainTextEdit()
        self.editor.setFont(_fixed_font(self.font(), 9.2))
        self.editor.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self._scroll_filters.append(_QuietScrollFilter(self.editor, self.editor.verticalScrollBar()))
        root.addWidget(self.editor, 1)

        self.status_lbl = QLabel("Edit carefully and click Save for atomic write.", objectName="dialogStatus")
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        self.open_folder_btn = QPushButton("Open Folder")
        self.open_folder_btn.setFixedHeight(30)
        self.open_folder_btn.clicked.connect(self.open_current_folder)
        btn_row.addWidget(self.open_folder_btn)
        btn_row.addStretch()

        self.save_btn = QPushButton("Save", objectName="launch")
        self.save_btn.setFixedHeight(30)
        self.save_btn.clicked.connect(self.save_current)
        btn_row.addWidget(self.save_btn)

        self.close_btn = QPushButton("Close")
        self.close_btn.setFixedHeight(30)
        self.close_btn.clicked.connect(self.accept)
        btn_row.addWidget(self.close_btn)
        root.addLayout(btn_row)

        self.file_combo.currentIndexChanged.connect(self.load_index)
        if self.config_files:
            self.load_index(0)

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        if self.status_lbl.property("severity") != severity:
            self.status_lbl.setProperty("severity", severity)
            self.status_lbl.style().unpolish(self.status_lbl)
            self.status_lbl.style().polish(self.status_lbl)
            self.status_lbl.update()

    def current_path(self) -> Path | None:
        idx = self.file_combo.currentIndex()
        if 0 <= idx < len(self.config_files):
            return self.config_files[idx]
        return None

    def load_index(self, idx: int) -> None:
        if not (0 <= idx < len(self.config_files)):
            self.editor.setPlainText("")
            self.path_lbl.setText("")
            self.save_btn.setEnabled(False)
            self.open_folder_btn.setEnabled(False)
            return
        path = self.config_files[idx]
        self.path_lbl.setText(str(path))
        self.open_folder_btn.setEnabled(path.parent.is_dir())
        try:
            text = read_config_text(path)
            self.editor.setPlainText(text)
            self.save_btn.setEnabled(True)
            self._set_dialog_status(f"Loaded {path.name} ({len(text.encode('utf-8'))} bytes).", "info")
        except Exception as err:
            self.editor.setPlainText("")
            self.save_btn.setEnabled(False)
            self._set_dialog_status(f"Failed to read {path.name}: {err}", "error")

    def save_current(self) -> bool:
        path = self.current_path()
        if path is None:
            return False
        text = self.editor.toPlainText()
        syntax_err = _validate_config_syntax(path, text)
        if syntax_err is not None:
            self._set_dialog_status(f"{syntax_err} — fix syntax before saving.", "error")
            return False
        try:
            write_config_text(path, text)
            if path not in self.saved_paths:
                self.saved_paths.append(path)
            self._set_dialog_status(f"Saved {path.name} atomically.", "ok")
            return True
        except Exception as err:
            self._set_dialog_status(f"Save failed: {err}", "error")
            return False

    def open_current_folder(self) -> None:
        path = self.current_path()
        if path is not None and path.parent.is_dir():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(path.parent.resolve())))


class MapEditBackupsDialog(QDialog):
    def __init__(self, profile_dir: Path, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("configDialog")
        self.setWindowTitle("Map Edit Backups")
        self.resize(540, 340)
        self.profile_dir = profile_dir

        layout = QVBoxLayout(self)
        self.list_widget = QListWidget()
        self.list_widget.setAccessibleName("Map edit backups")
        layout.addWidget(self.list_widget, 1)

        self.status_lbl = QLabel("Checking map edit backups…", objectName="dialogStatus")
        self.status_lbl.setTextFormat(Qt.TextFormat.PlainText)
        self.status_lbl.setWordWrap(True)
        layout.addWidget(self.status_lbl)

        buttons = QHBoxLayout()
        buttons.addStretch(1)
        self.open_folder_btn = QPushButton("Open Folder")
        self.open_folder_btn.setEnabled(False)
        self.open_folder_btn.clicked.connect(self.open_selected_folder)
        buttons.addWidget(self.open_folder_btn)
        close = QPushButton("Close")
        close.clicked.connect(self.reject)
        buttons.addWidget(close)
        layout.addLayout(buttons)

        self.list_widget.currentItemChanged.connect(self._update_open_button)
        replies: queue.SimpleQueue[tuple[list[saves.MapEditBackupRecord], str | None]] = queue.SimpleQueue()
        self._replies = replies
        self._poll = QTimer(self)
        self._poll.timeout.connect(self._read_scan_result)
        self.finished.connect(self._poll.stop)

        def scan() -> None:
            try:
                replies.put((saves.list_map_edit_backups(profile_dir), None))
            except Exception as error:
                replies.put(([], f"Could not check map edit backups. {error}"))

        threading.Thread(target=scan, name="dt-map-edit-backups-qt", daemon=True).start()
        self._poll.start(30)

    def _read_scan_result(self) -> None:
        try:
            records, error = self._replies.get_nowait()
        except queue.Empty:
            return
        self._poll.stop()
        self.status_lbl.setText(error or ("" if records else "No map edit backups for this profile."))
        for record in records:
            name = record.site_name or record.backup_id
            files = f"{record.file_count} file{'s' if record.file_count != 1 else ''}"
            item = QListWidgetItem(f"{record.status.capitalize()} · {files} · {name}")
            item.setData(Qt.ItemDataRole.UserRole, record.backup_id)
            item.setToolTip(record.backup_id)
            self.list_widget.addItem(item)
        if records:
            self.list_widget.setCurrentRow(0)

    def _update_open_button(self) -> None:
        self.open_folder_btn.setEnabled(self.list_widget.currentItem() is not None)

    def open_selected_folder(self) -> None:
        item = self.list_widget.currentItem()
        if item is None:
            return
        try:
            target = saves.map_edit_backup_folder(self.profile_dir, item.data(Qt.ItemDataRole.UserRole))
        except (OSError, ValueError) as error:
            self.status_lbl.setText(f"Could not open this backup folder. {error}")
            return
        if QDesktopServices.openUrl(QUrl.fromLocalFile(str(target))):
            self.status_lbl.clear()
        else:
            self.status_lbl.setText("Could not open this backup folder.")


class SavesBackupsDialog(QDialog):
    """Dark-themed Dirt Town save-safety, automatic backup, and refused-save recovery dialog."""

    _KIND_LABELS = saves.BACKUP_KIND_LABELS

    def __init__(
        self,
        game_dir: Path | None,
        profile_dir: Path,
        *,
        focus_game_backups: bool = False,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("configDialog")
        self.setWindowTitle("Dirt Town Saves & Backups")
        self.setModal(True)
        self.resize(680, 480)
        self.setMinimumSize(540, 380)
        self.setStyleSheet(STYLE)

        self.game_dir = game_dir
        self.profile_dir = profile_dir.expanduser().resolve()
        self.actions_taken: list[str] = []
        self._map_edit_profile_dir = profile_dir
        self._mode = "game" if focus_game_backups else "loader"
        self._loader_records: list = []
        self._game_records: list = []
        self._refused_names: set[str] = set()

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        self.path_lbl = _ElidedLabel(f"Profile: {self.profile_dir}", objectName="muted")
        self.path_lbl.setFont(_fixed_font(self.font(), 8.2))
        root.addWidget(self.path_lbl)

        self.summary_lbl = QLabel("", objectName="summaryText")
        self.summary_lbl.setWordWrap(True)
        root.addWidget(self.summary_lbl)

        self.refused_lbl = QLabel("", objectName="modConflictText")
        self.refused_lbl.setWordWrap(True)
        self.refused_lbl.setVisible(False)
        root.addWidget(self.refused_lbl)

        tab_row = QHBoxLayout()
        tab_row.setSpacing(6)
        self.loader_tab_btn = QPushButton("Loader Backups", objectName="mediaTabBtn")
        self.loader_tab_btn.setFixedHeight(26)
        self.loader_tab_btn.clicked.connect(lambda: self.set_mode("loader"))
        tab_row.addWidget(self.loader_tab_btn)

        self.game_tab_btn = QPushButton("Dirt Town backup/", objectName="mediaTabBtn")
        self.game_tab_btn.setFixedHeight(26)
        self.game_tab_btn.clicked.connect(lambda: self.set_mode("game"))
        tab_row.addWidget(self.game_tab_btn)

        self.map_edit_backups_btn = QPushButton("Map Edit Backups…", objectName="mediaTabBtn")
        self.map_edit_backups_btn.setFixedHeight(26)
        self.map_edit_backups_btn.clicked.connect(self.open_map_edit_backups)
        tab_row.addWidget(self.map_edit_backups_btn)

        tab_row.addStretch(1)

        self.backup_now_btn = QPushButton("Back Up Now", objectName="launch")
        self.backup_now_btn.setFixedHeight(26)
        self.backup_now_btn.clicked.connect(self.on_backup_now)
        tab_row.addWidget(self.backup_now_btn)
        root.addLayout(tab_row)

        self.list_widget = QListWidget()
        self.list_widget.setMinimumHeight(200)
        self.list_widget.currentRowChanged.connect(lambda _r: self._sync_restore_enabled())
        root.addWidget(self.list_widget, 1)

        opt_row = QHBoxLayout()
        opt_row.setSpacing(8)
        self.include_vehicle_sidecars_chk = QCheckBox("Also restore vehicle sidecars and recovery copies")
        self.include_vehicle_sidecars_chk.setChecked(False)
        opt_row.addWidget(self.include_vehicle_sidecars_chk, 1)
        root.addLayout(opt_row)

        self.status_lbl = QLabel(
            "Restoring brings back this backup's saves and player settings, including key bindings. Your current files are backed up first. Close Dirt Town before restoring.",
            objectName="dialogStatus",
        )
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        self.open_saves_btn = QPushButton("Open Saves Folder")
        self.open_saves_btn.setFixedHeight(30)
        self.open_saves_btn.clicked.connect(self.open_saves_folder)
        btn_row.addWidget(self.open_saves_btn)

        self.open_backups_btn = QPushButton("Open Backups Folder")
        self.open_backups_btn.setFixedHeight(30)
        self.open_backups_btn.clicked.connect(self.open_backups_folder)
        btn_row.addWidget(self.open_backups_btn)
        btn_row.addStretch(1)

        self.restore_btn = QPushButton("Restore Selected", objectName="secondaryAction")
        self.restore_btn.setFixedHeight(30)
        self.restore_btn.clicked.connect(self.on_restore_selected)
        btn_row.addWidget(self.restore_btn)

        self.close_btn = QPushButton("Close")
        self.close_btn.setFixedHeight(30)
        self.close_btn.clicked.connect(self.accept)
        btn_row.addWidget(self.close_btn)
        root.addLayout(btn_row)

        self.refresh()

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        self.status_lbl.setProperty("severity", severity)
        self.status_lbl.style().unpolish(self.status_lbl)
        self.status_lbl.style().polish(self.status_lbl)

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
        self.summary_lbl.setText(
            f"Active saves: {len(ov.active_saves)}{vf_txt} · "
            f"Loader backups: {len(ov.loader_backups)} · Game backup/: {len(ov.game_backups)}.{compat_txt}"
        )

        if ov.refused_saves:
            lines = [f"• {r.raw_line}" for r in ov.refused_saves[:3]]
            self.refused_lbl.setText(
                "Dirt Town set aside save(s) in backup/ (nothing was deleted):\n" + "\n".join(lines)
            )
            self.refused_lbl.setVisible(True)
        else:
            self.refused_lbl.setVisible(False)

        self.loader_tab_btn.setText(f"Loader Backups ({len(self._loader_records)})")
        self.game_tab_btn.setText(f"Dirt Town backup/ ({len(self._game_records)})")
        self.loader_tab_btn.setProperty("activeTab", self._mode == "loader")
        self.game_tab_btn.setProperty("activeTab", self._mode == "game")
        for btn in (self.loader_tab_btn, self.game_tab_btn):
            btn.style().unpolish(btn)
            btn.style().polish(btn)

        self.include_vehicle_sidecars_chk.setVisible(self._mode == "loader")

        self.list_widget.clear()
        if self._mode == "loader":
            for rec in self._loader_records:
                sidecars = rec.vehicle_sidecar_count
                item = QListWidgetItem(
                    f"{saves.loader_backup_display_label(rec)} ({format_bytes(rec.total_bytes)})"
                )
                settings_txt = f" · Mod settings: {rec.mod_settings_count}" if rec.mod_settings_count else ""
                item.setToolTip(
                    f"Backup ID: {rec.backup_id}\nCreated: {rec.created_at}\n"
                    f"Saves: {rec.save_count} · Player files: {rec.player_file_count}{settings_txt}"
                    f" · Vehicle sidecars: {sidecars}"
                )
                self.list_widget.addItem(item)
            if not self._loader_records:
                placeholder = QListWidgetItem("No loader backups yet — click 'Back Up Now' or apply mods to create one.")
                placeholder.setFlags(Qt.ItemFlag.NoItemFlags)
                self.list_widget.addItem(placeholder)
        else:
            for gb in self._game_records:
                refused_tag = "[SET ASIDE] " if gb.filename in self._refused_names else ""
                site_txt = gb.header.site_id or "?"
                stamp_txt = f" · stamp {gb.header.site_stamp_hex[:8]}" if gb.header.site_stamp_hex else ""
                header_txt = "" if gb.header.is_valid_digsaveg else " · Unreadable save header"
                item = QListWidgetItem(
                    f"{refused_tag}{gb.target_save_name}  ←  {gb.filename}  "
                    f"({gb.timestamp_display} · {site_txt}{stamp_txt} · {format_bytes(gb.size_bytes)}{header_txt})"
                )
                self.list_widget.addItem(item)
            if not self._game_records:
                placeholder = QListWidgetItem("No saves found in Dirt Town's profile backup/ folder.")
                placeholder.setFlags(Qt.ItemFlag.NoItemFlags)
                self.list_widget.addItem(placeholder)

        if self.list_widget.count() > 0 and (self._loader_records if self._mode == "loader" else self._game_records):
            self.list_widget.setCurrentRow(0)
        self._sync_restore_enabled()

    def _sync_restore_enabled(self) -> None:
        row = self.list_widget.currentRow()
        items = self._loader_records if self._mode == "loader" else self._game_records
        can_restore = 0 <= row < len(items) and (
            self._mode == "loader" or self._game_records[row].header.is_valid_digsaveg
        )
        self.restore_btn.setEnabled(can_restore)

    def on_backup_now(self) -> None:
        try:
            rec = create_save_backup(self.profile_dir, reason="manual", kind="manual", pinned=True, dedupe=False)
            if rec is None:
                self._set_dialog_status("No active saves or player progression files found to back up.", "warning")
                return
            self.actions_taken.append(f"Created manual save backup {rec.backup_id} ({rec.save_count} save(s)).")
            self._mode = "loader"
            self.refresh()
            self._set_dialog_status(
                f"Created pinned backup {rec.backup_id} ({rec.save_count} save(s), {format_bytes(rec.total_bytes)}).",
                "ok",
            )
        except Exception as err:
            self._set_dialog_status(f"Backup failed: {err}", "error")

    def on_restore_selected(self) -> None:
        row = self.list_widget.currentRow()
        try:
            if self._mode == "loader":
                if not (0 <= row < len(self._loader_records)):
                    return
                rec = self._loader_records[row]
                res = restore_loader_backup(
                    self.profile_dir,
                    rec.backup_id,
                    restore_player_files=True,
                    restore_vehicle_sidecars=self.include_vehicle_sidecars_chk.isChecked(),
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
                self.actions_taken.append(msg)
                self.refresh()
                self._set_dialog_status(msg, "ok")
            else:
                if not (0 <= row < len(self._game_records)):
                    return
                gb = self._game_records[row]
                res = restore_game_backup(self.profile_dir, gb.filename)
                msg = (
                    f"Restored {gb.filename} -> saves/{res['restored_save']} "
                    "(previous save backed up; timestamp updated for Steam Cloud)."
                )
                self.actions_taken.append(msg)
                self.refresh()
                self._set_dialog_status(msg, "ok")
        except Exception as err:
            self._set_dialog_status(f"Restore failed: {err}", "error")

    def open_map_edit_backups(self) -> None:
        dialog = MapEditBackupsDialog(self._map_edit_profile_dir, self)
        dialog.exec()
        dialog.deleteLater()

    def open_saves_folder(self) -> None:
        target = self.profile_dir / "saves"
        if not target.is_dir():
            target = self.profile_dir
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(target.resolve())))

    def open_backups_folder(self) -> None:
        target = self.profile_dir / SAVE_BACKUP_DIR_NAME
        target.mkdir(parents=True, exist_ok=True)
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(target.resolve())))


class TrustWarningDialog(QDialog):
    """Explicit confirmation modal warning users before adding or running untrusted third-party DLLs."""

    def __init__(
        self,
        entries: list[UntrustedDllEntry],
        context_label: str,
        parent: QWidget | None = None,
        *,
        chainload_override: bool = False,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("configDialog")
        self.setWindowTitle("Import as Chainload DLL" if chainload_override else "Untrusted Third-Party DLL Warning")
        self.setModal(True)
        screen = self.screen() or QApplication.primaryScreen()
        available = screen.availableGeometry() if screen is not None else QRect(0, 0, 800, 600)
        width = min(560, max(1, available.width() - 32))
        height = min(420, max(1, available.height() - 32))
        self.setMinimumSize(min(360, width), min(240, height))
        self.resize(width, height)
        self.setSizeGripEnabled(True)

        self.entries = list(entries)
        self.context_label = context_label
        self.allowed = False

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 14, 16, 14)
        layout.setSpacing(10)

        # Scroll the explanation instead of pushing the decision buttons off screen.
        content = QWidget(objectName="trustContent")
        body = QVBoxLayout(content)
        body.setContentsMargins(0, 0, 4, 0)
        body.setSpacing(10)
        scroll = QScrollArea()
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setWidgetResizable(True)
        scroll.setWidget(content)
        scroll.setMinimumSize(0, 0)
        layout.addWidget(scroll, 1)

        hdr = QBoxLayout(QBoxLayout.Direction.TopToBottom if width < 480 else QBoxLayout.Direction.LeftToRight)
        hdr.setContentsMargins(0, 0, 0, 0)
        hdr.setSpacing(8)
        badge = QLabel("WARNING", objectName="severityTag")
        badge.setProperty("severity", "warn")
        badge.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        hdr.addWidget(badge)
        title_lbl = QLabel(
            "Confirm third-party DLL import" if chainload_override else "Only add or run third-party DLLs from trusted sources",
            objectName="modTitle",
        )
        title_lbl.setWordWrap(True)
        hdr.addWidget(title_lbl, 1)
        body.addLayout(hdr)

        ctx_lbl = _ElidedLabel(f"Action: {context_label}", objectName="muted")
        ctx_lbl.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        body.addWidget(ctx_lbl)

        body_lbl = QLabel(
            (
                "The loader will try this DLL at game startup if you enable it and apply your mods. "
                "Compatibility is unverified. DLLs run with your user permissions, so only continue if you trust it."
                if chainload_override else
                "Native Windows DLLs execute with full access to your computer and files. "
                "Only import, chainload, or run third-party DLLs from trusted sources you have verified yourself."
            ),
            objectName="summaryText",
        )
        body_lbl.setWordWrap(True)
        body_lbl.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        body.addWidget(body_lbl)

        list_hdr = QLabel(f"DETECTED THIRD-PARTY DLL(S) ({len(self.entries)})", objectName="section")
        list_hdr.setWordWrap(True)
        body.addWidget(list_hdr)

        self.details_box = QPlainTextEdit()
        self.details_box.setReadOnly(True)
        self.details_box.setFont(_fixed_font(self.font(), 8.6))
        self.details_box.setMinimumHeight(96)
        self.details_box.setPlainText("\n".join(format_untrusted_dll_lines(self.entries)))
        body.addWidget(self.details_box, 1)

        self.dont_show_checkbox = QCheckBox("Don't show this warning again")
        self.dont_show_checkbox.setChecked(False)
        self.dont_show_checkbox.setToolTip(
            "Suppress future third-party DLL warnings (you can re-enable them anytime under Advanced -> Reset trust warnings)."
        )
        body.addWidget(self.dont_show_checkbox)
        self.dont_show_checkbox.setVisible(not chainload_override)

        btn_row = QBoxLayout(QBoxLayout.Direction.LeftToRight)
        btn_row.setContentsMargins(0, 4, 0, 0)
        btn_row.setSpacing(8)
        btn_row.addStretch(1)

        self.cancel_btn = QPushButton("Cancel")
        self.cancel_btn.setMinimumHeight(30)
        self.cancel_btn.setDefault(True)
        self.cancel_btn.setAutoDefault(True)
        self.cancel_btn.clicked.connect(self.confirm_cancel)
        btn_row.addWidget(self.cancel_btn)

        self.allow_btn = QPushButton(
            "Load this DLL anyway" if chainload_override else "Allow && Continue", objectName="launch",
        )
        self.allow_btn.setMinimumHeight(30)
        self.allow_btn.setAutoDefault(False)
        self.allow_btn.clicked.connect(self.confirm_allow)
        btn_row.addWidget(self.allow_btn)
        if self.cancel_btn.sizeHint().width() + self.allow_btn.sizeHint().width() + 40 > width:
            btn_row.setDirection(QBoxLayout.Direction.TopToBottom)
        layout.addLayout(btn_row)

        self.cancel_btn.setFocus()

    @property
    def summary_text(self) -> str:
        return self.details_box.toPlainText()

    @property
    def dont_show_again(self) -> bool:
        return bool(self.dont_show_checkbox.isChecked())

    def set_dont_show_again(self, value: bool) -> None:
        self.dont_show_checkbox.setChecked(bool(value))

    def confirm_allow(self) -> None:
        self.allowed = True
        self.accept()

    def confirm_cancel(self) -> None:
        self.allowed = False
        self.reject()


class _SearchLineEdit(QLineEdit):
    """Compact sidebar search field that clears on Escape when non-empty."""

    def keyPressEvent(self, event: QKeyEvent) -> None:  # noqa: N802
        if event.key() == Qt.Key.Key_Escape and self.text():
            self.clear()
            event.accept()
            return
        super().keyPressEvent(event)


class Window(QMainWindow):
    _inspectFinished = Signal(int, object, object)

    def __init__(
        self,
        kit_dir: Path,
        data_dir: Path,
        loader_dir: Path,
        initial_paths: list[Path] | None = None,
        *,
        defer_initial_refresh: bool = False,
    ):
        super().__init__()
        app = QApplication.instance()
        if app is not None and not isinstance(app.style(), _LoaderStyle):
            app.setStyle(_LoaderStyle())

        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self._initializing = True
        self._closing = False
        self._update_preview_worker: threading.Thread | None = None
        self._refresh_generation = 0
        self._inspect_in_flight = False
        self._initial_refresh_pending = bool(defer_initial_refresh)
        self._deferred_media_pending = bool(defer_initial_refresh)
        load_persistent_hash_cache(self.data_dir)
        self.prefs = QSettings(str(data_dir / "loader.ini"), QSettings.Format.IniFormat)
        self.mods: list[ModPackage] = []
        self._staged_profile: tuple[str | None, dict] | None = None
        self._profile_exe_sha256: str | None = None
        self._profile_revision_error: str | None = None
        self.provider_inputs: dict[str, QLineEdit] = {}
        self._provider_loaded: dict[str, tuple[str, bool]] = {}
        self._provider_edits: dict[str, str] = {}
        self._provider_save_errors: dict[str, str] = {}
        self.overlay_order: list[str] = load_overlay_order(self.data_dir)
        self._last_status: GameStatus | None = None
        self._preserved_chainload_changes: dict[Path, bool] = {}
        self._selected_mod_configs: list[Path] = []
        self._scroll_filters: list[_QuietScrollFilter] = []
        self.health_action_buttons: dict[str, QPushButton] = {}
        self._overlay_conflict_items: list[dict] = []
        self._pixmap_cache = _PixmapCache()
        self._loader_media: ModMedia | None = load_loader_media(self.loader_dir)
        self._active_banner_path: Path | None = None
        self._active_media_key: tuple[str, int] | None = None
        self._last_selected_mod_id: str | None = None
        self._mp_filter: str = "all"
        self._search_query: str = ""
        self._inspectFinished.connect(
            self._on_async_inspect_finished,
            Qt.ConnectionType.QueuedConnection,
        )

        self.setWindowTitle("Dirt Town Native Mod Loader")
        self.resize(1120, 780)
        self.setMinimumSize(780, 580)
        self.setStyleSheet(STYLE)
        self.setAcceptDrops(True)

        root = QWidget(objectName="root")
        frame = QVBoxLayout(root)
        frame.setContentsMargins(0, 0, 0, 0)
        frame.setSpacing(0)

        # Integrated Header Bar
        header = QFrame(objectName="header")
        header.setFixedHeight(40)
        hl = QHBoxLayout(header)
        hl.setContentsMargins(14, 0, 14, 0)
        hl.setSpacing(10)
        hl.addWidget(QLabel("Dirt Town Native Mod Loader", objectName="title"))
        hl.addStretch()
        self.header_meta_lbl = QLabel(f"Runtime Host ABI v1 · Build {steam.BUILD}", objectName="headerMeta")
        hl.addWidget(self.header_meta_lbl)
        self.scale_combo = _ChevronComboBox(objectName="profileCombo")
        self.scale_combo.setAccessibleName("UI scale")
        self.scale_combo.setToolTip("Change the interface scale on the next loader start")
        self.scale_combo.addItems([f"UI scale {percent}%" for percent in UI_SCALES])
        self.scale_combo.setCurrentIndex(UI_SCALES.index(load_ui_scale(data_dir)))
        self.scale_combo.activated.connect(self._save_ui_scale)
        hl.addWidget(self.scale_combo)
        frame.addWidget(header)

        # Integrated 2-Pane Body Splitter
        splitter = _ThinSplitter(Qt.Orientation.Horizontal)

        self.sidebar = QFrame(objectName="sidebar")
        self.sidebar.setMinimumWidth(280)
        self.sidebar.setMaximumWidth(450)
        sl = QVBoxLayout(self.sidebar)
        sl.setContentsMargins(8, 8, 8, 8)
        sl.setSpacing(6)

        mod_hdr = QHBoxLayout()
        mod_hdr.setContentsMargins(6, 0, 6, 0)
        mod_hdr.addWidget(QLabel("MODS", objectName="section"))
        mod_hdr.addStretch()
        self.mod_count_lbl = QLabel("0 / 0", objectName="countMeta")
        self.mod_count_lbl.setToolTip("Enabled mods out of discovered mods")
        mod_hdr.addWidget(self.mod_count_lbl)
        sl.addLayout(mod_hdr)

        # Compact Named Profile Selector Strip
        profile_bar = QWidget(objectName="profileBar")
        pl = QHBoxLayout(profile_bar)
        pl.setContentsMargins(2, 0, 2, 0)
        pl.setSpacing(2)
        self.profile_combo = _ChevronComboBox(objectName="profileCombo")
        self.profile_combo.setToolTip("Switch between saved mod profiles")
        self.profile_combo.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.profile_combo.setMinimumContentsLength(6)
        self.profile_combo.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.profile_combo.setFixedHeight(26)
        self.profile_combo.currentTextChanged.connect(self.on_profile_selected)
        pl.addWidget(self.profile_combo, 1)

        self.save_profile_btn = QPushButton("Save…", objectName="compactBtn")
        self.save_profile_btn.setFixedHeight(26)
        self.save_profile_btn.setToolTip("Save current enabled mods, overlay order, and chainload list as a named profile")
        self.save_profile_btn.clicked.connect(self.on_save_profile)
        pl.addWidget(self.save_profile_btn)

        self.delete_profile_btn = QPushButton("Delete", objectName="compactBtn")
        self.delete_profile_btn.setFixedHeight(26)
        self.delete_profile_btn.setToolTip("Delete the active saved profile")
        self.delete_profile_btn.clicked.connect(self.on_delete_profile)
        pl.addWidget(self.delete_profile_btn)

        self.share_pack_btn = QPushButton("Share…", objectName="compactBtn")
        self.share_pack_btn.setFixedHeight(26)
        self.share_pack_btn.setStyleSheet("QPushButton#compactBtn::menu-indicator { image: none; width: 0px; }")
        self.share_pack_btn.setToolTip(
            "Export or import co-op modpacks (.dtpack.zip), modlist presets (.dtpreset.json), or share codes"
        )
        self.share_pack_menu = QMenu(self.share_pack_btn)
        style_pack_menu(self.share_pack_menu)
        self.export_pack_action = self.share_pack_menu.addAction("Export Modpack / Preset…", self.on_export_pack)
        self.copy_share_code_action = self.share_pack_menu.addAction("Copy Share Code", self.on_copy_share_code)
        self.share_pack_menu.addSeparator()
        self.import_pack_action = self.share_pack_menu.addAction("Import Pack / Preset File…", self.on_import_pack_file)
        self.paste_share_code_action = self.share_pack_menu.addAction("Paste Share Code…", self.on_paste_share_code)
        self.share_pack_btn.setMenu(self.share_pack_menu)
        pl.addWidget(self.share_pack_btn)
        sl.addWidget(profile_bar)

        # Compact Multiplayer Scope Filter Strip
        mp_filter_bar = QWidget(objectName="mpFilterBar")
        mfl = QHBoxLayout(mp_filter_bar)
        mfl.setContentsMargins(2, 0, 2, 0)
        mfl.setSpacing(4)
        self.mp_filter_combo = _ChevronComboBox(objectName="mpFilterCombo")
        self.mp_filter_combo.setToolTip("Filter the mod list by multiplayer compatibility (does not disable hidden mods)")
        self.mp_filter_combo.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.mp_filter_combo.setFixedHeight(24)
        self.mp_filter_combo.currentIndexChanged.connect(self._on_mp_filter_index_changed)
        mfl.addWidget(self.mp_filter_combo, 1)
        sl.addWidget(mp_filter_bar)

        # Compact Live Search Bar directly above the mod list
        search_bar = QWidget(objectName="transparent")
        sbl = QHBoxLayout(search_bar)
        sbl.setContentsMargins(2, 0, 2, 0)
        sbl.setSpacing(4)
        self.search_edit = _SearchLineEdit(objectName="modSearchEdit")
        self.search_edit.setPlaceholderText("Search mods…")
        self.search_edit.setAccessibleName("Search mods")
        self.search_edit.setToolTip(
            "Filter the mod list by name, ID, author, or summary (does not disable hidden mods)"
        )
        self.search_edit.setFixedHeight(24)
        self.search_edit.setStyleSheet(
            "QLineEdit#modSearchEdit {"
            " background: #141414; border: 1px solid #2c2c2c; border-radius: 4px;"
            " padding: 2px 8px; min-height: 18px; font-size: 11.5px; color: #ececec;"
            " selection-background-color: #2f4237; selection-color: #f4f4f4;"
            "}"
            "QLineEdit#modSearchEdit:hover { border-color: #3d3d3d; }"
            "QLineEdit#modSearchEdit:focus { border: 1px solid #8fc29d; background: #121212; }"
        )
        spal = self.search_edit.palette()
        spal.setColor(QPalette.ColorRole.PlaceholderText, QColor("#9a9a9a"))
        self.search_edit.setPalette(spal)
        self.search_edit.textChanged.connect(self._on_search_changed)
        sbl.addWidget(self.search_edit, 1)

        self.search_clear_btn = QPushButton("×", objectName="compactBtn")
        self.search_clear_btn.setFixedSize(24, 24)
        self.search_clear_btn.setToolTip("Clear search")
        self.search_clear_btn.setAccessibleName("Clear search")
        self.search_clear_btn.setStyleSheet(
            "QPushButton#compactBtn {"
            " background: #1d1d1d; border: 1px solid #2c2c2c; border-radius: 4px;"
            " padding: 0px; min-height: 18px; font-size: 13px; font-weight: 600; color: #9a9a9a;"
            "}"
            "QPushButton#compactBtn:hover { background: #292929; border-color: #3d3d3d; color: #ececec; }"
        )
        self.search_clear_btn.setVisible(False)
        self.search_clear_btn.clicked.connect(self.clear_search)
        sbl.addWidget(self.search_clear_btn)
        sl.addWidget(search_bar)

        self.mod_list = QListWidget()
        self.mod_list.setAccessibleName("Imported mods")
        self.mod_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.mod_list.setVerticalScrollMode(QListWidget.ScrollMode.ScrollPerPixel)
        self.mod_list.setTextElideMode(Qt.TextElideMode.ElideRight)
        self.mod_list.setItemDelegate(_ModItemDelegate(self.mod_list))
        self._scroll_filters.append(_QuietScrollFilter(self.mod_list, self.mod_list.verticalScrollBar()))
        sl.addWidget(self.mod_list, 1)

        self.empty_filter_box = QWidget(objectName="transparent")
        efl = QVBoxLayout(self.empty_filter_box)
        efl.setContentsMargins(6, 10, 6, 10)
        efl.setSpacing(6)
        self.empty_filter_lbl = QLabel("", objectName="muted")
        self.empty_filter_lbl.setWordWrap(True)
        efl.addWidget(self.empty_filter_lbl)
        self.clear_filters_btn = QPushButton("Clear search", objectName="compactBtn")
        self.clear_filters_btn.setFixedHeight(24)
        self.clear_filters_btn.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        self.clear_filters_btn.setStyleSheet(
            "QPushButton#compactBtn {"
            " background: #222222; border: 1px solid #353535; border-radius: 4px;"
            " padding: 2px 9px; min-height: 18px; font-size: 11.5px; color: #dcdcdc;"
            "}"
            "QPushButton#compactBtn:hover { background: #2d2d2d; border-color: #4a4a4a; color: #f2f2f2; }"
        )
        self.clear_filters_btn.clicked.connect(self.clear_sidebar_filters)
        efl.addWidget(self.clear_filters_btn, 0, Qt.AlignmentFlag.AlignLeft)
        efl.addStretch(1)
        self.empty_filter_box.setVisible(False)
        sl.addWidget(self.empty_filter_box, 1)

        # Live Active-Selection Co-op Readiness Strip (quiet borderless line; hover for per-mod breakdown)
        sb_rule = QFrame(objectName="subRule")
        sl.addWidget(sb_rule)

        self.mp_summary_frame = QFrame(objectName="mpSummaryStrip")
        msl = QHBoxLayout(self.mp_summary_frame)
        msl.setContentsMargins(4, 2, 4, 2)
        msl.setSpacing(6)
        self.mp_summary_lbl = QLabel("", objectName="mpSummaryText")
        self.mp_summary_lbl.setWordWrap(True)
        msl.addWidget(self.mp_summary_lbl, 1)
        self.mp_summary_frame.setVisible(False)
        sl.addWidget(self.mp_summary_frame)

        self.import_btn = QPushButton("Import Mod / Pack…")
        self.import_btn.setMinimumHeight(30)
        self.import_btn.setToolTip(
            "Import a mod archive, loose DLL, modpack (.dtpack.zip), or preset (.dtpreset.json). "
            "You can also drop files or extracted mod folders onto this window."
        )
        self.import_btn.clicked.connect(self.on_import)
        self.import_folder_btn = QPushButton("Import Folder…")
        self.import_folder_btn.setMinimumHeight(30)
        self.import_folder_btn.setToolTip("Select an extracted mod folder to import.")
        self.import_folder_btn.clicked.connect(self.on_import_folder)
        import_row = QHBoxLayout()
        import_row.addWidget(self.import_btn, 1)
        import_row.addWidget(self.import_folder_btn, 1)
        sl.addLayout(import_row)

        self.library_btn = QPushButton("Library…", objectName="compactBtn")
        library_menu = QMenu(self.library_btn)
        self.remove_library_action = library_menu.addAction("Remove from Library…", self.on_remove_from_library)
        self.remove_library_action.setEnabled(False)
        library_menu.addAction("Archived Mods…", self.on_archived_mods)
        library_menu.addAction("Mod Inbox…", self.on_mod_inbox)
        library_menu.addAction("Copy Archives from Kit…", self.on_copy_kit_archives)
        self.library_btn.setMenu(library_menu)
        self.update_btn = QPushButton("Update…", objectName="compactBtn")
        self.update_btn.setToolTip("Preview updates from a ZIP or folder.")
        self.update_btn.clicked.connect(self.on_update_preview)
        library_row = QHBoxLayout()
        library_row.addWidget(self.library_btn, 1)
        library_row.addWidget(self.update_btn, 1)
        sl.addLayout(library_row)
        splitter.addWidget(self.sidebar)

        # Right Pane: Clean 2-Zone Vertical Split (Top = Mod Inspector, Bottom = Always-Visible Steam Setup & Log)
        self.right_splitter = _ThinSplitter(Qt.Orientation.Vertical)
        self.right_splitter.setMinimumWidth(440)

        # Top Zone: Mod Details & Media (independently scrollable, balanced 2-column hero on wide screens)
        self.details_scroll = QScrollArea(objectName="detailsScroll")
        self.details_scroll.setFrameShape(QFrame.Shape.NoFrame)
        self.details_scroll.setWidgetResizable(True)
        self.details_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self._scroll_filters.append(_QuietScrollFilter(self.details_scroll, self.details_scroll.verticalScrollBar()))

        pane = QFrame(objectName="details")
        details_root = QVBoxLayout(pane)
        details_root.setContentsMargins(16, 12, 16, 10)
        details_root.setSpacing(8)

        # Responsive 2-Column Hero: Left = Banner + Title + MP + Summary, Right = Media Showcase.
        # Keep vertical Preferred (not Minimum) on wrapped containers/labels so QScrollArea
        # sizes from heightForWidth(viewport_width) instead of narrow-column sizeHint().
        self.hero_container = QWidget(objectName="transparent")
        self.hero_container.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        self.hero_layout = QBoxLayout(QBoxLayout.Direction.LeftToRight, self.hero_container)
        self.hero_layout.setContentsMargins(0, 0, 0, 0)
        self.hero_layout.setSpacing(14)

        self.info_col = QWidget(objectName="transparent")
        self.info_col.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        info_lay = QVBoxLayout(self.info_col)
        info_lay.setContentsMargins(0, 0, 0, 0)
        info_lay.setSpacing(6)

        # Compact Aspect-True Banner Header (hidden automatically when a mod provides no banner)
        self.banner_widget = _BannerHeaderWidget(self._pixmap_cache)
        self.banner_widget.setVisible(False)
        self.banner_widget.clicked.connect(self._on_banner_clicked)
        info_lay.addWidget(self.banner_widget)

        # Mod Title + Edit Config (only shown when editable configs exist)
        mod_top = QHBoxLayout()
        mod_top.setContentsMargins(0, 0, 0, 0)
        mod_top.setSpacing(6)
        self.mod_title_lbl = _ElidedLabel("Dirt Town Native Mod Loader", objectName="modTitle")
        self.mod_title_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.mod_title_lbl.setFixedHeight(22)
        mod_top.addWidget(self.mod_title_lbl, 1)

        self.edit_config_btn = QPushButton("Edit Config…", objectName="compactBtn")
        self.edit_config_btn.setFixedHeight(22)
        self.edit_config_btn.setVisible(False)
        self.edit_config_btn.setEnabled(False)
        self.edit_config_btn.clicked.connect(self.on_edit_config)
        mod_top.addWidget(self.edit_config_btn)
        info_lay.addLayout(mod_top)

        # Quiet inline metadata row: Kind · Version · State (zero heavy pills)
        meta_row = QHBoxLayout()
        meta_row.setContentsMargins(0, 0, 0, 0)
        meta_row.setSpacing(6)
        self.mod_kind_pill_lbl = QLabel("", objectName="kindPill")
        self.mod_kind_pill_lbl.setVisible(False)
        meta_row.addWidget(self.mod_kind_pill_lbl)
        self._meta_dot_lbl = QLabel("·", objectName="muted")
        self._meta_dot_lbl.setVisible(False)
        meta_row.addWidget(self._meta_dot_lbl)
        self.mod_pill_lbl = QLabel("", objectName="modPill")
        self.mod_pill_lbl.setVisible(False)
        meta_row.addWidget(self.mod_pill_lbl)
        meta_row.addStretch(1)
        info_lay.addLayout(meta_row)

        # Clean borderless Multiplayer Compatibility line (compact badge + crisp plain-English note)
        self.mp_strip = QFrame(objectName="mpStrip")
        self.mp_strip.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        mpl = QHBoxLayout(self.mp_strip)
        mpl.setContentsMargins(0, 2, 0, 2)
        mpl.setSpacing(7)
        self.mp_pill_lbl = QLabel("", objectName="mpPill")
        self.mp_pill_lbl.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        mpl.addWidget(self.mp_pill_lbl, 0, Qt.AlignmentFlag.AlignTop)
        self.mp_note_lbl = QLabel("", objectName="mpNote")
        self.mp_note_lbl.setWordWrap(True)
        self.mp_note_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        mpl.addWidget(self.mp_note_lbl, 1)
        self.mp_strip.setVisible(False)
        info_lay.addWidget(self.mp_strip)

        self.summary = QLabel("Import or drop one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam.")
        self.summary.setObjectName("summaryText")
        self.summary.setWordWrap(True)
        self.summary.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        info_lay.addWidget(self.summary)

        self.mod_meta_lbl = QLabel("", objectName="modMeta")
        self.mod_meta_lbl.setWordWrap(True)
        self.mod_meta_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        self.mod_meta_lbl.setVisible(False)
        info_lay.addWidget(self.mod_meta_lbl)

        self.mod_conflict_lbl = QLabel("", objectName="modConflictText")
        self.mod_conflict_lbl.setWordWrap(True)
        self.mod_conflict_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        self.mod_conflict_lbl.setVisible(False)
        info_lay.addWidget(self.mod_conflict_lbl)

        self.hero_layout.addWidget(self.info_col, 56, Qt.AlignmentFlag.AlignTop)

        self.hero_vrule = QFrame(objectName="vRule")
        self.hero_vrule.setVisible(False)
        self.hero_layout.addWidget(self.hero_vrule)

        # Integrated Media Showcase (Right column on wide windows; stacks cleanly below on narrow viewports)
        self.media_showcase = _MediaShowcaseWidget(self._pixmap_cache)
        self.media_showcase.setVisible(False)
        self.media_showcase.collapsedChanged.connect(lambda _c: self._sync_hero_layout())
        self.hero_layout.addWidget(self.media_showcase, 44, Qt.AlignmentFlag.AlignTop)

        details_root.addWidget(self.hero_container)

        # Contextual Overlay Load Order & Conflict Strip (auto-hidden when unused)
        self.overlay_box = QFrame(objectName="overlayBox")
        ov_layout = QVBoxLayout(self.overlay_box)
        ov_layout.setContentsMargins(9, 6, 9, 6)
        ov_layout.setSpacing(4)

        self.overlay_order_row = QWidget(objectName="overlayActions")
        ool = QHBoxLayout(self.overlay_order_row)
        ool.setContentsMargins(0, 0, 0, 0)
        ool.setSpacing(6)
        self.overlay_order_lbl = QLabel("", objectName="overlayMeta")
        ool.addWidget(self.overlay_order_lbl, 1)
        self.overlay_up_btn = QPushButton("▲ Up", objectName="compactBtn")
        self.overlay_up_btn.setFixedHeight(22)
        self.overlay_up_btn.setToolTip("Move overlay earlier in load order (lower priority)")
        self.overlay_up_btn.clicked.connect(lambda: self.move_selected_overlay(-1))
        ool.addWidget(self.overlay_up_btn)
        self.overlay_down_btn = QPushButton("▼ Down", objectName="compactBtn")
        self.overlay_down_btn.setFixedHeight(22)
        self.overlay_down_btn.setToolTip("Move overlay later in load order (higher priority — wins overrides)")
        self.overlay_down_btn.clicked.connect(lambda: self.move_selected_overlay(1))
        ool.addWidget(self.overlay_down_btn)
        ov_layout.addWidget(self.overlay_order_row)

        self.overlay_conflicts_box = QWidget(objectName="transparent")
        self.overlay_conflicts_layout = QVBoxLayout(self.overlay_conflicts_box)
        self.overlay_conflicts_layout.setContentsMargins(0, 0, 0, 0)
        self.overlay_conflicts_layout.setSpacing(2)
        ov_layout.addWidget(self.overlay_conflicts_box)

        self.overlay_box.setVisible(False)
        details_root.addWidget(self.overlay_box)
        details_root.addStretch(1)

        self.details_scroll.setWidget(pane)
        self.right_splitter.addWidget(self.details_scroll)

        # Bottom Zone: Always-Visible Steam Installation, Provider DLLs & Deployment Log
        install_scroll = QScrollArea(objectName="installScroll")
        install_scroll.setFrameShape(QFrame.Shape.NoFrame)
        install_scroll.setWidgetResizable(True)
        # A clipped form needs a visible scroll affordance even before hover.
        for bar in (install_scroll.verticalScrollBar(), install_scroll.horizontalScrollBar()):
            bar.setProperty("scrollActive", True)

        install_pane = QFrame(objectName="installPane")
        fields = QVBoxLayout(install_pane)
        fields.setContentsMargins(16, 10, 16, 10)
        fields.setSpacing(6)

        install_hdr = QHBoxLayout()
        install_hdr.setContentsMargins(0, 0, 0, 0)
        install_hdr.addWidget(QLabel("STEAM INSTALLATION", objectName="section"))
        install_hdr.addStretch(1)
        self.loadout_btn = QPushButton("Loadout…", objectName="compactBtn")
        self.loadout_btn.setToolTip("Review the last applied loadout.")
        self.loadout_btn.clicked.connect(self.on_review_loadout)
        install_hdr.addWidget(self.loadout_btn)
        self.compatibility_btn = QPushButton("Compatibility", objectName="compactBtn")
        self.compatibility_btn.setToolTip("Check build support and native hook overlap evidence for selected mods.")
        self.compatibility_btn.clicked.connect(self.on_check_compatibility)
        install_hdr.addWidget(self.compatibility_btn)
        self.advanced_toggle_btn = QPushButton("▸ Advanced", objectName="disclosureBtn")
        self.advanced_toggle_btn.setToolTip("Show or hide optional Chainload DLL and Linux Proton launch options")
        self.advanced_toggle_btn.clicked.connect(self._toggle_advanced_section)
        install_hdr.addWidget(self.advanced_toggle_btn)
        fields.addLayout(install_hdr)

        # Contextual Install Health & Migration Banner (auto-hidden when clean)
        self.health_banner = QFrame(objectName="healthBanner")
        self.health_layout = QVBoxLayout(self.health_banner)
        self.health_layout.setContentsMargins(10, 7, 10, 7)
        self.health_layout.setSpacing(5)
        self.health_banner.setVisible(False)
        fields.addWidget(self.health_banner)

        # Aligned Steam Configuration Form (essential rows always visible)
        self.form = QFormLayout()
        self.form.setContentsMargins(0, 0, 0, 0)
        self.form.setHorizontalSpacing(10)
        self.form.setVerticalSpacing(5)
        self.form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        fields.addLayout(self.form)

        games = steam.discover()
        default_game = str(self.prefs.value("game", str(games[0]) if games else ""))
        self.game_edit = QLineEdit(default_game)
        self.game_edit.setPlaceholderText("Steamapps/common/Dirt Town")
        self.game_edit.setToolTip(default_game)
        self.game_edit.setCursorPosition(0)
        game_row = QWidget(objectName="transparent")
        game_row.setFixedHeight(26)
        gl = QHBoxLayout(game_row)
        gl.setContentsMargins(0, 0, 0, 0)
        gl.setSpacing(6)
        gl.addWidget(self.game_edit, 1)
        browse_game = QPushButton("Browse")
        browse_game.setFixedHeight(26)
        browse_game.clicked.connect(self.browse_game)
        gl.addWidget(browse_game)
        self.form.addRow(self._make_form_label("Steam game"), game_row)

        # Optional Profile Folder Row (auto-shown when detected or needed by official/map mods)
        self.profile_edit = QLineEdit(str(self.prefs.value("profile_dir", "")))
        self.profile_edit.setPlaceholderText("Auto-detected Dirt Town profile folder (<AppData>/Dirt Town/<id>)")
        self.profile_row = QWidget(objectName="transparent")
        self.profile_row.setFixedHeight(26)
        prl = QHBoxLayout(self.profile_row)
        prl.setContentsMargins(0, 0, 0, 0)
        prl.setSpacing(6)
        prl.addWidget(self.profile_edit, 1)
        self.browse_profile_btn = QPushButton("Browse")
        self.browse_profile_btn.setFixedHeight(26)
        self.browse_profile_btn.clicked.connect(self.browse_profile)
        prl.addWidget(self.browse_profile_btn)
        self.profile_label = self._make_form_label("Profile folder")
        self.form.addRow(self.profile_label, self.profile_row)
        self._set_profile_row_visible(False)

        # Status Row (always visible right under Steam game)
        status_row = QHBoxLayout()
        status_row.setContentsMargins(0, 0, 0, 0)
        status_row.setSpacing(10)
        status_label = self._make_form_label("Status")
        status_label.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignTop)
        status_row.addWidget(status_label)
        self.game_badge = QLabel("Not checked", objectName="gameBadge")
        self.game_badge.setTextFormat(Qt.TextFormat.PlainText)
        self.game_badge.setWordWrap(True)
        self.game_badge.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        status_row.addWidget(self.game_badge, 1)
        fields.addLayout(status_row)

        self.provider_box = QWidget(objectName="providerBox")
        self.provider_form = QFormLayout(self.provider_box)
        self.provider_form.setContentsMargins(0, 0, 0, 0)
        self.provider_form.setHorizontalSpacing(10)
        self.provider_form.setVerticalSpacing(5)
        self.provider_form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        fields.addWidget(self.provider_box)

        # Collapsible Advanced Options (Chainload & Linux Proton fallback — auto-expands if populated)
        self.advanced_box = QWidget(objectName="transparent")
        adv_form = QFormLayout(self.advanced_box)
        adv_form.setContentsMargins(0, 2, 0, 0)
        adv_form.setHorizontalSpacing(10)
        adv_form.setVerticalSpacing(5)
        adv_form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)

        if sys.platform.startswith("linux"):
            proton_hint = QLineEdit('WINEDLLOVERRIDES="version=n,b" %command%')
            proton_hint.setReadOnly(True)
            proton_hint.setFixedHeight(26)
            proton_hint.setFont(_fixed_font(self.font(), 8.6))
            proton_hint.setCursorPosition(0)
            proton_hint.setToolTip(
                "Configured automatically in Dirt Town's Proton prefix on Apply/Launch. "
                "Only needed in Steam -> Dirt Town -> Properties -> Launch Options as a manual fallback."
            )
            adv_form.addRow(self._make_form_label("Proton option"), proton_hint)

        saved_chainload = str(self.prefs.value("chainload", ""))
        self.chainload_edit = QLineEdit(saved_chainload)
        self.chainload_edit.setPlaceholderText("Optional sibling DLLs beside dirttown.exe (e.g. extra_loader.dll)")
        self.chainload_edit.setToolTip(
            "Optional comma-separated Win64 DLL filenames beside dirttown.exe. "
            "Managed and automatically preserved chainloads appear in the deployment status."
        )
        chain_row = QWidget(objectName="transparent")
        chain_row.setFixedHeight(26)
        cl = QHBoxLayout(chain_row)
        cl.setContentsMargins(0, 0, 0, 0)
        cl.setSpacing(6)
        cl.addWidget(self.chainload_edit, 1)
        add_chain = QPushButton("Add DLL")
        add_chain.setFixedHeight(26)
        add_chain.clicked.connect(self.browse_chainload)
        cl.addWidget(add_chain)
        adv_form.addRow(self._make_form_label("Manual chainload"), chain_row)

        self.load_preserved_chainload_chk = QCheckBox("Load preserved version.dll")
        self.load_preserved_chainload_chk.setToolTip(
            "Apply updates this game's setting. Leave unchecked to keep the original DLL "
            "for Uninstall without loading the backup."
        )
        self.load_preserved_chainload_chk.hide()
        self.load_preserved_chainload_chk.toggled.connect(self._stage_preserved_chainload_choice)
        adv_form.addRow(self.load_preserved_chainload_chk)

        self.chainload_sources_lbl = QLabel("", objectName="muted")
        self.chainload_sources_lbl.setTextFormat(Qt.TextFormat.PlainText)
        self.chainload_sources_lbl.setWordWrap(True)
        self.chainload_sources_lbl.setAccessibleName("Applied chainload sources")
        self.chainload_sources_lbl.hide()
        adv_form.addRow(self.chainload_sources_lbl)

        saved_iso_mods = str(self.prefs.value("chainload_mods_dirs", ""))
        self.chainload_iso_edit = QLineEdit(saved_iso_mods)
        self.chainload_iso_edit.setFixedHeight(26)
        self.chainload_iso_edit.setPlaceholderText(
            "Opt-in IAT mods/ per DLL (e.g. dt_chainload_comp.dll=dt_loader_mods/comp)"
        )
        self.chainload_iso_edit.setToolTip(
            "Optional opt-in per-DLL IAT mods/ virtualization ([chainload_mods_dir] in dt_mods.toml). "
            "Maps comma-separated DLL=relative_dir pairs so multiple mods/-scanning loaders can stay isolated. "
            "Leave empty for untouched black-box chainloading; keep DllMain-sync loaders on default mods/."
        )
        adv_form.addRow(self._make_form_label("Isolated mods/"), self.chainload_iso_edit)

        trust_row = QWidget(objectName="transparent")
        trust_row.setFixedHeight(26)
        trl = QHBoxLayout(trust_row)
        trl.setContentsMargins(0, 0, 0, 0)
        trl.setSpacing(6)
        self.trust_status_lbl = QLabel("", objectName="muted")
        trl.addWidget(self.trust_status_lbl, 1)
        self.reset_trust_btn = QPushButton("Reset trust warnings", objectName="compactBtn")
        self.reset_trust_btn.setFixedHeight(26)
        self.reset_trust_btn.setToolTip(
            "Re-enable third-party DLL trust confirmation prompts and clear acknowledged DLL hashes"
        )
        self.reset_trust_btn.clicked.connect(self.on_reset_trust_warnings)
        trl.addWidget(self.reset_trust_btn)
        adv_form.addRow(self._make_form_label("Trust warnings"), trust_row)
        self._refresh_trust_status()

        save_set_actions = QWidget(objectName="transparent")
        save_set_buttons = QHBoxLayout(save_set_actions)
        save_set_buttons.setContentsMargins(0, 0, 0, 0)
        save_set_buttons.setSpacing(6)
        self.apply_switch_saves_btn = QPushButton("Apply and Switch…", objectName="compactBtn")
        self.apply_switch_saves_btn.setToolTip("Apply the selected mods and switch to their matching save set")
        self.apply_switch_saves_btn.clicked.connect(lambda: self.on_apply(switch_saves=True))
        self.uninstall_switch_saves_btn = QPushButton("Uninstall and Switch…", objectName="compactBtn")
        self.uninstall_switch_saves_btn.setToolTip("Uninstall the mods and switch to the vanilla save set")
        self.uninstall_switch_saves_btn.clicked.connect(lambda: self.on_uninstall(switch_saves=True))
        save_set_buttons.addWidget(self.apply_switch_saves_btn)
        save_set_buttons.addWidget(self.uninstall_switch_saves_btn)
        save_set_buttons.addStretch(1)
        adv_form.addRow(self._make_form_label("Save sets"), save_set_actions)

        storage_actions = QWidget(objectName="transparent")
        storage_buttons = QHBoxLayout(storage_actions)
        storage_buttons.setContentsMargins(0, 0, 0, 0)
        self.storage_locations_btn = QPushButton("Storage Locations…", objectName="compactBtn")
        self.storage_locations_btn.clicked.connect(self.on_storage_locations)
        storage_buttons.addWidget(self.storage_locations_btn)
        storage_buttons.addStretch(1)
        adv_form.addRow(storage_actions)

        fields.addWidget(self.advanced_box)
        self._advanced_expanded = bool(saved_chainload.strip() or saved_iso_mods.strip())
        self._apply_advanced_visibility()

        log_rule = QFrame(objectName="subRule")
        fields.addWidget(log_rule)

        log_hdr = QLabel("DEPLOYMENT LOG", objectName="section")
        fields.addWidget(log_hdr)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setFont(_fixed_font(self.font(), 8.5))
        self.log.setMinimumHeight(64)
        self.log.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.log.setMaximumBlockCount(250)
        self.log.setPlaceholderText("Deployment log appears here. Stock dirttown.exe is never modified on disk.")
        self._scroll_filters.append(_QuietScrollFilter(self.log, self.log.verticalScrollBar()))
        fields.addWidget(self.log, 1)

        install_scroll.setWidget(install_pane)
        self.right_splitter.addWidget(install_scroll)
        available = self.screen().availableGeometry()
        self.right_splitter.setSizes([355, 300] if available.height() < self.height() else [415, 240])

        splitter.addWidget(self.right_splitter)
        splitter.setSizes([335, 785])
        splitter.splitterMoved.connect(lambda *_: self._sync_hero_layout())
        frame.addWidget(splitter, 1)

        # Quiet Footer Action Bar: borderless secondary utilities on left, crisp Apply/Launch on right
        footer = QFrame(objectName="footer")
        actions = QHBoxLayout(footer)
        actions.setContentsMargins(10, 7, 10, 7)
        actions.setSpacing(4)

        self.open_game_btn = QPushButton("Open folder", objectName="quietFooterBtn")
        self.open_game_btn.setFixedHeight(30)
        self.open_game_btn.clicked.connect(self.on_open_game)

        self.open_log_btn = QPushButton("Open runtime log", objectName="quietFooterBtn")
        self.open_log_btn.setFixedHeight(30)
        self.open_log_btn.clicked.connect(self.on_open_log)

        self.saves_btn = QPushButton("Saves & Backups…", objectName="quietFooterBtn")
        self.saves_btn.setFixedHeight(30)
        self.saves_btn.setToolTip(
            "Inspect active Dirt Town saves, create manual backups, or restore set-aside saves safely."
        )
        self.saves_btn.clicked.connect(lambda: self.on_manage_saves(focus_game_backups=False))

        self.diag_btn = QPushButton("Export diagnostics…", objectName="quietFooterBtn")
        self.diag_btn.setFixedHeight(30)
        self.diag_btn.setToolTip(
            "Save a 100% offline, privacy-scrubbed diagnostic ZIP (logs, hardware/driver info, mod status). "
            "No data is ever uploaded."
        )
        self.diag_btn.clicked.connect(self.on_export_diagnostics)

        self.uninstall_btn = QPushButton("Uninstall (Vanilla)", objectName="dangerAction")
        self.uninstall_btn.setFixedHeight(30)
        self.uninstall_btn.clicked.connect(self.on_uninstall)

        self.apply_btn = QPushButton("Apply to Steam", objectName="launch")
        self.apply_btn.setFixedHeight(30)
        self.apply_btn.clicked.connect(self.on_apply)

        self.launch_btn = QPushButton("Launch via Steam", objectName="secondaryAction")
        self.launch_btn.setFixedHeight(30)
        self.launch_btn.clicked.connect(self.on_launch)

        actions.addWidget(self.open_game_btn)
        actions.addWidget(self.open_log_btn)
        actions.addWidget(self.saves_btn)
        actions.addWidget(self.diag_btn)
        actions.addWidget(self.uninstall_btn)
        actions.addStretch()
        actions.addWidget(self.apply_btn)
        actions.addWidget(self.launch_btn)
        frame.addWidget(footer)

        self.status = QLabel("Ready.", objectName="message")
        self.status.setWordWrap(True)
        frame.addWidget(self.status)
        # Platform scaling alone can leave less room than the normal window minimum.
        zoomed = self.scale_combo.currentIndex() > 0
        if (available.width() < self.minimumWidth() or available.height() < self.minimumHeight()
                or (zoomed and (available.width() < 1000 or available.height() < 640))):
            hl.insertWidget(0, self.scale_combo)
            viewport = QScrollArea()
            viewport.setFrameShape(QFrame.Shape.NoFrame)
            viewport.setWidgetResizable(True)
            for bar in (viewport.verticalScrollBar(), viewport.horizontalScrollBar()):
                bar.setProperty("scrollActive", True)
            root.setMinimumSize(1000, 640)
            viewport.setWidget(root)
            self.setMinimumSize(300, 240)
            self.setCentralWidget(viewport)
            self.resize(min(1120, available.width()), min(780, available.height()))
        else:
            self.setCentralWidget(root)
            self.resize(min(self.width(), available.width()), min(self.height(), available.height()))

        self.mod_list.currentRowChanged.connect(self.on_select_mod)
        self.mod_list.itemChanged.connect(self.on_checks_changed)
        self.game_edit.textChanged.connect(self._on_game_dir_changed)
        self.profile_edit.textChanged.connect(self._on_profile_dir_edited)

        self.refresh_profiles()
        self.reload_mods(restore_ingame=True)
        self._initializing = False

        if defer_initial_refresh:
            self.refresh_state(async_inspect=True)
            QTimer.singleShot(0, self._run_deferred_media_panel)
        else:
            self.refresh_state()

        self._initial_paths: list[Path] = [Path(p) for p in initial_paths] if initial_paths else []
        if self._initial_paths:
            QTimer.singleShot(0, self._process_initial_paths)

    def closeEvent(self, event) -> None:  # noqa: N802
        self._closing = True
        self._inspect_in_flight = False
        self._initial_refresh_pending = False
        self._deferred_media_pending = False
        super().closeEvent(event)

    def _save_ui_scale(self, index: int) -> None:
        percent = UI_SCALES[index]
        try:
            save_ui_scale(self.data_dir, percent)
        except OSError as error:
            self.scale_combo.setCurrentIndex(UI_SCALES.index(load_ui_scale(self.data_dir)))
            self._set_status_msg(f"Could not save UI scale. {error}", "error")
            return
        self._set_status_msg(f"Reopen the loader to use {percent}% UI scale.", "ok")

    def _apply_advanced_visibility(self) -> None:
        self.advanced_box.setVisible(self._advanced_expanded)
        self.advanced_toggle_btn.setText("▾ Advanced" if self._advanced_expanded else "▸ Advanced")
        if hasattr(self, "profile_row"):
            needs_profile = any(m.kind in ("official", "map") for m in self.mods)
            self._set_profile_row_visible(needs_profile or self._advanced_expanded)

    def _toggle_advanced_section(self) -> None:
        self._advanced_expanded = not self._advanced_expanded
        self._apply_advanced_visibility()

    def _sync_hero_layout(self) -> None:
        """Keep Banner/Info and Media Showcase side-by-side on wide windows and cleanly stacked when narrow or collapsed."""
        has_media = self.media_showcase.isVisible()
        media_expanded = has_media and not self.media_showcase._collapsed
        avail_w = self.details_scroll.viewport().width() if self.details_scroll.viewport() is not None else 0
        side_by_side = media_expanded and avail_w >= 620
        target_dir = QBoxLayout.Direction.LeftToRight if side_by_side else QBoxLayout.Direction.TopToBottom
        if self.hero_layout.direction() != target_dir:
            self.hero_layout.setDirection(target_dir)
        self.hero_vrule.setVisible(side_by_side)
        if side_by_side:
            self.hero_layout.setStretch(0, 56)
            self.hero_layout.setStretch(2, 44)
            self.media_showcase.setMinimumWidth(280)
            self.media_showcase.setMaximumWidth(350)
        else:
            self.hero_layout.setStretch(0, 0)
            self.hero_layout.setStretch(2, 0)
            self.media_showcase.setMinimumWidth(0)
            self.media_showcase.setMaximumWidth(16777215)
        self.banner_widget._sync_height()
        self.media_showcase._sync_stage_height()
        self.info_col.updateGeometry()
        self.hero_container.updateGeometry()
        w = self.details_scroll.widget()
        if w is not None:
            if w.layout() is not None:
                w.layout().activate()
            w.updateGeometry()

    def showEvent(self, event) -> None:  # noqa: N802
        super().showEvent(event)
        QTimer.singleShot(0, self._sync_hero_layout)

    def resizeEvent(self, event) -> None:  # noqa: N802
        super().resizeEvent(event)
        self._sync_hero_layout()
        QTimer.singleShot(0, self._sync_hero_layout)

    def _make_form_label(self, text: str) -> QLabel:
        lbl = _ElidedLabel(text, objectName="formLabel")
        lbl.setFixedWidth(LABEL_COL_WIDTH)
        lbl.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        return lbl

    def _set_profile_row_visible(self, visible: bool) -> None:
        if hasattr(self.form, "setRowVisible"):
            self.form.setRowVisible(self.profile_row, visible)
        else:  # pragma: no cover - Qt < 6.4 fallback
            self.profile_label.setVisible(visible)
            self.profile_row.setVisible(visible)

    def _repolish(self, widget: QWidget) -> None:
        widget.style().unpolish(widget)
        widget.style().polish(widget)
        widget.update()

    def _set_status_msg(self, text: str, severity: str = "info") -> None:
        norm_sev = "warning" if severity == "warn" else severity
        self.status.setText(text)
        if self.status.property("severity") != norm_sev:
            self.status.setProperty("severity", norm_sev)
            self._repolish(self.status)

    def _set_drop_highlight(self, active: bool) -> None:
        if self.sidebar.property("dropActive") != active:
            self.sidebar.setProperty("dropActive", active)
            self._repolish(self.sidebar)

    @staticmethod
    def _extract_import_urls(event) -> list[Path]:
        mime = event.mimeData()
        if mime is None or not mime.hasUrls():
            return []
        supported_suffixes = core.DIRECT_ARCHIVE_SUFFIXES | {".zip", ".json", ".dll"}
        paths: list[Path] = []
        for url in mime.urls():
            if url.isLocalFile():
                p = Path(url.toLocalFile())
                if p.suffix.lower() in supported_suffixes or p.is_dir():
                    paths.append(p)
        return paths

    @staticmethod
    def _extract_zip_urls(event) -> list[Path]:
        return Window._extract_import_urls(event)

    def dragEnterEvent(self, event: QDragEnterEvent) -> None:  # noqa: N802
        if self._extract_import_urls(event):
            self._set_drop_highlight(True)
            event.acceptProposedAction()
        else:
            event.ignore()

    def dragLeaveEvent(self, event: QDragLeaveEvent) -> None:  # noqa: N802
        self._set_drop_highlight(False)
        super().dragLeaveEvent(event)

    def dropEvent(self, event: QDropEvent) -> None:  # noqa: N802
        self._set_drop_highlight(False)
        paths = self._extract_import_urls(event)
        if not paths:
            event.ignore()
            return
        event.acceptProposedAction()
        self.import_zip_paths(paths, interactive=True)

    def _active_game_dir(self) -> Path | None:
        raw = self.game_edit.text().strip()
        if not raw:
            return None
        cand = Path(raw).expanduser()
        return cand if (cand / "dirttown.exe").is_file() else None

    def _typed_profile_dir(self) -> Path | None:
        raw = self.profile_edit.text().strip()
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

    def _on_profile_dir_edited(self) -> None:
        self.prefs.setValue("profile_dir", self.profile_edit.text().strip())
        self.refresh_state()

    def _selected_mod(self) -> ModPackage | None:
        row = self.mod_list.currentRow()
        if 0 <= row < len(self.mods):
            return self.mods[row]
        return None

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

    def _refresh_config_button(self) -> None:
        mod = self._selected_mod()
        if mod is None:
            self._selected_mod_configs = []
            self.edit_config_btn.setVisible(False)
            self.edit_config_btn.setEnabled(False)
            return
        game_dir = self._active_game_dir()
        profile_dir = self._active_profile_dir()
        configs = discover_mod_config_files(mod, game_dir, profile_dir)
        self._selected_mod_configs = configs
        # Hide when no editable configs exist so non-configurable mods stay visually uncluttered.
        has_cfg = bool(configs)
        self.edit_config_btn.setVisible(has_cfg)
        self.edit_config_btn.setEnabled(has_cfg)
        if has_cfg:
            preview = ", ".join(p.name for p in configs[:4])
            extra = f" (+{len(configs) - 4} more)" if len(configs) > 4 else ""
            self.edit_config_btn.setToolTip(f"Edit mod configuration file(s): {preview}{extra}")
        else:
            self.edit_config_btn.setToolTip("")

    def _clear_layout(self, layout) -> None:
        while layout.count():
            item = layout.takeAt(0)
            w = item.widget()
            if w is not None:
                w.hide()
                w.setParent(None)
                w.deleteLater()
            elif item.layout() is not None:
                self._clear_layout(item.layout())

    def _refresh_overlay_panel(self) -> None:
        mod = self._selected_mod()
        enabled_ids = {m.id for m in self.enabled_mods()}
        order = self._effective_overlay_order()
        conflicts = detect_overlay_conflicts(self.mods, enabled_ids, order or None)
        self._overlay_conflict_items = conflicts

        is_overlay = mod is not None and mod.kind == "overlay"
        self.overlay_order_row.setVisible(is_overlay)
        if is_overlay and mod is not None and mod.id in order:
            idx = order.index(mod.id)
            total = len(order)
            self.overlay_order_lbl.setText(f"Overlay load order #{idx + 1} / {total} (later wins overrides)")
            self.overlay_up_btn.setEnabled(idx > 0)
            self.overlay_down_btn.setEnabled(idx + 1 < total)
        else:
            self.overlay_up_btn.setEnabled(False)
            self.overlay_down_btn.setEnabled(False)

        self._clear_layout(self.overlay_conflicts_layout)
        shown_conflicts = conflicts
        if is_overlay and mod is not None and conflicts:
            # Show conflicts involving the selected overlay first, then any other active overlay conflicts.
            mine = [c for c in conflicts if mod.id in c.get("mods", ())]
            others = [c for c in conflicts if mod.id not in c.get("mods", ())]
            shown_conflicts = mine + others

        if shown_conflicts:
            self.overlay_conflicts_box.setVisible(True)
            for item in shown_conflicts[:4]:
                res = str(item.get("resolution", "key-merged"))
                sev = str(item.get("severity", "info"))
                tag = {
                    "key-merged": "Key-merged",
                    "same-key override": "Same-key override",
                    "file-override": "File override",
                }.get(res, res)
                lbl = QLabel(f"[{tag}] {item['summary']}", objectName="overlayConflict")
                lbl.setWordWrap(True)
                lbl.setProperty("conflictSeverity", sev)
                self.overlay_conflicts_layout.addWidget(lbl)
            if len(shown_conflicts) > 4:
                more = QLabel(f"+{len(shown_conflicts) - 4} more overlay overlap(s)", objectName="muted")
                self.overlay_conflicts_layout.addWidget(more)
        else:
            self.overlay_conflicts_box.setVisible(False)

        self.overlay_box.setVisible(is_overlay or bool(shown_conflicts))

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

    def _foreign_dll_already_imported(self, game_dir: Path, dll_name: str, kind: str) -> bool:
        target = game_dir / dll_name
        if not target.is_file() or target.is_symlink():
            return False
        try:
            sha = cached_sha256_file(target)
        except OSError:
            return False
        return any(
            m.kind == kind and m.deploy_meta.get("dll_sha256") == sha
            for m in self.mods
        )

    def _rebuild_health_banner(self, st: GameStatus | None) -> None:
        self._clear_layout(self.health_layout)
        self.health_action_buttons.clear()
        if st is None or not st.health_issues:
            self.health_banner.setVisible(False)
            return

        severities = {i.severity for i in st.health_issues}
        top_sev = "error" if "error" in severities else ("warn" if "warn" in severities else "info")
        if self.health_banner.property("bannerSeverity") != top_sev:
            self.health_banner.setProperty("bannerSeverity", top_sev)
            self._repolish(self.health_banner)

        primary_codes = {"modified_exe", "unknown_build", "foreign_version_dll", "coexisting_winmm", "refused_saves", "game_build_changed"}
        primary_issues = [i for i in st.health_issues if i.code in primary_codes or i.severity in ("error", "warn")]
        minor_info = [i for i in st.health_issues if i not in primary_issues]

        for issue in primary_issues:
            row_w = QWidget(objectName="transparent")
            rl = QHBoxLayout(row_w)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.setSpacing(8)

            sev_txt = {"error": "ERROR", "warn": "WARN", "info": "INFO"}.get(issue.severity, issue.severity.upper())
            tag = QLabel(sev_txt, objectName="severityTag")
            tag.setProperty("severity", issue.severity)
            tag.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
            rl.addWidget(tag, 0, Qt.AlignmentFlag.AlignTop)

            text_col = QVBoxLayout()
            text_col.setContentsMargins(0, 0, 0, 0)
            text_col.setSpacing(1)
            title_txt, detail_txt = _format_issue_copy(issue, st)
            title_lbl = QLabel(title_txt, objectName="healthTitle")
            title_lbl.setWordWrap(True)
            detail_lbl = QLabel(detail_txt, objectName="healthDetail")
            detail_lbl.setWordWrap(True)
            text_col.addWidget(title_lbl)
            text_col.addWidget(detail_lbl)
            rl.addLayout(text_col, 1)

            if issue.code == "foreign_version_dll":
                imported = self._foreign_dll_already_imported(st.game_dir, HOST_DLL_NAME, "proxy_version")
                btn = QPushButton("Imported ✓" if imported else "Import && Chainload", objectName="bannerAction")
                btn.setFixedHeight(26)
                btn.setEnabled(not imported)
                btn.setToolTip(
                    "Already imported — click Apply to Steam to deploy host & chainload."
                    if imported
                    else "Import this third-party version.dll as a managed chainload proxy mod"
                )
                btn.clicked.connect(lambda: self.import_foreign_dll(HOST_DLL_NAME))
                rl.addWidget(btn, 0, Qt.AlignmentFlag.AlignVCenter)
                self.health_action_buttons[issue.code] = btn
            elif issue.code == "coexisting_winmm":
                imported = self._foreign_dll_already_imported(st.game_dir, WINMM_DLL_NAME, "proxy_winmm")
                btn = QPushButton("Imported ✓" if imported else "Import winmm.dll", objectName="bannerAction")
                btn.setFixedHeight(26)
                btn.setEnabled(not imported)
                btn.setToolTip(
                    "Already imported — toggle it in the mod list and click Apply to Steam."
                    if imported
                    else "Import this coexisting winmm.dll proxy into the loader for clean toggling"
                )
                btn.clicked.connect(lambda: self.import_foreign_dll(WINMM_DLL_NAME))
                rl.addWidget(btn, 0, Qt.AlignmentFlag.AlignVCenter)
                self.health_action_buttons[issue.code] = btn
            elif issue.code == "refused_saves":
                btn = QPushButton("Restore Save…", objectName="bannerAction")
                btn.setFixedHeight(26)
                btn.setToolTip("Open Saves & Backups to inspect and restore saves Dirt Town moved to backup/")
                btn.clicked.connect(lambda: self.on_manage_saves(focus_game_backups=True))
                rl.addWidget(btn, 0, Qt.AlignmentFlag.AlignVCenter)
                self.health_action_buttons[issue.code] = btn
            elif issue.code == "game_build_changed":
                btn = QPushButton("Review Loadout…", objectName="bannerAction")
                btn.setFixedHeight(26)
                btn.clicked.connect(self.on_review_loadout)
                rl.addWidget(btn, 0, Qt.AlignmentFlag.AlignVCenter)
                self.health_action_buttons[issue.code] = btn

            self.health_layout.addWidget(row_w)

        if minor_info:
            summary_txt = " · ".join(i.title for i in minor_info)
            row_w = QWidget(objectName="transparent")
            rl = QHBoxLayout(row_w)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.setSpacing(8)
            tag = QLabel("INFO", objectName="severityTag")
            tag.setProperty("severity", "info")
            tag.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
            rl.addWidget(tag, 0, Qt.AlignmentFlag.AlignTop)
            info_lbl = QLabel(summary_txt, objectName="healthDetail")
            info_lbl.setWordWrap(True)
            info_lbl.setToolTip("\n".join(f"{i.title}: {i.detail}" for i in minor_info))
            rl.addWidget(info_lbl, 1)
            self.health_layout.addWidget(row_w)

        self.health_banner.setVisible(True)

    def _refresh_trust_status(self) -> None:
        try:
            prefs = load_trust_prefs(self.data_dir)
        except Exception:
            prefs = {"suppress_unknown_dll_warning": False, "acknowledged_dll_hashes": []}
        suppressed = bool(prefs.get("suppress_unknown_dll_warning"))
        n_acked = len(prefs.get("acknowledged_dll_hashes") or ())
        if suppressed:
            self.trust_status_lbl.setText("Suppressed (warnings disabled)")
        elif n_acked:
            self.trust_status_lbl.setText(f"Active ({n_acked} DLL hash(es) acknowledged)")
        else:
            self.trust_status_lbl.setText("Active (prompts before untrusted DLLs)")
        self.reset_trust_btn.setEnabled(suppressed or n_acked > 0)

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
    ) -> TrustWarningDialog:
        return TrustWarningDialog(entries, context_label, parent=self, chainload_override=chainload_override)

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
        dlg.exec()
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
            self.prefs.setValue(f"enabled/{pkg.id}", True)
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

    def _on_search_changed(self, text: str) -> None:
        self._search_query = (text or "").strip()
        self.search_clear_btn.setVisible(bool(text))
        if not self._initializing:
            self._apply_sidebar_filters()

    def set_search_query(self, query: str) -> None:
        """Set the sidebar search bar query and filter visible mod rows immediately."""
        self.search_edit.setText(query or "")

    def clear_search(self) -> None:
        """Clear the sidebar search query without affecting enabled mod checkboxes."""
        if self.search_edit.text():
            self.search_edit.clear()

    def clear_sidebar_filters(self) -> None:
        """Clear both the search query and active multiplayer scope filter."""
        if self.search_edit.text():
            self.search_edit.clear()
        if self._mp_filter != "all":
            self.set_mp_filter("all")

    def _refresh_mp_filter_choices(self) -> None:
        choices = build_mp_filter_choices(self.mods)
        prev = self._mp_filter
        self.mp_filter_combo.blockSignals(True)
        self.mp_filter_combo.clear()
        sel_idx = 0
        for idx, (key, label) in enumerate(choices):
            self.mp_filter_combo.addItem(label, key)
            if key == prev:
                sel_idx = idx
        self._mp_filter = str(self.mp_filter_combo.itemData(sel_idx) or "all")
        self.mp_filter_combo.setCurrentIndex(sel_idx)
        self.mp_filter_combo.blockSignals(False)

    def _on_mp_filter_index_changed(self, idx: int) -> None:
        if idx < 0:
            return
        self._mp_filter = str(self.mp_filter_combo.itemData(idx) or "all")
        self._apply_sidebar_filters()

    def set_mp_filter(self, filter_key: str) -> bool:
        """Select a sidebar multiplayer filter by key (e.g. 'all', 'client_only', 'all_players', 'solo_only')."""
        for idx in range(self.mp_filter_combo.count()):
            if str(self.mp_filter_combo.itemData(idx) or "") == filter_key:
                self.mp_filter_combo.setCurrentIndex(idx)
                return True
        return False

    def _apply_mp_filter(self) -> None:
        self._apply_sidebar_filters()

    def _apply_sidebar_filters(self) -> None:
        first_visible: int | None = None
        visible_cnt = 0
        for i, mod in enumerate(self.mods):
            item = self.mod_list.item(i)
            if not item:
                continue
            visible = mod_matches_sidebar_filters(mod, self._mp_filter, self._search_query)
            item.setHidden(not visible)
            if visible:
                visible_cnt += 1
                if first_visible is None:
                    first_visible = i
        if self.mods and visible_cnt == 0:
            mp_lbl = MULTIPLAYER_SHORT_LABELS.get(self._mp_filter, self._mp_filter)
            if self._search_query and self._mp_filter != "all":
                self.empty_filter_lbl.setText(f"No mods match '{self._search_query}' in {mp_lbl}.")
                self.clear_filters_btn.setText("Reset filters")
            elif self._search_query:
                self.empty_filter_lbl.setText(f"No mods match '{self._search_query}'.")
                self.clear_filters_btn.setText("Clear search")
            else:
                self.empty_filter_lbl.setText(f"No {mp_lbl} mods found.")
                self.clear_filters_btn.setText("Show all mods")
            self.mod_list.setVisible(False)
            self.empty_filter_box.setVisible(True)
        else:
            self.empty_filter_box.setVisible(False)
            self.mod_list.setVisible(True)
        cur_row = self.mod_list.currentRow()
        cur_item = self.mod_list.item(cur_row) if 0 <= cur_row < len(self.mods) else None
        if cur_item is not None and cur_item.isHidden() and first_visible is not None:
            self.mod_list.setCurrentRow(first_visible)
        self._update_mod_counts_and_header()

    def _update_mod_counts_and_header(self) -> None:
        total = len(self.mods)
        enabled = self.enabled_mods()
        enabled_cnt = len(enabled)
        visible_cnt = sum(
            1 for i in range(total)
            if (it := self.mod_list.item(i)) is not None and not it.isHidden()
        )
        is_filtered = self._mp_filter != "all" or bool(self._search_query)
        if is_filtered and total > 0:
            self.mod_count_lbl.setText(f"{visible_cnt} shown · {enabled_cnt} / {total} enabled")
        else:
            self.mod_count_lbl.setText(f"{enabled_cnt} / {total} enabled")
        is_empty = enabled_cnt == 0
        if self.mod_count_lbl.property("empty") != is_empty:
            self.mod_count_lbl.setProperty("empty", is_empty)
            self._repolish(self.mod_count_lbl)

        if total > 0:
            mp_sum = summarize_selection_multiplayer(enabled)
            _s_bg, _s_border, s_fg = MP_SUMMARY_COLORS.get(mp_sum["level"], MP_SUMMARY_COLORS["vanilla"])
            self.mp_summary_lbl.setStyleSheet(f"color: {s_fg}; font-size: 11px; font-weight: 500;")
            self.mp_summary_lbl.setText(f"● {mp_sum['headline']}")
            self.mp_summary_frame.setToolTip(mp_sum["tooltip"])
            self.mp_summary_lbl.setToolTip(mp_sum["tooltip"])
            self.mp_summary_frame.setVisible(True)
        else:
            self.mp_summary_frame.setVisible(False)

        row = self.mod_list.currentRow()
        if 0 <= row < total:
            mod = self.mods[row]
            item = self.mod_list.item(row)
            checked = bool(item and item.checkState() == Qt.CheckState.Checked)
            incompatible = bool(item and item.data(ROLE_INCOMPATIBLE)) and not checked
            self.mod_title_lbl.setText(mod.name)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            _bg_hex, _border_hex, fg_hex = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
            self.mod_kind_pill_lbl.setText(kind_lbl)
            self.mod_kind_pill_lbl.setStyleSheet(
                f"background: transparent; border: none; color: {fg_hex}; "
                "font-size: 11px; font-weight: 600; padding: 0px;"
            )
            self.mod_kind_pill_lbl.setVisible(True)
            self._meta_dot_lbl.setVisible(True)
            state_txt = "Enabled" if checked else ("Conflict" if incompatible else "Disabled")
            self.mod_pill_lbl.setText(f"v{mod.version} · {state_txt}")
            self.mod_pill_lbl.setVisible(True)
            if incompatible:
                self.mod_pill_lbl.setStyleSheet("color: #dfba7c; font-size: 11.5px; font-weight: 500;")
            elif checked:
                self.mod_pill_lbl.setStyleSheet("color: #8fc29d; font-size: 11.5px; font-weight: 500;")
            else:
                self.mod_pill_lbl.setStyleSheet("color: #8c8c8c; font-size: 11.5px; font-weight: 500;")
            if self.mod_pill_lbl.property("enabled") != checked:
                self.mod_pill_lbl.setProperty("enabled", checked)
                self._repolish(self.mod_pill_lbl)

            mp = mod.multiplayer
            mp_bg, mp_border, mp_fg = MP_BADGE_COLORS.get(mp.scope, MP_BADGE_COLORS["all_players"])
            self.mp_pill_lbl.setText(mp.short_label)
            self.mp_pill_lbl.setStyleSheet(
                f"background: {mp_bg}; border: 1px solid {mp_border}; color: {mp_fg}; "
                "font-size: 10.5px; font-weight: 600; padding: 1px 6px; border-radius: 3px;"
            )
            src_hint = "Declared in mod manifest" if mp.declared else "Inferred from package type"
            self.mp_pill_lbl.setToolTip(f"Multiplayer: {mp.label}\n({src_hint})")
            self.mp_note_lbl.setText(mp.effective_note)
            self.mp_strip.setVisible(True)
        else:
            self.mod_title_lbl.setText("No mods imported")
            self.mod_kind_pill_lbl.setVisible(False)
            self._meta_dot_lbl.setVisible(False)
            self.mod_pill_lbl.setVisible(False)
            self.mp_strip.setVisible(False)

    def _sync_conflict_states(self) -> None:
        enabled_ids = {m.id for m in self.enabled_mods()}
        self.mod_list.blockSignals(True)
        for i, mod in enumerate(self.mods):
            item = self.mod_list.item(i)
            if not item:
                continue
            conflicts = active_conflicts_for(mod.id, self.mods, enabled_ids)
            is_incompat = bool(conflicts) and (mod.id not in enabled_ids)
            conflict_names = ", ".join(c.name for c in conflicts)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            mp = mod.multiplayer
            item.setData(ROLE_INCOMPATIBLE, is_incompat)
            item.setData(ROLE_CONFLICT_NAMES, conflict_names)
            item.setData(ROLE_MOD_KIND, mod.kind)
            item.setData(ROLE_MP_SCOPE, mp.scope)
            mp_tip = f"Multiplayer: {mp.label}\n{mp.effective_note}"
            if is_incompat:
                item.setToolTip(
                    f"{mod.name} (v{mod.version}) · {kind_lbl}\n"
                    f"{mp_tip}\n"
                    f"Conflicts with active: {conflict_names} (check to switch)"
                )
            else:
                item.setToolTip(f"{mod.name} (v{mod.version}) · {kind_lbl}\n{mp_tip}")
        self.mod_list.blockSignals(False)
        self.mod_list.viewport().update()

    def append_log(self, text: str) -> None:
        self.log.appendPlainText(text)

    def enabled_mods(self) -> list[ModPackage]:
        out: list[ModPackage] = []
        for i, mod in enumerate(self.mods):
            item = self.mod_list.item(i)
            if item and item.checkState() == Qt.CheckState.Checked:
                out.append(mod)
        return out

    def refresh_profiles(self, select_name: str | None = None) -> None:
        profiles = load_profiles(self.data_dir)
        current = select_name if select_name is not None else self.profile_combo.currentText()
        self.profile_combo.blockSignals(True)
        self.profile_combo.clear()
        self.profile_combo.addItem(DEFAULT_PROFILE_LABEL)
        for pname in sorted(profiles):
            self.profile_combo.addItem(pname)
        idx = self.profile_combo.findText(current)
        self.profile_combo.setCurrentIndex(idx if idx >= 0 else 0)
        self.profile_combo.blockSignals(False)
        self.delete_profile_btn.setEnabled(self.profile_combo.currentIndex() > 0)

    def on_profile_selected(self, name: str) -> None:
        is_saved = bool(name and name != DEFAULT_PROFILE_LABEL)
        self.delete_profile_btn.setEnabled(is_saved)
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

        if self.profile_combo.currentText() != name:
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
        self.chainload_edit.setText(chain_text)
        self.prefs.setValue("chainload", chain_text)
        iso_text = format_chainload_mods_dir_csv(rec.get("chainload_mods_dirs"))
        self.chainload_iso_edit.setText(iso_text)
        self.prefs.setValue("chainload_mods_dirs", iso_text)
        if chain_text.strip() or iso_text.strip():
            self._advanced_expanded = True
            self._apply_advanced_visibility()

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
                    self.prefs.setValue(f"enabled/{mod_id}", True)

        self.mod_list.blockSignals(True)
        for i, mod in enumerate(self.mods):
            it = self.mod_list.item(i)
            checked = mod.id in valid_enabled
            if it:
                it.setCheckState(Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked)
            self.prefs.setValue(f"enabled/{mod.id}", checked)
        self.mod_list.blockSignals(False)

        self._sync_conflict_states()
        self.on_select_mod(self.mod_list.currentRow())
        self.rebuild_providers()
        self.append_log(f"Loaded profile '{name}' ({len(valid_enabled)} mod(s) enabled).")
        if self._profile_revision_error is not None:
            self.append_log(self._profile_revision_error)
            self._set_status_msg(self._profile_revision_error, "error")
        elif missing:
            self._set_status_msg(f"Loaded profile '{name}' with missing mods: {', '.join(missing)}.", "warning")
        elif migration:
            self._set_status_msg(migration, "info")
        else:
            self._set_status_msg(f"Loaded profile '{name}' ({len(valid_enabled)} mod(s) enabled).", "ok")
        return True

    def save_current_profile(self, name: str) -> bool:
        clean = (name or "").strip()
        if not clean or clean == DEFAULT_PROFILE_LABEL:
            self._set_status_msg("Choose a valid profile name other than 'Default'.", "warning")
            return False
        raw_chain = self.chainload_edit.text().strip()
        try:
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
        except ValueError as err:
            self._set_status_msg(f"Invalid chainload list: {err}", "error")
            return False
        raw_iso = self.chainload_iso_edit.text().strip()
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
        current = self.profile_combo.currentText()
        default_name = current if current and current != DEFAULT_PROFILE_LABEL else ""
        name, ok = QInputDialog.getText(
            self,
            "Save Mod Profile",
            "Profile name (letters, digits, spaces, ., _, -):",
            text=default_name,
        )
        if ok and name.strip():
            self.save_current_profile(name.strip())

    def delete_active_profile(self) -> bool:
        name = self.profile_combo.currentText()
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
        game_text = self.game_edit.text().strip()
        game = Path(game_text).expanduser() if game_text else None
        saved = saved_ingame_choices(game) if restore_ingame and game else {}
        stamp = library.deployment_selection_stamp(game) if saved else ""
        mods = discover_mods(self.kit_dir, self.data_dir)
        self._profile_exe_sha256 = None
        self._profile_revision_error = None
        if self._staged_profile is not None:
            name, record = self._staged_profile
            if profile_ids is None:
                profile_ids = {mod.id for mod in self.enabled_mods()}
                visible_ids = {mod.id for mod in self.mods}
                for mod_id in record["revision_pins"].keys() - visible_ids:
                    if self.prefs.value(f"enabled/{mod_id}", False, type=bool):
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

        enabled_so_far: list[ModPackage] = []
        raw_enabled: set[str] = set()
        for mod in self.mods:
            default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far, available_mods=self.mods)
            if stamp and self.prefs.value(f"library_restore_stamp/{mod.id}") == stamp:
                saved.pop(mod.id, None)
            if profile_ids is None:
                saved_en = saved.get(mod.id, self.prefs.value(f"enabled/{mod.id}", default_en))
                checked = saved_en in (True, "true", "True", 1, "1")
            else:
                checked = mod.id in profile_ids
            if checked:
                raw_enabled.add(mod.id)
                enabled_so_far.append(mod)

        valid_enabled, notes = reconcile_mod_selection(self.mods, raw_enabled)
        for note in notes:
            self.append_log(note)

        self.mod_list.blockSignals(True)
        self.mod_list.clear()
        for mod in self.mods:
            item = QListWidgetItem(mod.name)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            item.setData(ROLE_MOD_KIND, mod.kind)
            item.setData(ROLE_MP_SCOPE, mod.multiplayer.scope)
            item.setToolTip(
                f"{mod.name} (v{mod.version}) · {kind_lbl}\n"
                f"Multiplayer: {mod.multiplayer.label}\n"
                f"{mod.multiplayer.effective_note}"
            )
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            checked = mod.id in valid_enabled
            if profile_ids is not None or mod.id in saved or checked != (mod.id in raw_enabled):
                self.prefs.setValue(f"enabled/{mod.id}", checked)
            item.setCheckState(Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked)
            self.mod_list.addItem(item)
        self.mod_list.blockSignals(False)
        self._sync_conflict_states()
        self._refresh_mp_filter_choices()
        if self.mods:
            idx = 0
            if select_id:
                for i, m in enumerate(self.mods):
                    if m.id == select_id:
                        idx = i
                        break
            self.mod_list.setCurrentRow(idx)
        else:
            self.on_select_mod(-1)
        self._apply_mp_filter()
        self._refresh_overlay_panel()
        self._refresh_config_button()
        self.rebuild_providers()
        return profile_ids

    def _on_banner_clicked(self) -> None:
        if self._active_banner_path is None:
            return
        dlg = self.media_showcase.create_lightbox(start_banner=self._active_banner_path)
        if dlg is not None:
            dlg.exec()

    def _run_deferred_media_panel(self) -> None:
        self._deferred_media_pending = False
        if self._closing:
            return
        self._refresh_media_panel()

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

        banner_path = media.banner if media is not None else None
        self._active_banner_path = banner_path
        self.banner_widget.set_banner(banner_path)
        self.banner_widget.setVisible(self.banner_widget.has_banner())

        has_showcase = self.media_showcase.set_media(title, media)
        self.media_showcase.setVisible(has_showcase)
        self._sync_hero_layout()

    def on_select_mod(self, row: int) -> None:
        if not self._initializing and self._deferred_media_pending:
            self._deferred_media_pending = False
        self.remove_library_action.setEnabled(0 <= row < len(self.mods))
        if 0 <= row < len(self.mods):
            enabled_ids = {m.id for m in self.enabled_mods()}
            full = format_mod_summary(self.mods[row], mods=self.mods, enabled_ids=enabled_ids)
            lines = [ln for ln in full.splitlines() if ln.strip()]
            body = lines[0] if lines else ""
            meta = ""
            conflict = ""
            for ln in lines[1:]:
                if ln.startswith("Conflicts with:"):
                    conflict = ln
                else:
                    meta = f"{meta}\n{ln}" if meta else ln
            self.summary.setText(body)
            self.mod_meta_lbl.setText(meta)
            self.mod_meta_lbl.setVisible(bool(meta))
            self.mod_conflict_lbl.setText(conflict)
            self.mod_conflict_lbl.setVisible(bool(conflict))
        else:
            self.summary.setText("Drop a mod ZIP, extracted mod folder, or DLL here to import it.")
            self.mod_meta_lbl.setVisible(False)
            self.mod_conflict_lbl.setVisible(False)
        self._update_mod_counts_and_header()
        self._refresh_media_panel()
        self._refresh_overlay_panel()
        self._refresh_config_button()
        selected_id = self.mods[row].id if 0 <= row < len(self.mods) else None
        if selected_id != self._last_selected_mod_id:
            self._last_selected_mod_id = selected_id
            self.details_scroll.verticalScrollBar().setValue(0)

    def on_checks_changed(self, changed_item: QListWidgetItem) -> None:
        changed_row = self.mod_list.row(changed_item)
        if 0 <= changed_row < len(self.mods):
            chosen = self.mods[changed_row]
            toggled_on = changed_item.checkState() == Qt.CheckState.Checked
            cur_enabled = {m.id for m in self.enabled_mods()}
            valid_enabled, notes = reconcile_mod_selection(
                self.mods, cur_enabled, toggled_id=chosen.id, toggled_state=toggled_on
            )
            for note in notes:
                self.append_log(note)
            if notes:
                self._set_status_msg(notes[-1], "warning")
            self.mod_list.blockSignals(True)
            for i, mod in enumerate(self.mods):
                it = self.mod_list.item(i)
                if it:
                    it.setCheckState(
                        Qt.CheckState.Checked if mod.id in valid_enabled else Qt.CheckState.Unchecked
                    )
            self.mod_list.blockSignals(False)
        for i, mod in enumerate(self.mods):
            it = self.mod_list.item(i)
            if it:
                self.prefs.setValue(f"enabled/{mod.id}", it.checkState() == Qt.CheckState.Checked)
        self._sync_conflict_states()
        self.on_select_mod(self.mod_list.currentRow())
        self.rebuild_providers()

    def rebuild_providers(self) -> None:
        self.provider_inputs.clear()
        self._provider_loaded.clear()
        while self.provider_form.rowCount():
            self.provider_form.removeRow(0)

        seen: dict[str, ProviderSpec] = {}
        for mod in self.enabled_mods():
            for spec in mod.providers:
                seen[spec.id] = spec
        choices = self._load_provider_choices(seen)
        for spec in seen.values():
            choice = choices[spec.id]
            self._provider_loaded[spec.id] = (choice.value, choice.legacy)
            entry = QLineEdit(self._provider_edits.get(spec.id, choice.value))
            entry.setPlaceholderText(f"Select local {spec.filename} ({spec.label})")
            entry.setProperty("providerHelp", f"Expected SHA-256: {spec.sha256}\nOfficial source: {spec.source_url}")
            entry.setProperty("providerLoadWarning", choice.warning)
            self._set_provider_warning(entry, self._provider_save_errors.get(spec.id, choice.warning))
            entry.textEdited.connect(lambda value, provider_id=spec.id: self._provider_edits.update({provider_id: value}))
            entry.editingFinished.connect(lambda provider_id=spec.id: self._finish_provider_edit(provider_id))
            pick = QPushButton("Browse")
            pick.setFixedHeight(28)
            pick.setProperty("providerId", spec.id)
            pick.setProperty("providerFile", spec.filename)
            pick.clicked.connect(self.browse_provider)
            row = QWidget(objectName="transparent")
            row.setFixedHeight(28)
            rl = QHBoxLayout(row)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.setSpacing(6)
            rl.addWidget(entry, 1)
            rl.addWidget(pick)
            self.provider_form.addRow(self._make_form_label(spec.filename), row)
            self.provider_inputs[spec.id] = entry
        self.provider_box.setVisible(bool(seen))
        if not self._initializing:
            self.refresh_state()

    def _load_provider_choices(self, provider_ids: Collection[str]) -> dict[str, ProviderChoice]:
        if not provider_ids:
            return {}
        legacy = {
            provider_id: self.prefs.value(key)
            for provider_id in provider_ids
            if self.prefs.contains(key := f"provider/{provider_id}")
        }
        return load_provider_choices(self.data_dir, provider_ids, qt_legacy=legacy)

    @staticmethod
    def _set_provider_warning(field: QLineEdit, warning: str) -> None:
        help_text = field.property("providerHelp")
        field.setToolTip(f"{warning}\n\n{help_text}" if warning else help_text)

    def _finish_provider_edit(self, provider_id: str, *, from_browse: bool = False) -> None:
        if self._closing or provider_id not in self.provider_inputs:
            return
        field = self.provider_inputs[provider_id]
        value = field.text().strip()
        saved, legacy = self._provider_loaded[provider_id]
        if value != saved or (from_browse and legacy):
            self._save_provider_paths({provider_id: value})
        else:
            self._provider_edits.pop(provider_id, None)
            if self._provider_save_errors.pop(provider_id, None):
                self._set_provider_warning(field, field.property("providerLoadWarning"))

    def _save_provider_paths(self, changes: dict[str, str], *, legacy: dict[str, str] | None = None) -> bool:
        if not changes and not legacy:
            return True
        legacy = legacy or {}
        self._provider_edits.update(changes)
        try:
            save_provider_choices(self.data_dir, changes, legacy=legacy)
        except (ValueError, OSError) as error:
            warning = f"Could not save provider DLL paths. {error}"
            for provider_id in changes.keys() | legacy.keys():
                self._provider_save_errors[provider_id] = warning
                self._set_provider_warning(self.provider_inputs[provider_id], warning)
            self.append_log(warning)
            self._set_status_msg(warning, "warning")
            return False

        for provider_id, value in (changes | legacy).items():
            self._provider_edits.pop(provider_id, None)
            self._provider_save_errors.pop(provider_id, None)
            self._provider_loaded[provider_id] = (value, False)
            field = self.provider_inputs[provider_id]
            field.setProperty("providerLoadWarning", "")
            self._set_provider_warning(field, "")
        return True

    def create_config_dialog(self) -> ConfigEditorDialog | None:
        mod = self._selected_mod()
        if mod is None:
            return None
        configs = discover_mod_config_files(mod, self._active_game_dir(), self._active_profile_dir())
        if not configs:
            return None
        return ConfigEditorDialog(mod, configs, self._active_game_dir(), self._active_profile_dir(), parent=self)

    def on_edit_config(self) -> None:
        dlg = self.create_config_dialog()
        if dlg is None:
            self._set_status_msg("No editable config files found for this mod.", "warning")
            return
        dlg.exec()
        if dlg.saved_paths:
            names = ", ".join(p.name for p in dlg.saved_paths)
            self.append_log(f"Saved config file(s): {names}")
            self._set_status_msg(f"Saved {names}.", "ok")
            self._refresh_overlay_panel()

    def browse_provider(self) -> None:
        button = self.sender()
        provider_id = button.property("providerId")
        field = self.provider_inputs[provider_id]
        filename = button.property("providerFile")
        chosen, _ = QFileDialog.getOpenFileName(self, f"Select {filename}", field.text(), "DLL files (*.dll)")
        if chosen:
            field.setText(chosen)
            self._finish_provider_edit(provider_id, from_browse=True)

    def _on_game_dir_changed(self) -> None:
        if self._staged_profile is not None:
            had_error = self._profile_revision_error is not None
            self.reload_mods(if_changed=True)
            if self._profile_revision_error is not None:
                self._set_status_msg(self._profile_revision_error, "error")
            elif had_error:
                self._set_status_msg("Profile revisions resolved.", "info")
        self.refresh_state()

    def browse_game(self) -> None:
        chosen = QFileDialog.getExistingDirectory(self, "Select Steam Dirt Town Folder", self.game_edit.text())
        if chosen:
            self.game_edit.setText(chosen)
            if self._staged_profile is None:
                self.reload_mods(restore_ingame=True)

    def browse_profile(self) -> None:
        start = self.profile_edit.text().strip() or (str(self._last_status.profile_dir) if self._last_status and self._last_status.profile_dir else "")
        chosen = QFileDialog.getExistingDirectory(self, "Select Dirt Town User Profile Folder", start)
        if chosen:
            self.profile_edit.setText(chosen)

    def _set_badge(self, text: str, state: str = "neutral") -> None:
        self.game_badge.setText(text)
        if self.game_badge.property("badgeState") != state:
            self.game_badge.setProperty("badgeState", state)
            self._repolish(self.game_badge)

    def add_chainload_dll(self, dll_path: Path) -> bool:
        raw_game = self.game_edit.text().strip()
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
            existing = parse_chainload_csv(self.chainload_edit.text())
        except ValueError:
            existing = []
        if not any(x.lower() == norm_name.lower() for x in existing):
            existing.append(norm_name)
        text = ", ".join(existing)
        self.chainload_edit.setText(text)
        self.prefs.setValue("chainload", text)
        return True

    def browse_chainload(self) -> None:
        raw_game = self.game_edit.text().strip()
        start_dir = str(Path(raw_game).expanduser()) if raw_game else ""
        chosen, _ = QFileDialog.getOpenFileName(self, "Select Sibling DLL to Chainload", start_dir, "DLL files (*.dll)")
        if not chosen:
            return
        self.add_chainload_dll(Path(chosen))

    def _set_uninstall_enabled(self, enabled: bool) -> None:
        self.uninstall_btn.setEnabled(enabled)
        self.uninstall_switch_saves_btn.setEnabled(enabled)

    def _stage_preserved_chainload_choice(self, checked: bool) -> None:
        status = self._last_status
        game = self._active_game_dir()
        if status is None or game is None or self.load_preserved_chainload_chk.isHidden():
            return
        game = game.resolve()
        if status.game_dir != game:
            return
        if checked == status.load_preserved_chainload:
            self._preserved_chainload_changes.pop(game, None)
        else:
            self._preserved_chainload_changes[game] = checked

    def _refresh_chainload_sources(self, status: GameStatus | None) -> None:
        available = status is not None and (
            status.foreign_host_dll or status.preserved_foreign_host == PRESERVED_FOREIGN_HOST_NAME
        )
        self.load_preserved_chainload_chk.setVisible(available)
        if available:
            with QSignalBlocker(self.load_preserved_chainload_chk):
                self.load_preserved_chainload_chk.setChecked(
                    self._preserved_chainload_changes.get(status.game_dir, status.load_preserved_chainload)
                )
        sources = format_chainload_sources(status) if status is not None else ""
        self.chainload_sources_lbl.setText(sources)
        self.chainload_sources_lbl.setVisible(bool(sources))

    def _apply_game_status(self, st: GameStatus | None, err: Exception | None = None) -> None:
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        if err is not None or st is None:
            self._last_status = None
            self._refresh_chainload_sources(None)
            self.header_meta_lbl.setText(_format_header_meta(None))
            self._set_badge(str(err) if err is not None else "Select folder containing dirttown.exe", "error" if err is not None else "warn")
            self._rebuild_health_banner(None)
            self._set_uninstall_enabled(False)
            self.open_log_btn.setEnabled(False)
            self._refresh_config_button()
            return

        self._last_status = st
        self._refresh_chainload_sources(st)
        self.header_meta_lbl.setText(_format_header_meta(st))
        has_error = any(i.severity == "error" for i in st.health_issues)
        has_warn = any(i.severity == "warn" for i in st.health_issues)
        if has_error:
            badge_state = "error"
        elif has_warn or not st.exe_is_stock:
            badge_state = "warn"
        elif st.host_installed or st.active_non_native:
            badge_state = "active"
        else:
            badge_state = "neutral"
        self._set_badge(_format_ui_status_line(st), badge_state)

        # Only show Profile folder row when official/map mods need it or user expanded Advanced.
        self._set_profile_row_visible(needs_profile or self._advanced_expanded)

        self._rebuild_health_banner(st)
        self._set_uninstall_enabled(st.host_installed or bool(st.active_mods) or bool(st.active_non_native))
        self.open_log_btn.setEnabled(st.has_log)
        self._refresh_config_button()

    def _on_async_inspect_finished(self, gen: int, st: GameStatus | None, err: Exception | None) -> None:
        if self._closing or gen != self._refresh_generation:
            return
        self._inspect_in_flight = False
        self._initial_refresh_pending = False
        self._apply_game_status(st, err)

    def refresh_state(self, *, async_inspect: bool = False) -> None:
        self._refresh_generation += 1
        gen = self._refresh_generation
        raw = self.game_edit.text().strip()
        self.game_edit.setToolTip(raw or "Steamapps/common/Dirt Town")
        if str(self.prefs.value("game", "")) != raw:
            self.prefs.setValue("game", raw)
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        self.open_game_btn.setEnabled(has_game)
        self.diag_btn.setEnabled(has_game)
        self.apply_btn.setEnabled(has_game)
        self.apply_switch_saves_btn.setEnabled(has_game)
        self.compatibility_btn.setEnabled(has_game)
        self.loadout_btn.setEnabled(has_game)
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        if not has_game:
            self._inspect_in_flight = False
            self._initial_refresh_pending = False
            self._last_status = None
            self._refresh_chainload_sources(None)
            self.header_meta_lbl.setText(_format_header_meta(None))
            self._set_badge("Select folder containing dirttown.exe", "warn")
            self._rebuild_health_banner(None)
            self._set_profile_row_visible(needs_profile or bool(self.profile_edit.text().strip()))
            self._set_uninstall_enabled(False)
            self.open_log_btn.setEnabled(False)
            self._refresh_config_button()
            return

        if async_inspect:
            self._inspect_in_flight = True
            if self._last_status is None or self._last_status.game_dir != Path(raw).expanduser().resolve():
                self._refresh_chainload_sources(None)
            self._set_badge("Checking Dirt Town install…", "neutral")
            self._set_uninstall_enabled(False)
            self.open_log_btn.setEnabled(False)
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
                    res_st, res_err = st, None
                except Exception as err:
                    res_st, res_err = None, err
                if not self._closing:
                    try:
                        self._inspectFinished.emit(gen, res_st, res_err)
                    except RuntimeError:
                        pass

            threading.Thread(target=_worker, name="dt-inspect-game-qt", daemon=True).start()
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
        return {
            provider_id: Path(value) if (value := field.text().strip()) else None
            for provider_id, field in self.provider_inputs.items()
        }

    def _provider_paths_for_apply(self, selected: list[ModPackage]) -> tuple[dict[str, Path | None], bool]:
        paths = self._provider_map()
        changes: dict[str, str] = {}
        legacy: dict[str, str] = {}
        ids = {spec.id for mod in selected for spec in mod.providers} & self.provider_inputs.keys()
        for provider_id in ids:
            value = self.provider_inputs[provider_id].text().strip()
            saved, is_legacy = self._provider_loaded[provider_id]
            if value != saved:
                changes[provider_id] = value
            elif is_legacy:
                legacy[provider_id] = saved
        paths_saved = self._save_provider_paths(changes, legacy=legacy)

        # Another loader may have changed a path while this window was open.
        # Keep explicit edits for deployment even if writing preferences failed.
        for provider_id, choice in self._load_provider_choices(ids - changes.keys()).items():
            self._provider_loaded[provider_id] = (choice.value, choice.legacy)
            self._provider_edits.pop(provider_id, None)
            field = self.provider_inputs[provider_id]
            field.setText(choice.value)
            field.setProperty("providerLoadWarning", choice.warning)
            self._set_provider_warning(field, self._provider_save_errors.get(provider_id, choice.warning))
            paths[provider_id] = Path(choice.value) if choice.value else None
        return paths, paths_saved

    def _auto_enable_imported(self, imported: list[ModPackage]) -> None:
        """Persist enabled state + transitive requires closure for newly imported packages."""
        all_mods = discover_mods(self.kit_dir, self.data_dir)
        cur_enabled = {m.id for m in self.enabled_mods()}
        for pkg in imported:
            if pkg.id == INGAME_CONTROL_ID:
                self.prefs.setValue(f"enabled/{pkg.id}", False)
                continue
            cur_enabled.add(pkg.id)
            cur_enabled, notes = reconcile_mod_selection(
                all_mods, cur_enabled, toggled_id=pkg.id, toggled_state=True
            )
            for note in notes:
                self.append_log(note)
        for mod in all_mods:
            if mod.id in cur_enabled or any(p.id == mod.id for p in imported):
                self.prefs.setValue(f"enabled/{mod.id}", mod.id in cur_enabled)

    def _process_initial_paths(self) -> None:
        paths = list(self._initial_paths)
        self._initial_paths.clear()
        if paths:
            self.import_zip_paths(paths, interactive=True)

    def _current_game_build_and_branch(self) -> tuple[str, str]:
        if self._profile_exe_sha256 is not None:
            build, _ = core.detect_stock_build(self._profile_exe_sha256, self.loader_dir)
            game = self._active_game_dir()
            branch, _ = steam.detect_steam_branch(game) if game is not None else (None, None)
            return build or "", branch or ""
        st = self._last_status
        if st is None:
            return "", ""
        build = st.steam_manifest_build or (st.build_id if st.build_id and st.build_id != "unknown" else "")
        branch = st.steam_branch or ""
        return build, branch

    def _current_chainload_dlls(self) -> list[str]:
        raw = self.chainload_edit.text().strip()
        if not raw:
            return []
        return parse_chainload_csv(raw)

    def import_zip_paths(
        self,
        paths: list[Path],
        *,
        interactive: bool = True,
    ) -> tuple[list[ModPackage], list[tuple[str, str]]]:
        pack_paths: list[Path] = []
        mod_paths: list[Path] = []
        errors: list[tuple[str, str]] = []
        for item_path in paths:
            p = Path(item_path)
            try:
                is_pack = bool(is_pack_file(p))
            except OSError:
                is_pack = False
            if is_pack:
                pack_paths.append(p)
            elif p.suffix.lower() == ".json" and not p.is_dir():
                msg = "Not a recognized Dirt Town modlist preset (.dtpreset.json)."
                errors.append((p.name, msg))
                self.append_log(f"Import failed ({p.name}): {msg}")
            else:
                mod_paths.append(p)

        imported: list[ModPackage] = []
        auto_enable: list[ModPackage] = []
        staged_ids: set[str] = set()
        staged_suffixes = core.DIRECT_ARCHIVE_SUFFIXES | {".dll"}
        cancelled_count = 0
        for source in mod_paths:
            try:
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
                    self.prefs.setValue(f"enabled/{mod_id}", False)
                    self.prefs.setValue(f"library_restore_stamp/{mod_id}", stamp)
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
                    f"Import failed for {len(errors)} item(s): {errors[0][0]} — {errors[0][1]}",
                    "error",
                )
        elif cancelled_count and not pack_paths:
            self._set_status_msg(f"Cancelled import for {cancelled_count} item(s).", "warning")

        for pack_path in pack_paths:
            if interactive:
                self.open_pack_import(pack_path)
            else:
                try:
                    entries = collect_untrusted_dll_entries(archive_paths=[pack_path])
                    if entries and not self.confirm_untrusted_dlls(entries, f"Import {pack_path.name}"):
                        cancelled_count += 1
                        continue
                    self.import_pack_source(pack_path)
                except Exception as err:
                    errors.append((pack_path.name, str(err)))
                    self.append_log(f"Pack import failed ({pack_path.name}): {err}")
                    self._set_status_msg(f"Pack import failed: {err}", "error")
        return imported, errors

    def create_pack_export_dialog(self, *, initial_mode: str = "zip") -> PackExportDialog:
        self._require_profile_revisions()
        active_profile = self.profile_combo.currentText()
        default_name = active_profile if active_profile and active_profile != DEFAULT_PROFILE_LABEL else "Dirt Town Co-op"
        game_build, steam_branch = self._current_game_build_and_branch()
        try:
            chainloads = self._current_chainload_dlls() or None
        except ValueError:
            chainloads = None
        return PackExportDialog(
            self.mods,
            [m.id for m in self.enabled_mods()],
            default_name=default_name,
            initial_mode=initial_mode,
            overlay_order=self._effective_overlay_order() or None,
            chainload_dlls=chainloads,
            game_dir=self._active_game_dir(),
            profile_dir=self._active_profile_dir(),
            kit_dir=self.kit_dir,
            data_dir=self.data_dir,
            game_build=game_build,
            steam_branch=steam_branch,
            parent=self,
        )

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
    ) -> PackExportResult:
        self._require_profile_revisions()
        enabled_ids = [m.id for m in self.enabled_mods()]
        overlay_order = self._effective_overlay_order() or None
        chainloads = self._current_chainload_dlls() or None
        game_build, steam_branch = self._current_game_build_and_branch()
        game_dir = self._active_game_dir()
        profile_dir = self._active_profile_dir()
        m = (mode or "zip").strip().lower()
        target = Path(out_path)
        if m in ("zip", "bundled", "pack"):
            res = export_pack_zip(
                target,
                name,
                self.mods,
                enabled_ids,
                overlay_order=overlay_order,
                chainload_dlls=chainloads,
                coop_only=coop_only,
                omit_media=omit_media,
                include_configs=include_configs,
                game_dir=game_dir,
                profile_dir=profile_dir,
                kit_dir=self.kit_dir,
                data_dir=self.data_dir,
                game_build=game_build,
                steam_branch=steam_branch,
                description=description,
                author=author,
            )
            self.append_log(
                f"Exported modpack ZIP '{res.name}' ({res.mod_count} mod(s), "
                f"{res.bundled_mod_count} bundled, {res.total_bytes} bytes): {res.out_path}"
            )
            sev = "warning" if res.warnings else "ok"
            self._set_status_msg(f"Exported modpack '{res.name}' ({res.mod_count} mod(s)).", sev)
        elif m in ("preset", "json"):
            res = export_preset_json(
                target,
                name,
                self.mods,
                enabled_ids,
                overlay_order=overlay_order,
                chainload_dlls=chainloads,
                coop_only=coop_only,
                include_configs=include_configs,
                game_dir=game_dir,
                profile_dir=profile_dir,
                kit_dir=self.kit_dir,
                data_dir=self.data_dir,
                game_build=game_build,
                steam_branch=steam_branch,
                description=description,
                author=author,
            )
            self.append_log(f"Exported modlist preset '{res.name}' ({res.mod_count} mod(s)): {res.out_path}")
            sev = "warning" if res.warnings else "ok"
            self._set_status_msg(f"Exported modlist preset '{res.name}' ({res.mod_count} mod(s)).", sev)
        elif m in ("share_code", "code"):
            res = export_share_code(
                name,
                self.mods,
                enabled_ids,
                overlay_order=overlay_order,
                chainload_dlls=chainloads,
                coop_only=coop_only,
                include_configs=include_configs,
                game_dir=game_dir,
                profile_dir=profile_dir,
                kit_dir=self.kit_dir,
                data_dir=self.data_dir,
                game_build=game_build,
                steam_branch=steam_branch,
                description=description,
                author=author,
            )
            self.append_log(f"Generated share code for '{res.name}' ({res.mod_count} mod(s)).")
            self._set_status_msg(f"Generated share code for '{res.name}' ({res.mod_count} mod(s)).", "ok")
        else:
            raise ValueError(f"Unsupported export mode: {mode!r}")

        for warn in res.warnings or ():
            self.append_log(f"Pack export note: {warn}")
        return res

    def copy_share_code(
        self,
        name: str | None = None,
        *,
        coop_only: bool = False,
        include_configs: bool = False,
        description: str = "",
        author: str = "",
    ) -> PackExportResult | None:
        try:
            self._require_profile_revisions()
        except ValueError as err:
            self._set_status_msg(str(err), "error")
            return None
        enabled = self.enabled_mods()
        if not enabled:
            self._set_status_msg("Enable at least one mod before copying a share code.", "warning")
            return None
        active_profile = self.profile_combo.currentText()
        pack_name = (name or "").strip() or (
            active_profile if active_profile and active_profile != DEFAULT_PROFILE_LABEL else "Dirt Town Loadout"
        )
        try:
            chainloads = self._current_chainload_dlls() or None
            game_build, steam_branch = self._current_game_build_and_branch()
            res = export_share_code(
                pack_name,
                self.mods,
                [m.id for m in enabled],
                overlay_order=self._effective_overlay_order() or None,
                chainload_dlls=chainloads,
                coop_only=coop_only,
                include_configs=include_configs,
                game_dir=self._active_game_dir(),
                profile_dir=self._active_profile_dir(),
                kit_dir=self.kit_dir,
                data_dir=self.data_dir,
                game_build=game_build,
                steam_branch=steam_branch,
                description=description,
                author=author,
            )
        except Exception as err:
            self.append_log(f"Share code export failed: {err}")
            self._set_status_msg(f"Share code export failed: {err}", "error")
            return None

        code = str(getattr(res, "share_code", "") or "")
        clipboard = QApplication.clipboard()
        if clipboard is not None:
            clipboard.setText(code)
        self.append_log(
            f"Copied {SHARE_CODE_PREFIX} share code for '{res.name}' ({res.mod_count} mod(s), {len(code)} chars)."
        )
        self._set_status_msg(
            f"Copied {SHARE_CODE_PREFIX} share code to clipboard ({res.mod_count} mod(s), {len(code)} chars).",
            "ok",
        )
        return res

    def import_pack_source(
        self,
        source: Path | str,
        *,
        profile_name: str | None = None,
        overwrite_profile: bool = False,
        include_client_only: bool = True,
        overwrite_existing: bool = False,
        import_configs: bool = False,
        selected_mod_ids: list[str] | set[str] | None = None,
    ) -> PackImportResult:
        preserve_local = (
            [
                m.id
                for m in self.enabled_mods()
                if canonical_mp_scope(m.multiplayer.scope) == "client_only"
            ]
            if not include_client_only
            else None
        )
        res = apply_pack_import(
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

        imported_ids = [
            item.id if hasattr(item, "id") else str(item)
            for item in (res.imported_mods or ())
        ]
        select_id = imported_ids[-1] if imported_ids else (res.enabled_ids[0] if res.enabled_ids else None)
        self.reload_mods(select_id=select_id)

        target_profile = (res.profile_name or "").strip()
        if target_profile and target_profile in load_profiles(self.data_dir):
            self.refresh_profiles(select_name=target_profile)
            self.apply_profile_by_name(target_profile)
        else:
            self.refresh_profiles()
            if res.overlay_order:
                self.overlay_order = list(res.overlay_order)
                try:
                    save_overlay_order(self.data_dir, self.overlay_order)
                except ValueError:
                    pass
            chain_text = ", ".join(res.chainload_dlls or ())
            self.chainload_edit.setText(chain_text)
            self.prefs.setValue("chainload", chain_text)
            valid_enabled, _notes = reconcile_mod_selection(self.mods, set(res.enabled_ids or ()))
            self.mod_list.blockSignals(True)
            for i, mod in enumerate(self.mods):
                it = self.mod_list.item(i)
                checked = mod.id in valid_enabled
                if it:
                    it.setCheckState(Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked)
                self.prefs.setValue(f"enabled/{mod.id}", checked)
            self.mod_list.blockSignals(False)
            self._sync_conflict_states()
            self.on_select_mod(self.mod_list.currentRow())
            self.rebuild_providers()

        summary_parts: list[str] = [f"{len(res.enabled_ids)} enabled"]
        if imported_ids:
            summary_parts.append(f"{len(imported_ids)} imported")
        if res.mismatched_ids:
            summary_parts.append(f"{len(res.mismatched_ids)} version/hash diff")
        if res.missing_ids:
            summary_parts.append(f"{len(res.missing_ids)} missing")
        if res.configs_written:
            summary_parts.append(f"{len(res.configs_written)} config(s) applied")
        label = f"profile '{target_profile}'" if target_profile else "pack"
        self.append_log(f"Imported {label} ({', '.join(summary_parts)}).")
        for warn in res.warnings or ():
            self.append_log(f"Pack import note: {warn}")
        sev = "warning" if (res.missing_ids or res.mismatched_ids or res.warnings) else "ok"
        self._set_status_msg(f"Applied {label} ({', '.join(summary_parts)}).", sev)
        return res

    def open_pack_import(self, source: Path | str) -> PackImportResult | None:
        game_build, _branch = self._current_game_build_and_branch()
        try:
            inspection = inspect_pack(source, self.kit_dir, self.data_dir, current_game_build=game_build)
        except Exception as err:
            self.append_log(f"Failed to inspect pack: {err}")
            self._set_status_msg(f"Failed to inspect pack: {err}", "error")
            return None

        dlg = PackImportPreviewDialog(
            inspection,
            existing_profiles=set(load_profiles(self.data_dir)),
            parent=self,
        )
        if dlg.exec() != QDialog.DialogCode.Accepted:
            return None
        opts = dlg.import_options()
        try:
            return self.import_pack_source(
                source,
                profile_name=opts["profile_name"] or None,
                include_client_only=opts["include_client_only"],
                overwrite_existing=opts["overwrite_existing"],
                import_configs=opts["import_configs"],
                selected_mod_ids=opts["selected_mod_ids"],
            )
        except Exception as err:
            self.append_log(f"Pack import failed: {err}")
            self._set_status_msg(f"Pack import failed: {err}", "error")
            return None

    def on_export_pack(self) -> None:
        try:
            dlg = self.create_pack_export_dialog(initial_mode="zip")
        except ValueError as err:
            self._set_status_msg(str(err), "error")
            return
        accepted = dlg.exec() == QDialog.DialogCode.Accepted
        if dlg.last_export_result is not None:
            res = dlg.last_export_result
            code_len = len(str(getattr(res, "share_code", "") or ""))
            self.append_log(
                f"Copied {SHARE_CODE_PREFIX} share code for '{res.name}' ({res.mod_count} mod(s), {code_len} chars)."
            )
            self._set_status_msg(
                f"Copied {SHARE_CODE_PREFIX} share code to clipboard ({res.mod_count} mod(s)).",
                "ok",
            )
        if not accepted:
            return
        opts = dlg.export_options()
        mode = opts["mode"]
        if mode not in ("zip", "preset"):
            return
        is_zip = mode == "zip"
        suggested = default_pack_filename(opts["name"], bundled=is_zip)
        file_filter = (
            f"Dirt Town Modpack (*{PACK_ZIP_SUFFIX});;ZIP archives (*.zip)"
            if is_zip
            else f"Dirt Town Modlist Preset (*{PRESET_FILE_SUFFIX});;JSON files (*.json)"
        )
        chosen, _ = QFileDialog.getSaveFileName(
            self,
            "Save Dirt Town Modpack" if is_zip else "Save Dirt Town Modlist Preset",
            suggested,
            file_filter,
        )
        if not chosen:
            return
        out_path = Path(chosen)
        if is_zip and not out_path.name.lower().endswith(".zip"):
            out_path = out_path.with_name(out_path.name + PACK_ZIP_SUFFIX)
        elif not is_zip and not out_path.name.lower().endswith(".json"):
            out_path = out_path.with_name(out_path.name + PRESET_FILE_SUFFIX)
        try:
            self.export_pack_to_file(
                out_path,
                opts["name"],
                mode=mode,
                coop_only=opts["coop_only"],
                omit_media=opts["omit_media"],
                include_configs=opts["include_configs"],
                description=opts["description"],
            )
        except Exception as err:
            self.append_log(f"Pack export failed: {err}")
            self._set_status_msg(f"Pack export failed: {err}", "error")

    def on_copy_share_code(self) -> None:
        self.copy_share_code()

    def on_import_pack_file(self) -> None:
        chosen, _ = QFileDialog.getOpenFileName(
            self,
            "Import Dirt Town Modpack or Preset",
            "",
            f"Dirt Town Packs & Presets (*{PACK_ZIP_SUFFIX} *{PRESET_FILE_SUFFIX} *.zip *.json);;All files (*)",
        )
        if chosen:
            self.open_pack_import(Path(chosen))

    def on_paste_share_code(self) -> None:
        dlg = ShareCodeInputDialog(parent=self)
        if dlg.exec() == QDialog.DialogCode.Accepted:
            code = dlg.share_code()
            if code:
                self.open_pack_import(code)

    def on_import(self) -> None:
        mod_globs = "*.zip *.dll *.json"
        filters = ["Mod / Pack ZIP (*.zip)", "DLLs (*.dll)", "Modlist Presets (*.dtpreset.json *.json)"]
        if direct_globs := _direct_archive_globs():
            mod_globs = f"{mod_globs} {direct_globs}"
            filters.insert(1, f"7z and RAR archives ({direct_globs})")
        chosen, _ = QFileDialog.getOpenFileNames(
            self,
            "Import Dirt Town Mods & Packs",
            "",
            ";;".join([f"Dirt Town Mods & Packs ({mod_globs})", *filters]),
        )
        if not chosen:
            return
        self.import_zip_paths([Path(p) for p in chosen], interactive=True)

    def on_import_folder(self) -> None:
        chosen = QFileDialog.getExistingDirectory(self, "Import Extracted Dirt Town Mod Folder")
        if chosen:
            self.import_zip_paths([Path(chosen)], interactive=True)

    def on_remove_from_library(self) -> None:
        mod = self._selected_mod()
        if mod is None:
            return
        try:
            game_text = self.game_edit.text().strip()
            game = Path(game_text).expanduser() if game_text else None
            enabled_ids = {item.id for item in self.enabled_mods()}
            impact = library.inspect_removal(self.kit_dir, self.data_dir, mod.id, enabled_ids, game)
            answer = QMessageBox.question(
                self, "Remove from Library", library.removal_message(mod.name, impact),
                QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                QMessageBox.StandardButton.Cancel,
            )
            if answer != QMessageBox.StandardButton.Yes:
                return
            library.archive_mod(self.kit_dir, self.data_dir, mod.id)
        except (OSError, ValueError) as error:
            QMessageBox.warning(self, "Remove from Library", str(error))
            return
        self.prefs.setValue(f"enabled/{mod.id}", False)
        self.reload_mods()
        message = f"Moved {mod.name} to Archived Mods."
        if impact.is_deployed:
            message += " Close Dirt Town and use Apply to Steam to update the installation."
        self.append_log(message)
        self._set_status_msg(message, "info")

    def on_archived_mods(self) -> None:
        try:
            entries = library.list_archived(self.kit_dir, self.data_dir)
            if not entries:
                QMessageBox.information(self, "Archived Mods", "There are no archived mods.")
                return
            by_label = {entry.label: entry for entry in entries}
            picker = QInputDialog(self)
            picker.setWindowTitle("Archived Mods")
            picker.setLabelText("Choose a copy to restore unchecked.")
            picker.setComboBoxItems(list(by_label))
            picker.setOption(QInputDialog.InputDialogOption.UseListViewForComboBoxItems)
            picker.setOkButtonText("Restore")
            if picker.exec() != QDialog.DialogCode.Accepted:
                return
            entry = by_label[picker.textValue()]
            current, approval = library.preview_archive_restore(self.kit_dir, self.data_dir, entry)
            if current is not None:
                answer = QMessageBox.question(
                    self, "Choose Mod Version", library.replacement_message(current, entry),
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                )
                if answer != QMessageBox.StandardButton.Yes:
                    return
            restored = library.restore_archived(
                self.kit_dir, self.data_dir, entry, replace=current is not None, expected_replacement=approval,
            )
        except (OSError, ValueError) as error:
            QMessageBox.warning(self, "Archived Mods", str(error))
            return
        self.prefs.setValue(f"enabled/{restored.id}", False)
        game_text = self.game_edit.text().strip()
        game = Path(game_text).expanduser() if game_text else None
        self.prefs.setValue(f"library_restore_stamp/{restored.id}", library.deployment_selection_stamp(game))
        self.reload_mods(select_id=restored.id)
        message = f"Restored {restored.name} v{restored.version}. It is unchecked."
        self.append_log(message)
        self._set_status_msg(message, "info")

    def on_copy_kit_archives(self) -> None:
        chosen = QFileDialog.getExistingDirectory(
            self, "Choose the kit folder containing archived-mods", str(self.kit_dir),
        )
        if not chosen:
            return
        QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
        try:
            result = library.copy_archives_from_kit(Path(chosen), self.data_dir)
        except (OSError, ValueError) as error:
            message = f"Could not copy kit archives. {error}"
            self.append_log(message)
            self._set_status_msg(message, "error")
            return
        finally:
            QApplication.restoreOverrideCursor()

        if result.copied or result.already_present:
            message = (
                f"Copied {result.copied} archived mod{'s' if result.copied != 1 else ''}. "
                f"{result.already_present} already present. See Library → Archived Mods."
            )
        else:
            message = "No archived mods were found in the chosen kit."
        self.append_log(message)
        self._set_status_msg(message, "ok")

    def create_mod_inbox_dialog(self) -> tuple[QDialog, QListWidget]:
        picker = QDialog(self)
        picker.setWindowTitle("Mod Inbox")
        picker.resize(590, 350)
        layout = QVBoxLayout(picker)
        folder = QLineEdit(str(library.mod_inbox_path(self.data_dir)))
        folder.setReadOnly(True)
        folder.setAccessibleName("Mod Inbox folder")
        layout.addWidget(folder)
        entries = QListWidget()
        entries.setAccessibleName("Mod Inbox packages")
        layout.addWidget(entries, 1)
        notice = QLabel()
        notice.setWordWrap(True)
        layout.addWidget(notice)

        footer = QHBoxLayout()
        refresh = QPushButton("Refresh")
        footer.addWidget(refresh)
        footer.addStretch(1)
        import_button = QPushButton("Import Selected")
        import_button.setEnabled(False)
        import_button.clicked.connect(picker.accept)
        entries.currentRowChanged.connect(lambda row: import_button.setEnabled(row >= 0))
        footer.addWidget(import_button)
        close = QPushButton("Close")
        close.clicked.connect(picker.reject)
        footer.addWidget(close)
        layout.addLayout(footer)

        def refresh_entries(*, create: bool = False) -> None:
            entries.clear()
            try:
                paths = library.list_inbox_entries(self.data_dir, create=create)
            except (OSError, ValueError) as error:
                notice.setText(f"Could not read the Mod Inbox. {error}")
                return
            entries.addItems([path.name for path in paths])
            notice.setText("" if paths else "Place a supported mod package in this folder, then select Refresh.")

        refresh.clicked.connect(lambda: refresh_entries())
        refresh_entries(create=True)
        return picker, entries

    def on_mod_inbox(self) -> None:
        picker, entries = self.create_mod_inbox_dialog()
        accepted = picker.exec() == QDialog.DialogCode.Accepted
        selection = entries.currentItem()
        name = selection.text() if accepted and selection is not None else None
        picker.deleteLater()
        if name:
            self._import_mod_inbox_entry(name)

    def _import_mod_inbox_entry(self, name: str) -> None:
        def confirm_dlls(entries: list[UntrustedDllEntry], override: bool) -> bool:
            return self.confirm_untrusted_dlls(entries, f"Import {name}", chainload_override=override)

        try:
            try:
                result = library.import_inbox_entry(self.kit_dir, self.data_dir, name, confirm_dlls=confirm_dlls)
            except library.InboxReplacementRequired as error:
                answer = QMessageBox.question(
                    self, "Replace Library Copy", f"{error}\n\nThe imported copy starts unchecked.",
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                )
                if answer != QMessageBox.StandardButton.Yes:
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
            row = next((index for index, old in enumerate(self.mods) if old.id == mod.id), None)
            if row is not None:
                with QSignalBlocker(self.mod_list):
                    self.mod_list.item(row).setCheckState(Qt.CheckState.Unchecked)
            self.prefs.setValue(f"enabled/{mod.id}", False)
            stamp = library.deployment_selection_stamp(self._active_game_dir())
            self.prefs.setValue(f"library_restore_stamp/{mod.id}", stamp)
            self.reload_mods(select_id=mod.id)
            message = f"Imported {mod.name} v{mod.version} unchecked."
        elif result.status == "unchanged":
            message = f"{mod.name} v{mod.version} already matches the library copy."
        else:
            message = f"An exact copy of {mod.name} v{mod.version} is in Archived Mods."
        self.append_log(message)
        self._set_status_msg(message, "ok")

    def on_update_preview(self) -> None:
        if self._update_preview_worker is not None and self._update_preview_worker.is_alive():
            self._set_status_msg("The previous update scan is still finishing.", "info")
            return
        from updates import default_downloads_dir, preview_updates

        downloads = default_downloads_dir()
        initial_dir = str(downloads if downloads.is_dir() else Path.home())
        game_dir = self._active_game_dir()
        direct_globs = _direct_archive_globs()
        dialog = QDialog(self)
        dialog.setWindowTitle("Update Preview")
        dialog.resize(700, 460)
        layout = QVBoxLayout(dialog)
        layout.addWidget(QLabel("Read-only comparison of available updates."))
        source_row = QHBoxLayout()
        layout.addLayout(source_row)

        report_box = QPlainTextEdit()
        report_box.setObjectName("updatePreviewReport")
        report_box.setReadOnly(True)
        report_box.setFont(_fixed_font(self.font(), 9))
        source_label = "an archive" if direct_globs else "a ZIP"
        report_box.setPlaceholderText(f"Choose {source_label} or folder, or scan Downloads.")
        layout.addWidget(report_box, 1)

        replies: queue.SimpleQueue[str] = queue.SimpleQueue()
        poll = QTimer(dialog)
        choices: list[QPushButton] = []

        def finish_preview() -> None:
            try:
                report = replies.get_nowait()
            except queue.Empty:
                return
            poll.stop()
            report_box.setPlainText(report)
            for button in choices:
                button.setEnabled(True)

        poll.timeout.connect(finish_preview)

        def start_preview(source: Path) -> None:
            for button in choices:
                button.setEnabled(False)
            report_box.setPlainText("Checking update source…")

            def worker() -> None:
                try:
                    report = preview_updates(source, self.kit_dir, self.data_dir, self.loader_dir, game_dir)
                except Exception as err:
                    report = f"Update preview failed.\n\n{err}"
                replies.put(report)

            self._update_preview_worker = threading.Thread(target=worker, name="dt-update-preview-qt", daemon=True)
            self._update_preview_worker.start()
            poll.start(30)

        def choose_archive() -> None:
            title = "Choose an Update Archive" if direct_globs else "Choose an Update ZIP"
            filters = "ZIP archives (*.zip)"
            if direct_globs:
                filters = f"Update archives (*.zip {direct_globs});;{filters}"
            path, _ = QFileDialog.getOpenFileName(dialog, title, initial_dir, filters)
            if path:
                start_preview(Path(path))

        def choose_folder() -> None:
            path = QFileDialog.getExistingDirectory(dialog, "Choose an Update Folder", initial_dir)
            if path:
                start_preview(Path(path))

        for label, action in (
            ("Choose Archive…" if direct_globs else "Choose ZIP…", choose_archive),
            ("Choose Folder…", choose_folder),
            ("Scan Downloads", lambda: start_preview(downloads)),
        ):
            button = QPushButton(label)
            button.setAutoDefault(False)
            button.clicked.connect(action)
            source_row.addWidget(button)
            choices.append(button)
        source_row.addStretch(1)

        footer = QHBoxLayout()
        download = QPushButton("Official All-in-One Bundle…")
        download.setAutoDefault(False)
        download.clicked.connect(lambda: _open_external_url(ALL_IN_ONE_BUNDLE_URL))
        footer.addWidget(download)
        footer.addStretch(1)
        close = QPushButton("Close")
        close.setAutoDefault(False)
        close.clicked.connect(dialog.reject)
        footer.addWidget(close)
        layout.addLayout(footer)
        dialog.exec()
        poll.stop()
        dialog.deleteLater()

    def _confirm_loadout_recovery(self, report: str, can_stage: bool) -> bool:
        dialog = QDialog(self)
        dialog.setWindowTitle("Review Last Applied Loadout")
        dialog.resize(660, 440)
        layout = QVBoxLayout(dialog)
        details = QPlainTextEdit(report)
        details.setAccessibleName("Last applied loadout")
        details.setReadOnly(True)
        layout.addWidget(details, 1)
        footer = QHBoxLayout()
        footer.addStretch(1)
        close = QPushButton("Close")
        close.setDefault(True)
        close.clicked.connect(dialog.reject)
        footer.addWidget(close)
        stage = QPushButton("Stage Without Recent Mods")
        stage.setAutoDefault(False)
        stage.setEnabled(can_stage)
        stage.setToolTip("Update the working selection for your next Apply to Steam.")
        stage.clicked.connect(dialog.accept)
        footer.addWidget(stage)
        layout.addLayout(footer)
        result = dialog.exec() == QDialog.DialogCode.Accepted
        dialog.deleteLater()
        return result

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
                self.prefs.setValue(f"enabled/{mod.id}", mod.id in kept)
                self.prefs.setValue(f"library_restore_stamp/{mod.id}", stamp)
            chain_text = ", ".join(current.chainload_dlls)
            iso_text = format_chainload_mods_dir_csv(current.chainload_mods_dirs)
            self.chainload_edit.setText(chain_text)
            self.chainload_iso_edit.setText(iso_text)
            self.prefs.setValue("chainload", chain_text)
            self.prefs.setValue("chainload_mods_dirs", iso_text)
            offline_profile = game / "out" / "home" / "local"
            if (self._typed_profile_dir() is None and current.profile_dir is not None
                    and core.expand_windows_short_path(current.profile_dir) != offline_profile):
                profile_text = str(current.profile_dir)
                self.profile_edit.blockSignals(True)
                self.profile_edit.setText(profile_text)
                self.profile_edit.setCursorPosition(0)
                self.profile_edit.blockSignals(False)
                self.prefs.setValue("profile_dir", profile_text)
            if chain_text or iso_text:
                self._advanced_expanded = True
                self._apply_advanced_visibility()
            self.prefs.sync()
            revision_pins = {
                mod_id: {"default": digest} for mod_id, digest in getattr(current, "revision_pins", ())
            }
            self._staged_profile = None
            if revision_pins:
                self._staged_profile = (None, {"enabled_ids": current.safe_ids, "revision_pins": revision_pins})
            self.profile_combo.blockSignals(True)
            self.profile_combo.setCurrentIndex(0)
            self.profile_combo.blockSignals(False)
            self.delete_profile_btn.setEnabled(False)
            selected = self._selected_mod()
            self.reload_mods(select_id=selected.id if selected else None, profile_ids=kept if revision_pins else None)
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
            game = Path(self.game_edit.text().strip())
            selected = self.enabled_mods()
            label, report = inspect_mod_build_compatibility(game, selected, self.loader_dir)
            self.append_log(format_mod_build_compatibility(label, report))
            hooks = native_hooks.inspect_native_hooks(
                game, selected, self.kit_dir, self.loader_dir,
                explicit_chainloads=bool(self.chainload_edit.text().strip()),
            )
            self.append_log(native_hooks.format_native_hooks(hooks))
            self._set_status_msg("Build compatibility and native hook evidence are in the deployment log.", "info")
        except (OSError, ValueError) as err:
            self._set_status_msg(str(err), "error")

    def on_apply(self, *, switch_saves: bool = False) -> None:
        try:
            self._require_profile_revisions()
            game = Path(self.game_edit.text().strip())
            selected = self.enabled_mods()
            raw_chain = self.chainload_edit.text().strip()
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
            omitted: set[str] = set()
            label, report = inspect_mod_build_compatibility(game, selected, self.loader_dir)
            trial = not switch_saves and offer_host_trial(label, report, chainloads)
            if trial:
                self.append_log(format_mod_build_compatibility(label, report))
                if QMessageBox.question(
                    self, label, HOST_TRIAL_PROMPT,
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                ) != QMessageBox.StandardButton.Yes:
                    return
                omitted = {mod.id for mod in selected}
                selected = []
            elif any(result.excluded for result in report):
                self.append_log(format_mod_build_compatibility(label, report))
                selected, omitted = compatible_mod_subset(selected, report, has_chainloads=bool(chainloads))
                question = (f"Apply with {len(selected)} eligible mod(s)?" if selected
                            else "Apply only the selected chainload DLLs?")
                answer = QMessageBox.question(
                    self, "Apply Compatible Mods",
                    f"{question} See the deployment log for omissions. "
                    "Your checked mods stay selected.",
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                )
                if answer != QMessageBox.StandardButton.Yes:
                    return
            if switch_saves and QMessageBox.question(
                self, "Apply and Switch Saves",
                "Apply these mods and resume their matching saves? The loader will back up the active saves "
                "before restoring a matching set.",
                QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                QMessageBox.StandardButton.Cancel,
            ) != QMessageBox.StandardButton.Yes:
                return
            check_manual_chainload_aliases(game, selected, chainloads)
            self.prefs.setValue("chainload", raw_chain)
            raw_iso = self.chainload_iso_edit.text().strip()
            self.prefs.setValue("chainload_mods_dirs", raw_iso)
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
            provider_paths, provider_paths_saved = self._provider_paths_for_apply(selected)
            game_key = game.expanduser().resolve()
            preserved_choice = self._preserved_chainload_changes.get(game_key)
            state = deploy_to_steam(
                game,
                selected,
                self.kit_dir,
                self.data_dir,
                self.loader_dir,
                provider_paths=provider_paths,
                chainload_dlls=chainloads,
                chainload_mods_dirs=iso_dirs or None,
                overlay_order=eff_order,
                profile_dir=self._typed_profile_dir(),
                omitted_mod_ids=omitted,
                **({"try_unknown_host": True} if trial else {}),
                expected_profile_exe_sha256=self._profile_exe_sha256,
                **({"load_preserved_chainload": preserved_choice} if preserved_choice is not None else {}),
                **({"switch_saves": True} if switch_saves else {}),
            )
            self._preserved_chainload_changes.pop(game_key, None)
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            if state.get("host_dll"):
                self.append_log(f"Applied runtime host (version.dll) + mods [{names}] to {game}. Stock dirttown.exe untouched.")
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
            sev = "warning" if state.get("proton_notice") or state.get("skipped_mods") or not provider_paths_saved else "ok"
            provider_notice = " Provider paths could not be saved." if not provider_paths_saved else ""
            self._set_status_msg(
                f"Applied ({len(state['enabled_mods'])} mod(s) active{extra}). Launch via Steam.{provider_notice}", sev,
            )
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            self._set_status_msg(f"Apply failed: {err}", "error")
        self.refresh_state()

    def create_storage_locations_dialog(self) -> QDialog:
        from install_inventory import format_storage_locations, inspect_storage_locations

        game_text = self.game_edit.text().strip()
        profile_text = self.profile_edit.text().strip()
        report = inspect_storage_locations(
            Path(game_text) if game_text else None,
            Path(profile_text) if profile_text else None,
            self.kit_dir,
            self.data_dir,
        )

        dialog = QDialog(self)
        dialog.setWindowTitle("Storage Locations")
        dialog.resize(680, 460)
        layout = QVBoxLayout(dialog)
        details = QPlainTextEdit(format_storage_locations(report))
        details.setAccessibleName("Storage locations")
        details.setReadOnly(True)
        layout.addWidget(details, 1)
        close = QPushButton("Close")
        close.setDefault(True)
        close.clicked.connect(dialog.reject)
        layout.addWidget(close, alignment=Qt.AlignmentFlag.AlignRight)
        return dialog

    def on_storage_locations(self) -> None:
        dialog = self.create_storage_locations_dialog()
        dialog.exec()
        dialog.deleteLater()

    def create_saves_dialog(self, *, focus_game_backups: bool = False) -> SavesBackupsDialog:
        game = self._active_game_dir()
        profile = resolve_save_operation_profile(game, self._typed_profile_dir())
        return SavesBackupsDialog(
            game,
            profile,
            focus_game_backups=focus_game_backups,
            parent=self,
        )

    def on_manage_saves(self, *, focus_game_backups: bool = False) -> None:
        try:
            dlg = self.create_saves_dialog(focus_game_backups=focus_game_backups)
        except (OSError, ValueError) as error:
            self._set_status_msg(str(error), "warning")
            return
        dlg.exec()
        for act in dlg.actions_taken:
            self.append_log(act)
        if dlg.actions_taken:
            self._set_status_msg(dlg.actions_taken[-1], "ok")
        self.refresh_state()

    def on_uninstall(self, *, interactive: bool = True, switch_saves: bool = False) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            prof = self._typed_profile_dir()
            restore_vanilla = False
            if switch_saves:
                if QMessageBox.question(
                    self, "Uninstall and Switch Saves",
                    "Uninstall these mods and resume your vanilla saves? The loader will back up the active "
                    "saves before restoring the vanilla set.",
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                ) != QMessageBox.StandardButton.Yes:
                    return
            elif interactive:
                plan = inspect_uninstall_plan(game, profile_dir=prof)
                if plan.mismatched_saves and plan.vanilla_baseline_id:
                    box = QMessageBox(self)
                    box.setWindowTitle("Uninstall (Vanilla) — Save Transfer")
                    box.setIcon(QMessageBox.Icon.Question)
                    box.setText(plan.summary)
                    box.setInformativeText(
                        "Your current modded saves will be safely backed up either way.\n\n"
                        "• Swap to Vanilla Saves: stashes modded saves (so they return if you re-apply mods) "
                        "and restores your pre-mod vanilla saves.\n"
                        "• Keep Current Saves: backs up saves and leaves your saves folder unchanged."
                    )
                    swap_btn = box.addButton("Swap to Vanilla Saves", QMessageBox.ButtonRole.AcceptRole)
                    keep_btn = box.addButton("Keep Current Saves", QMessageBox.ButtonRole.ActionRole)
                    cancel_btn = box.addButton(QMessageBox.StandardButton.Cancel)
                    box.setDefaultButton(swap_btn)
                    box.exec()
                    clicked = box.clickedButton()
                    if clicked == cancel_btn:
                        return
                    restore_vanilla = clicked == swap_btn

            uninstall_kwargs: dict[str, object] = {"profile_dir": prof}
            if restore_vanilla:
                uninstall_kwargs["restore_vanilla_saves"] = True
            if switch_saves:
                uninstall_kwargs["switch_saves"] = True
            res = uninstall_from_steam(game, self.data_dir, **uninstall_kwargs)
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
                self.append_log("Removed runtime host and all managed mods. Game is pure vanilla (saves untouched).")
                self._set_status_msg("Uninstalled mods (vanilla — saves untouched).", "info")
        except Exception as err:
            self.append_log(f"Uninstall failed: {err}")
            self._set_status_msg(f"Uninstall failed: {err}", "error")
        self.refresh_state()

    def on_open_game(self) -> None:
        raw = self.game_edit.text().strip()
        if raw:
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(Path(raw).expanduser().resolve())))

    def on_open_log(self) -> None:
        raw = self.game_edit.text().strip()
        if raw:
            log = Path(raw).expanduser().resolve() / LOG_FILENAME
            if log.is_file():
                QDesktopServices.openUrl(QUrl.fromLocalFile(str(log)))

    def on_export_diagnostics(self) -> None:
        raw = self.game_edit.text().strip()
        if not raw:
            self._set_status_msg("Select the Dirt Town game folder first.", "warning")
            return
        chosen, _ = QFileDialog.getSaveFileName(
            self,
            "Save Offline Diagnostics Bundle",
            default_diagnostics_filename(),
            "ZIP archives (*.zip)",
        )
        if not chosen:
            return
        try:
            res = export_diagnostics_bundle(
                Path(raw),
                self.kit_dir,
                self.data_dir,
                self.loader_dir,
                Path(chosen),
                profile_dir=self._active_profile_dir(),
            )
            self.append_log(
                f"Exported offline diagnostics ZIP ({len(res.files_included)} files, "
                f"{res.redactions_total} sensitive items scrubbed, self-audit PASS): {res.zip_path}"
            )
            self._set_status_msg(
                f"Exported offline diagnostics ({res.redactions_total} sensitive items scrubbed).", "ok"
            )
            findings_preview = "\n".join(f"• {f}" for f in res.findings[:6])
            QMessageBox.information(
                self,
                "Offline Diagnostics Exported",
                f"Saved scrubbed support bundle (100% offline — nothing was uploaded):\n{res.zip_path}\n\n"
                f"Files included: {len(res.files_included)} | Sensitive items scrubbed: {res.redactions_total} (Self-audit: PASS)\n"
                f"Never included: save files, Steam login files, screenshots, vendor DLLs.\n\n"
                f"Quick findings:\n{findings_preview}",
            )
        except Exception as err:
            self.append_log(f"Diagnostics export failed: {err}")
            self._set_status_msg(f"Diagnostics export failed: {err}", "error")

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

                steam.monitor_launch(request, QTimer.singleShot, failed)
        except Exception as err:
            self.append_log(f"Launch failed: {err}")
            self._set_status_msg(f"Launch failed: {err}", "error")


def _create_application(data_dir: Path) -> QApplication:
    # Qt samples the global scale at startup and already handles per-monitor DPI.
    # Restore the environment so Steam and other child processes never inherit our zoom.
    percent = load_ui_scale(data_dir)
    if percent == 100:
        return QApplication([])
    previous = os.environ.get("QT_SCALE_FACTOR")
    os.environ["QT_SCALE_FACTOR"] = str(percent / 100)
    try:
        return QApplication([])
    finally:
        if previous is None:
            os.environ.pop("QT_SCALE_FACTOR", None)
        else:
            os.environ["QT_SCALE_FACTOR"] = previous


def run(
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    initial_paths: list[Path] | None = None,
) -> int:
    app = _create_application(data_dir)
    app.setStyle(_LoaderStyle())
    app.setApplicationName("Dirt Town Native Mod Loader")
    win = Window(
        kit_dir,
        data_dir,
        loader_dir,
        initial_paths=initial_paths,
        defer_initial_refresh=True,
    )
    win.show()
    return app.exec()
