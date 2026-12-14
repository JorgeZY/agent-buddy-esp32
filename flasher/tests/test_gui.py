"""Drive the same Tk buttons as the shipped program, without hardware or user data."""
import gc
import tempfile
import time
import tkinter as tk
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from flasher import editor, engine
from flasher.gui import App, Port, redact
from flasher.images import OFFSET, TABLE, TABLE_SIZE, Part, Plan, sha
from flasher.tests.fixtures import sample_images
from flasher.tests.test_esplink import RAMStub
from flasher.tests.test_images import change_app


def descendants(widget):
    for child in widget.winfo_children():
        yield child
        yield from descendants(child)


class TestGui(unittest.TestCase):
    def setUp(self):
        # Every case owns its own Tcl interpreter. Dispose any cycles left by the
        # previous test on this thread, before starting another I/O worker.
        gc.collect()
        self.win = tk.Tk()
        self.win.withdraw()
        self.ports = [Port("COM2", "Bluetooth", False), Port("COM4", "USB Serial/JTAG", True)]
        self.ui = App(self.win, lambda: self.ports)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.ui.root = Path(tmp.name) / "中文 测试"
        self.app, self.full = sample_images()
        self.stub = RAMStub(self.full)
        self.stub.memory[OFFSET + 588] ^= 1
        p = patch("flasher.esplink.cmds.connect_esp", return_value=self.stub)
        self.addCleanup(p.stop)
        self.connect = p.start()

    def tearDown(self):
        if self.ui.busy:
            self.wait()
        self.win.update_idletasks()
        self.ui.quit()
        del self.ui, self.win
        gc.collect()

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

    def import_image(self, name, data):
        path = self.ui.root.parent / name
        path.write_bytes(data)
        with patch("flasher.gui.filedialog.askopenfilename", return_value=str(path)):
            self.ui.browse.invoke()
            self.wait()
        self.assertIsNotNone(self.ui.plan)
        self.assertIsNone(self.ui.detected)

    def test_no_selection_is_read_only_even_after_repeated_probes(self):
        self.assertIsNone(self.ui.plan)
        self.assertIsNone(self.ui.input_file)
        self.assertIn("尚未选择", self.ui.source_title["text"])
        self.assertEqual(self.ui.clear_btn["state"], "disabled")
        self.assertEqual(self.ui.export["state"], "disabled")
        self.connect.assert_not_called()
        with patch("flasher.editor.confirm") as confirm:
            for _ in range(2):
                self.probe()
                self.assertEqual(self.ui.action["text"], "重新检测")
                self.assertEqual(self.ui.backup_btn["state"], "normal")
                self.assertEqual(self.ui.detected.plan_token, "")
                self.ui.start("external")
                self.assertFalse(self.ui.busy)
            confirm.assert_not_called()
        self.assertFalse(self.stub.writes)
        self.assertFalse(self.ui.root.exists())
        self.import_image("app.bin", self.app)
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.assertEqual(self.ui.backup_btn["state"], "disabled")

    def test_clear_selection_invalidates_previous_probe_and_reload(self):
        self.import_image("app.bin", self.app)
        self.probe()
        self.assertEqual(self.ui.action["text"], "备份并升级")
        self.ui.clear_btn.invoke()
        self.assertIsNone(self.ui.detected)
        self.assertIsNone(self.ui.plan)
        self.assertIsNone(self.ui.input_file)
        self.assertFalse(self.ui.reload_btn.winfo_manager())
        self.ui.reload()
        self.assertFalse(self.ui.busy)
        self.probe()
        self.assertEqual(self.ui.action["text"], "重新检测")
        self.assertFalse(self.stub.writes)

    def test_cancel_zip_choice_never_selects_an_image_or_reuses_a_probe(self):
        path = self.ui.root.parent / "手动导入.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("firmware/upgrade_0x10000/app.bin", self.app)
            archive.writestr("firmware/full_0x0/merged.bin", self.full)
        for has_plan in (False, True):
            if has_plan:
                self.import_image("selected.bin", self.app)
            self.probe()
            previous, source = self.ui.plan, self.ui.input_file
            with patch("flasher.editor.choose", return_value=None) as choose:
                self.ui._file_op(path)
                self.wait()
                choose.assert_called_once()
                self.assertEqual([plan.kind for plan in choose.call_args.args[1]], ["app", "merged"])
            self.assertIs(self.ui.plan, previous)
            self.assertEqual(self.ui.input_file, source)
            self.assertIsNone(self.ui.detected)
            self.assertEqual(self.ui.action["text"], "检测设备")
            self.assertFalse(self.stub.writes)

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
        self.import_image("app.bin", self.app)
        self.probe()
        self.assertEqual(self.ui.summary["text"], "设备检查通过")
        self.assertEqual(self.ui.action["text"], "备份并升级")
        self.assertFalse(self.stub.writes)
        with patch("flasher.editor.confirm", return_value=False):
            self.ui.action.invoke()
        self.assertFalse(self.stub.writes)
        with patch("flasher.editor.confirm", return_value=True):
            self.ui.action.invoke()
            self.ui.quit()
            self.assertTrue(self.ui.closing_hint)
            self.wait()
        self.assertEqual(self.ui.step, 4)
        self.assertEqual(self.ui.summary["text"], "写入与校验完成")
        self.assertEqual(len(self.stub.writes), 1)
        self.assertTrue((self.ui.backup / "backup.json").is_file())
        self.assertEqual(self.ui.backup_btn["state"], "disabled")
        self.assertEqual(self.ui.action["text"], "检测设备")

    def test_probe_finds_exact_image_without_writing_or_backing_up(self):
        self.stub.memory[:] = self.full
        self.import_image("app.bin", self.app)
        self.probe()
        self.assertEqual(self.ui.summary["text"], "所选内容已一致")
        self.assertEqual(self.ui.action["text"], "重新检测")
        self.assertFalse(self.stub.writes)
        self.assertFalse(self.ui.root.exists())

    def test_blank_board_requires_explicit_merged_import_and_confirmation(self):
        self.stub.memory[:] = b"\xff" * engine.FLASH_SIZE
        self.probe()
        self.assertEqual(self.ui.action["text"], "重新检测")
        self.import_image("app.bin", self.app)
        self.probe()
        self.assertIsNone(self.ui.detected)
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.import_image("merged.bin", self.full)
        self.probe()
        self.assertEqual(self.ui.action["text"], "备份并重装")
        with patch("flasher.editor.confirm", return_value=False):
            self.ui.action.invoke()
        self.assertFalse(self.ui.busy)
        self.assertFalse(self.stub.writes)
        with patch("flasher.editor.confirm", return_value=True):
            self.ui.action.invoke()
            self.wait()
        self.assertEqual(self.stub.writes, [(0, engine.FLASH_SIZE)])

    def test_port_change_invalidates_probe(self):
        self.probe()
        self.ui.combo.current(0)
        self.ui.selected()
        self.assertIsNone(self.ui.detected)
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.assertEqual(self.ui.backup_btn["state"], "disabled")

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

    def test_open_save_reload_cancel_and_write_external_application(self):
        binary = self.ui.root.parent / "新编译.bin"
        link = self.ui.root.parent / "开发版.json"
        app, _ = sample_images()
        binary.write_bytes(app)
        with patch("flasher.gui.filedialog.askopenfilename", return_value=str(binary)):
            self.ui.browse.invoke()
            self.wait()
        self.connect.assert_not_called()
        self.assertEqual(self.ui.plan.kind, "app")
        self.assertTrue(self.ui.reload_btn.winfo_manager())
        self.probe()
        original = self.ui.detected.plan_token
        with patch("flasher.editor.save_format", return_value=".json"), \
                patch("flasher.gui.filedialog.asksaveasfilename", return_value=str(link)):
            self.ui.export.invoke()
            self.wait()
        self.assertEqual(self.ui.input_file, link)
        binary.write_bytes(change_app(app))
        self.ui.reload_btn.invoke()
        self.wait()
        self.assertNotEqual(self.ui.plan.token, original)
        self.assertIsNone(self.ui.detected)
        self.assertEqual(self.ui.action["text"], "检测设备")
        self.probe()
        with patch("flasher.editor.confirm", return_value=False):
            self.ui.action.invoke()
        self.assertFalse(self.stub.writes)
        with patch("flasher.editor.confirm", return_value=True):
            self.ui.action.invoke()
            self.assertEqual(self.ui.browse["state"], "disabled")
            self.wait()
        self.assertEqual(self.ui.step, 4)
        self.assertEqual(self.stub.memory[OFFSET:OFFSET+len(app)], change_app(app))
        self.ui.clear_btn.invoke()
        self.assertIsNone(self.ui.plan)
        self.assertFalse(self.ui.reload_btn.winfo_manager())
        self.assertIsNone(self.ui.detected)

    def test_failed_load_disarms_previous_plan_without_falling_back(self):
        self.import_image("app.bin", self.app)
        self.probe()
        path = self.ui.root.parent / "bad.bin"
        path.write_bytes(b"invalid")
        self.ui._file_op(path)
        self.wait()
        self.assertTrue(self.ui.load_failed)
        self.assertIsNone(self.ui.detected)
        self.assertEqual(self.ui.action["state"], "disabled")
        self.ui.action.invoke()
        self.assertIsNone(self.ui.plan)
        self.assertFalse(self.stub.writes)
        self.connect.assert_called_once()
        path.write_bytes(sample_images()[0])
        self.ui.reload()
        self.wait()
        self.assertFalse(self.ui.load_failed)
        self.assertEqual(self.ui.plan.kind, "app")
        self.assertIsNone(self.ui.detected)

    def test_backup_only_and_import_original_backup(self):
        self.probe()
        with patch("flasher.gui.messagebox.askokcancel", return_value=True):
            self.ui.backup_btn.invoke()
            self.wait()
        self.assertFalse(self.stub.writes)
        self.assertEqual(self.ui.summary["text"], "设备备份完成")
        self.stub.memory[OFFSET+80] ^= 1
        path = self.ui.backup / "backup.json"
        with patch("flasher.gui.filedialog.askopenfilename", return_value=str(path)):
            self.ui.restore.invoke()
            self.wait()
        self.assertEqual(self.ui.plan.kind, "restore")
        self.assertEqual(self.ui.export["state"], "disabled")
        self.probe()
        self.assertEqual(self.ui.action["text"], "备份并恢复")
        self.assertFalse(self.stub.writes)

    def test_editor_replaces_one_file_and_blocks_overlapping_ranges(self):
        app, full = sample_images()
        root = self.ui.root.parent
        paths = [root / n for n in ("app.bin", "partitions.bin", "replacement.bin")]
        for path, data in zip(paths, [app, full[0x8000:0x8C00], change_app(app)]):
            path.write_bytes(data)
        dialog = editor.Editor(self.ui, None)
        with patch("flasher.editor.filedialog.askopenfilenames", return_value=paths[:2]):
            dialog.add()
        self.assertEqual(len(dialog.parts), 2)
        dialog.tree.selection_set("0")
        dialog.selection()
        with patch("flasher.editor.filedialog.askopenfilename", return_value=str(paths[2])):
            dialog.replace()
        self.assertEqual(dialog.parts[0].address, OFFSET)
        self.assertEqual(dialog.parts[0].data, change_app(app))
        dialog.value.set("0x8000")
        dialog.apply()
        self.assertIn("重叠", dialog.notice["text"])
        self.assertIsNone(dialog.result)
        dialog.value.set("10000")
        dialog.apply()
        self.assertEqual(dialog.result.kind, "custom")
        self.assertEqual([p.address for p in dialog.result.parts], [0x8000, 0x10000])

    def test_typed_confirmation_required_and_cancel_allowed(self):
        full = self.full
        dev = engine.Device("COM4", "02:01:02:03:04:05", engine.FLASH_SIZE, sha(full[TABLE:TABLE + TABLE_SIZE]))
        for plan, word in ((Plan("merged", (Part(0, "all.bin", full),)), "重装"),
                           (Plan("custom", (Part(0x310000, "user.bin", b"data"),)), "写入"),
                           (Plan("restore", (Part(0, "flash-0x0.bin", full),), dev.mac, dev.capacity), "恢复")):
            def act(_app, win):
                widgets = list(descendants(win))
                entry = next(w for w in widgets if isinstance(w, tk.Entry))
                button = next(w for w in widgets if isinstance(w, tk.Button) and w["text"] == "确认" + word)
                self.assertEqual(button["state"], "disabled")
                entry.insert(0, "确定")
                self.assertEqual(button["state"], "disabled")
                entry.delete(0, "end")
                entry.insert(0, word)
                self.assertEqual(button["state"], "normal")
                button.invoke()

            with patch("flasher.editor._show", lambda app, win: win.destroy()):
                self.assertFalse(editor.confirm(self.ui, plan, dev))
            with patch("flasher.editor._show", act):
                self.assertTrue(editor.confirm(self.ui, plan, dev))
        self.connect.assert_not_called()

    def test_editor_keeps_pending_address_when_switching_rows(self):
        plan = Plan("custom", (Part(0x310000, "one.bin", b"one"), Part(0x311000, "two.bin", b"two")))
        dialog = editor.Editor(self.ui, plan)
        dialog.value.set("0x123")
        dialog.tree.selection_set("1")
        self.win.update()
        self.assertEqual(dialog.tree.selection(), ("0",))
        self.assertEqual(dialog.value.get(), "0x123")
        dialog.value.set("0x320000")
        dialog.tree.selection_set("1")
        self.win.update()
        self.assertEqual(dialog.parts[0].address, 0x320000)
        self.assertEqual(dialog.value.get(), "0x311000")
        dialog.apply()
        self.assertEqual(dialog.result.parts[1].address, 0x320000)
