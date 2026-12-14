# SPDX-License-Identifier: MIT
"""Windowed entry point. No command-line write or port selection options."""
from __future__ import annotations

import ctypes
import os
import sys
from pathlib import Path


def main():
    test = sys.argv[1:2] == ["--self-test"]
    try:
        if os.name == "nt":
            ctypes.windll.user32.SetProcessDPIAware()
        import tkinter as tk
        from flasher.gui import App
        root = tk.Tk()
        root.withdraw()
        icon = Path(getattr(sys, "_MEIPASS", "")) / "flasher.ico"
        if getattr(sys, "frozen", False) and icon.is_file():
            root.iconbitmap(default=str(icon))
        if test:
            # Exercise the RAM loader, logger, Tk and optional user inputs, never a serial port.
            from esptool.cmds import StubFlasher
            from esptool.targets.esp32s3 import ESP32S3ROM
            from flasher import packages
            from flasher.engine import Job
            from flasher.esplink import Reporter
            if not StubFlasher(ESP32S3ROM.__new__(ESP32S3ROM)).text:
                raise RuntimeError("缺少 ESP32-S3 下载程序")
            ui = App(root, scanner=lambda: [])
            if ui.plan is not None or ui.input_file is not None:
                raise RuntimeError("未导入文件时不应有刷写方案")
            for path in map(Path, sys.argv[2:]):
                for plan in packages.load(path):
                    ui.set_plan(plan, path)
                    if ui.plan is not plan or ui.busy:
                        raise RuntimeError("离线固件导入失败")
            reporter = Reporter(Job(lambda *_: None, Path(".")))
            with reporter.progress(1) as progress:
                progress.update(1)
            root.update_idletasks()
            if str(ui.action["state"]) != "disabled":
                raise RuntimeError("启动状态错误")
            root.destroy()
            return 0
        ui = App(root)
        root.deiconify()
        if len(sys.argv) == 2 and Path(sys.argv[1]).suffix.lower() in (".bin", ".zip", ".json"):
            # Windows supports dropping a file on the EXE. Loading never starts an operation.
            root.after(50, lambda: ui._file_op(Path(sys.argv[1])))
        root.mainloop()
        return 0
    except Exception as exc:
        error = f"{type(exc).__name__} · {exc}"
        if sys.stderr is not None:
            import traceback
            traceback.print_exc()
        if not test and os.name == "nt":
            ctypes.windll.user32.MessageBoxW(
                None, "工具无法启动，请检查完整解压的运行库和本机权限。\n\n" + error,
                "Agent Desk", 0x10)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
