"""Render just our own Tk client area with injected example data, without opening a port."""
import ctypes
import sys
import time
import tkinter as tk
from ctypes import wintypes as wt
from pathlib import Path

from PIL import Image
from flasher import engine
from flasher.gui import App, Port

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
    dev = engine.Device("COM4", "02:00:00:00:17:A2", engine.FLASH_SIZE, engine.TABLE_SHA)
    ui.log("以下为界面演示数据，未连接开发板。")
    grab(win, output / "ready.png")
    ui.log(dev.label + " · 分区匹配")
    ui.finish(engine.Result(dev, "probe"))
    grab(win, output / "checked.png")
    ui.start("upgrade")
    ui.events.put(("log", "备份已保存并校验 · flash-0x0.bin"))
    ui.events.put(("phase", ("write", "正在写入 0x10000，请勿断电或拔线")))
    ui.events.put(("progress", 67))
    ui.started -= 34
    ui._drain()
    grab(win, output / "writing.png")
    ui.log("设备摘要及逐字节回读校验通过。")
    ui.finish(engine.Result(dev, "upgrade"))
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
    win.destroy()


if __name__ == "__main__":
    examples(Path(sys.argv[1]), float(sys.argv[2]) if len(sys.argv) > 2 else 1)
