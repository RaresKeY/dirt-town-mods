"""Run explicit Mod Inbox actions in the two desktop loaders."""

from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from test_ui import LOADER_DIR, _make_native_zip, _make_steam_fixture, _make_win64_dll, sha256_bytes

import library


class TestDesktopModInbox(unittest.TestCase):
    def _check_inbox(self, backend: str) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            stock = b"mod inbox"
            kit, game, _ = _make_steam_fixture(root, stock)
            data = root / "data"
            inbox = library.mod_inbox_path(data)

            with patch("steam.discover", return_value=[game]), \
                 patch.object(library, "list_inbox_entries", wraps=library.list_inbox_entries) as scan:
                if backend == "qt":
                    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
                    try:
                        from PySide6.QtCore import Qt
                        from PySide6.QtWidgets import QApplication, QDialog, QLineEdit, QPushButton
                    except ImportError:
                        self.skipTest("PySide6 unavailable")
                    import ui as ui_module

                    qt_app = QApplication.instance() or QApplication([])
                    self.assertEqual(qt_app.platformName(), "offscreen")
                    window = ui_module.Window(kit, data, LOADER_DIR)
                    close = window.close
                    status_text = window.status.text
                    replacement = (ui_module.QMessageBox, "question")
                    approve = ui_module.QMessageBox.StandardButton.Yes
                    cancel = ui_module.QMessageBox.StandardButton.Cancel

                    def show_inbox() -> tuple[str, list[str]]:
                        picker, entries = window.create_mod_inbox_dialog()
                        try:
                            return picker.findChild(QLineEdit).text(), [
                                entries.item(i).text() for i in range(entries.count())
                            ]
                        finally:
                            picker.close()

                    def import_selected(name: str) -> None:
                        build_dialog = window.create_mod_inbox_dialog

                        def choose_entry() -> tuple[QDialog, object]:
                            picker, entries = build_dialog()
                            button = next(
                                item for item in picker.findChildren(QPushButton) if item.text() == "Import Selected"
                            )
                            self.assertFalse(button.isEnabled())
                            row = next(i for i in range(entries.count()) if entries.item(i).text() == name)
                            entries.setCurrentRow(row)
                            self.assertTrue(button.isEnabled())
                            picker.exec = lambda: QDialog.DialogCode.Accepted
                            return picker, entries

                        with patch.object(window, "create_mod_inbox_dialog", side_effect=choose_entry):
                            window.on_mod_inbox()

                    def check_mod(mod_id: str) -> None:
                        row = next(i for i, mod in enumerate(window.mods) if mod.id == mod_id)
                        window.mod_list.item(row).setCheckState(Qt.CheckState.Checked)
                else:
                    try:
                        import tkinter as tk
                    except ImportError:
                        self.skipTest("Tkinter unavailable")
                    try:
                        root_tk = tk.Tk()
                    except tk.TclError as err:
                        self.skipTest(f"Tk display unavailable: {err}")
                    import ui_tk as ui_module

                    root_tk.withdraw()
                    window = ui_module.TkLoaderApp(root_tk, kit, data, LOADER_DIR)
                    close = root_tk.destroy
                    status_text = window.status_var.get
                    replacement = (ui_module.messagebox, "askokcancel")
                    approve, cancel = True, False

                    def inbox_list(picker: tk.Toplevel) -> tk.Listbox:
                        return next(
                            widget for frame in picker.winfo_children() for widget in frame.winfo_children()
                            if isinstance(widget, tk.Listbox)
                        )

                    def show_inbox() -> tuple[str, list[str]]:
                        picker, _ = window.create_mod_inbox_dialog()
                        try:
                            folder = next(widget for widget in picker.winfo_children() if isinstance(widget, tk.Entry))
                            return folder.get(), list(inbox_list(picker).get(0, "end"))
                        finally:
                            picker.destroy()

                    def import_selected(name: str) -> None:
                        def choose_entry(picker: tk.Toplevel) -> None:
                            entries = inbox_list(picker)
                            button = next(
                                widget for frame in picker.winfo_children() for widget in frame.winfo_children()
                                if isinstance(widget, ui_module.ttk.Button) and widget.cget("text") == "Import Selected"
                            )
                            self.assertEqual(str(button.cget("state")), "disabled")
                            entries.selection_set(list(entries.get(0, "end")).index(name))
                            button.configure(state="normal")
                            button.invoke()

                        with patch.object(tk.Toplevel, "grab_set"), \
                             patch.object(root_tk, "wait_window", side_effect=choose_entry):
                            window.on_mod_inbox()

                    def check_mod(mod_id: str) -> None:
                        window.mod_check_vars[mod_id].set(True)

                try:
                    self.assertFalse(inbox.exists())
                    scan.assert_not_called()
                    self.assertEqual(show_inbox(), (str(inbox), []))
                    self.assertTrue(inbox.is_dir())
                    self.assertEqual(window.mods, [])
                    stock_sha = sha256_bytes(stock)
                    first = _make_native_zip(inbox / "first.zip", "inbox-mod", "Inbox Test", stock_sha)
                    second = _make_native_zip(
                        inbox / "second.zip", "inbox-mod", "Inbox Test", stock_sha, version="2.0",
                    )
                    other = _make_native_zip(inbox / "other.zip", "other", "Other Mod", stock_sha)
                    self.assertCountEqual(show_inbox()[1], [first.name, second.name, other.name])
                    self.assertEqual(window.mods, [])

                    with patch.object(window, "confirm_untrusted_dlls", return_value=True) as trust:
                        import_selected(first.name)
                        self.assertEqual([(mod.id, mod.version) for mod in window.mods], [("inbox-mod", "1.0.0")])
                        self.assertEqual(window.enabled_mods(), [])
                        trust.assert_called()

                        check_mod("inbox-mod")
                        window._import_mod_inbox_entry(first.name)
                        self.assertIn("matches the library copy", status_text())
                        self.assertEqual([mod.version for mod in window.enabled_mods()], ["1.0.0"])

                        replacement_bytes = second.read_bytes()
                        changed = _make_native_zip(
                            root / "changed.zip", "inbox-mod", "Changed Mod", stock_sha, version="3.0",
                        )
                        for package in (changed, other):
                            with self.subTest(replacement_source=package.name):
                                def approve_after_change(*args, **kwargs):
                                    second.write_bytes(package.read_bytes())
                                    return approve

                                with patch.object(*replacement, side_effect=approve_after_change) as confirm:
                                    window._import_mod_inbox_entry(second.name)
                                    confirm.assert_called_once()
                                self.assertIn("review", status_text().lower())
                                self.assertEqual([mod.version for mod in window.enabled_mods()], ["1.0.0"])
                                self.assertEqual([mod.id for mod in window.mods], ["inbox-mod"])
                                second.write_bytes(replacement_bytes)

                        with patch.object(*replacement, return_value=cancel) as confirm:
                            window._import_mod_inbox_entry(second.name)
                            confirm.assert_called_once()
                            self.assertEqual([mod.version for mod in window.enabled_mods()], ["1.0.0"])
                            confirm.reset_mock()
                            confirm.return_value = approve
                            window._import_mod_inbox_entry(second.name)
                            confirm.assert_called_once()
                        self.assertEqual([(mod.id, mod.version) for mod in window.mods], [("inbox-mod", "2.0")])
                        self.assertEqual(window.enabled_mods(), [])

                        check_mod("inbox-mod")
                        window._import_mod_inbox_entry(first.name)
                        self.assertIn("is in Archived Mods", status_text())
                        self.assertEqual([mod.version for mod in window.enabled_mods()], ["2.0"])

                        dll = inbox / "Local.dll"
                        dll.write_bytes(_make_win64_dll(b"INBOX_OVERRIDE"))
                        trust.reset_mock()
                        trust.return_value = False
                        window._import_mod_inbox_entry(dll.name)
                        trust.assert_called_once()
                        self.assertTrue(trust.call_args.kwargs["chainload_override"])
                        self.assertEqual([mod.id for mod in window.mods], ["inbox-mod"])
                finally:
                    close()

    def test_qt_requires_explicit_selection_for_inbox_imports(self) -> None:
        self._check_inbox("qt")

    def test_tk_requires_explicit_selection_for_inbox_imports(self) -> None:
        self._check_inbox("tk")


if __name__ == "__main__":
    unittest.main()
