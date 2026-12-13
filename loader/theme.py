"""Charcoal integrated panes adapted from the user's default UI references."""

from pathlib import Path

from core import atomic_write


UI_SCALES = (100, 125, 150, 175, 200)


def load_ui_scale(data_dir: Path) -> int:
    try:
        with (data_dir / "ui-scale.txt").open("rb") as stream:
            value = stream.read(16)
        if len(value) < 16 and value.strip().isdigit():
            percent = int(value)
            if percent in UI_SCALES:
                return percent
    except OSError:
        pass
    return 100


def save_ui_scale(data_dir: Path, percent: int) -> None:
    if percent not in UI_SCALES:
        raise ValueError("Unsupported interface scale")
    atomic_write(data_dir / "ui-scale.txt", f"{percent}\n".encode("ascii"))


COLORS = {
    'background': '#181818',
    'surface': '#1e1e1e',
    'header': '#191919',
    'field': '#141414',
    'control': '#252525',
    'hover': '#303030',
    'pressed': '#1f1f1f',
    'selected': '#2e2e2e',
    'line': '#2d2d2d',
    'text': '#ececec',
    'muted': '#9e9e9e',
    'checked': '#243029',
    'checked_hover': '#2c3a32',
    'checked_selected': '#2e3e35',
    'checked_accent': '#8fc29d',
    'focus': '#a8a8a8',
    'warning': '#dfba7c',
    'danger': '#ee8f89',
    'info': '#8cb4d6',
}

# Subtle low-saturation dark pill palettes per ModPackage.kind: (bg, border, fg).
KIND_BADGE_COLORS: dict[str, tuple[str, str, str]] = {
    'plugin': ('#232629', '#353a40', '#a6b0ba'),
    'shader_pack': ('#24232e', '#3a384d', '#b5b1d6'),
    'official': ('#1e2b27', '#324d43', '#8ec7b2'),
    'map': ('#28281e', '#444430', '#c0bd8c'),
    'overlay': ('#2b251c', '#4c3e2b', '#dab884'),
    'community': ('#1e262f', '#324354', '#94b6d8'),
    'proxy_version': ('#2a222b', '#47374a', '#c8a6ce'),
    'proxy_winmm': ('#2b2421', '#493c36', '#cca99d'),
}

# Distinct low-saturation dark pill palettes per multiplayer scope: (bg, border, fg).
MP_BADGE_COLORS: dict[str, tuple[str, str, str]] = {
    'client_only': ('#1c2b23', '#325342', '#8fc29d'),
    'all_players': ('#1d2735', '#354d6b', '#8eb9e8'),
    'solo_only': ('#232528', '#3a3e44', '#9ba4ae'),
}

# Compact co-op loadout summary banner palettes by summary level: (bg, border, fg).
MP_SUMMARY_COLORS: dict[str, tuple[str, str, str]] = {
    'vanilla': ('#1a1a1a', '#2c2c2c', '#9a9a9a'),
    'client_only': ('#1a241e', '#2f4a3a', '#8fc29d'),
    'all_players': ('#1a222d', '#31455e', '#8eb9e8'),
    'solo_only': ('#1d1f22', '#34383d', '#a5adb6'),
    'warn': ('#262017', '#544226', '#dfba7c'),
}

