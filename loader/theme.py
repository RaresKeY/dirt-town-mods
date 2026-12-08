"""Charcoal integrated panes adapted from the user's default UI references."""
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
}

STYLE = '''
QMainWindow {
    background: #181818;
    color: #ececec;
}
QWidget {
    color: #ececec;
    font-family: "Noto Sans", "Segoe UI", sans-serif;
    font-size: 13px;
}
QWidget#root {
    background: #181818;
}
QWidget#transparent, QWidget#providerBox {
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
    font-size: 11px;
    font-weight: 600;
    padding: 2px 8px;
    border-radius: 3px;
    background: #252525;
    border: 1px solid #353535;
    color: #9e9e9e;
}
QLabel#modPill[enabled="true"] {
    background: #1f2e24;
    border-color: #365942;
    color: #8fc29d;
}
QLabel#summaryText {
    color: #c2c2c2;
    font-size: 12px;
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
QLabel#message[severity="ok"] {
    color: #8fc29d;
}
QLabel#message[severity="warning"], QLabel[severity="warning"] {
    color: #dfba7c;
}
QLabel#message[severity="error"], QLabel#launchStatusText[severity="error"], QLabel[severity="error"] {
    color: #ee8f89;
}

/* Integrated Pane Surfaces */
QFrame#header {
    background: #191919;
    border: none;
    border-bottom: 1px solid #2c2c2c;
}
QFrame#sidebar {
    background: #181818;
    border: none;
}
QFrame#details {
    background: #1e1e1e;
    border: none;
}
QFrame#footer {
    background: #1a1a1a;
    border: none;
    border-top: 1px solid #2c2c2c;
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

/* Buttons */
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
QPushButton:disabled {
    color: #646464;
    background: #202020;
    border-color: #2b2b2b;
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
    background: #252525;
    border-color: #383838;
    color: #d6d6d6;
}
QPushButton#dangerAction:hover {
    background: #342121;
    border-color: #8f4c48;
    color: #f0a19c;
}
QPushButton#dangerAction:disabled {
    background: #202020;
    border-color: #2b2b2b;
    color: #646464;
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
    border: none;
    width: 22px;
}
QComboBox QAbstractItemView {
    background: #252525;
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
