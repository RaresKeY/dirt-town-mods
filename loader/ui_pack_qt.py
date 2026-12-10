"""PySide6 dialogs for exporting, sharing, and trust-previewing Dirt Town modpacks and presets."""

from __future__ import annotations

from collections.abc import Sequence
import html
from pathlib import Path
import re
from typing import Any
import webbrowser

from PySide6.QtCore import QEvent, QObject, QRectF, QSize, Qt, QTimer
from PySide6.QtGui import QColor, QFont, QFontDatabase, QFontMetrics, QPainter, QPainterPath, QPalette, QPen
from PySide6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QCheckBox,
    QDialog,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMenu,
    QPlainTextEdit,
    QPushButton,
    QRadioButton,
    QScrollArea,
    QSizePolicy,
    QVBoxLayout,
    QWidget,
)

from core import (
    MOD_KIND_LABELS,
    MULTIPLAYER_SHORT_LABELS,
    PROFILE_NAME_RE,
    ModPackage,
)
from packs import (
    ALL_IN_ONE_BUNDLE_URL,
    FIRST_PARTY_MOD_IDS,
    GITHUB_RELEASES_URL,
    PACK_ZIP_SUFFIX,
    PRESET_FILE_SUFFIX,
    SHARE_CODE_PREFIX,
    PackExportResult,
    PackImportResult,
    PackInspection,
    PackModInspection,
    apply_pack_import,
    canonical_mp_scope,
    default_pack_filename,
    export_pack_zip,
    export_preset_json,
    export_share_code,
    inspect_pack,
    is_first_party_mod,
    is_pack_file,
    is_share_code,
    resolve_mod_download_source,
)
from theme import COLORS, KIND_BADGE_COLORS, MP_BADGE_COLORS, STYLE


# Scoped dialog & menu styles layered cleanly on top of theme.STYLE using theme.COLORS.
PACK_DIALOG_STYLE = f"""
QDialog#packDialog {{
    background: {COLORS['background']};
    color: {COLORS['text']};
}}
QCheckBox, QRadioButton {{
    spacing: 7px;
    color: #e4e4e4;
    background: transparent;
    font-size: 12.5px;
}}
QCheckBox:disabled, QRadioButton:disabled {{
    color: #646464;
}}
QFrame#packWarningsBox {{
    background: #1f1c16;
    border: 1px solid #453824;
    border-radius: 4px;
}}
QLabel#packWarningLine {{
    color: {COLORS['warning']};
    font-size: 11.5px;
}}
QScrollArea#packModScroll {{
    background: #1a1a1a;
    border: 1px solid {COLORS['line']};
    border-radius: 4px;
}}
QWidget#packModListBody {{
    background: #1a1a1a;
}}
QFrame#packModRow {{
    background: transparent;
    border: none;
    border-bottom: 1px solid #252525;
}}
QFrame#packModRow[mutedRow="true"] {{
    background: #171717;
}}
QLabel#packModName {{
    color: {COLORS['text']};
    font-size: 12.5px;
    font-weight: 600;
}}
QLabel#packModName[dimmed="true"] {{
    color: #7c7c7c;
}}
QLabel#packModSub {{
    color: {COLORS['muted']};
    font-size: 11px;
}}
QLabel#packBadge {{
    font-size: 10.5px;
    font-weight: 600;
    padding: 1px 6px;
    border-radius: 3px;
}}
QLabel#packDllBadge {{
    font-size: 10px;
    font-weight: 700;
    padding: 1px 5px;
    border-radius: 3px;
    background: #332a1b;
    border: 1px solid #6b5632;
    color: {COLORS['warning']};
}}
QLabel#packHint {{
    color: {COLORS['muted']};
    font-size: 11.5px;
}}
QFrame#packTipBox {{
    background: #1a222b;
    border: 1px solid #2e4359;
    border-radius: 4px;
}}
QLabel#packTipText {{
    color: #c2d6ea;
    font-size: 11.5px;
}}
QFrame#packMissingBanner {{
    background: #281b1a;
    border: 1px solid #6b3b36;
    border-radius: 4px;
}}
QFrame#packMissingBanner[bannerTone="optional"] {{
    background: #241f17;
    border: 1px solid #594626;
}}
QLabel#packMissingTitle {{
    color: #f3c4be;
    font-size: 12.5px;
    font-weight: 700;
}}
QLabel#packMissingTitle[bannerTone="optional"] {{
    color: #efd4a5;
}}
QLabel#packMissingDetail {{
    color: #d9c3c0;
    font-size: 11.5px;
}}
QLabel#packMissingDetail[bannerTone="optional"] {{
    color: #d6c8ad;
}}
QLabel#packSourceLink {{
    color: {COLORS['info']};
    font-size: 11px;
}}
QFrame#packLinkCard {{
    background: #1c1c1c;
    border: 1px solid #303030;
    border-radius: 4px;
}}
QLabel#packLinkUrl {{
    color: {COLORS['info']};
    font-size: 11px;
}}
"""

PACK_MENU_STYLE = f"""
QMenu {{
    background: #202020;
    border: 1px solid #3a3a3a;
    border-radius: 4px;
    padding: 4px 0px;
    color: {COLORS['text']};
    font-size: 12px;
}}
QMenu::item {{
    padding: 5px 16px 5px 12px;
    background: transparent;
}}
QMenu::item:selected {{
    background: #2f2f2f;
    color: #f4f4f4;
}}
QMenu::item:disabled {{
    color: #626262;
}}
QMenu::separator {{
    height: 1px;
    background: #303030;
    margin: 4px 8px;
}}
"""

_CANONICAL_MP_LABELS: dict[str, str] = {
    "all_players": "All Players",
    "client_only": "Client Only",
    "solo_only": "Solo Only",
}

_CANONICAL_MP_PALETTE: dict[str, tuple[str, str, str]] = {
    "all_players": MP_BADGE_COLORS["all_players"],
    "client_only": MP_BADGE_COLORS["client_only"],
    "solo_only": MP_BADGE_COLORS.get("solo_only") or MP_BADGE_COLORS.get("unsynced", MP_BADGE_COLORS["all_players"]),
}

_STATUS_BADGE_META: dict[str, tuple[str, str, str, str]] = {
    # status: (label, bg, border, fg)
    "exact_match": ("Exact Match", "#1c2b23", "#325342", COLORS["checked_accent"]),
    "new_bundled": ("Bundled (New)", "#1d2735", "#354d6b", COLORS["info"]),
    "version_mismatch": ("Version/Hash Diff", "#332a1b", "#6b5632", COLORS["warning"]),
    "missing": ("Missing", "#2f1f1e", "#663b38", COLORS["danger"]),
}

_MODE_HINTS: dict[str, str] = {
    "zip": "Recommended for friends starting from a clean install — bundles selected mod packages into one .dtpack.zip for one-step offline import.",
    "preset": "Lightweight JSON modlist only (no mod files). Receivers install listed mods locally — use a bundled .dtpack.zip for clean installs.",
    "share_code": "Compact DTPACK1: text code referencing mods already installed locally (no mod files). For groups starting from a clean install, export a bundled .dtpack.zip instead.",
}

_CLEAN_INSTALL_TIP_TEXT = (
    "Tip: Share Codes & Presets only reference mods already installed locally. "
    "Export a bundled .dtpack.zip for friends or groups starting from a clean install."
)


def _open_external_url(url: str) -> bool:
    """Open an explicit user-clicked http(s) URL in the default browser (zero background network calls)."""
    clean = str(url or "").strip()
    if not (clean.startswith("https://") or clean.startswith("http://")):
        return False
    return bool(webbrowser.open(clean))


def _mod_is_first_party(mi: Any) -> bool:
    val = getattr(mi, "is_first_party", None)
    if val is not None:
        return bool(val)
    entry = getattr(mi, "entry", None)
    return is_first_party_mod(str(getattr(entry, "id", "") or ""))


def _mod_required_for_coop(mi: Any) -> bool:
    val = getattr(mi, "required_for_coop", None)
    if val is not None:
        return bool(val)
    entry = getattr(mi, "entry", None)
    return canonical_mp_scope(str(getattr(entry, "multiplayer_scope", "") or "")) == "all_players"


def _mod_source_info(mi: Any) -> tuple[str, str]:
    lbl = getattr(mi, "source_label", None)
    url = getattr(mi, "source_url", None)
    if lbl is not None and str(lbl).strip():
        return str(lbl).strip(), str(url or "").strip()
    entry = getattr(mi, "entry", None)
    mid = str(getattr(entry, "id", "") or "")
    hint = str(getattr(entry, "source_hint", "") or "")
    src = resolve_mod_download_source(mid, hint)
    return src.label, src.url


def _extract_missing_groups(
    inspection: Any,
) -> tuple[tuple[Any, ...], tuple[Any, ...], tuple[Any, ...], bool]:
    mods_tuple = tuple(getattr(inspection, "mods", ()) or ())
    raw_missing = getattr(inspection, "missing_mods", None)
    if raw_missing is None:
        missing = tuple(mi for mi in mods_tuple if str(getattr(mi, "status", "")) == "missing")
    else:
        missing = tuple(raw_missing)

    raw_fp = getattr(inspection, "missing_first_party_mods", None)
    if raw_fp is None:
        missing_fp = tuple(mi for mi in missing if _mod_is_first_party(mi))
    else:
        missing_fp = tuple(raw_fp)

    raw_coop = getattr(inspection, "missing_coop_required_mods", None)
    if raw_coop is None:
        missing_coop = tuple(mi for mi in missing if _mod_required_for_coop(mi))
    else:
        missing_coop = tuple(raw_coop)

    can_partial = getattr(inspection, "can_import_partial", None)
    if can_partial is None:
        has_avail = any(str(getattr(mi, "status", "")) != "missing" for mi in mods_tuple)
        has_extra = bool(
            getattr(inspection, "configs", ())
            or getattr(inspection, "overlay_order", ())
            or getattr(inspection, "chainload_dlls", ())
        )
        can_partial = has_avail or has_extra or not missing
    return missing, missing_fp, missing_coop, bool(can_partial)


def _missing_coop_badge_meta(mi: Any) -> tuple[str, str, str, str]:
    """Return (text, bg, border, fg) for a missing mod's co-op requirement badge."""
    if _mod_required_for_coop(mi):
        return ("Co-op Required", "#3a231e", "#7d4338", "#f0a38b")
    entry = getattr(mi, "entry", None)
    scope = canonical_mp_scope(str(getattr(entry, "multiplayer_scope", "") or ""))
    if scope == "client_only":
        return ("Client-only / Optional", "#202730", "#3a495c", "#a3bdd6")
    return ("Optional (Solo Only)", "#262626", "#3e3e3e", "#a8a8a8")


def style_pack_menu(menu: QMenu) -> None:
    """Apply cohesive dark charcoal styling to the Share… dropdown menu."""
    menu.setStyleSheet(PACK_MENU_STYLE)