STYLE = '''
QMainWindow, QDialog {
    background: #181818;
    color: #ececec;
}
QWidget {
    color: #ececec;
    font-family: "Noto Sans", "Segoe UI", sans-serif;
    font-size: 13px;
}
QWidget#root, QWidget#trustContent, QDialog#configDialog {
    background: #181818;
}
QWidget#transparent, QWidget#providerBox, QWidget#overlayActions, QWidget#profileBar, QWidget#mpFilterBar {
    background: transparent;
}
QLabel {
    background: transparent;
    color: #e4e4e4;
}
QLabel#title {
    font-size: 15px;
    font-weight: 600;
    color: #f2f2f2;
}
QLabel#muted, QLabel#path, QLabel#launchStatusText {
    color: #9a9a9a;
}
QLabel#headerMeta {
    color: #8c8c8c;
    font-size: 11.5px;
}
QLabel#section {
    font-size: 11px;
    font-weight: 600;
    letter-spacing: 0.6px;
    color: #8f8f8f;
}
QLabel#countMeta {
    font-size: 11px;
    font-weight: 600;
    color: #8fc29d;
}
QLabel#countMeta[empty="true"] {
    color: #707070;
}
QLabel#modTitle {
    font-size: 15px;
    font-weight: 600;
    color: #f2f2f2;
}
QLabel#modPill {
    font-size: 11.5px;
    font-weight: 500;
    padding: 0px;
    background: transparent;
    border: none;
    color: #8f8f8f;
}
QLabel#modPill[enabled="true"] {
    background: transparent;
    border: none;
    color: #8fc29d;
}
QLabel#kindPill {
    font-size: 11px;
    font-weight: 600;
    padding: 0px;
    background: transparent;
    border: none;
    color: #8c96a0;
}
QFrame#mpStrip {
    background: transparent;
    border: none;
}
QLabel#mpPill {
    font-size: 10.5px;
    font-weight: 600;
    padding: 1px 6px;
    border-radius: 3px;
    background: #1d2735;
    border: 1px solid #354d6b;
    color: #8eb9e8;
}
QLabel#mpNote {
    font-size: 11.5px;
    color: #b4b4b4;
    padding-top: 1px;
}
QFrame#mpSummaryStrip {
    background: transparent;
    border: none;
}
QLabel#mpSummaryText {
    font-size: 11px;
    font-weight: 500;
    color: #9a9a9a;
}
QComboBox#mpFilterCombo {
    background: #1d1d1d;
    border: 1px solid #2c2c2c;
    padding: 2px 8px;
    min-height: 18px;
    font-size: 11.5px;
    color: #cfcfcf;
}
QComboBox#mpFilterCombo:hover {
    background: #242424;
    border-color: #3d3d3d;
}
QLabel#summaryText {
    color: #bdbdbd;
    font-size: 12px;
}
QLabel#modMeta {
    color: #7c7c7c;
    font-size: 11px;
}
QLabel#modConflictText {
    color: #dfba7c;
    font-size: 11.5px;
}
QLabel#formLabel {
    color: #9a9a9a;
    font-size: 12.5px;
}
QLabel#gameBadge {
    color: #b8b8b8;
    font-size: 12px;
}
QLabel#gameBadge[badgeState="active"] {
    color: #8fc29d;
}
QLabel#gameBadge[badgeState="warn"] {
    color: #dfba7c;
}
QLabel#gameBadge[badgeState="error"] {
    color: #ee8f89;
}
QLabel#message {
    background: #161616;
    color: #9a9a9a;
    font-size: 12px;
    padding: 6px 14px;
    border-top: 1px solid #262626;
}
QLabel#message[severity="ok"], QLabel#dialogStatus[severity="ok"] {
    color: #8fc29d;
}
QLabel#message[severity="warning"], QLabel#message[severity="warn"], QLabel#dialogStatus[severity="warning"], QLabel[severity="warning"] {
    color: #dfba7c;
}
QLabel#message[severity="error"], QLabel#launchStatusText[severity="error"], QLabel#dialogStatus[severity="error"], QLabel[severity="error"] {
    color: #ee8f89;
}
QLabel#dialogStatus {
    color: #9a9a9a;
    font-size: 12px;
}

/* Integrated Pane Surfaces */
QFrame#header {
    background: #191919;
    border: none;
    border-bottom: 1px solid #2c2c2c;
}
QFrame#sidebar {
    background: #181818;
    border: 1px solid transparent;
}
QFrame#sidebar[dropActive="true"] {
    background: #1b221e;
    border: 1px dashed #8fc29d;
}
QFrame#details {
    background: #1e1e1e;
    border: none;
}
QScrollArea#detailsScroll {
    background: #1e1e1e;
    border: none;
}
QFrame#installPane {
    background: #1b1b1b;
    border: none;
}
QScrollArea#installScroll {
    background: #1b1b1b;
    border: none;
}
QFrame#vRule {
    background: #2b2b2b;
    min-width: 1px;
    max-width: 1px;
    border: none;
}
QFrame#footer {
    background: #1a1a1a;
    border: none;
    border-top: 1px solid #2c2c2c;
}
QFrame#footer QPushButton {
    padding: 3px 8px;
    font-size: 12px;
}
QFrame#footer QPushButton#quietFooterBtn {
    background: transparent;
    border: 1px solid transparent;
    color: #b5b5b5;
}
QFrame#footer QPushButton#quietFooterBtn:hover {
    background: #272727;
    border-color: #363636;
    color: #ececec;
}
QFrame#footer QPushButton#quietFooterBtn:pressed {
    background: #202020;
}
QFrame#footer QPushButton#quietFooterBtn:disabled {
    background: transparent;
    border-color: transparent;
    color: #555555;
}
QFrame#footer QPushButton#launch {
    padding: 3px 11px;
    font-size: 12px;
}
QFrame#subRule {
    background: #2b2b2b;
    min-height: 1px;
    max-height: 1px;
    border: none;
}
QFrame#launchStatus {
    border-top: 1px solid #2c2c2c;
}

/* Contextual Health & Migration Banner */
QFrame#healthBanner {
    background: #1c2227;
    border: 1px solid #303d47;
    border-radius: 5px;
}
QFrame#healthBanner[bannerSeverity="warn"] {
    background: #252119;
    border: 1px solid #594a2e;
}
QFrame#healthBanner[bannerSeverity="error"] {
    background: #271b1b;
    border: 1px solid #6b3b39;
}
QLabel#severityTag {
    font-size: 10px;
    font-weight: 700;
    letter-spacing: 0.4px;
    padding: 1px 6px;
    border-radius: 3px;
    background: #24303a;
    border: 1px solid #394d5c;
    color: #8cb4d6;
}
QLabel#severityTag[severity="warn"] {
    background: #332a1b;
    border-color: #6b5632;
    color: #dfba7c;
}
QLabel#severityTag[severity="error"] {
    background: #382121;
    border-color: #7d4240;
    color: #ee8f89;
}
QLabel#healthTitle {
    font-size: 12px;
    font-weight: 600;
    color: #ededed;
}
QLabel#healthDetail {
    font-size: 11.5px;
    color: #b4b4b4;
}
QPushButton#bannerAction {
    background: #2c2c2c;
    border: 1px solid #525252;
    border-radius: 4px;
    padding: 3px 9px;
    min-height: 18px;
    font-size: 11.5px;
    font-weight: 600;
    color: #f0f0f0;
}
QPushButton#bannerAction:hover {
    background: #383838;
    border-color: #707070;
}
QPushButton#bannerAction:disabled {
    background: #222222;
    border-color: #343434;
    color: #7d9685;
}

/* Overlay Order & Conflict Strip */
QFrame#overlayBox {
    background: #1a1a1a;
    border: 1px solid #2e2e2e;
    border-radius: 5px;
}
/* Mod Media Showcase (Integrated on shared details surface — zero heavy outer box) */
QFrame#mediaBox {
    background: transparent;
    border: none;
}
QPushButton#mediaTabBtn {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 2px 7px;
    min-height: 18px;
    font-size: 11.5px;
    font-weight: 500;
    color: #9a9a9a;
}
QPushButton#mediaTabBtn:hover {
    background: #272727;
    border-color: #363636;
    color: #e6e6e6;
}
QPushButton#mediaTabBtn[active="true"] {
    background: #2a2a2a;
    border-color: #3f3f3f;
    color: #f2f2f2;
    font-weight: 600;
}
QPushButton#mediaTabBtn[compareAccent="true"] {
    color: #8fc29d;
}
QPushButton#mediaTabBtn[compareAccent="true"][active="true"] {
    background: #213027;
    border-color: #3c6149;
    color: #d6eedc;
}
QPushButton#mediaPairBtn {
    background: #1f1f1f;
    border: 1px solid #303030;
    border-radius: 3px;
    padding: 1px 7px;
    min-height: 18px;
    font-size: 11px;
    color: #a8a8a8;
}
QPushButton#mediaPairBtn:hover {
    background: #2a2a2a;
    color: #ececec;
}
QPushButton#mediaPairBtn[active="true"] {
    background: #233328;
    border-color: #4f7d5e;
    color: #d7eedd;
    font-weight: 600;
}
QLabel#mediaCaption {
    font-size: 11.5px;
    color: #9e9e9e;
}
QScrollArea#thumbScroll {
    background: transparent;
    border: none;
}
QWidget#thumbStrip {
    background: transparent;
}
QDialog#lightboxDialog {
    background: #121212;
}
QFrame#lightboxBar {
    background: #181818;
    border-bottom: 1px solid #2a2a2a;
}
QFrame#lightboxFooter {
    background: #181818;
    border-top: 1px solid #2a2a2a;
}
QLabel#overlayMeta {
    font-size: 11.5px;
    color: #b5b5b5;
}
QLabel#overlayConflict {
    font-size: 11.5px;
    color: #9ec5a8;
}
QLabel#overlayConflict[conflictSeverity="warn"] {
    color: #dfba7c;
}

/* Inputs */
QLineEdit {
    background: #141414;
    border: 1px solid #303030;
    border-radius: 4px;
    padding: 4px 8px;
    min-height: 18px;
    color: #e8e8e8;
    selection-background-color: #2f4237;
    selection-color: #f4f4f4;
}
QLineEdit:hover {
    border-color: #464646;
}
QLineEdit:focus {
    border: 1px solid #8fc29d;
    background: #121212;
}
QLineEdit[readOnly="true"] {
    background: #161616;
    border-color: #282828;
    color: #b0b6be;
}
QLineEdit[readOnly="true"]:hover {
    border-color: #383838;
}

/* Buttons & Combos */
QPushButton, QComboBox {
    background: #252525;
    border: 1px solid #383838;
    border-radius: 4px;
    padding: 4px 9px;
    min-height: 20px;
    color: #e4e4e4;
    font-size: 12.5px;
}
QPushButton:hover, QComboBox:hover {
    background: #303030;
    border-color: #4b4b4b;
}
QPushButton:pressed {
    background: #1f1f1f;
    border-color: #424242;
}
QPushButton:focus, QComboBox:focus {
    border: 1px solid #a8a8a8;
    outline: none;
}
QPushButton:checked {
    background: #353535;
    border-color: #6b6b6b;
}
QPushButton:disabled, QComboBox:disabled {
    color: #646464;
    background: #202020;
    border-color: #2b2b2b;
}
QPushButton#compactBtn {
    background: transparent;
    border: 1px solid transparent;
    padding: 2px 7px;
    min-height: 18px;
    font-size: 11.5px;
    color: #b0b0b0;
}
QPushButton#compactBtn:hover {
    background: #292929;
    border-color: #3d3d3d;
    color: #ececec;
}
QPushButton#compactBtn:disabled {
    background: transparent;
    border-color: transparent;
    color: #525252;
}
QPushButton#disclosureBtn {
    background: transparent;
    border: 1px solid transparent;
    border-radius: 3px;
    padding: 2px 4px;
    min-height: 18px;
    font-size: 11.5px;
    font-weight: 500;
    color: #8f8f8f;
    text-align: left;
}
QPushButton#disclosureBtn:hover {
    background: #242424;
    color: #d6d6d6;
}
QComboBox#profileCombo {
    background: #1d1d1d;
    border: 1px solid #2c2c2c;
    padding: 2px 8px;
    min-height: 20px;
    font-size: 12px;
}
QComboBox#profileCombo:hover {
    background: #242424;
    border-color: #3d3d3d;
}
QPushButton#secondaryAction {
    background: #262626;
    border-color: #3d3d3d;
    color: #e8e8e8;
    font-weight: 500;
}
QPushButton#secondaryAction:hover {
    background: #323232;
    border-color: #525252;
}
QPushButton#dangerAction {
    background: transparent;
    border-color: transparent;
    color: #b5b5b5;
}
QPushButton#dangerAction:hover {
    background: #342121;
    border-color: #8f4c48;
    color: #f0a19c;
}
QPushButton#dangerAction:disabled {
    background: transparent;
    border-color: transparent;
    color: #555555;
}
QPushButton#launch {
    background: #e6e6e6;
    border: 1px solid #f0f0f0;
    color: #181818;
    font-size: 12.5px;
    font-weight: 600;
    padding: 4px 13px;
    min-height: 20px;
}
QPushButton#launch:hover {
    background: #ffffff;
    border-color: #ffffff;
}
QPushButton#launch:pressed {
    background: #d0d0d0;
    border-color: #d0d0d0;
}
QPushButton#launch:focus {
    border: 1px solid #8fc29d;
}
QPushButton#launch:disabled {
    background: #2e2e2e;
    border-color: #383838;
    color: #787878;
}

/* Lists & Console Log */
QListWidget {
    background: transparent;
    border: none;
    outline: none;
    padding: 2px 0px;
}
QListWidget:focus {
    border: none;
    outline: none;
}
QTextEdit, QPlainTextEdit {
    background: #141414;
    border: 1px solid #2b2b2b;
    border-radius: 4px;
    padding: 6px 8px;
    color: #d2d2d2;
    selection-background-color: #2f4237;
    selection-color: #f4f4f4;
}
QPlainTextEdit:focus {
    border-color: #505050;
}
QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: top right;
    border: none;
    width: 22px;
}
QComboBox::down-arrow {
    width: 10px;
    height: 10px;
}
QComboBox QAbstractItemView {
    background: #252525;
    border: 1px solid #3c3c3c;
    color: #ececec;
    selection-background-color: #393939;
}
QToolTip {
    background: #2a2a2a;
    color: #ececec;
    border: 1px solid #484848;
    padding: 5px 7px;
}

/* Quiet Arrowless Hover-Revealed Scrollbars */
QScrollBar:vertical {
    background: transparent;
    width: 8px;
    margin: 2px 0px;
    border: none;
}
QScrollBar:horizontal {
    background: transparent;
    height: 8px;
    margin: 0px 2px;
    border: none;
}
QScrollBar::handle:vertical {
    background: transparent;
    border-radius: 2px;
    min-height: 28px;
    margin: 0px 2px;
}
QScrollBar::handle:horizontal {
    background: transparent;
    border-radius: 2px;
    min-width: 28px;
    margin: 2px 0px;
}
QScrollBar[scrollActive="true"]::handle:vertical,
QScrollBar[scrollActive="true"]::handle:horizontal {
    background: #525252;
}
QScrollBar[scrollActive="true"]::handle:vertical:hover,
QScrollBar[scrollActive="true"]::handle:horizontal:hover {
    background: #737373;
}
QScrollBar::add-line, QScrollBar::sub-line,
QScrollBar::add-page, QScrollBar::sub-page {
    background: transparent;
    border: none;
    height: 0px;
    width: 0px;
}
'''
