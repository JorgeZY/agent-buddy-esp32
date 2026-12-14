"""Render just our own Tk client area with injected example data, without opening a port."""
import ctypes
import sys
import time
import tkinter as tk
from ctypes import wintypes as wt
from pathlib import Path
from unittest.mock import patch

from PIL import Image
from flasher import editor, engine
from flasher.gui import App, Port
from flasher.images import FLASH_SIZE, OFFSET, TABLE, TABLE_SIZE, Part, Plan, inspect_image, sha
from flasher.tests.fixtures import sample_images

user32, gdi = ctypes.windll.user32, ctypes.windll.gdi32


def grab(win, output):
    win.update_idletasks()
    win.update()
    ctypes.windll.dwmapi.DwmFlush()
    time.sleep(.12)
    win.update()
    user32.GetAncestor.restype = wt.HWND
    hwnd = wt.HWND(user32.GetAncestor(wt.HWND(win.winfo_id()), 2))
    width, height = win.winfo_width(), win.winfo_height()
    user32.GetDC.restype = gdi.CreateCompatibleDC.restype = wt.HDC
    gdi.CreateCompatibleBitmap.restype = gdi.SelectObject.restype = wt.HANDLE
    dc = wt.HDC(user32.GetDC(hwnd))
    mem = wt.HDC(gdi.CreateCompatibleDC(dc))
    bmp = wt.HANDLE(gdi.CreateCompatibleBitmap(dc, width, height))
    old = wt.HANDLE(gdi.SelectObject(mem, bmp))
    try:
        if not user32.PrintWindow(hwnd, mem, 3):
            raise OSError("PrintWindow failed")
        gdi.SelectObject(mem, old)
        header = (ctypes.c_uint32 * 10)(40, width, -height, (32 << 16) | 1)
        buf = ctypes.create_string_buffer(width * height * 4)
        if gdi.GetDIBits(mem, bmp, 0, height, buf, header, 0) != height:
            raise OSError("GetDIBits failed")
        Image.frombytes("RGB", (width, height), buf.raw, "raw", "BGRX").save(output)
    finally:
        gdi.DeleteObject(bmp)
        gdi.DeleteDC(mem)
        user32.ReleaseDC(hwnd, dc)


def examples(output, scale):
    user32.SetProcessDPIAware()
    win = tk.Tk()
    win.withdraw()
    win.tk.call("tk", "scaling", scale * 96 / 72)
    win.overrideredirect(True)
    win.geometry("+50+50")
    win.attributes("-alpha", 0.01)
    ui = App(win, lambda: [Port("COM4", "Espressif USB Serial/JTAG", True)], lambda *_: None)
    win.deiconify()
    output.mkdir(exist_ok=True, parents=True)
    win.update()
    time.sleep(.1)
    app_bin, full_bin = sample_images()
    app = Plan("app", (Part(OFFSET, "app.bin", app_bin, Path("app.bin")),))
    dev = engine.Device("COM4", "02:00:00:00:17:A2", FLASH_SIZE,
                        sha(full_bin[TABLE:TABLE + TABLE_SIZE]), app.token)
    ui.log("以下为界面演示数据，未连接开发板。")
    grab(win, output / "ready.png")
    ui.set_plan(app, Path("app.bin"))
    ui.log(dev.label + " · 分区匹配")
    ui.finish(engine.Result(dev, "probe"))
    grab(win, output / "checked.png")
    ui.start("external")
    ui.events.put(("log", "备份已保存并校验 · flash-0x0.bin"))
    ui.events.put(("phase", ("write", "正在写入 0x10000，请勿断电或拔线")))
    ui.events.put(("progress", 67))
    ui.started -= 34
    ui._drain()
    grab(win, output / "writing.png")
    ui.log("设备摘要及逐字节回读校验通过。")
    ui.finish(engine.Result(dev, "external"))
    grab(win, output / "done.png")
    ui.text.configure(state="normal")
    ui.text.delete("1.0", "end")
    ui.text.configure(state="disabled")
    ui.log("以下为界面演示数据，未连接开发板。")
    ui.log("只读检测 · COM4 · 自动连接")
    ui.selected()
    ui.events.put(("error", ("访问被拒绝。请退出桥接和下载工具，若仍失败请联系 IT 核查权限。",
                             "PermissionError · Access is denied", False)))
    ui._drain()
    grab(win, output / "failure.png")
    plan = Plan("custom", (
        Part(0, "bootloader.bin", full_bin[:inspect_image(full_bin).length]),
        Part(0x8000, "partitions.bin", full_bin[0x8000:0x8c00]),
        Part(0xe000, "boot_app0.bin", full_bin[0xe000:0x10000]),
        *app.parts,
    ))
    ui.text.configure(state="normal")
    ui.text.delete("1.0", "end")
    ui.text.configure(state="disabled")
    ui.log("以下为界面演示数据，未连接开发板。")
    ui.set_plan(app, Path("app.bin"))
    ui.finish(engine.Result(dev, "probe"))
    grab(win, output / "external.png")
    ui.set_plan(plan)
    ui.finish(engine.Result(dev, "probe"))
    grab(win, output / "custom.png")

    def shot(name):
        def show(_host, dialog):
            dialog.overrideredirect(True)
            dialog.attributes("-alpha", 0.01)
            dialog.geometry("+60+60")
            dialog.deiconify()
            dialog.update()
            grab(dialog, output / name)
            dialog.destroy()
        return show

    with patch("flasher.editor._show", shot("editor.png")):
        editor.Editor(ui, plan).run()
    with patch("flasher.editor._show", shot("confirm.png")):
        editor.confirm(ui, plan, dev)
    with patch("flasher.editor._show", shot("choice.png")):
        editor.choose(ui, [app, Plan("merged", (Part(0, "merged.bin", full_bin),))])
    with patch("flasher.editor._show", shot("save.png")):
        editor.save_format(ui, app)
    with patch("flasher.editor._show", shot("restore.png")):
        editor.confirm(ui, Plan("restore", (Part(0, "flash-0x0.bin", full_bin),), dev.mac, dev.capacity), dev)
    ui.finish(engine.Result(dev, "backup"))
    grab(win, output / "backup.png")
    win.destroy()


if __name__ == "__main__":
    examples(Path(sys.argv[1]), float(sys.argv[2]) if len(sys.argv) > 2 else 1)
