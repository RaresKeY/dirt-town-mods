"""Installation controls must stay reachable as the form grows on short screens."""

import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

LOADER = Path(__file__).resolve().parents[1] / "loader"
if str(LOADER) not in sys.path:
    sys.path.insert(0, str(LOADER))


class SteamPanelTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.data = Path(folder.name)
        self.kit = self.data / "kit"
        discovery = patch("steam.discover", return_value=[])
        discovery.start()
        self.addCleanup(discovery.stop)

    def test_qt_advanced_overflow_is_visible_and_reachable(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtWidgets import QApplication
        except ImportError:
            self.skipTest("PySide6 unavailable")
        import ui

        app = QApplication.instance() or QApplication([])
        window = ui.Window(self.kit, self.data, LOADER)
        self.addCleanup(window.close)
        window.resize(780, 580)
        window.show()
        window._toggle_advanced_section()
        for _ in range(4):
            app.processEvents()
        area = window.right_splitter.widget(1)
        vertical = area.verticalScrollBar()
        self.assertGreater(vertical.maximum(), 0)
        self.assertTrue(vertical.property("scrollActive"))
        horizontal = area.horizontalScrollBar()
        if horizontal.maximum():
            self.assertTrue(horizontal.isVisible())
            self.assertTrue(horizontal.property("scrollActive"))
        vertical.setValue(vertical.maximum())
        app.processEvents()
        bottom = window.log.mapTo(area.viewport(), window.log.rect().bottomLeft())
        self.assertTrue(area.viewport().rect().contains(bottom), bottom)
        for widget in (window.uninstall_switch_saves_btn, window.advanced_toggle_btn):
            area.ensureWidgetVisible(widget)
            app.processEvents()
            center = widget.mapTo(area.viewport(), widget.rect().center())
            self.assertTrue(area.viewport().rect().contains(center), (widget.text(), center))
        self.assertEqual(window.details_scroll.verticalScrollBar().value(), 0)

    def test_qt_short_screen_keeps_actions_reachable_at_default_zoom(self):
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        try:
            from PySide6.QtCore import QRect
            from PySide6.QtWidgets import QApplication
        except ImportError:
            self.skipTest("PySide6 unavailable")
        import ui

        app = QApplication.instance() or QApplication([])
        for width in (1020, 700):
            with self.subTest(width=width):
                screen = SimpleNamespace(availableGeometry=lambda: QRect(0, 0, width, 900))
                with patch.object(ui.Window, "screen", return_value=screen):
                    narrow = ui.Window(self.kit, self.data, LOADER)
                self.addCleanup(narrow.close)
                narrow.show()
                app.processEvents()
                self.assertLessEqual(narrow.width(), width)
                if width == 700:
                    bar = narrow.centralWidget().horizontalScrollBar()
                    self.assertGreater(bar.maximum(), 0)
                    self.assertTrue(bar.isVisible())
                narrow.close()
        screen = SimpleNamespace(availableGeometry=lambda: QRect(0, 0, 1280, 540))
        with patch.object(ui.Window, "screen", return_value=screen):
            window = ui.Window(self.kit, self.data, LOADER)
        self.addCleanup(window.close)
        window.show()
        app.processEvents()
        self.assertLessEqual(window.height(), 540)
        area = window.centralWidget()
        self.assertGreater(area.verticalScrollBar().maximum(), 0)
        area.ensureWidgetVisible(window.apply_btn, 0, 0)
        center = window.apply_btn.mapTo(area.viewport(), window.apply_btn.rect().center())
        self.assertTrue(area.viewport().rect().contains(center))

    def test_tk_high_dpi_form_scrolls_independently_and_tracks_focus(self):
        try:
            import tkinter as tk
            window = tk.Tk()
        except ImportError:
            self.skipTest("Tk unavailable")
        except tk.TclError as error:
            self.skipTest(f"Tk display unavailable: {error}")
        self.addCleanup(window.destroy)
        import ui_tk

        window.tk.call("tk", "scaling", 192 / 72)
        with patch.object(window, "maxsize", return_value=(3440, 1440)):
            app = ui_tk.TkLoaderApp(window, self.kit, self.data, LOADER)
        window.geometry("3440x1440")
        window.update()
        canvas = app._install_canvas
        top_view = app._right_canvas.yview()
        app._toggle_advanced_section()
        app._rebuild_health_banner(SimpleNamespace(health_issues=[
            SimpleNamespace(severity="warn", code="game_build_changed", title="Game updated",
                            detail="Review the previous loadout before applying these mods."),
            SimpleNamespace(severity="warn", code="refused_saves", title="Save unavailable",
                            detail="Check the latest backup and the installed mods before restoring."),
        ]))
        window.update()
        self.assertLess(canvas.yview()[1], 1)
        self.assertTrue(app.storage_locations_btn.winfo_ismapped())
        self.assertTrue(app.log.winfo_ismapped())
        wheel = SimpleNamespace(widget=app.advanced_toggle_btn, delta=-120)
        self.assertEqual(app._on_install_mousewheel(wheel), "break")
        self.assertGreater(canvas.yview()[0], 0)
        self.assertEqual(top_view, app._right_canvas.yview())
        self.assertIsNone(app._on_install_mousewheel(SimpleNamespace(widget=app.log)))

        window.geometry("1560x1160")
        provider = tk.Entry(app.provider_frame)
        provider.pack(fill="x")
        window.update()
        for widget in (app.uninstall_switch_saves_btn, provider, app.log,
                       app.health_action_buttons["game_build_changed"], app.loadout_btn):
            app._reveal_install_focus(SimpleNamespace(widget=widget))
            window.update()
            x = widget.winfo_rootx() - canvas.winfo_rootx()
            y = widget.winfo_rooty() - canvas.winfo_rooty()
            self.assertGreaterEqual(x, 0)
            self.assertGreaterEqual(y, 0)
            self.assertLessEqual(x + min(widget.winfo_width(), canvas.winfo_width()), canvas.winfo_width())
            self.assertLessEqual(y + min(widget.winfo_height(), canvas.winfo_height()), canvas.winfo_height())
        canvas.yview_moveto(1)
        provider.destroy()
        app._rebuild_health_banner(None)
        app._toggle_advanced_section()
        window.geometry("3440x1440")
        window.update()
        self.assertEqual(canvas.yview()[1], 1)
        if canvas.winfo_height() >= app._install_pane.winfo_reqheight():
            self.assertEqual(canvas.yview()[0], 0)
        if canvas.winfo_width() >= app._install_pane.winfo_reqwidth():
            self.assertEqual(canvas.xview(), (0, 1))