def _fixed_font(base: QFont, point_size: float = 8.8) -> QFont:
    font = QFont(base)
    fixed = QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont)
    if fixed.family():
        font.setFamily(fixed.family())
    font.setPointSizeF(point_size)
    return font


def _apply_dark_palette(widget: QWidget) -> None:
    """Keep Fusion's native vector checkboxes and radio buttons crisp on dark charcoal surfaces."""
    pal = QPalette(widget.palette())
    pal.setColor(QPalette.ColorRole.Window, QColor(COLORS["background"]))
    pal.setColor(QPalette.ColorRole.WindowText, QColor(COLORS["text"]))
    pal.setColor(QPalette.ColorRole.Base, QColor("#151515"))
    pal.setColor(QPalette.ColorRole.AlternateBase, QColor(COLORS["surface"]))
    pal.setColor(QPalette.ColorRole.Text, QColor("#e8f4eb"))
    pal.setColor(QPalette.ColorRole.Button, QColor(COLORS["control"]))
    pal.setColor(QPalette.ColorRole.ButtonText, QColor(COLORS["text"]))
    pal.setColor(QPalette.ColorRole.Highlight, QColor("#274030"))
    pal.setColor(QPalette.ColorRole.HighlightedText, QColor("#e8f4eb"))
    pal.setColor(QPalette.ColorRole.Mid, QColor("#525252"))
    pal.setColor(QPalette.ColorRole.Dark, QColor("#121212"))
    pal.setColor(QPalette.ColorRole.PlaceholderText, QColor("#747474"))
    widget.setPalette(pal)


def _repolish(widget: QWidget) -> None:
    widget.style().unpolish(widget)
    widget.style().polish(widget)
    widget.update()


class _PackCheckBox(QCheckBox):
    """Crisp 16x16 dark-charcoal vector checkbox matching _ModItemDelegate."""

    _BOX = 16
    _GAP = 8

    def __init__(self, text: str = "", parent: QWidget | None = None) -> None:
        super().__init__(text, parent)
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        self._hovered = False

    def sizeHint(self) -> QSize:  # noqa: N802
        fm = QFontMetrics(self.font())
        h = max(self._BOX + 4, fm.height() + 4)
        txt = self.text()
        if not txt:
            return QSize(self._BOX + 4, h)
        return QSize(self._BOX + self._GAP + fm.horizontalAdvance(txt) + 6, h)

    def minimumSizeHint(self) -> QSize:  # noqa: N802
        return self.sizeHint()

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
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        enabled = self.isEnabled()
        checked = self.isChecked()
        cy = float(self.height()) / 2.0
        box = QRectF(1.5, cy - self._BOX / 2.0, float(self._BOX), float(self._BOX))

        if checked:
            border = QColor("#78ab87" if enabled else "#485e4f")
            fill = QColor("#274030" if enabled else "#1f2b23")
            p.setPen(QPen(border, 1.2))
            p.setBrush(fill)
            p.drawRoundedRect(box, 3.2, 3.2)
            tick = QPen(
                QColor("#e8f4eb" if enabled else "#8ea393"),
                2.0,
                Qt.PenStyle.SolidLine,
                Qt.PenCapStyle.RoundCap,
                Qt.PenJoinStyle.RoundJoin,
            )
            p.setPen(tick)
            p.setBrush(Qt.BrushStyle.NoBrush)
            path = QPainterPath()
            path.moveTo(box.left() + 3.5, box.top() + 8.3)
            path.lineTo(box.left() + 6.7, box.top() + 11.5)
            path.lineTo(box.left() + 12.4, box.top() + 4.7)
            p.drawPath(path)
        else:
            if not enabled:
                border = QColor("#363636")
                fill = QColor("#141414")
            elif self._hovered or self.hasFocus():
                border = QColor("#858585")
                fill = QColor("#1a1a1a")
            else:
                border = QColor("#565656")
                fill = QColor("#151515")
            p.setPen(QPen(border, 1.15))
            p.setBrush(fill)
            p.drawRoundedRect(box, 3.2, 3.2)

        txt = self.text()
        if txt:
            text_rect = QRectF(box.right() + self._GAP, 0.0, max(0.0, self.width() - box.right() - self._GAP), float(self.height()))
            p.setFont(self.font())
            p.setPen(QColor("#e4e4e4" if enabled else "#6a6a6a"))
            p.drawText(text_rect, int(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter), txt)


class _PackRadioButton(QRadioButton):
    """Crisp 16x16 dark-charcoal vector radio button matching the charcoal palette."""

    _DOT = 16
    _GAP = 8

    def __init__(self, text: str = "", parent: QWidget | None = None) -> None:
        super().__init__(text, parent)
        self.setAttribute(Qt.WidgetAttribute.WA_Hover, True)
        self._hovered = False

    def sizeHint(self) -> QSize:  # noqa: N802
        fm = QFontMetrics(self.font())
        h = max(self._DOT + 4, fm.height() + 4)
        return QSize(self._DOT + self._GAP + fm.horizontalAdvance(self.text()) + 6, h)

    def minimumSizeHint(self) -> QSize:  # noqa: N802
        return self.sizeHint()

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
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        enabled = self.isEnabled()
        checked = self.isChecked()
        cy = float(self.height()) / 2.0
        ring = QRectF(1.5, cy - self._DOT / 2.0, float(self._DOT), float(self._DOT))

        if checked:
            border = QColor("#78ab87" if enabled else "#485e4f")
            fill = QColor("#274030" if enabled else "#1f2b23")
            p.setPen(QPen(border, 1.3))
            p.setBrush(fill)
            p.drawEllipse(ring)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#e8f4eb" if enabled else "#8ea393"))
            p.drawEllipse(QRectF(ring.center().x() - 3.2, ring.center().y() - 3.2, 6.4, 6.4))
        else:
            border = QColor("#363636" if not enabled else ("#858585" if (self._hovered or self.hasFocus()) else "#565656"))
            p.setPen(QPen(border, 1.15))
            p.setBrush(QColor("#151515"))
            p.drawEllipse(ring)

        txt = self.text()
        if txt:
            text_rect = QRectF(ring.right() + self._GAP, 0.0, max(0.0, self.width() - ring.right() - self._GAP), float(self.height()))
            p.setFont(self.font())
            p.setPen(QColor("#e4e4e4" if enabled else "#6a6a6a"))
            p.drawText(text_rect, int(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter), txt)


def _format_bytes(num_bytes: int) -> str:
    if num_bytes <= 0:
        return ""
    if num_bytes < 1024:
        return f"{num_bytes} B"
    if num_bytes < 1024 * 1024:
        return f"{num_bytes / 1024.0:.1f} KB"
    return f"{num_bytes / (1024.0 * 1024.0):.1f} MB"


def _format_pack_mode(mode: str, source_kind: str = "") -> str:
    m = (mode or "").strip().lower()
    sk = (source_kind or "").strip().lower()
    if sk == "share_code" or m in ("share_code", "code"):
        return "Share Code"
    if m in ("zip", "bundled", "pack", "modpack", "pack_zip") or sk in ("zip", "pack_zip", "dtpack"):
        return "Modpack ZIP"
    if m in ("preset", "preset_json", "json", "modlist") or sk in ("preset", "preset_json", "json", "dtpreset"):
        return "Modlist Preset"
    return (mode or "Modpack").replace("_", " ").title()


def _has_overwrite_risk(mi: PackModInspection) -> bool:
    risk = getattr(mi, "overwrite_risk", "none")
    if isinstance(risk, bool):
        return risk
    return bool(risk) and str(risk).strip().lower() not in ("none", "false", "0")


def _is_bundled_inspection(inspection: PackInspection) -> bool:
    m = str(getattr(inspection, "mode", "") or "").strip().lower()
    sk = str(getattr(inspection, "source_kind", "") or "").strip().lower()
    if m in ("zip", "bundled", "pack", "modpack", "pack_zip") or sk in ("zip", "pack_zip", "dtpack"):
        return True
    return any(bool(getattr(getattr(mi, "entry", None), "bundled", False)) for mi in (getattr(inspection, "mods", ()) or ()))


def _sanitize_profile_name(raw: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9 _.-]+", "", (raw or "").strip())
    cleaned = re.sub(r"\s+", " ", cleaned).strip(" ._-")[:64]
    if cleaned and PROFILE_NAME_RE.match(cleaned) and cleaned != "Default":
        return cleaned
    return "Imported Pack"


def _compute_export_partition(
    mods: Sequence[ModPackage],
    enabled_ids: set[str],
    *,
    coop_only: bool,
) -> tuple[list[ModPackage], list[ModPackage]]:
    """Return (included_mods, skipped_enabled_mods) reflecting the Co-op Required Only filter."""
    by_id = {m.id: m for m in mods}
    enabled_ordered = [m for m in mods if m.id in enabled_ids]
    if not coop_only:
        return enabled_ordered, []

    included_ids: set[str] = set()
    queue: list[ModPackage] = [
        m for m in enabled_ordered if canonical_mp_scope(m.multiplayer.scope) == "all_players"
    ]
    for m in queue:
        included_ids.add(m.id)

    idx = 0
    while idx < len(queue):
        cur = queue[idx]
        idx += 1
        for req_id in cur.requires:
            req_mod = by_id.get(req_id)
            if req_mod is not None and req_mod.id not in included_ids:
                included_ids.add(req_mod.id)
                queue.append(req_mod)

    included = [m for m in mods if m.id in included_ids]
    skipped = [m for m in enabled_ordered if m.id not in included_ids]
    return included, skipped


class _QuietScrollFilter(QObject):
    """Reveal thin arrowless scrollbars only on hover, drag, or focus."""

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
        _repolish(self._scrollbar)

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


