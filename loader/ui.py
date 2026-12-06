"""PySide6 desktop GUI for the Dirt Town Native Mod Loader."""

from __future__ import annotations

from pathlib import Path

from PySide6.QtCore import QSettings, QUrl
from PySide6.QtGui import QDesktopServices
from PySide6.QtWidgets import (
    QApplication,
    QFileDialog,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QMainWindow,
    QPlainTextEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core import (
    ModPackage,
    discover_mods,
    import_mod_zip,
    inspect_game,
    install_to_steam,
    restore_steam,
    stage_copy,
)
import steam
from theme import STYLE


class Window(QMainWindow):
    def __init__(self, kit_dir: Path, data_dir: Path, loader_dir: Path):
        super().__init__()
        self.kit_dir = kit_dir
        self.data_dir = data_dir
        self.loader_dir = loader_dir
        self.prefs = QSettings(str(data_dir / "loader.ini"), QSettings.Format.IniFormat)
        self.mods: list[ModPackage] = []
        self.provider_inputs: dict[str, QLineEdit] = {}

        self.setWindowTitle("Dirt Town Native Mod Loader")
        self.resize(860, 560)
        self.setMinimumSize(640, 440)
        self.setStyleSheet(STYLE + """
            QListWidget::item { padding: 7px 10px; }
            QListWidget::item:selected { background: #353535; }
            QLabel#message { padding: 7px 12px; }
        """)

        root = QWidget()
        frame = QVBoxLayout(root)
        frame.setContentsMargins(0, 0, 0, 0)
        frame.setSpacing(0)

        header = QFrame(objectName="header")
        hl = QHBoxLayout(header)
        hl.addWidget(QLabel("Dirt Town Native Mod Loader", objectName="title"))
        hl.addStretch()
        hl.addWidget(QLabel(f"Steam build {steam.BUILD}", objectName="muted"))
        frame.addWidget(header)

        body = QHBoxLayout()
        body.setSpacing(0)

        sidebar = QWidget()
        sidebar.setFixedWidth(220)
        sl = QVBoxLayout(sidebar)
        sl.setContentsMargins(8, 8, 8, 8)
        sl.setSpacing(6)
        self.mod_list = QListWidget()
        self.mod_list.setAccessibleName("Imported mods")
        sl.addWidget(self.mod_list, 1)
        self.import_btn = QPushButton("Import Mod ZIP…")
        self.import_btn.clicked.connect(self.on_import)
        sl.addWidget(self.import_btn)
        body.addWidget(sidebar)

        pane = QFrame(objectName="details")
        fields = QVBoxLayout(pane)
        fields.setContentsMargins(16, 14, 16, 12)
        self.summary = QLabel("Import a Dirt Town mod ZIP (e.g. Dirt Town DLSS & DLAA) to get started.")
        self.summary.setWordWrap(True)
        fields.addWidget(self.summary)

        self.form = QFormLayout()
        fields.addLayout(self.form)

        games = steam.discover()
        default_game = str(self.prefs.value("game", str(games[0]) if games else ""))
        self.game_edit = QLineEdit(default_game)
        self.game_edit.setPlaceholderText("Steamapps/common/Dirt Town")
        game_row = QWidget()
        gl = QHBoxLayout(game_row)
        gl.setContentsMargins(0, 0, 0, 0)
        gl.addWidget(self.game_edit, 1)
        browse_game = QPushButton("Browse")
        browse_game.clicked.connect(self.browse_game)
        gl.addWidget(browse_game)
        self.form.addRow("Steam game", game_row)

        self.game_badge = QLabel("Not checked", objectName="muted")
        self.form.addRow("Game status", self.game_badge)

        self.provider_box = QWidget()
        self.provider_form = QFormLayout(self.provider_box)
        self.provider_form.setContentsMargins(0, 0, 0, 0)
        fields.addWidget(self.provider_box)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(200)
        self.log.setPlaceholderText("Installation and verification log appears here.")
        fields.addWidget(self.log, 1)
        body.addWidget(pane, 1)
        frame.addLayout(body, 1)

        footer = QFrame(objectName="footer")
        actions = QHBoxLayout(footer)
        self.open_game_btn = QPushButton("Open folder")
        self.open_game_btn.clicked.connect(self.on_open_game)
        self.restore_btn = QPushButton("Restore Stock")
        self.restore_btn.clicked.connect(self.on_restore)
        self.stage_btn = QPushButton("Stage Copy…")
        self.stage_btn.clicked.connect(self.on_stage)
        self.install_btn = QPushButton("Install to Steam", objectName="launch")
        self.install_btn.clicked.connect(self.on_install)
        self.launch_btn = QPushButton("Launch via Steam")
        self.launch_btn.clicked.connect(self.on_launch)
        actions.addWidget(self.open_game_btn)
        actions.addWidget(self.restore_btn)
        actions.addStretch()
        actions.addWidget(self.stage_btn)
        actions.addWidget(self.install_btn)
        actions.addWidget(self.launch_btn)
        frame.addWidget(footer)

        self.status = QLabel("Ready.", objectName="message")
        self.status.setWordWrap(True)
        frame.addWidget(self.status)
        self.setCentralWidget(root)

        self.mod_list.currentRowChanged.connect(self.on_select_mod)
        self.game_edit.textChanged.connect(self.refresh_state)
        self.reload_mods()
        self.refresh_state()

    def append_log(self, text: str) -> None:
        self.log.appendPlainText(text)

    def current_mod(self) -> ModPackage | None:
        row = self.mod_list.currentRow()
        if 0 <= row < len(self.mods):
            return self.mods[row]
        return None

    def reload_mods(self, select_id: str | None = None) -> None:
        self.mods = discover_mods(self.kit_dir, self.data_dir)
        self.mod_list.clear()
        for mod in self.mods:
            self.mod_list.addItem(f"{mod.name} (v{mod.version})")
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

    def _clear_provider_rows(self) -> None:
        while self.provider_form.rowCount():
            self.provider_form.removeRow(0)
        self.provider_inputs.clear()

    def on_select_mod(self, _row: int) -> None:
        self._clear_provider_rows()
        mod = self.current_mod()
        if mod is None:
            self.summary.setText("No mod packages imported yet. Click 'Import Mod ZIP…' to add a mod.")
            self.refresh_state()
            return
        self.summary.setText(f"{mod.summary}\nTarget: Steam App {mod.steam_app_id}, Build {mod.steam_build_id}.")
        for spec in mod.providers:
            saved = str(self.prefs.value(f"provider/{spec.id}", ""))
            entry = QLineEdit(saved)
            entry.setPlaceholderText(f"Select {spec.filename} ({spec.label})")
            entry.setToolTip(f"Expected SHA-256: {spec.sha256}\nOfficial source: {spec.source_url}")
            pick = QPushButton("Browse")

            def make_picker(target_entry: QLineEdit, title: str):
                def _pick():
                    sel, _ = QFileDialog.getOpenFileName(self, title, target_entry.text(), "DLL files (*.dll)")
                    if sel:
                        target_entry.setText(sel)
                        self.prefs.setValue(f"provider/{spec.id}", sel)
                return _pick

            pick.clicked.connect(make_picker(entry, f"Select {spec.filename}"))
            row = QWidget()
            rl = QHBoxLayout(row)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.addWidget(entry, 1)
            rl.addWidget(pick)
            self.provider_form.addRow(spec.filename, row)
            self.provider_inputs[spec.id] = entry
        self.refresh_state()

    def browse_game(self) -> None:
        chosen = QFileDialog.getExistingDirectory(self, "Select Steam Dirt Town Folder", self.game_edit.text())
        if chosen:
            self.game_edit.setText(chosen)

    def refresh_state(self) -> None:
        raw = self.game_edit.text().strip()
        self.prefs.setValue("game", raw)
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        has_mod = self.current_mod() is not None
        self.open_game_btn.setEnabled(has_game)
        self.install_btn.setEnabled(has_game and has_mod)
        self.stage_btn.setEnabled(has_game and has_mod)
        if not has_game:
            self.game_badge.setText("Select folder containing dirttown.exe")
            self.restore_btn.setEnabled(False)
            return
        try:
            st = inspect_game(Path(raw), self.data_dir, self.loader_dir)
            backup_txt = "verified backup ready" if st.backup_verified else "no backup yet"
            if st.state == "stock":
                self.game_badge.setText(f"Stock build {steam.BUILD} ({backup_txt})")
            elif st.state == "modded":
                self.game_badge.setText(f"Modded: {st.active_mod_name or st.active_mod_id} ({backup_txt})")
            else:
                self.game_badge.setText(f"Modified / different build ({backup_txt})")
            self.restore_btn.setEnabled(st.backup_verified)
        except Exception as err:
            self.game_badge.setText(str(err))
            self.restore_btn.setEnabled(False)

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
            self.append_log(f"Imported {pkg.name} v{pkg.version} ({pkg.id}).")
            self.status.setText(f"Imported {pkg.name} v{pkg.version}.")
            self.reload_mods(select_id=pkg.id)
        except Exception as err:
            self.append_log(f"Import failed: {err}")
            self.status.setText(f"Import failed: {err}")

    def on_install(self) -> None:
        mod = self.current_mod()
        if mod is None:
            return
        try:
            game = Path(self.game_edit.text().strip())
            state = install_to_steam(game, mod, self.data_dir, self.loader_dir, provider_paths=self._provider_map())
            self.append_log(
                f"Installed {state['mod_name']} v{state['mod_version']} into {game}.\n"
                f"Verified stock backup preserved at {state['backup_path']}.\n"
                "Launch Dirt Town through Steam to play."
            )
            self.status.setText(f"Installed {state['mod_name']}. Launch via Steam.")
        except Exception as err:
            self.append_log(f"Install failed: {err}")
            self.status.setText(f"Install failed: {err}")
        self.refresh_state()

    def on_restore(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            restored = restore_steam(game, self.data_dir)
            self.append_log(f"Restored verified stock {restored} and removed managed mod files.")
            self.status.setText("Restored stock Dirt Town executable.")
        except Exception as err:
            self.append_log(f"Restore failed: {err}")
            self.status.setText(f"Restore failed: {err}")
        self.refresh_state()

    def on_stage(self) -> None:
        mod = self.current_mod()
        if mod is None:
            return
        parent = QFileDialog.getExistingDirectory(self, "Choose Parent Folder for Staged Copy")
        if not parent:
            return
        target = Path(parent) / f"dirt-town-{mod.id}-staged"
        try:
            out = stage_copy(Path(self.game_edit.text().strip()), target, mod, self.data_dir, self._provider_map())
            self.append_log(f"Staged patched files to {out}.")
            self.status.setText(f"Staged copy at {out}.")
        except Exception as err:
            self.append_log(f"Stage failed: {err}")
            self.status.setText(f"Stage failed: {err}")

    def on_open_game(self) -> None:
        raw = self.game_edit.text().strip()
        if raw:
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(Path(raw).expanduser().resolve())))

    def on_launch(self) -> None:
        try:
            steam.launch_via_steam()
            self.append_log(f"Requested Steam launch (steam://rungameid/{steam.APP_ID}).")
            self.status.setText("Launched Dirt Town via Steam.")
        except Exception as err:
            self.append_log(f"Launch failed: {err}")
            self.status.setText(f"Launch failed: {err}")


def run(kit_dir: Path, data_dir: Path, loader_dir: Path) -> int:
    app = QApplication([])
    app.setApplicationName("Dirt Town Native Mod Loader")
    win = Window(kit_dir, data_dir, loader_dir)
    win.show()
    return app.exec()
