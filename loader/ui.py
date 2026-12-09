"""PySide6 multi-mod desktop GUI for Dirt Town Native Mod Loader (v0.5.0)."""

from __future__ import annotations

import json
from pathlib import Path
import sys

try:
    import tomllib  # Python 3.11+
except ImportError:  # pragma: no cover - Python 3.10 fallback
    tomllib = None  # type: ignore[assignment]

from PySide6.QtCore import QEvent, QObject, QRect, QRectF, QSettings, QSize, QUrl, Qt
from PySide6.QtGui import (
    QColor,
    QDesktopServices,
    QDragEnterEvent,
    QDragLeaveEvent,
    QDropEvent,
    QFont,
    QFontDatabase,
    QFontMetrics,
    QPainter,
    QPainterPath,
    QPen,
)
from PySide6.QtWidgets import (
    QApplication,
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
    QMessageBox,
    QPlainTextEdit,
    QProxyStyle,
    QPushButton,
    QScrollArea,
    QSizePolicy,
    QSplitter,
    QSplitterHandle,
    QStyle,
    QStyleOption,
    QStyleOptionViewItem,
    QStyledItemDelegate,
    QVBoxLayout,
    QWidget,
)

from core import (
    HOST_DLL_NAME,
    INGAME_CONTROL_ID,
    LOG_FILENAME,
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
from theme import KIND_BADGE_COLORS, STYLE

LABEL_COL_WIDTH = 104
DEFAULT_PROFILE_LABEL = "Default"
ROLE_INCOMPATIBLE = Qt.ItemDataRole.UserRole + 1
ROLE_CONFLICT_NAMES = Qt.ItemDataRole.UserRole + 2
ROLE_MOD_KIND = Qt.ItemDataRole.UserRole + 3


def _fixed_font(base: QFont, point_size: float = 8.8) -> QFont:
    font = QFont(base)
    fixed = QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont)
    if fixed.family():
        font.setFamily(fixed.family())
    font.setPointSizeF(point_size)
    return font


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
    has_modified = any(i.code == "modified_exe" for i in st.health_issues)
    if has_modified:
        return f"Runtime Host ABI v1 · {branch_title or 'Steam'} · Modified EXE"
    return f"Runtime Host ABI v1 · {branch_title or 'Unknown'} · Survival Mode"


