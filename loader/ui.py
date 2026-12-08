"""PySide6 multi-mod desktop GUI for Dirt Town Native Mod Loader (v0.4.2)."""

from __future__ import annotations

from pathlib import Path
import sys

from PySide6.QtCore import QEvent, QObject, QPointF, QRect, QRectF, QSettings, QSize, QUrl, Qt
from PySide6.QtGui import (
    QColor,
    QDesktopServices,
    QFont,
    QFontDatabase,
    QFontMetrics,
    QPainter,
    QPainterPath,
    QPen,
)
from PySide6.QtWidgets import (
    QApplication,
    QFileDialog,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QMainWindow,
    QMessageBox,
    QPlainTextEdit,
    QProxyStyle,
    QPushButton,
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
    PRESERVED_FOREIGN_HOST_NAME,
    ModPackage,
    ProviderSpec,
    active_conflicts_for,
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
from theme import STYLE

LABEL_COL_WIDTH = 104
ROLE_INCOMPATIBLE = Qt.ItemDataRole.UserRole + 1
ROLE_CONFLICT_NAMES = Qt.ItemDataRole.UserRole + 2


def _fixed_font(base: QFont, point_size: float = 8.8) -> QFont:
    font = QFont(base)
    fixed = QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont)
    if fixed.family():
        font.setFamily(fixed.family())
    font.setPointSizeF(point_size)
    return font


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
    """Draws clear high-contrast vector checkboxes, conflict dimming, and clean focus cues."""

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

        badge_reserve = 0
        if incompatible:
            badge_font = QFont(opt.font)
            badge_font.setPointSizeF(7.8)
            badge_font.setWeight(QFont.Weight.Medium)
            bfm = QFontMetrics(badge_font)
            badge_text = "Conflict"
            bw = bfm.horizontalAdvance(badge_text) + 12
            badge_reserve = bw + 8
            badge_rect = QRect(row_rect.right() - bw - 6, row_rect.top() + 9, bw, row_rect.height() - 18)
            painter.setFont(badge_font)
            painter.setPen(QColor("#a88982"))
            painter.drawText(badge_rect, Qt.AlignmentFlag.AlignCenter, badge_text)

        # Mod name text
        text_left = int(box.right()) + 10
        text_rect = QRect(
            text_left,
            row_rect.top(),
            max(16, row_rect.right() - text_left - 8 - badge_reserve),
            row_rect.height(),
        )
        font = QFont(opt.font)
        font.setPointSizeF(10.0)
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
        self._scroll_filters: list[_QuietScrollFilter] = []

        self.setWindowTitle("Dirt Town Native Mod Loader")
        self.resize(1040, 700)
        self.setMinimumSize(780, 580)
        self.setStyleSheet(STYLE)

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
        hl.addWidget(QLabel(f"Runtime Host ABI v1 · Build {steam.BUILD}", objectName="headerMeta"))
        frame.addWidget(header)

        # Integrated 2-Pane Body Splitter
        splitter = _ThinSplitter(Qt.Orientation.Horizontal)

        sidebar = QFrame(objectName="sidebar")
        sidebar.setMinimumWidth(260)
        sidebar.setMaximumWidth(420)
        sl = QVBoxLayout(sidebar)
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
        self.import_btn.clicked.connect(self.on_import)
        sl.addWidget(self.import_btn)
        splitter.addWidget(sidebar)

        # Details Pane
        pane = QFrame(objectName="details")
        pane.setMinimumWidth(420)
        fields = QVBoxLayout(pane)
        fields.setContentsMargins(14, 10, 14, 10)
        fields.setSpacing(7)

        # Selected Mod Header + Summary
        mod_top = QHBoxLayout()
        mod_top.setContentsMargins(0, 0, 0, 0)
        mod_top.setSpacing(8)
        self.mod_title_lbl = _ElidedLabel("Dirt Town Native Mod Loader", objectName="modTitle")
        self.mod_title_lbl.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        mod_top.addWidget(self.mod_title_lbl, 1)
        self.mod_pill_lbl = QLabel("", objectName="modPill")
        self.mod_pill_lbl.setVisible(False)
        mod_top.addWidget(self.mod_pill_lbl)
        fields.addLayout(mod_top)

        self.summary = QLabel("Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam.")
        self.summary.setObjectName("summaryText")
        self.summary.setWordWrap(True)
        self.summary.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
        fields.addWidget(self.summary)

        top_rule = QFrame(objectName="subRule")
        fields.addWidget(top_rule)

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
        gl = QHBoxLayout(game_row)
        gl.setContentsMargins(0, 0, 0, 0)
        gl.setSpacing(6)
        gl.addWidget(self.game_edit, 1)
        browse_game = QPushButton("Browse")
        browse_game.setFixedHeight(28)
        browse_game.clicked.connect(self.browse_game)
        gl.addWidget(browse_game)
        self.form.addRow(self._make_form_label("Steam game"), game_row)

        if sys.platform.startswith("linux"):
            proton_hint = QLineEdit('WINEDLLOVERRIDES="version=n,b" %command%')
            proton_hint.setReadOnly(True)
            proton_hint.setFont(_fixed_font(self.font(), 8.6))
            proton_hint.setCursorPosition(0)
            proton_hint.setToolTip(
                "Configured automatically in Dirt Town's Proton prefix on Apply/Launch. "
                "Only needed in Steam -> Dirt Town -> Properties -> Launch Options as a manual fallback."
            )
            self.form.addRow(self._make_form_label("Proton option"), proton_hint)

        self.chainload_edit = QLineEdit(str(self.prefs.value("chainload", "")))
        self.chainload_edit.setPlaceholderText("Optional sibling DLLs beside dirttown.exe (e.g. veilednet_version.dll)")
        self.chainload_edit.setToolTip(
            "Optional comma-separated Win64 DLL filenames in the game folder to load via [chainload]. "
            "An existing third-party version.dll is automatically preserved as dt_chainload_version.dll."
        )
        chain_row = QWidget()
        cl = QHBoxLayout(chain_row)
        cl.setContentsMargins(0, 0, 0, 0)
        cl.addWidget(self.chainload_edit, 1)
        add_chain = QPushButton("Add DLL")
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
        self.log.setMinimumHeight(44)
        self.log.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.log.setMaximumBlockCount(200)
        self.log.setPlaceholderText("Deployment log appears here. Stock dirttown.exe is never modified on disk.")
        self._scroll_filters.append(_QuietScrollFilter(self.log, self.log.verticalScrollBar()))
        fields.addWidget(self.log, 1)

        splitter.addWidget(pane)
        splitter.setSizes([330, 705])
        frame.addWidget(splitter, 1)

        # Uniform-Height Footer Action Bar
        footer = QFrame(objectName="footer")
        actions = QHBoxLayout(footer)
        actions.setContentsMargins(10, 8, 10, 8)
        actions.setSpacing(5)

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
        self.reload_mods(restore_ingame=True)
        self.refresh_state()

    def _make_form_label(self, text: str) -> QLabel:
        lbl = _ElidedLabel(text, objectName="formLabel")
        lbl.setFixedWidth(LABEL_COL_WIDTH)
        lbl.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        return lbl

    def _repolish(self, widget: QWidget) -> None:
        widget.style().unpolish(widget)
        widget.style().polish(widget)
        widget.update()

    def _set_status_msg(self, text: str, severity: str = "info") -> None:
        self.status.setText(text)
        if self.status.property("severity") != severity:
            self.status.setProperty("severity", severity)
            self._repolish(self.status)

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
            state_txt = "Enabled" if checked else ("Conflict" if incompatible else "Disabled")
            self.mod_pill_lbl.setText(f"v{mod.version} · {state_txt}")
            self.mod_pill_lbl.setVisible(True)
            if self.mod_pill_lbl.property("enabled") != checked:
                self.mod_pill_lbl.setProperty("enabled", checked)
                self._repolish(self.mod_pill_lbl)
        else:
            self.mod_title_lbl.setText("No mods imported")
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
            item.setData(ROLE_INCOMPATIBLE, is_incompat)
            item.setData(ROLE_CONFLICT_NAMES, conflict_names)
            if is_incompat:
                item.setToolTip(f"{mod.name} (v{mod.version})\nConflicts with active: {conflict_names} (check to switch)")
            else:
                item.setToolTip(f"{mod.name} (v{mod.version})")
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

    def reload_mods(self, select_id: str | None = None, restore_ingame: bool = False) -> None:
        game = self.game_edit.text().strip()
        saved = saved_ingame_choices(Path(game).expanduser()) if restore_ingame and game else {}
        self.mods = discover_mods(self.kit_dir, self.data_dir)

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
            item.setToolTip(f"{mod.name} (v{mod.version})")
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
        self.rebuild_providers()

    def on_select_mod(self, row: int) -> None:
        if 0 <= row < len(self.mods):
            enabled_ids = {m.id for m in self.enabled_mods()}
            self.summary.setText(format_mod_summary(self.mods[row], mods=self.mods, enabled_ids=enabled_ids))
        else:
            self.summary.setText("No mods imported yet. Click 'Import Mod ZIP…' to add Dirt Town plugins.")
        self._update_mod_counts_and_header()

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
            rl = QHBoxLayout(row)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.setSpacing(6)
            rl.addWidget(entry, 1)
            rl.addWidget(pick)
            self.provider_form.addRow(self._make_form_label(spec.filename), row)
            self.provider_inputs[spec.id] = entry
        self.provider_box.setVisible(bool(seen))
        self.refresh_state()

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
            self._set_status_msg("Place chainload DLLs directly beside dirttown.exe first.", "warn")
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
        if not has_game:
            self._set_badge("Select folder containing dirttown.exe", "warn")
            self.uninstall_btn.setEnabled(False)
            self.open_log_btn.setEnabled(False)
            return
        try:
            st = inspect_game(Path(raw), self.kit_dir, self.loader_dir)
            badge_state = ("active" if st.exe_is_stock else "warn") if st.host_installed else ("neutral" if st.exe_is_stock else "warn")
            self._set_badge(format_game_status(st), badge_state)
            if st.chainload_dlls and not self.chainload_edit.text().strip():
                self.chainload_edit.setText(", ".join(st.chainload_dlls))
            self.uninstall_btn.setEnabled(st.host_installed or bool(st.active_mods))
            self.open_log_btn.setEnabled(st.has_log)
        except Exception as err:
            self._set_badge(str(err), "error")
            self.uninstall_btn.setEnabled(False)
            self.open_log_btn.setEnabled(False)

    def _provider_map(self) -> dict[str, Path | None]:
        out: dict[str, Path | None] = {}
        for key, edit in self.provider_inputs.items():
            val = edit.text().strip()
            self.prefs.setValue(f"provider/{key}", val)
            out[key] = Path(val) if val else None
        return out

    def on_import(self) -> None:
        chosen, _ = QFileDialog.getOpenFileName(self, "Import Dirt Town Mod ZIP", "", "Mod archives (*.zip)")
        if not chosen:
            return
        try:
            pkg = import_mod_zip(Path(chosen), self.data_dir)
            if pkg.id != INGAME_CONTROL_ID:
                self.prefs.setValue(f"enabled/{pkg.id}", True)
            self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}).")
            self._set_status_msg(f"Imported {pkg.name} v{pkg.version}.", "ok")
            self.reload_mods(select_id=pkg.id)
        except Exception as err:
            self.append_log(f"Import failed: {err}")
            self._set_status_msg(f"Import failed: {err}", "error")

    def on_apply(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            selected = self.enabled_mods()
            raw_chain = self.chainload_edit.text().strip()
            self.prefs.setValue("chainload", raw_chain)
            chainloads = parse_chainload_csv(raw_chain) if raw_chain else []
            state = deploy_to_steam(
                game, selected, self.kit_dir, self.data_dir, self.loader_dir,
                provider_paths=self._provider_map(),
                chainload_dlls=chainloads,
            )
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            self.append_log(f"Applied runtime host (version.dll) + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            if state.get("chainload_dlls"):
                chain_str = ", ".join(state["chainload_dlls"])
                self.chainload_edit.setText(chain_str)
                self.prefs.setValue("chainload", chain_str)
                self.append_log(f"Chainload enabled via dt_mods.toml: {chain_str}")
            for note in state.get("warnings", ()):
                self.append_log(f"Notice: {note}")
            if sys.platform.startswith("linux"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log('Proton prefix not found yet: launch Dirt Town once and re-apply, or set Steam Launch Option -> WINEDLLOVERRIDES="version=n,b" %command%')
            extra = f" · {len(state['chainload_dlls'])} chainload DLL(s)" if state.get("chainload_dlls") else ""
            self._set_status_msg(f"Applied ({len(state['enabled_mods'])} mod(s) active{extra}). Launch via Steam.", "ok")
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            self._set_status_msg(f"Apply failed: {err}", "error")
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            res = uninstall_from_steam(game, self.data_dir)
            if res.get("restored_foreign_host"):
                try:
                    rem = [x for x in parse_chainload_csv(self.chainload_edit.text())
                           if x.lower() != PRESERVED_FOREIGN_HOST_NAME.lower()]
                except ValueError:
                    rem = []
                text = ", ".join(rem)
                self.chainload_edit.setText(text)
                self.prefs.setValue("chainload", text)
                self.append_log("Removed our version.dll host and managed mods; restored previous third-party version.dll.")
                self._set_status_msg("Uninstalled our mods (previous third-party version.dll restored).", "info")
            else:
                self.append_log("Removed version.dll host and managed mods. Game is pure vanilla.")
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
            self._set_status_msg("Select the Dirt Town game folder first.", "warn")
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
            res = export_diagnostics_bundle(Path(raw), self.kit_dir, self.data_dir, self.loader_dir, Path(chosen))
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
