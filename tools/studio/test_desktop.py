"""Optional offline smoke for the desktop panel. No visible windows."""
import tempfile
from pathlib import Path
import time
import unittest
from unittest.mock import patch
import importlib.util

from test_studio import sample
from project import write


@unittest.skipUnless(importlib.util.find_spec("tkinter"), "No Tk")
class Desktop(unittest.TestCase):
    def test_actions(self):
        import desktop
        try:
            root = desktop.tk.Tk()
        except desktop.tk.TclError as e:
            self.skipTest(str(e))
        root.withdraw()
        self.addCleanup(root.destroy)
        app = desktop.Studio(root)
        for i, action in enumerate(app.items):
            if not action:
                continue
            app.nav.selection_clear(0, "end")
            app.nav.selection_set(i)
            app.select()
            self.assertEqual(app.command, action[1])
        app.query.set("Проверить монтаж")
        self.assertEqual(app.command, "inspect $edit")
        with tempfile.TemporaryDirectory() as tmp:
            app.layout_file = Path(tmp)/"layouts.json"
            app.layouts.clear()
            with patch("desktop.simpledialog.askstring",return_value="Ревью"):
                app.save_layout()
            app.query.set("Эфир")
            app.restore_layout()
            self.assertEqual(app.command,"inspect $edit")
            self.assertEqual(app.query.get(),"Проверить монтаж")
            self.assertTrue(app.layout_file.is_file())
            path = Path(tmp)/"edit.xerproj"
            write(path,sample())
            app.values["edit"].set(str(path))
            app.submit()
            deadline = time.monotonic()+5
            while app.busy and time.monotonic()<deadline:
                root.update()
                time.sleep(.01)
            self.assertFalse(app.busy)
            self.assertEqual(app.result["duration"],2)
        app.query.set("not-found-123")
        self.assertEqual(app.command, "")