class PackExportDialog(QDialog):
    """Compact dark dialog for exporting a modpack ZIP, modlist preset JSON, or DTPACK1 share code."""

    def __init__(
        self,
        mods: Sequence[ModPackage],
        enabled_ids: Sequence[str] | set[str],
        *,
        default_name: str = "Dirt Town Co-op",
        initial_mode: str = "zip",
        overlay_order: Sequence[str] | None = None,
        chainload_dlls: Sequence[str] | None = None,
        game_dir: Path | None = None,
        profile_dir: Path | None = None,
        kit_dir: Path | None = None,
        data_dir: Path | None = None,
        game_build: str = "",
        steam_branch: str = "",
        author: str = "",
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("packDialog")
        self.setWindowTitle("Export Modpack / Modlist Preset")
        self.setModal(True)
        self.resize(580, 620)
        self.setMinimumSize(480, 500)
        self.setStyleSheet(STYLE + PACK_DIALOG_STYLE)
        _apply_dark_palette(self)

        self._mods: list[ModPackage] = list(mods)
        self._enabled_ids: set[str] = set(enabled_ids)
        self._overlay_order: list[str] | None = list(overlay_order) if overlay_order else None
        self._chainload_dlls: list[str] | None = list(chainload_dlls) if chainload_dlls else None
        self._game_dir = game_dir
        self._profile_dir = profile_dir
        self._kit_dir = kit_dir
        self._data_dir = data_dir
        self._game_build = game_build
        self._steam_branch = steam_branch
        self._author = author
        self._included_mods: list[ModPackage] = []
        self._skipped_mods: list[ModPackage] = []
        self._scroll_filters: list[_QuietScrollFilter] = []
        self.last_export_result: PackExportResult | None = None

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        # Name & Description form
        form = QFormLayout()
        form.setContentsMargins(0, 0, 0, 0)
        form.setHorizontalSpacing(10)
        form.setVerticalSpacing(6)
        form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)

        self.name_edit = QLineEdit((default_name or "").strip() or "Dirt Town Co-op")
        self.name_edit.setPlaceholderText("Pack or preset name (e.g. Friday Co-op)")
        self.name_edit.textChanged.connect(self._sync_action_state)
        form.addRow(QLabel("Pack name", objectName="formLabel"), self.name_edit)

        self.description_edit = QLineEdit()
        self.description_edit.setPlaceholderText("Optional short note for friends (e.g. 4p vehicle co-op)")
        form.addRow(QLabel("Description", objectName="formLabel"), self.description_edit)
        root.addLayout(form)

        root.addWidget(QFrame(objectName="subRule"))

        # Export Mode Selection (vertical stack avoids text truncation at every width)
        root.addWidget(QLabel("EXPORT FORMAT", objectName="section"))

        mode_col = QVBoxLayout()
        mode_col.setContentsMargins(0, 0, 0, 0)
        mode_col.setSpacing(5)
        self.mode_group = QButtonGroup(self)
        self.mode_zip_radio = _PackRadioButton("Modpack ZIP (.dtpack.zip)")
        self.mode_preset_radio = _PackRadioButton("Modlist Preset (.dtpreset.json)")
        self.mode_code_radio = _PackRadioButton("Share Code (DTPACK1:...)")
        self.mode_group.addButton(self.mode_zip_radio, 0)
        self.mode_group.addButton(self.mode_preset_radio, 1)
        self.mode_group.addButton(self.mode_code_radio, 2)
        mode_col.addWidget(self.mode_zip_radio)
        mode_col.addWidget(self.mode_preset_radio)
        mode_col.addWidget(self.mode_code_radio)
        root.addLayout(mode_col)

        self.mode_hint_lbl = QLabel("", objectName="packHint")
        self.mode_hint_lbl.setWordWrap(True)
        root.addWidget(self.mode_hint_lbl)

        self.sharing_tip_box = QFrame(objectName="packTipBox")
        tip_lay = QHBoxLayout(self.sharing_tip_box)
        tip_lay.setContentsMargins(9, 6, 9, 6)
        tip_lay.setSpacing(6)
        self.sharing_tip_lbl = QLabel(_CLEAN_INSTALL_TIP_TEXT, objectName="packTipText")
        self.sharing_tip_lbl.setWordWrap(True)
        tip_lay.addWidget(self.sharing_tip_lbl, 1)
        root.addWidget(self.sharing_tip_box)

        root.addWidget(QFrame(objectName="subRule"))

        # Export Options
        root.addWidget(QLabel("OPTIONS", objectName="section"))

        enabled_mods_now = [m for m in self._mods if m.id in self._enabled_ids]
        has_all_players = any(canonical_mp_scope(m.multiplayer.scope) == "all_players" for m in enabled_mods_now)

        coop_row = QHBoxLayout()
        coop_row.setContentsMargins(0, 0, 0, 0)
        coop_row.setSpacing(8)
        self.coop_only_cb = _PackCheckBox("Co-op Required Only (All Players + deps)")
        self.coop_only_cb.setChecked(has_all_players)
        self.coop_only_cb.setToolTip(
            "Export only mods all players need for multiplayer sync plus their required dependencies, "
            "skipping Client-Only and Solo-Only mods."
        )
        coop_row.addWidget(self.coop_only_cb)
        coop_row.addStretch(1)
        self.coop_preview_lbl = QLabel("", objectName="packHint")
        coop_row.addWidget(self.coop_preview_lbl)
        root.addLayout(coop_row)

        self.omit_media_cb = _PackCheckBox("Omit preview media (smaller co-op ZIP)")
        self.omit_media_cb.setChecked(True)
        self.omit_media_cb.setToolTip("Exclude banner/gallery PNG screenshots to keep co-op ZIP downloads small.")
        root.addWidget(self.omit_media_cb)

        self.include_configs_cb = _PackCheckBox("Include privacy-scrubbed mod configs")
        self.include_configs_cb.setChecked(False)
        self.include_configs_cb.setToolTip(
            "Bundle scrubbed mod config files (paths and account IDs stripped); receivers choose whether to apply them."
        )
        root.addWidget(self.include_configs_cb)

        root.addWidget(QFrame(objectName="subRule"))

        # Included Mods Read-Only Preview
        prev_hdr = QHBoxLayout()
        prev_hdr.setContentsMargins(0, 0, 0, 0)
        prev_hdr.addWidget(QLabel("INCLUDED MODS", objectName="section"))
        prev_hdr.addStretch(1)
        self.preview_count_lbl = QLabel("", objectName="countMeta")
        prev_hdr.addWidget(self.preview_count_lbl)
        root.addLayout(prev_hdr)

        self.preview_box = QPlainTextEdit()
        self.preview_box.setReadOnly(True)
        self.preview_box.setFont(_fixed_font(self.font(), 8.6))
        self.preview_box.setMinimumHeight(68)
        self._scroll_filters.append(_QuietScrollFilter(self.preview_box, self.preview_box.verticalScrollBar()))
        root.addWidget(self.preview_box, 1)

        self.warning_lbl = QLabel("", objectName="packWarningLine")
        self.warning_lbl.setWordWrap(True)
        self.warning_lbl.setVisible(False)
        root.addWidget(self.warning_lbl)

        # Share Code Output Box (visible in Share Code mode)
        self.share_code_box = QWidget(objectName="transparent")
        scl = QVBoxLayout(self.share_code_box)
        scl.setContentsMargins(0, 4, 0, 0)
        scl.setSpacing(4)
        sc_hdr = QHBoxLayout()
        sc_hdr.setContentsMargins(0, 0, 0, 0)
        sc_hdr.addWidget(QLabel("SHARE CODE", objectName="section"))
        sc_hdr.addStretch(1)
        self.share_code_meta_lbl = QLabel("", objectName="packHint")
        sc_hdr.addWidget(self.share_code_meta_lbl)
        scl.addLayout(sc_hdr)

        self.share_code_edit = QPlainTextEdit()
        self.share_code_edit.setReadOnly(True)
        self.share_code_edit.setFont(_fixed_font(self.font(), 8.4))
        self.share_code_edit.setFixedHeight(64)
        self.share_code_edit.setPlaceholderText("Click 'Copy Share Code' to generate a DTPACK1:... code.")
        self._scroll_filters.append(_QuietScrollFilter(self.share_code_edit, self.share_code_edit.verticalScrollBar()))
        scl.addWidget(self.share_code_edit)
        self.share_code_box.setVisible(False)
        root.addWidget(self.share_code_box)

        self.status_lbl = QLabel("", objectName="dialogStatus")
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        # Action Row
        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        btn_row.addStretch(1)
        self.cancel_btn = QPushButton("Cancel")
        self.cancel_btn.setFixedHeight(30)
        self.cancel_btn.clicked.connect(self.reject)
        btn_row.addWidget(self.cancel_btn)

        self.export_btn = QPushButton("Export…", objectName="launch")
        self.export_btn.setFixedHeight(30)
        self.export_btn.clicked.connect(self._on_primary_clicked)
        btn_row.addWidget(self.export_btn)
        root.addLayout(btn_row)

        self.mode_group.idToggled.connect(self._on_mode_changed)
        self.coop_only_cb.toggled.connect(self._update_preview)
        self.omit_media_cb.toggled.connect(self._on_option_mutated)
        self.include_configs_cb.toggled.connect(self._on_option_mutated)

        self.set_mode(initial_mode)
        self._update_preview()

    def current_mode(self) -> str:
        if self.mode_preset_radio.isChecked():
            return "preset"
        if self.mode_code_radio.isChecked():
            return "share_code"
        return "zip"

    def set_mode(self, mode: str) -> None:
        m = (mode or "zip").strip().lower()
        if m in ("preset", "json"):
            self.mode_preset_radio.setChecked(True)
        elif m in ("share_code", "code"):
            self.mode_code_radio.setChecked(True)
        else:
            self.mode_zip_radio.setChecked(True)
        self._sync_mode_ui()

    def _on_mode_changed(self, _btn_id: int, checked: bool) -> None:
        if checked:
            self._sync_mode_ui()

    def _on_option_mutated(self) -> None:
        if self.current_mode() == "share_code" and self.share_code_edit.toPlainText():
            self.share_code_meta_lbl.setText("Options changed — click 'Copy Share Code' to refresh")

    def _sync_mode_ui(self) -> None:
        mode = self.current_mode()
        is_zip = mode == "zip"
        is_code = mode == "share_code"
        self.omit_media_cb.setEnabled(is_zip)
        self.omit_media_cb.setVisible(is_zip)
        self.share_code_box.setVisible(is_code)
        self.mode_hint_lbl.setText(_MODE_HINTS.get(mode, ""))
        self.export_btn.setText("Copy Share Code" if is_code else "Export…")
        if self.layout() is not None:
            self.layout().activate()
        min_h = self.minimumSizeHint().height()
        if min_h > self.height():
            self.resize(self.width(), min_h)
        self._sync_action_state()

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        if self.status_lbl.property("severity") != severity:
            self.status_lbl.setProperty("severity", severity)
            _repolish(self.status_lbl)

    def _update_preview(self) -> None:
        coop_only = self.coop_only_cb.isChecked()
        included, skipped = _compute_export_partition(self._mods, self._enabled_ids, coop_only=coop_only)
        self._included_mods = included
        self._skipped_mods = skipped

        # Live co-op filter count breakdown
        if coop_only and skipped:
            c_cnt = sum(1 for m in skipped if canonical_mp_scope(m.multiplayer.scope) == "client_only")
            s_cnt = sum(1 for m in skipped if canonical_mp_scope(m.multiplayer.scope) == "solo_only")
            other_cnt = len(skipped) - c_cnt - s_cnt
            skip_parts: list[str] = []
            if c_cnt:
                skip_parts.append(f"{c_cnt} Client Only")
            if s_cnt:
                skip_parts.append(f"{s_cnt} Solo Only")
            if other_cnt:
                skip_parts.append(f"{other_cnt} other")
            self.coop_preview_lbl.setText(f"{len(included)} included · skips {', '.join(skip_parts)}")
        elif included:
            self.coop_preview_lbl.setText(f"{len(included)} mod(s) will be exported")
        else:
            self.coop_preview_lbl.setText("0 mods matched")

        self.preview_count_lbl.setText(f"{len(included)} mod(s)")
        is_empty = len(included) == 0
        if self.preview_count_lbl.property("empty") != is_empty:
            self.preview_count_lbl.setProperty("empty", is_empty)
            _repolish(self.preview_count_lbl)

        if included:
            lines: list[str] = []
            for mod in included:
                kind_lbl = MOD_KIND_LABELS.get(mod.kind, mod.kind)
                canon = canonical_mp_scope(mod.multiplayer.scope)
                mp_lbl = _CANONICAL_MP_LABELS.get(canon, mod.multiplayer.short_label)
                tags = [kind_lbl, mp_lbl]
                if mod.is_plugin or mod.kind in ("proxy_version", "proxy_winmm"):
                    tags.append("DLL")
                if mod.providers:
                    tags.append("Vendor DLL")
                lines.append(f"• {mod.name} v{mod.version}  [{', '.join(tags)}]")
            self.preview_box.setPlainText("\n".join(lines))
        elif not self._enabled_ids:
            self.preview_box.setPlainText("No mods are currently checked in the sidebar.")
        else:
            self.preview_box.setPlainText(
                "No checked mods match 'Co-op Required Only'. Uncheck the filter above to export all checked mods."
            )

        warnings: list[str] = []
        provider_mods = [m for m in included if m.providers]
        if provider_mods:
            names = ", ".join(m.id for m in provider_mods)
            warnings.append(
                f"Vendor DLLs are never bundled ({names}) — friends must supply their own local vendor DLLs."
            )
        solo_mods = [m for m in included if canonical_mp_scope(m.multiplayer.scope) == "solo_only"]
        if solo_mods:
            names = ", ".join(m.id for m in solo_mods)
            warnings.append(f"Includes Solo-Only mod(s) ({names}) which do not sync in co-op.")
        if warnings:
            self.warning_lbl.setText("\n".join(f"Note: {w}" for w in warnings))
            self.warning_lbl.setVisible(True)
        else:
            self.warning_lbl.setText("")
            self.warning_lbl.setVisible(False)

        self._on_option_mutated()
        self._sync_action_state()

    def _sync_action_state(self) -> None:
        has_name = bool(self.name_edit.text().strip())
        has_mods = bool(self._included_mods)
        self.export_btn.setEnabled(has_name and has_mods)

    def included_mod_ids(self) -> list[str]:
        return [m.id for m in self._included_mods]

    def skipped_mod_ids(self) -> list[str]:
        return [m.id for m in self._skipped_mods]

    def share_code_text(self) -> str:
        return self.share_code_edit.toPlainText().strip()

    def export_options(self) -> dict[str, Any]:
        return {
            "name": self.name_edit.text().strip(),
            "description": self.description_edit.text().strip(),
            "mode": self.current_mode(),
            "coop_only": self.coop_only_cb.isChecked(),
            "omit_media": self.omit_media_cb.isChecked(),
            "include_configs": self.include_configs_cb.isChecked(),
            "included_mod_ids": self.included_mod_ids(),
            "skipped_mod_ids": self.skipped_mod_ids(),
        }

    def generate_share_code(self) -> PackExportResult | None:
        opts = self.export_options()
        if not opts["name"]:
            self._set_dialog_status("Enter a pack name first.", "warning")
            return None
        if not self._included_mods:
            self._set_dialog_status("No mods selected to export.", "warning")
            return None
        try:
            res = export_share_code(
                opts["name"],
                self._mods,
                sorted(self._enabled_ids),
                overlay_order=self._overlay_order,
                chainload_dlls=self._chainload_dlls,
                coop_only=opts["coop_only"],
                include_configs=opts["include_configs"],
                game_dir=self._game_dir,
                profile_dir=self._profile_dir,
                kit_dir=self._kit_dir,
                data_dir=self._data_dir,
                game_build=self._game_build,
                steam_branch=self._steam_branch,
                description=opts["description"],
                author=self._author,
            )
        except Exception as err:
            self._set_dialog_status(f"Failed to generate share code: {err}", "error")
            return None

        code = str(getattr(res, "share_code", "") or "")
        self.last_export_result = res
        self.share_code_edit.setPlainText(code)
        self.share_code_meta_lbl.setText(f"{getattr(res, 'mod_count', len(self._included_mods))} mod(s) · {len(code)} chars")
        clipboard = QApplication.clipboard()
        if clipboard is not None:
            clipboard.setText(code)
        self.cancel_btn.setText("Close")
        self._set_dialog_status(
            f"Copied {SHARE_CODE_PREFIX} share code to clipboard ({len(code)} chars).",
            "ok",
        )
        return res

    def _on_primary_clicked(self) -> None:
        if not self.name_edit.text().strip():
            self._set_dialog_status("Enter a pack name first.", "warning")
            return
        if not self._included_mods:
            self._set_dialog_status("No mods selected to export.", "warning")
            return
        if self.current_mode() == "share_code":
            self.generate_share_code()
            return
        self.accept()


