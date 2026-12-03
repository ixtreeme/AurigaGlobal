"""Exercise the Mission Studio desktop layout with a real Tk display."""
from pathlib import Path
import runpy
import sys
import tempfile
import tkinter as tk
import unittest


STUDIO_DIR = Path(__file__).resolve().parents[2] / "SRC/Tools/MissionStudio"
sys.path.insert(0, str(STUDIO_DIR))
Studio = runpy.run_path(str(STUDIO_DIR / "studio.pyw"))["Studio"]


class MissionStudioLayoutTests(unittest.TestCase):
    def setUp(self):
        drafts = tempfile.TemporaryDirectory()
        self.addCleanup(drafts.cleanup)
        self.root = tk.Tk()
        self.addCleanup(self.root.destroy)
        self.app = Studio(self.root, Path(drafts.name))
        self.app.flow_example()
        self.root.update()

    def assert_reachable(self, widget):
        self.assertTrue(widget.winfo_viewable(), str(widget))
        x, y = widget.winfo_rootx(), widget.winfo_rooty()
        right, bottom = x + widget.winfo_width(), y + widget.winfo_height()
        ancestor = widget.master
        while ancestor:
            left, top = ancestor.winfo_rootx(), ancestor.winfo_rooty()
            self.assertGreaterEqual(x, left, str(widget))
            self.assertGreaterEqual(y, top, str(widget))
            self.assertLessEqual(right, left + ancestor.winfo_width(), str(widget))
            self.assertLessEqual(bottom, top + ancestor.winfo_height(), str(widget))
            ancestor = ancestor.master

    def test_primary_actions_and_navigation_survive_resizing(self):
        for size in ("1440x880", "1024x640", "760x510"):
            self.root.geometry(size)
            self.root.update()
            for (page, name), (button, _) in zip(self.app.pages, self.app.page_controls):
                with self.subTest(size=size, page=name):
                    self.assert_reachable(button)
                    button.invoke()
                    self.root.update()
                    self.assertEqual(self.app.tabs.select(), str(page))
                    for action in (self.app.file_menu, self.app.new_button, self.app.export_button,
                                   self.app.library_button):
                        self.assert_reachable(action)
                    if hasattr(self.app, "export_selector"):
                        self.assert_reachable(self.app.export_selector)
                    was_open = self.app.dock.winfo_viewable()
                    for opened in (not was_open, was_open):
                        self.app.library_button.invoke()
                        self.root.update()
                        self.assertEqual(bool(self.app.dock.winfo_viewable()), opened)
                        self.assert_reachable(self.app.export_button)

    def test_keyboard_navigation_and_save(self):
        self.root.focus_force()
        self.root.update()
        for i, (page, _) in enumerate(self.app.pages, start=1):
            self.root.event_generate(f"<Alt-Key-{i}>")
            self.root.update()
            self.assertEqual(self.app.tabs.select(), str(page))
        was_open = self.app.dock.winfo_viewable()
        self.root.event_generate("<F4>")
        self.root.update()
        self.assertNotEqual(self.app.dock.winfo_viewable(), was_open)
        self.root.event_generate("<Control-s>")
        self.root.update()
        self.assertTrue(self.app.path.is_file())


if __name__ == "__main__":
    unittest.main()
