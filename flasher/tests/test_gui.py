"""Drive the same Tk buttons as the shipped program, without hardware or user data."""
import tempfile
import time
import tkinter as tk
import unittest
from pathlib import Path
from unittest.mock import patch

from flasher import engine
from flasher.gui import App, Port, redact
from flasher.tests.test_esplink import RAMStub


class TestGui(unittest.TestCase):
    def setUp(self):
        self.win = tk.Tk()
        self.win.withdraw()
        self.ports = [Port("COM2", "Bluetooth", False), Port("COM4", "USB Serial/JTAG", True)]
        self.ui = App(self.win, lambda: self.ports)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.ui.root = Path(tmp.name) / "中文 测试"
        self.stub = RAMStub(engine.load_firmware()[1])
        self.stub.memory[engine.OFFSET + 588] ^= 1
        p = patch("flasher.esplink.cmds.connect_esp", return_value=self.stub)
        self.addCleanup(p.stop)
        self.connect = p.start()

    def tearDown(self):
        if self.ui.busy:
            self.wait()
        self.win.update_idletasks()
        self.ui.quit()

    def wait(self):
        start = time.monotonic()
        while self.ui.busy and time.monotonic() - start < 20:
            self.win.update()
            time.sleep(.01)
        self.assertFalse(self.ui.busy, "UI did not unlock after worker completion")

    def probe(self):
        self.ui.action.invoke()
        self.assertTrue(self.ui.busy)
        self.assertEqual(self.ui.action["state"], "disabled")
        self.assertTrue(self.ui.combo.instate(["disabled"]))
        self.wait()

    def test_no_auto_connect_and_refresh_no_device(self):
        self.assertEqual(self.ui.port, "COM4")
        self.ports.clear()
        self.ui.rescan.invoke()
        self.assertEqual(self.ui.port, "")
        self.assertEqual(self.ui.action["state"], "disabled")
        self.ui.action.invoke()
        self.connect.assert_not_called()

    def test_multiple_native_ports_need_selection(self):
        self.ports.clear()
        self.ui.refresh()
        self.ports.extend([Port(f"COM{i}", "Espressif", True) for i in [4, 6]])
        self.ui.refresh()
        self.assertEqual(self.ui.port, "")
        self.assertEqual(self.ui.action["state"], "disabled")
        self.connect.assert_not_called()

    def test_probe_cancel_then_upgrade(self):
        self.probe()
        self.assertEqual(self.ui.summary["text"], "设备检查通过")
        self.assertEqual(self.ui.action["text"], "备份并升级")
        self.assertFalse(self.stub.writes)
        with patch("flasher.gui.messagebox.askokcancel", return_value=False):
            self.ui.action.invoke()
        self.assertFalse(self.stub.writes)
        with patch("flasher.gui.messagebox.askokcancel", return_value=True):
            self.ui.action.invoke()
            self.ui.quit()
            self.assertTrue(self.ui.closing_hint)
            self.wait()
        self.assertEqual(self.ui.step, 4)
        self.assertEqual(self.ui.summary["text"], "写入与校验完成")
        self.assertEqual(len(self.stub.writes), 1)
        self.assertTrue((self.ui.backup / "backup.json").is_file())
        self.assertEqual(self.ui.install["state"], "disabled")
        self.assertEqual(self.ui.action["text"], "检测设备")

    def test_probe_finds_exact_image_without_writing_or_backing_up(self):
        self.stub.memory[:] = engine.load_firmware()[1]
        self.probe()
        self.assertEqual(self.ui.summary["text"], f"已是 v{engine.FIRMWARE}")
        self.assertEqual(self.ui.action["text"], "重新检测")
        self.assertFalse(self.stub.writes)
        self.assertFalse(self.ui.root.exists())

    def test_mismatch_no_implicit_full_install(self):
        self.stub.memory[:] = b"\xff" * engine.FLASH_SIZE
        self.probe()
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.assertEqual(self.ui.install["state"], "normal")
        for answer in [None, "确定", "重 装"]:
            with patch("flasher.gui.simpledialog.askstring", return_value=answer):
                self.ui.install.invoke()
            self.assertFalse(self.ui.busy)
        self.assertFalse(self.stub.writes)
        with patch("flasher.gui.simpledialog.askstring", return_value="重装"):
            self.ui.install.invoke()
            self.wait()
        self.assertEqual(self.stub.writes, [(0, engine.FLASH_SIZE)])

    def test_port_change_invalidates_probe(self):
        self.probe()
        self.ui.combo.current(0)
        self.ui.selected()
        self.assertIsNone(self.ui.detected)
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.assertEqual(self.ui.install["state"], "disabled")

    def test_busy_port_shows_exception_and_advice(self):
        self.connect.side_effect = PermissionError("Access is denied")
        self.probe()
        self.assertEqual(self.ui.step_state, "error")
        self.assertIn("拒绝", self.ui.hint["text"])
        self.assertTrue(any("PermissionError" in line for line in self.ui.lines))
        self.assertEqual(self.ui.action["state"], "normal")
        self.assertIsNone(self.ui.detected)

    def test_worker_start_failure_unlocks_window(self):
        with patch("threading.Thread.start", side_effect=RuntimeError("Cannot create thread")):
            self.probe()
        self.assertEqual(self.ui.step_state, "error")
        self.assertIn("无法启动", self.ui.hint["text"])
        self.assertEqual(self.ui.action["state"], "normal")
        self.connect.assert_not_called()

    def test_remove_personal_fields(self):
        with patch.dict("os.environ", {"USERPROFILE": r"C:\Users\Someone"}):
            self.assertEqual(redact(r"C:\Users\Someone\file 12:34:56:78:9a:bc"),
                             r"%USERPROFILE%\file **:**:**:**:9a:bc")