def _format_issue_copy(issue: GameHealthIssue, st: GameStatus) -> tuple[str, str]:
    """Return concise player-facing (title, detail) for contextual health banner rows."""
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
        mid = w // 2
        p.fillRect(0, 0, mid, h, QColor("#181818"))
        p.fillRect(mid, 0, w - mid, h, QColor("#1e1e1e"))
        p.fillRect(mid, 0, 1, h, QColor("#585858") if self._hovered else QColor("#2c2c2c"))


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
    """Draws clear high-contrast vector checkboxes, subtle category pills, conflict dimming, and clean focus cues."""

    def sizeHint(self, option, index) -> QSize:  # noqa: N802
        return QSize(option.rect.width(), 38)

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

        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        row_rect = opt.rect.adjusted(2, 2, -2, -2)

        # Row background + subtle left accent bar
        bg: QColor | None = None
        accent: QColor | None = None
        if selected:
            if incompatible:
                bg = QColor("#2a2222")
                accent = QColor("#a3756c")
            else:
                bg = QColor("#2a362f") if checked else QColor("#2c2c2c")
                accent = QColor("#8fc29d") if checked else QColor("#8a8a8a")
        elif hovered:
            if incompatible:
                bg = QColor("#211c1c")
            else:
                bg = QColor("#232d27") if checked else QColor("#222222")
        elif checked:
            bg = QColor("#1d231f")
        elif incompatible:
            bg = QColor("#181616")

        if bg is not None:
            border_pen = QPen(QColor("#5b6b61" if checked else "#5a5a5a"), 1.0) if (selected and focused) else Qt.PenStyle.NoPen
            painter.setPen(border_pen)
            painter.setBrush(bg)
            painter.drawRoundedRect(QRectF(row_rect), 5.0, 5.0)

        if accent is not None:
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(accent)
            painter.drawRoundedRect(QRectF(row_rect.left() + 1.0, row_rect.top() + 6, 3.0, row_rect.height() - 12), 1.5, 1.5)

        # Paint 20x20 checkbox centered over Qt's 24x24 native hit-test indicator rect
        chk_rect = style.subElementRect(QStyle.SubElement.SE_ItemViewItemCheckIndicator, opt, widget)
        if not chk_rect.isValid() or chk_rect.width() < 8:
            cx, cy = row_rect.left() + 20.0, float(row_rect.center().y())
        else:
            cx = max(float(chk_rect.center().x()), row_rect.left() + 19.0)
            cy = float(chk_rect.center().y())
        box = QRectF(cx - 10.0, cy - 10.0, 20.0, 20.0)

        if checked:
            painter.setPen(QPen(QColor("#8fc29d"), 1.35))
            painter.setBrush(QColor("#2c4a37"))
            painter.drawRoundedRect(box, 4.0, 4.0)
            check_pen = QPen(QColor("#eff7f1"), 2.35, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
            painter.setPen(check_pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            path = QPainterPath()
            path.moveTo(box.left() + 4.4, box.top() + 10.4)
            path.lineTo(box.left() + 8.5, box.top() + 14.5)
            path.lineTo(box.left() + 15.6, box.top() + 5.8)
            painter.drawPath(path)
        else:
            if incompatible:
                border_col = QColor("#574946") if hovered else QColor("#3e3838")
                fill_col = QColor("#111010")
            else:
                border_col = QColor("#989898") if hovered else QColor("#646464")
                fill_col = QColor("#141414")
            painter.setPen(QPen(border_col, 1.25))
            painter.setBrush(fill_col)
            painter.drawRoundedRect(box, 4.0, 4.0)

        text_left = int(box.right()) + 10
        pill_font = QFont(opt.font)
        pill_font.setPointSizeF(7.5)
        pill_font.setWeight(QFont.Weight.DemiBold)
        pfm = QFontMetrics(pill_font)
        pill_h = 18
        pill_y = row_rect.top() + (row_rect.height() - pill_h) // 2
        right_edge = row_rect.right() - 6

        def draw_pill(right_x: int, text: str, bg_hex: str, border_hex: str, fg_hex: str) -> int:
            pw = pfm.horizontalAdvance(text) + 11
            rect = QRectF(float(right_x - pw), float(pill_y), float(pw), float(pill_h))
            painter.setPen(QPen(QColor(border_hex), 1.0))
            painter.setBrush(QColor(bg_hex))
            painter.drawRoundedRect(rect, 3.0, 3.0)
            painter.setFont(pill_font)
            painter.setPen(QColor(fg_hex))
            painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, text)
            return right_x - pw - 5

        kind_bg, kind_border, kind_fg = KIND_BADGE_COLORS.get(mod_kind, KIND_BADGE_COLORS["plugin"])
        if incompatible:
            # Show Conflict pill and keep the kind pill as well whenever at least 84px remains for the mod name.
            conflict_w = pfm.horizontalAdvance("Conflict") + 11
            kind_w = pfm.horizontalAdvance(kind_label) + 11
            if (right_edge - conflict_w - kind_w - 10) - text_left >= 84:
                right_edge = draw_pill(right_edge, kind_label, "#201c1c", "#3a3131", "#8d7e7c")
            right_edge = draw_pill(right_edge, "Conflict", "#332222", "#694240", "#d49791")
        else:
            right_edge = draw_pill(right_edge, kind_label, kind_bg, kind_border, kind_fg)

        # Mod name text
        text_rect = QRect(
            text_left,
            row_rect.top(),
            max(16, right_edge - text_left - 3),
            row_rect.height(),
        )
        font = QFont(opt.font)
        font.setPointSizeF(9.8)
        font.setWeight(QFont.Weight.DemiBold if selected else QFont.Weight.Normal)
        painter.setFont(font)
        if incompatible:
            text_col = QColor("#968885") if selected else QColor("#656161")
        elif selected:
            text_col = QColor("#f4f4f4")
        elif checked:
            text_col = QColor("#e6e6e6")
        else:
            text_col = QColor("#a4a4a4")
        painter.setPen(text_col)
        fm = QFontMetrics(font)
        label = str(index.data(Qt.ItemDataRole.DisplayRole) or "")
        painter.drawText(
            text_rect,
            Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter,
            fm.elidedText(label, Qt.TextElideMode.ElideRight, text_rect.width()),
        )
        painter.restore()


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


class Window(QMainWindow):
    def __init__(self, kit_dir: Path, data_dir: Path, loader_dir: Path):
        super().__init__()
        app = QApplication.instance()
        if app is not None and not isinstance(app.style(), _LoaderStyle):
            app.setStyle(_LoaderStyle())

        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self.prefs = QSettings(str(data_dir / "loader.ini"), QSettings.Format.IniFormat)
        self.mods: list[ModPackage] = []
        self.provider_inputs: dict[str, QLineEdit] = {}
        self.overlay_order: list[str] = load_overlay_order(self.data_dir)
        self._last_status: GameStatus | None = None
        self._selected_mod_configs: list[Path] = []
        self._scroll_filters: list[_QuietScrollFilter] = []
        self.health_action_buttons: dict[str, QPushButton] = {}
        self._overlay_conflict_items: list[dict] = []

        self.setWindowTitle("Dirt Town Native Mod Loader")
        self.resize(1060, 720)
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
        pl.setSpacing(4)
        self.profile_combo = _ChevronComboBox(objectName="profileCombo")
        self.profile_combo.setToolTip("Switch between saved mod profiles")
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
        sl.addWidget(profile_bar)

        self.mod_list = QListWidget()
        self.mod_list.setAccessibleName("Imported mods")
        self.mod_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.mod_list.setVerticalScrollMode(QListWidget.ScrollMode.ScrollPerPixel)
        self.mod_list.setTextElideMode(Qt.TextElideMode.ElideRight)
        self.mod_list.setItemDelegate(_ModItemDelegate(self.mod_list))
        self._scroll_filters.append(_QuietScrollFilter(self.mod_list, self.mod_list.verticalScrollBar()))
        sl.addWidget(self.mod_list, 1)

        sb_rule = QFrame(objectName="subRule")
        sl.addWidget(sb_rule)

        self.import_btn = QPushButton("Import Mod ZIP…")
        self.import_btn.setMinimumHeight(32)
        self.import_btn.setToolTip("Import one or more Dirt Town mod ZIPs (or drag & drop .zip files onto this window)")
        self.import_btn.clicked.connect(self.on_import)
        sl.addWidget(self.import_btn)
        splitter.addWidget(self.sidebar)

        # Details Pane inside a borderless scroll area so stacked banners never crush form rows at min height
        details_scroll = QScrollArea(objectName="detailsScroll")
        details_scroll.setFrameShape(QFrame.Shape.NoFrame)
        details_scroll.setWidgetResizable(True)
        details_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        details_scroll.setMinimumWidth(440)
        self._scroll_filters.append(_QuietScrollFilter(details_scroll, details_scroll.verticalScrollBar()))

        pane = QFrame(objectName="details")
        fields = QVBoxLayout(pane)
        fields.setContentsMargins(14, 10, 14, 10)
        fields.setSpacing(7)

        # Selected Mod Header + Category Pill + State Pill + Edit Config Button
        mod_top = QHBoxLayout()
        mod_top.setContentsMargins(0, 0, 0, 0)
        mod_top.setSpacing(6)
        self.mod_title_lbl = _ElidedLabel("Dirt Town Native Mod Loader", objectName="modTitle")
        self.mod_title_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        mod_top.addWidget(self.mod_title_lbl, 1)

        self.mod_kind_pill_lbl = QLabel("", objectName="kindPill")
        self.mod_kind_pill_lbl.setVisible(False)
        mod_top.addWidget(self.mod_kind_pill_lbl)

        self.mod_pill_lbl = QLabel("", objectName="modPill")
        self.mod_pill_lbl.setVisible(False)
        mod_top.addWidget(self.mod_pill_lbl)

        self.edit_config_btn = QPushButton("Edit Config…", objectName="compactBtn")
        self.edit_config_btn.setFixedHeight(24)
        self.edit_config_btn.setVisible(False)
        self.edit_config_btn.setEnabled(False)
        self.edit_config_btn.clicked.connect(self.on_edit_config)
        mod_top.addWidget(self.edit_config_btn)
        fields.addLayout(mod_top)

        self.summary = QLabel("Import or drop one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam.")
        self.summary.setObjectName("summaryText")
        self.summary.setWordWrap(True)
        self.summary.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        fields.addWidget(self.summary)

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
        self.overlay_up_btn.setFixedHeight(24)
        self.overlay_up_btn.setToolTip("Move overlay earlier in load order (lower priority)")
        self.overlay_up_btn.clicked.connect(lambda: self.move_selected_overlay(-1))
        ool.addWidget(self.overlay_up_btn)
        self.overlay_down_btn = QPushButton("▼ Down", objectName="compactBtn")
        self.overlay_down_btn.setFixedHeight(24)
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
        fields.addWidget(self.overlay_box)

        top_rule = QFrame(objectName="subRule")
        fields.addWidget(top_rule)

        # Contextual Install Health & Migration Banner (auto-hidden when clean)
        self.health_banner = QFrame(objectName="healthBanner")
        self.health_layout = QVBoxLayout(self.health_banner)
        self.health_layout.setContentsMargins(10, 7, 10, 7)
        self.health_layout.setSpacing(5)
        self.health_banner.setVisible(False)
        fields.addWidget(self.health_banner)

        # Aligned Steam Configuration Form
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
        game_row = QWidget(objectName="transparent")
        game_row.setFixedHeight(28)
        gl = QHBoxLayout(game_row)
        gl.setContentsMargins(0, 0, 0, 0)
        gl.setSpacing(6)
        gl.addWidget(self.game_edit, 1)
        browse_game = QPushButton("Browse")
        browse_game.setFixedHeight(28)
        browse_game.clicked.connect(self.browse_game)
        gl.addWidget(browse_game)
        self.form.addRow(self._make_form_label("Steam game"), game_row)

        # Optional Profile Folder Row (auto-shown when detected or needed by official/map mods)
        self.profile_edit = QLineEdit(str(self.prefs.value("profile_dir", "")))
        self.profile_edit.setPlaceholderText("Auto-detected Dirt Town profile folder (<AppData>/Dirt Town/<id>)")
        self.profile_row = QWidget(objectName="transparent")
        self.profile_row.setFixedHeight(28)
        prl = QHBoxLayout(self.profile_row)
        prl.setContentsMargins(0, 0, 0, 0)
        prl.setSpacing(6)
        prl.addWidget(self.profile_edit, 1)
        self.browse_profile_btn = QPushButton("Browse")
        self.browse_profile_btn.setFixedHeight(28)
        self.browse_profile_btn.clicked.connect(self.browse_profile)
        prl.addWidget(self.browse_profile_btn)
        self.profile_label = self._make_form_label("Profile folder")
        self.form.addRow(self.profile_label, self.profile_row)
        self._set_profile_row_visible(False)

        if sys.platform.startswith("linux"):
            proton_hint = QLineEdit('WINEDLLOVERRIDES="version=n,b" %command%')
            proton_hint.setReadOnly(True)
            proton_hint.setFixedHeight(28)
            proton_hint.setFont(_fixed_font(self.font(), 8.6))
            proton_hint.setCursorPosition(0)
            proton_hint.setToolTip(
                "Configured automatically in Dirt Town's Proton prefix on Apply/Launch. "
                "Only needed in Steam -> Dirt Town -> Properties -> Launch Options as a manual fallback."
            )
            self.form.addRow(self._make_form_label("Proton option"), proton_hint)

        self.chainload_edit = QLineEdit(str(self.prefs.value("chainload", "")))
        self.chainload_edit.setPlaceholderText("Optional sibling DLLs beside dirttown.exe (e.g. dt_chainload_version.dll)")
        self.chainload_edit.setToolTip(
            "Optional comma-separated Win64 DLL filenames in the game folder to load via [chainload]. "
            "An existing third-party version.dll is automatically preserved as dt_chainload_version.dll."
        )
        chain_row = QWidget(objectName="transparent")
        chain_row.setFixedHeight(28)
        cl = QHBoxLayout(chain_row)
        cl.setContentsMargins(0, 0, 0, 0)
        cl.setSpacing(6)
        cl.addWidget(self.chainload_edit, 1)
        add_chain = QPushButton("Add DLL")
        add_chain.setFixedHeight(28)
        add_chain.clicked.connect(self.browse_chainload)
        cl.addWidget(add_chain)
        self.form.addRow(self._make_form_label("Chainload"), chain_row)

        # Keep status_row directly inside `pane` so game_badge & provider_box share parent coordinates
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

        log_hdr = QLabel("DEPLOYMENT LOG", objectName="section")
        fields.addWidget(log_hdr)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setFont(_fixed_font(self.font(), 8.6))
        self.log.setMinimumHeight(76)
        self.log.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.log.setMaximumBlockCount(250)
        self.log.setPlaceholderText("Deployment log appears here. Stock dirttown.exe is never modified on disk.")
        self._scroll_filters.append(_QuietScrollFilter(self.log, self.log.verticalScrollBar()))
        fields.addWidget(self.log, 1)

        details_scroll.setWidget(pane)
        splitter.addWidget(details_scroll)
        splitter.setSizes([345, 710])
        frame.addWidget(splitter, 1)

        # Uniform-Height Footer Action Bar
        footer = QFrame(objectName="footer")
        actions = QHBoxLayout(footer)
        actions.setContentsMargins(10, 7, 10, 7)
        actions.setSpacing(4)

        self.open_game_btn = QPushButton("Open folder")
        self.open_game_btn.setFixedHeight(30)
        self.open_game_btn.clicked.connect(self.on_open_game)

        self.open_log_btn = QPushButton("Open runtime log")
        self.open_log_btn.setFixedHeight(30)
        self.open_log_btn.clicked.connect(self.on_open_log)

        self.diag_btn = QPushButton("Export diagnostics…")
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
        actions.addWidget(self.diag_btn)
        actions.addWidget(self.uninstall_btn)
        actions.addStretch()
        actions.addWidget(self.apply_btn)
        actions.addWidget(self.launch_btn)
        frame.addWidget(footer)

        self.status = QLabel("Ready.", objectName="message")
        self.status.setWordWrap(True)
        frame.addWidget(self.status)
        self.setCentralWidget(root)

        self.mod_list.currentRowChanged.connect(self.on_select_mod)
        self.mod_list.itemChanged.connect(self.on_checks_changed)
        self.game_edit.textChanged.connect(self.refresh_state)
        self.profile_edit.textChanged.connect(self._on_profile_dir_edited)

        self.refresh_profiles()
        self.reload_mods(restore_ingame=True)
        self.refresh_state()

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
    def _extract_zip_urls(event) -> list[Path]:
        mime = event.mimeData()
        if mime is None or not mime.hasUrls():
            return []
        paths: list[Path] = []
        for url in mime.urls():
            if url.isLocalFile():
                p = Path(url.toLocalFile())
                if p.suffix.lower() == ".zip":
                    paths.append(p)
        return paths

    def dragEnterEvent(self, event: QDragEnterEvent) -> None:  # noqa: N802
        if self._extract_zip_urls(event):
            self._set_drop_highlight(True)
            event.acceptProposedAction()
        else:
            event.ignore()

    def dragLeaveEvent(self, event: QDragLeaveEvent) -> None:  # noqa: N802
        self._set_drop_highlight(False)
        super().dragLeaveEvent(event)

    def dropEvent(self, event: QDropEvent) -> None:  # noqa: N802
        self._set_drop_highlight(False)
        paths = self._extract_zip_urls(event)
        if not paths:
            event.ignore()
            return
        event.acceptProposedAction()
        self.import_zip_paths(paths)

    def _active_game_dir(self) -> Path | None:
        raw = self.game_edit.text().strip()
        if not raw:
            return None
        cand = Path(raw).expanduser()
        return cand if (cand / "dirttown.exe").is_file() else None

    def _explicit_profile_dir(self) -> Path | None:
        raw = self.profile_edit.text().strip()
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
        self.edit_config_btn.setVisible(True)
        self.edit_config_btn.setEnabled(bool(configs))
        if configs:
            preview = ", ".join(p.name for p in configs[:4])
            extra = f" (+{len(configs) - 4} more)" if len(configs) > 4 else ""
            self.edit_config_btn.setToolTip(f"Edit mod configuration file(s): {preview}{extra}")
        else:
            self.edit_config_btn.setToolTip("No editable .toml / .ini config files found for this mod yet")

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

        primary_codes = {"modified_exe", "unknown_build", "foreign_version_dll", "coexisting_winmm"}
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

    def import_foreign_dll(self, dll_name: str = HOST_DLL_NAME) -> ModPackage | None:
        game_dir = self._active_game_dir()
        if game_dir is None:
            self._set_status_msg("Select a valid Dirt Town folder first.", "warning")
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

    def _update_mod_counts_and_header(self) -> None:
        total = len(self.mods)
        enabled_cnt = len(self.enabled_mods())
        self.mod_count_lbl.setText(f"{enabled_cnt} / {total} enabled")
        is_empty = enabled_cnt == 0
        if self.mod_count_lbl.property("empty") != is_empty:
            self.mod_count_lbl.setProperty("empty", is_empty)
            self._repolish(self.mod_count_lbl)

        row = self.mod_list.currentRow()
        if 0 <= row < total:
            mod = self.mods[row]
            item = self.mod_list.item(row)
            checked = bool(item and item.checkState() == Qt.CheckState.Checked)
            incompatible = bool(item and item.data(ROLE_INCOMPATIBLE)) and not checked
            self.mod_title_lbl.setText(mod.name)
            kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
            bg_hex, border_hex, fg_hex = KIND_BADGE_COLORS.get(mod.kind, KIND_BADGE_COLORS["plugin"])
            self.mod_kind_pill_lbl.setText(kind_lbl)
            self.mod_kind_pill_lbl.setStyleSheet(
                f"background: {bg_hex}; border: 1px solid {border_hex}; color: {fg_hex}; "
                "font-size: 10.5px; font-weight: 600; padding: 2px 7px; border-radius: 3px;"
            )
            self.mod_kind_pill_lbl.setVisible(True)
            state_txt = "Enabled" if checked else ("Conflict" if incompatible else "Disabled")
            self.mod_pill_lbl.setText(f"v{mod.version} · {state_txt}")
            self.mod_pill_lbl.setVisible(True)
            if self.mod_pill_lbl.property("enabled") != checked:
                self.mod_pill_lbl.setProperty("enabled", checked)
                self._repolish(self.mod_pill_lbl)
        else:
            self.mod_title_lbl.setText("No mods imported")
            self.mod_kind_pill_lbl.setVisible(False)
            self.mod_pill_lbl.setVisible(False)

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
            item.setData(ROLE_INCOMPATIBLE, is_incompat)
            item.setData(ROLE_CONFLICT_NAMES, conflict_names)
            item.setData(ROLE_MOD_KIND, mod.kind)
            if is_incompat:
                item.setToolTip(
                    f"{mod.name} (v{mod.version}) · {kind_lbl}\n"
                    f"Conflicts with active: {conflict_names} (check to switch)"
                )
            else:
                item.setToolTip(f"{mod.name} (v{mod.version}) · {kind_lbl}")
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
        self.chainload_edit.setText(chain_text)
        self.prefs.setValue("chainload", chain_text)

        known_ids = {m.id for m in self.mods}
        requested = list(rec.get("enabled_ids", ()))
        missing = [mid for mid in requested if mid not in known_ids]
        valid_enabled, notes = reconcile_mod_selection(self.mods, set(requested))
        for note in notes:
            self.append_log(note)
        if missing:
            self.append_log(f"Profile '{name}' skipped missing mod(s): {', '.join(missing)}")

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
        if removed:
            self.append_log(f"Deleted profile '{name}'.")
            self._set_status_msg(f"Deleted profile '{name}'.", "info")
        return removed

    def on_delete_profile(self) -> None:
        self.delete_active_profile()

    def reload_mods(self, select_id: str | None = None, restore_ingame: bool = False) -> None:
        game = self.game_edit.text().strip()
        saved = saved_ingame_choices(Path(game).expanduser()) if restore_ingame and game else {}
        self.mods = discover_mods(self.kit_dir, self.data_dir)
        self.overlay_order = self._effective_overlay_order()

        enabled_so_far: list[ModPackage] = []
        raw_enabled: set[str] = set()
        for mod in self.mods:
            default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far)
            saved_en = saved.get(mod.id, self.prefs.value(f"enabled/{mod.id}", default_en))
            checked = saved_en in (True, "true", "True", 1, "1")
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
            item.setToolTip(f"{mod.name} (v{mod.version}) · {kind_lbl}")
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            checked = mod.id in valid_enabled
            if mod.id in saved or checked != (mod.id in raw_enabled):
                self.prefs.setValue(f"enabled/{mod.id}", checked)
            item.setCheckState(Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked)
            self.mod_list.addItem(item)
        self.mod_list.blockSignals(False)
        self._sync_conflict_states()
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
        self._update_mod_counts_and_header()
        self._refresh_overlay_panel()
        self._refresh_config_button()
        self.rebuild_providers()

    def on_select_mod(self, row: int) -> None:
        if 0 <= row < len(self.mods):
            enabled_ids = {m.id for m in self.enabled_mods()}
            self.summary.setText(format_mod_summary(self.mods[row], mods=self.mods, enabled_ids=enabled_ids))
        else:
            self.summary.setText(
                "No mods imported yet. Click 'Import Mod ZIP…' or drag & drop Dirt Town mod ZIPs onto this window."
            )
        self._update_mod_counts_and_header()
        self._refresh_overlay_panel()
        self._refresh_config_button()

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
        for provider_id, field in self.provider_inputs.items():
            self.prefs.setValue(f"provider/{provider_id}", field.text())
        while self.provider_form.rowCount():
            self.provider_form.removeRow(0)
        self.provider_inputs.clear()

        seen: dict[str, ProviderSpec] = {}
        for mod in self.enabled_mods():
            for spec in mod.providers:
                seen[spec.id] = spec
        for spec in seen.values():
            saved = str(self.prefs.value(f"provider/{spec.id}", ""))
            entry = QLineEdit(saved)
            entry.setPlaceholderText(f"Select local {spec.filename} ({spec.label})")
            entry.setToolTip(f"Expected SHA-256: {spec.sha256}\nOfficial source: {spec.source_url}")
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
        self.refresh_state()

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
            self.prefs.setValue(f"provider/{provider_id}", chosen)

    def browse_game(self) -> None:
        chosen = QFileDialog.getExistingDirectory(self, "Select Steam Dirt Town Folder", self.game_edit.text())
        if chosen:
            self.game_edit.setText(chosen)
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

    def browse_chainload(self) -> None:
        raw_game = self.game_edit.text().strip()
        start_dir = str(Path(raw_game).expanduser()) if raw_game else ""
        chosen, _ = QFileDialog.getOpenFileName(self, "Select Sibling DLL to Chainload", start_dir, "DLL files (*.dll)")
        if not chosen:
            return
        dll_path = Path(chosen).expanduser().resolve()
        if raw_game and dll_path.parent != Path(raw_game).expanduser().resolve():
            self._set_status_msg("Place chainload DLLs directly beside dirttown.exe first.", "warning")
            return
        try:
            existing = parse_chainload_csv(self.chainload_edit.text())
        except ValueError:
            existing = []
        if not any(x.lower() == dll_path.name.lower() for x in existing):
            existing.append(dll_path.name)
        text = ", ".join(existing)
        self.chainload_edit.setText(text)
        self.prefs.setValue("chainload", text)

    def refresh_state(self) -> None:
        raw = self.game_edit.text().strip()
        self.game_edit.setToolTip(raw or "Steamapps/common/Dirt Town")
        self.prefs.setValue("game", raw)
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        self.open_game_btn.setEnabled(has_game)
        self.diag_btn.setEnabled(has_game)
        self.apply_btn.setEnabled(has_game)
        needs_profile = any(m.kind in ("official", "map") for m in self.mods)
        if not has_game:
            self._last_status = None
            self.header_meta_lbl.setText(_format_header_meta(None))
            self._set_badge("Select folder containing dirttown.exe", "warn")
            self._rebuild_health_banner(None)
            self._set_profile_row_visible(needs_profile or bool(self.profile_edit.text().strip()))
            self.uninstall_btn.setEnabled(False)
            self.open_log_btn.setEnabled(False)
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

            if st.profile_dir is not None and not self.profile_edit.text().strip():
                self.profile_edit.blockSignals(True)
                self.profile_edit.setText(str(st.profile_dir))
                self.profile_edit.setToolTip(str(st.profile_dir))
                self.profile_edit.blockSignals(False)
            self._set_profile_row_visible(st.profile_dir is not None or needs_profile or bool(self.profile_edit.text().strip()))

            if st.chainload_dlls and not self.chainload_edit.text().strip():
                self.chainload_edit.setText(", ".join(st.chainload_dlls))
            self._rebuild_health_banner(st)
            self.uninstall_btn.setEnabled(st.host_installed or bool(st.active_mods) or bool(st.active_non_native))
            self.open_log_btn.setEnabled(st.has_log)
        except Exception as err:
            self._last_status = None
            self.header_meta_lbl.setText(_format_header_meta(None))
            self._set_badge(str(err), "error")
            self._rebuild_health_banner(None)
            self.uninstall_btn.setEnabled(False)
            self.open_log_btn.setEnabled(False)
        self._refresh_config_button()

    def _provider_map(self) -> dict[str, Path | None]:
        out: dict[str, Path | None] = {}
        for key, edit in self.provider_inputs.items():
            val = edit.text().strip()
            self.prefs.setValue(f"provider/{key}", val)
            out[key] = Path(val) if val else None
        return out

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
        chosen, _ = QFileDialog.getOpenFileNames(self, "Import Dirt Town Mod ZIPs", "", "Mod archives (*.zip)")
        if not chosen:
            return
        self.import_zip_paths([Path(p) for p in chosen])

    def on_apply(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            selected = self.enabled_mods()
            raw_chain = self.chainload_edit.text().strip()
            self.prefs.setValue("chainload", raw_chain)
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
                self.append_log(f"Applied runtime host (version.dll) + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            else:
                self.append_log(f"Applied [{names}] in survival mode to {game} (without version.dll host).")
            if state.get("skipped_mods"):
                self.append_log(f"Skipped pinned native mod(s) on this build: {', '.join(state['skipped_mods'])}")
            if state.get("chainload_dlls"):
                chain_str = ", ".join(state["chainload_dlls"])
                self.chainload_edit.setText(chain_str)
                self.prefs.setValue("chainload", chain_str)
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
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            res = uninstall_from_steam(game, self.data_dir, profile_dir=self._active_profile_dir())
            notes: list[str] = []
            if res.get("restored_foreign_host"):
                try:
                    rem = [x for x in parse_chainload_csv(self.chainload_edit.text())
                           if x.lower() != PRESERVED_FOREIGN_HOST_NAME.lower()]
                except ValueError:
                    rem = []
                text = ", ".join(rem)
                self.chainload_edit.setText(text)
                self.prefs.setValue("chainload", text)
                notes.append("restored previous third-party version.dll")
            if res.get("restored_foreign_winmm"):
                notes.append("restored previous third-party winmm.dll")
            if notes:
                detail = "; ".join(notes)
                self.append_log(f"Removed managed host and mods ({detail}).")
                self._set_status_msg(f"Uninstalled managed mods ({detail}).", "info")
            else:
                self.append_log("Removed runtime host and all managed mods. Game is pure vanilla.")
                self._set_status_msg("Uninstalled mods (vanilla).", "info")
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
            raw = self.game_edit.text().strip()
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


def run(kit_dir: Path, data_dir: Path, loader_dir: Path) -> int:
    app = QApplication([])
    app.setStyle(_LoaderStyle())
    app.setApplicationName("Dirt Town Native Mod Loader")
    win = Window(kit_dir, data_dir, loader_dir)
    win.show()
    return app.exec()
