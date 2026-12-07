"""PySide6 multi-mod desktop GUI for Dirt Town Native Mod Loader (v0.2.0)."""

from __future__ import annotations

from pathlib import Path
import sys

from PySide6.QtCore import QSettings, QUrl, Qt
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
    QListWidgetItem,
    QMainWindow,
    QPlainTextEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core import (
    HOST_DLL_NAME,
    LOG_FILENAME,
    INGAME_CONTROL_ID,
    ModPackage,
    ProviderSpec,
    default_enabled_for_mod,
    deploy_to_steam,
    discover_mods,
    ensure_proton_dll_override,
    import_mod_zip,
    inspect_game,
    saved_ingame_choices,
    uninstall_from_steam,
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
        self.resize(880, 580)
        self.setMinimumSize(660, 510)
        self.setStyleSheet(STYLE + """
            QListWidget::item { padding: 7px 10px; }
            QListWidget::item:selected { background: #353535; }
            QPushButton#launch { padding-left: 12px; padding-right: 12px; }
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
        hl.addWidget(QLabel(f"Runtime Host ABI v1 · Build {steam.BUILD}", objectName="muted"))
        frame.addWidget(header)

        body = QHBoxLayout()
        body.setSpacing(0)

        sidebar = QWidget()
        sidebar.setFixedWidth(260)
        sl = QVBoxLayout(sidebar)
        sl.setContentsMargins(8, 8, 8, 8)
        sl.setSpacing(6)
        sl.addWidget(QLabel("Mods (check to enable)", objectName="muted"))
        self.mod_list = QListWidget()
        self.mod_list.setAccessibleName("Imported mods")
        self.mod_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.mod_list.setTextElideMode(Qt.TextElideMode.ElideRight)
        sl.addWidget(self.mod_list, 1)
        self.import_btn = QPushButton("Import Mod ZIP…")
        self.import_btn.clicked.connect(self.on_import)
        sl.addWidget(self.import_btn)
        body.addWidget(sidebar)

        pane = QFrame(objectName="details")
        fields = QVBoxLayout(pane)
        fields.setContentsMargins(16, 14, 16, 12)
        self.summary = QLabel("Import one or more Dirt Town mod ZIPs, check the ones you want, and click Apply to Steam.")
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

        if sys.platform.startswith("linux"):
            proton_hint = QLineEdit('WINEDLLOVERRIDES="version=n,b" %command%')
            proton_hint.setReadOnly(True)
            proton_hint.setCursorPosition(0)
            proton_hint.setToolTip(
                "Configured automatically in Dirt Town's Proton prefix on Apply/Launch. "
                "Only needed in Steam -> Dirt Town -> Properties -> Launch Options as a manual fallback."
            )
            self.form.addRow("Proton option", proton_hint)

        status_row = QHBoxLayout()
        status_label = QLabel("Status")
        status_label.setAlignment(Qt.AlignmentFlag.AlignTop)
        status_row.addWidget(status_label)
        self.game_badge = QLabel("Not checked", objectName="muted")
        self.game_badge.setTextFormat(Qt.TextFormat.PlainText)
        self.game_badge.setWordWrap(True)
        status_row.addWidget(self.game_badge, 1)
        fields.addLayout(status_row)

        self.provider_box = QWidget()
        self.provider_form = QFormLayout(self.provider_box)
        self.provider_form.setContentsMargins(0, 0, 0, 0)
        fields.addWidget(self.provider_box)

        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(200)
        self.log.setPlaceholderText("Deployment log appears here. Stock dirttown.exe is never modified on disk.")
        fields.addWidget(self.log, 1)
        body.addWidget(pane, 1)
        frame.addLayout(body, 1)

        footer = QFrame(objectName="footer")
        actions = QHBoxLayout(footer)
        self.open_game_btn = QPushButton("Open folder")
        self.open_game_btn.clicked.connect(self.on_open_game)
        self.open_log_btn = QPushButton("Open runtime log")
        self.open_log_btn.clicked.connect(self.on_open_log)
        self.uninstall_btn = QPushButton("Uninstall (Vanilla)")
        self.uninstall_btn.clicked.connect(self.on_uninstall)
        self.apply_btn = QPushButton("Apply to Steam", objectName="launch")
        self.apply_btn.clicked.connect(self.on_apply)
        self.launch_btn = QPushButton("Launch via Steam")
        self.launch_btn.clicked.connect(self.on_launch)
        actions.addWidget(self.open_game_btn)
        actions.addWidget(self.open_log_btn)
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
        self.mod_list.blockSignals(True)
        self.mod_list.clear()
        enabled_so_far: list[ModPackage] = []
        for mod in self.mods:
            item = QListWidgetItem(mod.name)
            item.setToolTip(mod.name)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            default_en = default_enabled_for_mod(mod, self.kit_dir, enabled_so_far)
            saved_en = saved.get(mod.id, self.prefs.value(f"enabled/{mod.id}", default_en))
            checked = saved_en in (True, "true", "True", 1, "1")
            if checked and any(mod.id in m.conflicts or m.id in mod.conflicts for m in enabled_so_far):
                checked = False
                self.prefs.setValue(f"enabled/{mod.id}", False)
            if mod.id in saved:
                self.prefs.setValue(f"enabled/{mod.id}", checked)
            if checked:
                enabled_so_far.append(mod)
            item.setCheckState(Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked)
            self.mod_list.addItem(item)
        self.mod_list.blockSignals(False)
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
        self.rebuild_providers()

    def on_select_mod(self, row: int) -> None:
        if 0 <= row < len(self.mods):
            mod = self.mods[row]
            conflict_txt = f" · Exclusive with: {', '.join(mod.conflicts)}" if mod.conflicts else ""
            req_txt = f" · Requires: {', '.join(mod.requires)}" if mod.requires else ""
            if mod.shader_pack:
                atlas_txt = " + 1K GPU atlas" if mod.shader_pack.atlas else ""
                kind_txt = f"Shader pack: mods/{mod.id}/ ({len(mod.shader_pack.patch_files)} shaders{atlas_txt})"
            else:
                kind_txt = f"Plugin: mods/{mod.id}/{mod.plugin_dll_name}"
            builds_txt = ", ".join(mod.supported_builds) if mod.supported_builds else mod.steam_build_id
            build_lbl = "Target builds" if len(mod.supported_builds) > 1 else "Target build"
            self.summary.setText(
                f"{mod.summary}\n{kind_txt} · {build_lbl} {builds_txt}{req_txt}{conflict_txt}."
            )
        else:
            self.summary.setText("No mods imported yet. Click 'Import Mod ZIP…' to add Dirt Town plugins.")

    def on_checks_changed(self, changed_item: QListWidgetItem) -> None:
        changed_row = self.mod_list.row(changed_item)
        if 0 <= changed_row < len(self.mods) and changed_item.checkState() == Qt.CheckState.Checked:
            chosen = self.mods[changed_row]
            self.mod_list.blockSignals(True)
            for i, other in enumerate(self.mods):
                if i != changed_row and (other.id in chosen.conflicts or chosen.id in other.conflicts):
                    it = self.mod_list.item(i)
                    if it and it.checkState() == Qt.CheckState.Checked:
                        it.setCheckState(Qt.CheckState.Unchecked)
                        self.append_log(f"Unchecked {other.name} (conflicts with {chosen.name}).")
                if other.id in chosen.requires:
                    it = self.mod_list.item(i)
                    if it and it.checkState() != Qt.CheckState.Checked:
                        it.setCheckState(Qt.CheckState.Checked)
                        self.append_log(f"Auto-enabled {other.name} (required by {chosen.name}).")
            self.mod_list.blockSignals(False)
        for i, mod in enumerate(self.mods):
            it = self.mod_list.item(i)
            if it:
                self.prefs.setValue(f"enabled/{mod.id}", it.checkState() == Qt.CheckState.Checked)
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

            pick.setProperty("providerId", spec.id)
            pick.setProperty("providerFile", spec.filename)
            pick.clicked.connect(self.browse_provider)
            row = QWidget()
            rl = QHBoxLayout(row)
            rl.setContentsMargins(0, 0, 0, 0)
            rl.addWidget(entry, 1)
            rl.addWidget(pick)
            self.provider_form.addRow(spec.filename, row)
            self.provider_inputs[spec.id] = entry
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

    def refresh_state(self) -> None:
        raw = self.game_edit.text().strip()
        self.prefs.setValue("game", raw)
        has_game = bool(raw and (Path(raw).expanduser() / "dirttown.exe").is_file())
        self.open_game_btn.setEnabled(has_game)
        self.apply_btn.setEnabled(has_game)
        if not has_game:
            self.game_badge.setText("Select folder containing dirttown.exe")
            self.uninstall_btn.setEnabled(False)
            self.open_log_btn.setEnabled(False)
            return
        try:
            st = inspect_game(Path(raw), self.kit_dir, self.loader_dir)
            exe_txt = f"Stock build {st.build_id}" if st.exe_is_stock else "Different/modified exe"
            if st.host_installed:
                mods_txt = ", ".join(st.active_mods) if st.active_mods else "host only"
                self.game_badge.setText(f"{exe_txt} · Host active ({mods_txt})")
            else:
                self.game_badge.setText(f"{exe_txt} · Vanilla (host not installed)")
            self.uninstall_btn.setEnabled(st.host_installed or bool(st.active_mods))
            self.open_log_btn.setEnabled(st.has_log)
        except Exception as err:
            self.game_badge.setText(str(err))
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
            self.status.setText(f"Imported {pkg.name} v{pkg.version}.")
            self.reload_mods(select_id=pkg.id)
        except Exception as err:
            self.append_log(f"Import failed: {err}")
            self.status.setText(f"Import failed: {err}")

    def on_apply(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            selected = self.enabled_mods()
            state = deploy_to_steam(
                game, selected, self.kit_dir, self.data_dir, self.loader_dir,
                provider_paths=self._provider_map(),
            )
            names = ", ".join(state["enabled_mods"]) or "none (host only)"
            self.append_log(f"Applied runtime host (version.dll) + mods [{names}] to {game}. Stock dirttown.exe untouched.")
            if sys.platform.startswith("linux"):
                if state.get("proton_override"):
                    self.append_log("Configured Proton DLL override (version=native,builtin) automatically — no Steam Launch Options needed.")
                else:
                    self.append_log('Proton prefix not found yet: launch Dirt Town once and re-apply, or set Steam Launch Option -> WINEDLLOVERRIDES="version=n,b" %command%')
            self.status.setText(f"Applied ({len(state['enabled_mods'])} mod(s) active). Launch via Steam.")
        except Exception as err:
            self.append_log(f"Apply failed: {err}")
            self.status.setText(f"Apply failed: {err}")
        self.refresh_state()

    def on_uninstall(self) -> None:
        try:
            game = Path(self.game_edit.text().strip())
            uninstall_from_steam(game, self.data_dir)
            self.append_log("Removed version.dll host and managed mods. Game is pure vanilla.")
            self.status.setText("Uninstalled mods (vanilla).")
        except Exception as err:
            self.append_log(f"Uninstall failed: {err}")
            self.status.setText(f"Uninstall failed: {err}")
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