class MissingFirstPartyModsDialog(QDialog):
    """Modal dark dialog listing missing first-party Dirt Town mods with official download links."""

    def __init__(
        self,
        missing_mods: Sequence[PackModInspection | Any],
        *,
        pack_name: str = "",
        other_missing_count: int = 0,
        all_in_one_url: str = ALL_IN_ONE_BUNDLE_URL,
        releases_url: str = GITHUB_RELEASES_URL,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("packDialog")
        self.setWindowTitle("Missing Dirt Town Mods")
        self.setModal(True)
        self.resize(620, 560)
        self.setMinimumSize(460, 380)
        self.setStyleSheet(STYLE + PACK_DIALOG_STYLE)
        _apply_dark_palette(self)

        self.missing_mods: tuple[Any, ...] = tuple(missing_mods)
        self.pack_name = (pack_name or "").strip()
        self.other_missing_count = max(0, int(other_missing_count))
        self.all_in_one_url = str(all_in_one_url or ALL_IN_ONE_BUNDLE_URL)
        self.releases_url = str(releases_url or GITHUB_RELEASES_URL)
        self._scroll_filters: list[_QuietScrollFilter] = []
        self.mod_rows: list[dict[str, Any]] = []

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        # Header
        hdr_row = QHBoxLayout()
        hdr_row.setContentsMargins(0, 0, 0, 0)
        hdr_row.setSpacing(8)
        badge = QLabel("FIRST-PARTY MODS", objectName="severityTag")
        badge.setProperty("severity", "warn")
        badge.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        hdr_row.addWidget(badge, 0, Qt.AlignmentFlag.AlignVCenter)
        self.title_lbl = QLabel("Missing Official Dirt Town Mods", objectName="modTitle")
        self.title_lbl.setWordWrap(True)
        hdr_row.addWidget(self.title_lbl, 1)
        root.addLayout(hdr_row)

        # Scrollable main body so long lists and wrapped text never clip footer buttons at high DPI
        self.content_scroll = QScrollArea(objectName="packModScroll")
        self.content_scroll.setWidgetResizable(True)
        self.content_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.content_scroll.setFrameShape(QFrame.Shape.NoFrame)
        self._scroll_filters.append(_QuietScrollFilter(self.content_scroll, self.content_scroll.verticalScrollBar()))

        scroll_body = QWidget(objectName="packModListBody")
        body = QVBoxLayout(scroll_body)
        body.setContentsMargins(10, 10, 10, 10)
        body.setSpacing(8)

        coop_cnt = sum(1 for mi in self.missing_mods if _mod_required_for_coop(mi))
        if self.pack_name:
            intro = (
                f"Share code / pack '{self.pack_name}' references {len(self.missing_mods)} official "
                f"Dirt Town mod(s) that are not installed locally"
            )
        else:
            intro = (
                f"This share code references {len(self.missing_mods)} official Dirt Town mod(s) "
                "that are not installed locally"
            )
        if coop_cnt:
            intro += f" ({coop_cnt} required for co-op)."
        else:
            intro += "."
        intro += (
            " The loader stays 100% offline — open an official download link below in your browser, "
            "import the downloaded ZIP(s), then re-import or resume this share code."
        )
        self.intro_lbl = QLabel(intro, objectName="summaryText")
        self.intro_lbl.setWordWrap(True)
        body.addWidget(self.intro_lbl)

        body.addWidget(QLabel(f"MISSING FIRST-PARTY MODS ({len(self.missing_mods)})", objectName="section"))

        list_frame = QFrame(objectName="packLinkCard")
        list_lay = QVBoxLayout(list_frame)
        list_lay.setContentsMargins(8, 6, 8, 6)
        list_lay.setSpacing(5)
        summary_lines: list[str] = []
        for mi in self.missing_mods:
            entry = getattr(mi, "entry", mi)
            mid = str(getattr(entry, "id", "") or "")
            mname = str(getattr(entry, "name", mid) or mid)
            mver = str(getattr(entry, "version", "") or "").strip()
            ver_part = f"v{mver}" if mver else "version unspecified"
            req_coop = _mod_required_for_coop(mi)
            c_label, c_bg, c_bd, c_fg = _missing_coop_badge_meta(mi)

            row_w = QWidget()
            row_l = QHBoxLayout(row_w)
            row_l.setContentsMargins(2, 2, 2, 2)
            row_l.setSpacing(8)
            info_lbl = QLabel(f"{mname} ({mid}) — {ver_part}", objectName="packModName")
            info_lbl.setWordWrap(True)
            row_l.addWidget(info_lbl, 1)

            c_badge = QLabel(c_label, objectName="packBadge")
            c_badge.setStyleSheet(
                f"background: {c_bg}; border: 1px solid {c_bd}; color: {c_fg}; "
                "font-size: 10.5px; font-weight: 600; padding: 1px 6px; border-radius: 3px;"
            )
            c_badge.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
            row_l.addWidget(c_badge, 0, Qt.AlignmentFlag.AlignVCenter)
            list_lay.addWidget(row_w)

            self.mod_rows.append({
                "id": mid,
                "name": mname,
                "version": mver,
                "required_for_coop": req_coop,
                "coop_badge_text": c_label,
                "label": info_lbl,
                "coop_badge": c_badge,
            })
            summary_lines.append(f"{mname} ({mid}) {ver_part} [{c_label}]")
        self._summary_text = "\n".join(summary_lines)
        body.addWidget(list_frame)

        if self.other_missing_count > 0:
            extra_lbl = QLabel(
                f"Note: {self.other_missing_count} additional third-party mod(s) are also missing — "
                "check the preview list for their sources.",
                objectName="packHint",
            )
            extra_lbl.setWordWrap(True)
            body.addWidget(extra_lbl)

        body.addWidget(QLabel("OFFICIAL DOWNLOAD LINKS", objectName="section"))

        # Card 1: All-in-One Bundle
        aio_card = QFrame(objectName="packLinkCard")
        aio_lay = QVBoxLayout(aio_card)
        aio_lay.setContentsMargins(10, 8, 10, 8)
        aio_lay.setSpacing(4)
        aio_title = QLabel("All-in-One Bundle (Recommended — 1 download)", objectName="packModName")
        aio_title.setWordWrap(True)
        aio_lay.addWidget(aio_title)
        aio_desc = QLabel(
            "Includes all official Dirt Town mods pre-staged together so you can get every missing first-party mod at once.",
            objectName="packHint",
        )
        aio_desc.setWordWrap(True)
        aio_lay.addWidget(aio_desc)
        esc_aio = html.escape(self.all_in_one_url, quote=True)
        self.all_in_one_link_lbl = QLabel(
            f'<a href="{esc_aio}" style="color: #8cb4d6;">{esc_aio}</a>',
            objectName="packLinkUrl",
        )
        self.all_in_one_link_lbl.setWordWrap(True)
        self.all_in_one_link_lbl.setTextFormat(Qt.TextFormat.RichText)
        self.all_in_one_link_lbl.setOpenExternalLinks(False)
        self.all_in_one_link_lbl.setTextInteractionFlags(Qt.TextInteractionFlag.TextBrowserInteraction)
        self.all_in_one_link_lbl.linkActivated.connect(lambda _u: self.open_all_in_one_bundle())
        aio_lay.addWidget(self.all_in_one_link_lbl)
        aio_btns = QHBoxLayout()
        aio_btns.setContentsMargins(0, 2, 0, 0)
        aio_btns.setSpacing(6)
        self.all_in_one_btn = QPushButton("Open All-in-One Bundle", objectName="launch")
        self.all_in_one_btn.setFixedHeight(28)
        self.all_in_one_btn.clicked.connect(self.open_all_in_one_bundle)
        aio_btns.addWidget(self.all_in_one_btn)
        self.copy_all_in_one_btn = QPushButton("Copy URL", objectName="compactBtn")
        self.copy_all_in_one_btn.setFixedHeight(28)
        self.copy_all_in_one_btn.clicked.connect(
            lambda: self.copy_url(self.all_in_one_url, "All-in-One Bundle")
        )
        aio_btns.addWidget(self.copy_all_in_one_btn)
        aio_btns.addStretch(1)
        aio_lay.addLayout(aio_btns)
        body.addWidget(aio_card)

        # Card 2: Individual Mod Downloads (Latest GitHub Releases)
        rel_card = QFrame(objectName="packLinkCard")
        rel_lay = QVBoxLayout(rel_card)
        rel_lay.setContentsMargins(10, 8, 10, 8)
        rel_lay.setSpacing(4)
        rel_title = QLabel("Latest GitHub Releases (Individual Mod Downloads)", objectName="packModName")
        rel_title.setWordWrap(True)
        rel_lay.addWidget(rel_title)
        rel_desc = QLabel(
            "Download standalone ZIP archives for only the specific first-party mods listed above.",
            objectName="packHint",
        )
        rel_desc.setWordWrap(True)
        rel_lay.addWidget(rel_desc)
        esc_rel = html.escape(self.releases_url, quote=True)
        self.releases_link_lbl = QLabel(
            f'<a href="{esc_rel}" style="color: #8cb4d6;">{esc_rel}</a>',
            objectName="packLinkUrl",
        )
        self.releases_link_lbl.setWordWrap(True)
        self.releases_link_lbl.setTextFormat(Qt.TextFormat.RichText)
        self.releases_link_lbl.setOpenExternalLinks(False)
        self.releases_link_lbl.setTextInteractionFlags(Qt.TextInteractionFlag.TextBrowserInteraction)
        self.releases_link_lbl.linkActivated.connect(lambda _u: self.open_github_releases())
        rel_lay.addWidget(self.releases_link_lbl)
        rel_btns = QHBoxLayout()
        rel_btns.setContentsMargins(0, 2, 0, 0)
        rel_btns.setSpacing(6)
        self.releases_btn = QPushButton("Open GitHub Releases (Individual Mods)")
        self.releases_btn.setFixedHeight(28)
        self.releases_btn.clicked.connect(self.open_github_releases)
        rel_btns.addWidget(self.releases_btn)
        self.copy_releases_btn = QPushButton("Copy URL", objectName="compactBtn")
        self.copy_releases_btn.setFixedHeight(28)
        self.copy_releases_btn.clicked.connect(
            lambda: self.copy_url(self.releases_url, "GitHub Releases")
        )
        rel_btns.addWidget(self.copy_releases_btn)
        rel_btns.addStretch(1)
        rel_lay.addLayout(rel_btns)
        body.addWidget(rel_card)

        body.addStretch(1)
        self.content_scroll.setWidget(scroll_body)
        root.addWidget(self.content_scroll, 1)

        # Always-visible footer
        self.status_lbl = QLabel("", objectName="dialogStatus")
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        btn_row.addStretch(1)
        self.close_btn = QPushButton("Close")
        self.close_btn.setFixedHeight(30)
        self.close_btn.clicked.connect(self.accept)
        btn_row.addWidget(self.close_btn)
        root.addLayout(btn_row)

    @property
    def summary_text(self) -> str:
        return self._summary_text

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        if self.status_lbl.property("severity") != severity:
            self.status_lbl.setProperty("severity", severity)
            _repolish(self.status_lbl)

    def open_all_in_one_bundle(self) -> bool:
        opened = _open_external_url(self.all_in_one_url)
        self._set_dialog_status(
            "Opened All-in-One Bundle release page in your browser."
            if opened
            else f"Could not open browser automatically — copy URL: {self.all_in_one_url}",
            "ok" if opened else "warning",
        )
        return opened

    def open_github_releases(self) -> bool:
        opened = _open_external_url(self.releases_url)
        self._set_dialog_status(
            "Opened latest GitHub Releases page in your browser."
            if opened
            else f"Could not open browser automatically — copy URL: {self.releases_url}",
            "ok" if opened else "warning",
        )
        return opened

    def copy_url(self, url: str, label: str) -> bool:
        cb = QApplication.clipboard()
        if cb is not None:
            cb.setText(url)
            self._set_dialog_status(f"Copied {label} URL to clipboard.", "ok")
            return True
        return False


class PackModRow(QFrame):
    """Single mod review row inside PackImportPreviewDialog showing status, MP scope, source, and DLL tag."""

    def __init__(self, mod_insp: PackModInspection, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("packModRow")
        self.mod_insp = mod_insp
        entry = mod_insp.entry
        self.mod_id: str = str(entry.id)
        self.status: str = str(mod_insp.status)
        self.canonical_scope: str = canonical_mp_scope(str(getattr(entry, "multiplayer_scope", "") or ""))
        self.contains_dll: bool = bool(getattr(mod_insp, "contains_dll", False) or getattr(entry, "contains_dll", False))
        self._is_missing: bool = self.status == "missing"
        self.is_first_party: bool = _mod_is_first_party(mod_insp)
        self.required_for_coop: bool = _mod_required_for_coop(mod_insp)
        self.source_label, self.source_url = _mod_source_info(mod_insp)

        lay = QHBoxLayout(self)
        lay.setContentsMargins(8, 6, 8, 6)
        lay.setSpacing(8)

        self.checkbox = _PackCheckBox()
        self.checkbox.setAccessibleName(str(entry.name))
        if self._is_missing:
            self.checkbox.setChecked(False)
            self.checkbox.setEnabled(False)
            self.checkbox.setToolTip("Not installed locally and not bundled in this preset.")
        else:
            self.checkbox.setChecked(True)
        lay.addWidget(self.checkbox, 0, Qt.AlignmentFlag.AlignTop)

        # Center text block
        text_col = QVBoxLayout()
        text_col.setContentsMargins(0, 0, 0, 0)
        text_col.setSpacing(2)

        top_line = QHBoxLayout()
        top_line.setContentsMargins(0, 0, 0, 0)
        top_line.setSpacing(6)

        self.name_lbl = QLabel(str(entry.name), objectName="packModName")
        self.name_lbl.setProperty("dimmed", self._is_missing)
        top_line.addWidget(self.name_lbl)

        ver_txt = f"v{entry.version}" if getattr(entry, "version", "") else ""
        kind_key = str(getattr(entry, "kind", "") or "plugin")
        kind_lbl = MOD_KIND_LABELS.get(kind_key, kind_key)
        _kbg, _kbd, kfg = KIND_BADGE_COLORS.get(kind_key, KIND_BADGE_COLORS["plugin"])
        meta_parts = [p for p in (ver_txt, kind_lbl) if p]
        bundled_sz = _format_bytes(int(getattr(mod_insp, "bundled_bytes", 0) or 0))
        if bundled_sz and bool(getattr(entry, "bundled", False)):
            meta_parts.append(bundled_sz)
        self.kind_lbl = QLabel(" · ".join(meta_parts), objectName="packModSub")
        self.kind_lbl.setStyleSheet(f"color: {kfg}; font-size: 11px;")
        top_line.addWidget(self.kind_lbl)
        top_line.addStretch(1)
        text_col.addLayout(top_line)

        self._base_sub_text = self._build_sub_detail()
        self.sub_lbl = QLabel(self._base_sub_text, objectName="packModSub")
        self.sub_lbl.setWordWrap(True)
        self.sub_lbl.setVisible(bool(self._base_sub_text))
        text_col.addWidget(self.sub_lbl)

        self.source_lbl = QLabel("", objectName="packSourceLink" if self.source_url else "packModSub")
        self.source_lbl.setWordWrap(True)
        if self._is_missing and self.source_label:
            if self.source_url:
                esc_url = html.escape(self.source_url, quote=True)
                esc_lbl = html.escape(self.source_label)
                self.source_lbl.setTextFormat(Qt.TextFormat.RichText)
                self.source_lbl.setOpenExternalLinks(False)
                self.source_lbl.setTextInteractionFlags(Qt.TextInteractionFlag.TextBrowserInteraction)
                self.source_lbl.setText(f'Source: <a href="{esc_url}" style="color: #8cb4d6;">{esc_lbl} ↗</a>')
                self.source_lbl.linkActivated.connect(lambda url: _open_external_url(url))
            else:
                self.source_lbl.setText(f"Source: {self.source_label}")
            self.source_lbl.setVisible(True)
        else:
            self.source_lbl.setVisible(False)
        text_col.addWidget(self.source_lbl)
        lay.addLayout(text_col, 1)

        # Right badge strip: [DLL] (if any) + Co-op Req (when missing) + MP Scope + Status
        badges = QHBoxLayout()
        badges.setContentsMargins(0, 0, 0, 0)
        badges.setSpacing(5)

        self.dll_badge = QLabel("[DLL]", objectName="packDllBadge")
        self.dll_badge.setToolTip("Contains a native Win64 .dll executable.")
        self.dll_badge.setVisible(self.contains_dll)
        badges.addWidget(self.dll_badge, 0, Qt.AlignmentFlag.AlignVCenter)

        c_label, c_bg, c_bd, c_fg = _missing_coop_badge_meta(mod_insp)
        self.coop_badge = QLabel(c_label, objectName="packBadge")
        self.coop_badge.setStyleSheet(
            f"background: {c_bg}; border: 1px solid {c_bd}; color: {c_fg}; "
            "font-size: 10.5px; font-weight: 600; padding: 1px 6px; border-radius: 3px;"
        )
        self.coop_badge.setVisible(self._is_missing)
        badges.addWidget(self.coop_badge, 0, Qt.AlignmentFlag.AlignVCenter)

        mp_text = _CANONICAL_MP_LABELS.get(
            self.canonical_scope,
            MULTIPLAYER_SHORT_LABELS.get(self.canonical_scope, self.canonical_scope),
        )
        mp_bg, mp_bd, mp_fg = _CANONICAL_MP_PALETTE.get(self.canonical_scope, MP_BADGE_COLORS["all_players"])
        self.mp_badge = QLabel(mp_text, objectName="packBadge")
        self.mp_badge.setStyleSheet(
            f"background: {mp_bg}; border: 1px solid {mp_bd}; color: {mp_fg}; "
            "font-size: 10.5px; font-weight: 600; padding: 1px 6px; border-radius: 3px;"
        )
        mp_note = str(getattr(entry, "multiplayer_note", "") or "")
        if mp_note:
            self.mp_badge.setToolTip(mp_note)
        badges.addWidget(self.mp_badge, 0, Qt.AlignmentFlag.AlignVCenter)

        st_label, st_bg, st_bd, st_fg = _STATUS_BADGE_META.get(
            self.status,
            (self.status.replace("_", " ").title(), "#232528", "#3a3e44", "#9ba4ae"),
        )
        self.status_badge = QLabel(st_label, objectName="packBadge")
        self.status_badge.setStyleSheet(
            f"background: {st_bg}; border: 1px solid {st_bd}; color: {st_fg}; "
            "font-size: 10.5px; font-weight: 600; padding: 1px 6px; border-radius: 3px;"
        )
        badges.addWidget(self.status_badge, 0, Qt.AlignmentFlag.AlignVCenter)
        lay.addLayout(badges, 0)

        self.setToolTip(self._build_tooltip())
        if self._is_missing:
            self.setProperty("mutedRow", True)

    def _build_sub_detail(self) -> str:
        entry = self.mod_insp.entry
        parts: list[str] = []
        if self.status == "version_mismatch":
            loc_ver = getattr(self.mod_insp, "local_version", "") or ""
            if loc_ver and loc_ver != entry.version:
                parts.append(f"Local v{loc_ver} → Pack v{entry.version}")
            else:
                parts.append("Content hash differs from local install")
        elif self.status == "missing":
            ver_req = f"v{entry.version}" if getattr(entry, "version", "") else "any version"
            parts.append(f"ID: {entry.id} · Required: {ver_req}")
            if self.is_first_party:
                parts.append("Official Dirt Town mod")
        needs_prov = getattr(entry, "needs_provider", False)
        if needs_prov:
            if isinstance(needs_prov, (list, tuple, set)):
                parts.append(f"Requires vendor DLL: {', '.join(str(x) for x in needs_prov)}")
            else:
                parts.append("Requires local vendor DLL")
        return " · ".join(parts)

    def _build_tooltip(self) -> str:
        entry = self.mod_insp.entry
        lines = [f"{entry.name} ({entry.id}) v{entry.version}"]
        mp_note = str(getattr(entry, "multiplayer_note", "") or "").strip()
        if mp_note:
            lines.append(mp_note)
        if self.contains_dll:
            lines.append("Contains native Win64 .dll executable code.")
        if getattr(self.mod_insp, "local_from_kit", False):
            lines.append("Local copy comes from the loader kit (bundled kit mods are not overwritten).")
        if self.source_label:
            lines.append(f"Source: {self.source_label}")
        if self.source_url:
            lines.append(f"URL: {self.source_url}")
        return "\n".join(lines)

    def set_excluded_by_client_filter(self, excluded: bool) -> None:
        if self._is_missing:
            return
        self.checkbox.setEnabled(not excluded)
        self.name_lbl.setProperty("dimmed", excluded)
        self.setProperty("mutedRow", excluded)
        if excluded:
            extra = "Skipped (keeping your own Client-Only mods)"
            self.sub_lbl.setText(f"{self._base_sub_text} · {extra}" if self._base_sub_text else extra)
            self.sub_lbl.setVisible(True)
        else:
            self.sub_lbl.setText(self._base_sub_text)
            self.sub_lbl.setVisible(bool(self._base_sub_text))
        _repolish(self.name_lbl)
        _repolish(self)


class PackImportPreviewDialog(QDialog):
    """Explicit Trust & Diff Preview dialog shown before any modpack or preset is imported."""

    def __init__(
        self,
        inspection: PackInspection,
        *,
        existing_profiles: Sequence[str] | set[str] | None = None,
        auto_popup_first_party: bool | None = None,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("packDialog")
        self.setWindowTitle(f"Import Preview — {inspection.name}")
        self.setModal(True)
        self.resize(740, 720)
        self.setMinimumSize(560, 520)
        self.setStyleSheet(STYLE + PACK_DIALOG_STYLE)
        _apply_dark_palette(self)

        self.inspection = inspection
        self._existing_profiles: set[str] = set(existing_profiles or ())
        self._is_bundled = _is_bundled_inspection(inspection)
        self._auto_popup_first_party = auto_popup_first_party
        self._first_party_popup_shown = False
        self._last_first_party_dialog: MissingFirstPartyModsDialog | None = None
        self._scroll_filters: list[_QuietScrollFilter] = []
        self.mod_rows: dict[str, PackModRow] = {}
        self.mod_checkboxes: dict[str, QCheckBox] = {}

        (
            self._missing_mods,
            self._missing_first_party_mods,
            self._missing_coop_required_mods,
            self._can_import_partial,
        ) = _extract_missing_groups(inspection)

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        # Header: Name, mode, game build/branch, mod count
        hdr_col = QVBoxLayout()
        hdr_col.setContentsMargins(0, 0, 0, 0)
        hdr_col.setSpacing(3)

        self.pack_title_lbl = QLabel(str(inspection.name or "Modpack"), objectName="modTitle")
        self.pack_title_lbl.setWordWrap(True)
        hdr_col.addWidget(self.pack_title_lbl)

        mode_label = _format_pack_mode(
            str(getattr(inspection, "mode", "") or ""),
            str(getattr(inspection, "source_kind", "") or ""),
        )
        mods_tuple = tuple(getattr(inspection, "mods", ()) or ())
        bundled_cnt = sum(1 for mi in mods_tuple if bool(getattr(mi.entry, "bundled", False)))
        meta_parts: list[str] = [mode_label, f"{len(mods_tuple)} mod(s)"]
        if bundled_cnt:
            meta_parts.append(f"{bundled_cnt} bundled")
        game_build = str(getattr(inspection, "game_build", "") or "").strip()
        steam_branch = str(getattr(inspection, "steam_branch", "") or "").strip()
        if game_build or steam_branch:
            b_txt = f"Build {game_build}" if game_build else ""
            br_txt = steam_branch.capitalize() if steam_branch else ""
            meta_parts.append(" · ".join(p for p in (br_txt, b_txt) if p))
        author = str(getattr(inspection, "author", "") or "").strip()
        if author:
            meta_parts.append(f"by {author}")
        self.pack_meta_lbl = QLabel(" · ".join(meta_parts), objectName="headerMeta")
        self.pack_meta_lbl.setWordWrap(True)
        hdr_col.addWidget(self.pack_meta_lbl)

        desc = str(getattr(inspection, "description", "") or "").strip()
        self.pack_desc_lbl = QLabel(desc, objectName="summaryText")
        self.pack_desc_lbl.setWordWrap(True)
        self.pack_desc_lbl.setVisible(bool(desc))
        hdr_col.addWidget(self.pack_desc_lbl)
        root.addLayout(hdr_col)

        # Prominent Amber DLL Trust Warning Banner (when any mod contains native Win64 .dll code)
        dll_ids = tuple(getattr(inspection, "untrusted_dll_mod_ids", getattr(inspection, "dll_mod_ids", ())) or ())
        if not hasattr(inspection, "untrusted_dll_mod_ids") and not dll_ids:
            dll_ids = tuple(
                str(mi.entry.id)
                for mi in mods_tuple
                if bool(getattr(mi, "contains_dll", False) or getattr(mi.entry, "contains_dll", False))
            )
        self.dll_warning_banner = QFrame(objectName="healthBanner")
        self.dll_warning_banner.setProperty("bannerSeverity", "warn")
        dbl = QHBoxLayout(self.dll_warning_banner)
        dbl.setContentsMargins(10, 8, 10, 8)
        dbl.setSpacing(8)

        dll_tag = QLabel("DLL TRUST", objectName="severityTag")
        dll_tag.setProperty("severity", "warn")
        dll_tag.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        dbl.addWidget(dll_tag, 0, Qt.AlignmentFlag.AlignTop)

        dll_text_col = QVBoxLayout()
        dll_text_col.setContentsMargins(0, 0, 0, 0)
        dll_text_col.setSpacing(2)
        self.dll_warning_title_lbl = QLabel(
            f"Native DLL warning — {len(dll_ids)} mod(s) contain Win64 .dll executables",
            objectName="healthTitle",
        )
        self.dll_warning_title_lbl.setWordWrap(True)
        self.dll_warning_detail_lbl = QLabel(
            f"Native DLL mod(s): {', '.join(dll_ids)}. Native DLLs run code directly inside Dirt Town — "
            "only import modpacks from people you trust.",
            objectName="healthDetail",
        )
        self.dll_warning_detail_lbl.setWordWrap(True)
        dll_text_col.addWidget(self.dll_warning_title_lbl)
        dll_text_col.addWidget(self.dll_warning_detail_lbl)
        dbl.addLayout(dll_text_col, 1)
        self.dll_warning_banner.setVisible(bool(dll_ids))
        root.addWidget(self.dll_warning_banner)

        # Prominent Missing Mods Summary Banner (co-op warning, partial profile & resume guidance, first-party download action)
        has_missing = bool(self._missing_mods)
        has_coop_missing = bool(self._missing_coop_required_mods)
        banner_tone = "coop" if has_coop_missing else "optional"

        self.missing_mods_banner = QFrame(objectName="packMissingBanner")
        self.missing_mods_banner.setProperty("bannerTone", banner_tone)
        mbl = QVBoxLayout(self.missing_mods_banner)
        mbl.setContentsMargins(10, 8, 10, 8)
        mbl.setSpacing(5)

        mb_top = QHBoxLayout()
        mb_top.setContentsMargins(0, 0, 0, 0)
        mb_top.setSpacing(8)
        miss_tag = QLabel("MISSING MODS", objectName="severityTag")
        miss_tag.setProperty("severity", "error" if has_coop_missing else "warn")
        miss_tag.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        mb_top.addWidget(miss_tag, 0, Qt.AlignmentFlag.AlignTop)

        if has_coop_missing:
            miss_title = (
                f"{len(self._missing_mods)} missing mod(s) — "
                f"{len(self._missing_coop_required_mods)} required for co-op"
            )
        else:
            miss_title = f"{len(self._missing_mods)} optional mod(s) not installed locally"
        self.missing_banner_title_lbl = QLabel(miss_title, objectName="packMissingTitle")
        self.missing_banner_title_lbl.setProperty("bannerTone", banner_tone)
        self.missing_banner_title_lbl.setWordWrap(True)
        mb_top.addWidget(self.missing_banner_title_lbl, 1)
        mbl.addLayout(mb_top)

        if has_coop_missing:
            if self._can_import_partial:
                miss_detail = (
                    "Co-op will not match the host until all Co-op Required mods are installed. "
                    "Check 'Allow partial profile' below to import available mods now and save a resume checklist; "
                    "after installing the missing mods, re-import or resume this share code to complete the profile. "
                    "For groups starting from a clean install, ask the host for a bundled .dtpack.zip."
                )
            else:
                miss_detail = (
                    "Co-op will not match the host until all Co-op Required mods are installed, and none of this "
                    "pack's mods are installed locally yet. Install the missing mods first, then re-import this "
                    "share code — or ask the host for a bundled .dtpack.zip."
                )
        elif has_missing:
            if self._can_import_partial:
                miss_detail = (
                    "Missing mods are Client-only / Optional, so co-op sync is unaffected. "
                    "Importing will skip them and save a resume checklist so you can complete the profile after adding them."
                )
            else:
                miss_detail = (
                    "None of the mods in this pack are installed locally yet. Install them first or ask the "
                    "pack creator for a bundled .dtpack.zip."
                )
        else:
            miss_detail = ""
        self.missing_banner_detail_lbl = QLabel(miss_detail, objectName="packMissingDetail")
        self.missing_banner_detail_lbl.setProperty("bannerTone", banner_tone)
        self.missing_banner_detail_lbl.setWordWrap(True)
        mbl.addWidget(self.missing_banner_detail_lbl)

        self.download_first_party_btn = QPushButton("Download Missing First-Party Mods…", objectName="launch")
        self.download_first_party_btn.setFixedHeight(26)
        self.download_first_party_btn.clicked.connect(self.show_missing_first_party_popup)
        self.download_first_party_btn.setVisible(bool(self._missing_first_party_mods))
        fp_btn_row = QHBoxLayout()
        fp_btn_row.setContentsMargins(0, 2, 0, 0)
        fp_btn_row.addWidget(self.download_first_party_btn, 0, Qt.AlignmentFlag.AlignLeft)
        fp_btn_row.addStretch(1)
        mbl.addLayout(fp_btn_row)

        self.missing_mods_banner.setVisible(has_missing)
        root.addWidget(self.missing_mods_banner)

        # Secondary Warnings List (mismatches, solo_only, provider DLLs, build warnings)
        warning_lines = self._collect_warnings(mods_tuple)
        self.warnings_box = QFrame(objectName="packWarningsBox")
        wbl = QVBoxLayout(self.warnings_box)
        wbl.setContentsMargins(10, 7, 10, 7)
        wbl.setSpacing(2)
        self.warnings_lbl = QLabel("\n".join(f"• {w}" for w in warning_lines), objectName="packWarningLine")
        self.warnings_lbl.setWordWrap(True)
        wbl.addWidget(self.warnings_lbl)
        self.warnings_box.setVisible(bool(warning_lines))
        root.addWidget(self.warnings_box)

        # Mod Review List Header + Select All / Clear controls
        list_hdr = QHBoxLayout()
        list_hdr.setContentsMargins(0, 2, 0, 0)
        list_hdr.setSpacing(6)
        list_hdr.addWidget(QLabel("MODS IN PACK", objectName="section"))
        self.selected_count_lbl = QLabel("", objectName="countMeta")
        list_hdr.addWidget(self.selected_count_lbl)
        list_hdr.addStretch(1)

        self.select_all_btn = QPushButton("Select All", objectName="compactBtn")
        self.select_all_btn.setFixedHeight(22)
        self.select_all_btn.clicked.connect(lambda: self._set_all_rows_checked(True))
        list_hdr.addWidget(self.select_all_btn)

        self.clear_all_btn = QPushButton("Clear", objectName="compactBtn")
        self.clear_all_btn.setFixedHeight(22)
        self.clear_all_btn.clicked.connect(lambda: self._set_all_rows_checked(False))
        list_hdr.addWidget(self.clear_all_btn)
        root.addLayout(list_hdr)

        # Scrollable Per-Mod Review List
        self.mod_scroll = QScrollArea(objectName="packModScroll")
        self.mod_scroll.setWidgetResizable(True)
        self.mod_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.mod_scroll.setMinimumHeight(130)
        self._scroll_filters.append(_QuietScrollFilter(self.mod_scroll, self.mod_scroll.verticalScrollBar()))

        body = QWidget(objectName="packModListBody")
        body_lay = QVBoxLayout(body)
        body_lay.setContentsMargins(0, 0, 0, 0)
        body_lay.setSpacing(0)
        for mi in mods_tuple:
            row = PackModRow(mi, body)
            row.checkbox.toggled.connect(self._sync_selection_counts)
            body_lay.addWidget(row)
            self.mod_rows[row.mod_id] = row
            self.mod_checkboxes[row.mod_id] = row.checkbox
        if not mods_tuple:
            empty_lbl = QLabel("This pack contains no mod entries.", objectName="muted")
            empty_lbl.setContentsMargins(10, 14, 10, 14)
            body_lay.addWidget(empty_lbl)
        body_lay.addStretch(1)
        self.mod_scroll.setWidget(body)
        root.addWidget(self.mod_scroll, 1)

        root.addWidget(QFrame(objectName="subRule"))

        # Options Strip (flat QHBoxLayout avoids Qt6 QFormLayout-in-QVBoxLayout height collapse)
        prof_row = QHBoxLayout()
        prof_row.setContentsMargins(0, 2, 0, 2)
        prof_row.setSpacing(10)
        prof_lbl = QLabel("Profile name", objectName="formLabel")
        prof_lbl.setSizePolicy(QSizePolicy.Policy.Fixed, QSizePolicy.Policy.Fixed)
        prof_row.addWidget(prof_lbl)
        self.profile_name_edit = QLineEdit(_sanitize_profile_name(str(inspection.name or "")))
        self.profile_name_edit.setFixedHeight(28)
        self.profile_name_edit.setPlaceholderText("New profile name (letters, digits, spaces, ., _, -)")
        self.profile_name_edit.textChanged.connect(self._sync_action_state)
        prof_row.addWidget(self.profile_name_edit, 1)
        root.addLayout(prof_row)

        self.allow_partial_cb = _PackCheckBox("Allow partial profile (skip missing mods and save resume checklist)")
        self.allow_partial_cb.setVisible(has_missing)
        if not has_missing:
            self.allow_partial_cb.setChecked(True)
            self.allow_partial_cb.setEnabled(False)
        elif not self._can_import_partial:
            self.allow_partial_cb.setChecked(False)
            self.allow_partial_cb.setEnabled(False)
            self.allow_partial_cb.setToolTip(
                "Partial import requires at least one installed mod, config, or overlay order entry."
            )
        elif has_coop_missing:
            self.allow_partial_cb.setChecked(False)
            self.allow_partial_cb.setEnabled(True)
            self.allow_partial_cb.setToolTip(
                "Explicit confirmation required because one or more Co-op Required mods are missing."
            )
        else:
            self.allow_partial_cb.setChecked(True)
            self.allow_partial_cb.setEnabled(True)
            self.allow_partial_cb.setToolTip(
                "Skips missing optional/client-only mods and saves a resume checklist so you can add them later."
            )
        self.allow_partial_cb.toggled.connect(self._sync_action_state)
        root.addWidget(self.allow_partial_cb)

        self.include_client_only_cb = _PackCheckBox("Include Client-Only mods from pack")
        self.include_client_only_cb.setChecked(True)
        self.include_client_only_cb.setToolTip(
            "When unchecked, pack Client-Only mods are skipped and your own checked Client-Only mods "
            "(shaders, upscalers, audio) are preserved."
        )
        self.include_client_only_cb.toggled.connect(self._on_include_client_only_toggled)
        root.addWidget(self.include_client_only_cb)

        has_diff_or_bundled = self._is_bundled or any(
            _has_overwrite_risk(mi) or mi.status == "version_mismatch"
            for mi in mods_tuple
        )
        self.overwrite_existing_cb = _PackCheckBox("Overwrite existing mods when version/hash differs")
        self.overwrite_existing_cb.setChecked(False)
        self.overwrite_existing_cb.setEnabled(has_diff_or_bundled)
        self.overwrite_existing_cb.setToolTip(
            "Off by default so local mod installs are never overwritten silently; kit-bundled mods are never overwritten."
            if has_diff_or_bundled
            else "Modlist presets do not contain bundled mod files to overwrite."
        )
        root.addWidget(self.overwrite_existing_cb)

        configs_tuple = tuple(getattr(inspection, "configs", ()) or ())
        cfg_label = (
            f"Apply bundled mod configs ({len(configs_tuple)} file(s))"
            if configs_tuple
            else "Apply bundled mod configs"
        )
        self.import_configs_cb = _PackCheckBox(cfg_label)
        self.import_configs_cb.setChecked(False)
        self.import_configs_cb.setEnabled(bool(configs_tuple))
        if configs_tuple:
            preview_names = ", ".join(
                str(
                    getattr(c, "relpath", None)
                    or getattr(c, "rel_path", None)
                    or getattr(c, "path", None)
                    or getattr(c, "filename", None)
                    or getattr(c, "name", None)
                    or c
                )
                for c in configs_tuple[:5]
            )
            self.import_configs_cb.setToolTip(f"Bundled configs: {preview_names}")
        else:
            self.import_configs_cb.setToolTip("No mod config files were bundled in this pack.")
        root.addWidget(self.import_configs_cb)

        self.status_lbl = QLabel("", objectName="dialogStatus")
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        # Footer Buttons
        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        btn_row.addStretch(1)
        self.cancel_btn = QPushButton("Cancel")
        self.cancel_btn.setFixedHeight(30)
        self.cancel_btn.clicked.connect(self.reject)
        btn_row.addWidget(self.cancel_btn)

        primary_label = "Import Pack && Create Profile" if self._is_bundled else "Apply Preset Profile"
        self.import_btn = QPushButton(primary_label, objectName="launch")
        self.import_btn.setFixedHeight(30)
        self.import_btn.clicked.connect(self._on_accept_clicked)
        btn_row.addWidget(self.import_btn)
        root.addLayout(btn_row)

        self._on_include_client_only_toggled(self.include_client_only_cb.isChecked())
        self._sync_selection_counts()

    def _should_auto_popup_first_party(self) -> bool:
        if not self._missing_first_party_mods:
            return False
        return self._auto_popup_first_party is not False

    def create_missing_first_party_dialog(self) -> MissingFirstPartyModsDialog:
        return MissingFirstPartyModsDialog(
            self._missing_first_party_mods,
            pack_name=str(getattr(self.inspection, "name", "") or ""),
            other_missing_count=max(0, len(self._missing_mods) - len(self._missing_first_party_mods)),
            parent=self,
        )

    def show_missing_first_party_popup(self) -> MissingFirstPartyModsDialog | None:
        if not self._missing_first_party_mods:
            return None
        self._first_party_popup_shown = True
        dlg = self.create_missing_first_party_dialog()
        self._last_first_party_dialog = dlg
        dlg.exec()
        return dlg

    def _maybe_auto_show_first_party_popup(self) -> None:
        if self._first_party_popup_shown or not self._should_auto_popup_first_party():
            return
        if not self.isVisible():
            return
        self.show_missing_first_party_popup()

    def exec(self) -> int:  # noqa: A003
        if self._should_auto_popup_first_party() and not self._first_party_popup_shown:
            QTimer.singleShot(0, self._maybe_auto_show_first_party_popup)
        return super().exec()

    def _collect_warnings(self, mods_tuple: tuple[PackModInspection, ...]) -> list[str]:
        out: list[str] = []
        seen: set[str] = set()

        def add(msg: str) -> None:
            clean = (msg or "").strip()
            if clean and clean.lower() not in seen:
                seen.add(clean.lower())
                out.append(clean)

        for w in getattr(self.inspection, "warnings", ()) or ():
            add(str(w))

        missing_ids = [mi.entry.id for mi in mods_tuple if mi.status == "missing"]
        if missing_ids and not any("missing" in x.lower() for x in out):
            add(f"{len(missing_ids)} mod(s) are not installed locally and not bundled: {', '.join(missing_ids)}.")

        mismatch_ids = [mi.entry.id for mi in mods_tuple if mi.status == "version_mismatch"]
        if mismatch_ids and not any(("mismatch" in x.lower() or "differ" in x.lower()) for x in out):
            add(
                f"{len(mismatch_ids)} mod(s) have a version/hash mismatch ({', '.join(mismatch_ids)}) — "
                "Official 0.2.0 and co-op mods require matching hashes across players."
            )

        solo_ids = tuple(getattr(self.inspection, "solo_only_ids", ()) or ())
        if solo_ids and not any("solo" in x.lower() for x in out):
            add(f"Solo-Only mod(s) included ({', '.join(solo_ids)}) — may not synchronize in multiplayer.")

        prov_ids = tuple(getattr(self.inspection, "provider_mod_ids", ()) or ())
        if prov_ids and not any(("provider" in x.lower() or "vendor" in x.lower()) for x in out):
            add(f"Requires user-supplied local vendor DLL(s) for: {', '.join(prov_ids)}.")

        return out

    def _set_all_rows_checked(self, checked: bool) -> None:
        for row in self.mod_rows.values():
            if row.checkbox.isEnabled():
                row.checkbox.setChecked(checked)
        self._sync_selection_counts()

    def _on_include_client_only_toggled(self, include_client: bool) -> None:
        for row in self.mod_rows.values():
            if row.canonical_scope == "client_only":
                row.set_excluded_by_client_filter(not include_client)
        self._sync_selection_counts()

    def _sync_selection_counts(self) -> None:
        sel = self.selected_mod_ids()
        total = len(self.mod_rows)
        self.selected_count_lbl.setText(f"{len(sel)} / {total} selected")
        is_empty = len(sel) == 0
        if self.selected_count_lbl.property("empty") != is_empty:
            self.selected_count_lbl.setProperty("empty", is_empty)
            _repolish(self.selected_count_lbl)
        self._sync_action_state()

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        if self.status_lbl.property("severity") != severity:
            self.status_lbl.setProperty("severity", severity)
            _repolish(self.status_lbl)

    def _partial_gate_error(self) -> str:
        if not self._missing_mods:
            return ""
        if not self._can_import_partial:
            return (
                "None of the mods in this pack are installed locally yet — install them first "
                "or ask the host for a bundled .dtpack.zip."
            )
        if not self.allow_partial_cb.isChecked():
            if self._missing_coop_required_mods:
                return (
                    "Missing co-op required mod(s) — install them first, or check "
                    "'Allow partial profile' to skip them and save a resume checklist."
                )
            return "Check 'Allow partial profile' above to import while mods are missing."
        return ""

    def _sync_action_state(self) -> None:
        name = self.profile_name_edit.text().strip()
        if not name or name == "Default" or not PROFILE_NAME_RE.match(name):
            self.import_btn.setEnabled(False)
            self._set_dialog_status(
                "Enter a valid profile name (letters, digits, spaces, ., _, -; not 'Default').",
                "warning",
            )
            return
        partial_err = self._partial_gate_error()
        if partial_err:
            self.import_btn.setEnabled(False)
            self._set_dialog_status(partial_err, "warning")
            return
        if name in self._existing_profiles:
            self._set_dialog_status(
                f"Profile '{name}' already exists — importing will create a unique profile name.",
                "info",
            )
        elif not self.selected_mod_ids() and self.include_client_only_cb.isChecked():
            self._set_dialog_status("No available mods selected from this pack.", "warning")
        else:
            self._set_dialog_status("", "info")
        self.import_btn.setEnabled(True)

    def selected_mod_ids(self) -> list[str]:
        include_client = self.include_client_only_cb.isChecked()
        out: list[str] = []
        for mod_id, row in self.mod_rows.items():
            if row.status == "missing":
                continue
            if not include_client and row.canonical_scope == "client_only":
                continue
            if row.checkbox.isChecked():
                out.append(mod_id)
        return out

    def import_options(self) -> dict[str, Any]:
        return {
            "profile_name": self.profile_name_edit.text().strip(),
            "include_client_only": self.include_client_only_cb.isChecked(),
            "overwrite_existing": self.overwrite_existing_cb.isChecked() and self.overwrite_existing_cb.isEnabled(),
            "import_configs": self.import_configs_cb.isChecked() and self.import_configs_cb.isEnabled(),
            "allow_partial": bool(self.allow_partial_cb.isChecked()) if self._missing_mods else True,
            "selected_mod_ids": self.selected_mod_ids(),
        }

    def _on_accept_clicked(self) -> None:
        name = self.profile_name_edit.text().strip()
        if not name or name == "Default" or not PROFILE_NAME_RE.match(name):
            self._set_dialog_status(
                "Enter a valid profile name (letters, digits, spaces, ., _, -; not 'Default').",
                "error",
            )
            return
        partial_err = self._partial_gate_error()
        if partial_err:
            self._set_dialog_status(partial_err, "error")
            return
        self.accept()


class ShareCodeInputDialog(QDialog):
    """Compact dialog for pasting and validating a DTPACK1:... modlist share code."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("packDialog")
        self.setWindowTitle("Paste Share Code")
        self.setModal(True)
        self.resize(520, 250)
        self.setMinimumSize(420, 210)
        self.setStyleSheet(STYLE + PACK_DIALOG_STYLE)
        _apply_dark_palette(self)

        self._scroll_filters: list[_QuietScrollFilter] = []

        root = QVBoxLayout(self)
        root.setContentsMargins(14, 12, 14, 12)
        root.setSpacing(8)

        top = QHBoxLayout()
        top.setContentsMargins(0, 0, 0, 0)
        top.setSpacing(8)
        top.addWidget(QLabel(f"Paste a Dirt Town share code ({SHARE_CODE_PREFIX}...)", objectName="formLabel"))
        top.addStretch(1)
        self.paste_btn = QPushButton("Paste Clipboard", objectName="compactBtn")
        self.paste_btn.setFixedHeight(24)
        self.paste_btn.clicked.connect(self._paste_clipboard)
        top.addWidget(self.paste_btn)
        root.addLayout(top)

        self.code_edit = QPlainTextEdit()
        self.code_edit.setFont(_fixed_font(self.font(), 8.8))
        self.code_edit.setPlaceholderText(f"{SHARE_CODE_PREFIX}...")
        self.code_edit.setMinimumHeight(90)
        self.code_edit.textChanged.connect(self._validate_live)
        self._scroll_filters.append(_QuietScrollFilter(self.code_edit, self.code_edit.verticalScrollBar()))
        root.addWidget(self.code_edit, 1)

        self.status_lbl = QLabel("Share codes are previewed before any profile or mod is changed.", objectName="dialogStatus")
        self.status_lbl.setWordWrap(True)
        root.addWidget(self.status_lbl)

        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        btn_row.addStretch(1)
        self.cancel_btn = QPushButton("Cancel")
        self.cancel_btn.setFixedHeight(30)
        self.cancel_btn.clicked.connect(self.reject)
        btn_row.addWidget(self.cancel_btn)

        self.preview_btn = QPushButton("Preview Pack…", objectName="launch")
        self.preview_btn.setFixedHeight(30)
        self.preview_btn.setEnabled(False)
        self.preview_btn.clicked.connect(self._on_accept_clicked)
        btn_row.addWidget(self.preview_btn)
        root.addLayout(btn_row)

    def _paste_clipboard(self) -> None:
        cb = QApplication.clipboard()
        if cb is not None:
            txt = cb.text()
            if txt:
                self.code_edit.setPlainText(txt.strip())

    def share_code(self) -> str:
        raw = self.code_edit.toPlainText().strip()
        collapsed = "".join(raw.split())
        if collapsed and is_share_code(collapsed):
            return collapsed
        return raw

    def is_valid(self) -> bool:
        return is_share_code(self.share_code())

    def _set_dialog_status(self, text: str, severity: str = "info") -> None:
        self.status_lbl.setText(text)
        if self.status_lbl.property("severity") != severity:
            self.status_lbl.setProperty("severity", severity)
            _repolish(self.status_lbl)

    def _validate_live(self) -> None:
        raw = self.code_edit.toPlainText().strip()
        if not raw:
            self.preview_btn.setEnabled(False)
            self._set_dialog_status("Share codes are previewed before any profile or mod is changed.", "info")
            return
        if self.is_valid():
            self.preview_btn.setEnabled(True)
            self._set_dialog_status("Valid share code — click Preview Pack… to inspect mods.", "ok")
        else:
            self.preview_btn.setEnabled(False)
            self._set_dialog_status(
                f"Not a valid share code (expected {SHARE_CODE_PREFIX}... format).",
                "error",
            )

    def _on_accept_clicked(self) -> None:
        if self.is_valid():
            self.accept()
