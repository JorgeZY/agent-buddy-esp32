# SPDX-License-Identifier: MIT
"""Tk front end. Only the UI thread touches widgets; serial work has its own queue."""
from __future__ import annotations

import os
import queue
import re
import threading
import time
import tkinter as tk
from datetime import datetime
from pathlib import Path
from tkinter import messagebox, simpledialog, ttk

from flasher import engine
from flasher.esplink import EspLink, Port, scan_ports

INK, MUTED, BLUE = "#17263e", "#576880", "#285bd9"
PAPER, WHITE, LINE = "#f2f5fa", "#ffffff", "#dce4ee"
GREEN, RED, PALE = "#08775c", "#b8392f", "#eaf1ff"
LABELS = ("设备检查", "自动备份", "写入固件", "回读校验")
STEPS = {"connect": 0, "inspect": 0, "backup": 1, "write": 2, "verify": 3}
PIXEL = (
    "     ##     ",
    "      #     ",
    "  ########  ",
    " ##......## ",
    " #..#..#..# ",
    "##..#..#..##",
    "##........##",
    " #..####..# ",
    "  ########  ",
    "   #    #   ",
    "  ##    ##  ",
)


def redact(text: str) -> str:
    for key in ("LOCALAPPDATA", "USERPROFILE"):
        if path := os.environ.get(key):
            text = re.sub(re.escape(path), f"%{key}%", text, flags=re.I)
    return re.sub(r"\b(?:[0-9a-fA-F]{2}:){4}([0-9a-fA-F]{2}:[0-9a-fA-F]{2})\b",
                  r"**:**:**:**:\1", text)


def run_job(out: queue.Queue, root: Path, port: str, mode: engine.Mode,
            expected: engine.Device | None, manual: bool, factory=EspLink):
    job = engine.Job(lambda key, value: out.put((key, value)), root)
    try:
        result = job.run(factory(job), port, mode, expected, manual)
    except (Exception, SystemExit) as exc:
        detail = f"{type(exc).__name__} · {exc}"
        out.put(("error", (engine.describe_failure(job, exc), detail, job.started_write)))
    else:
        out.put(("done", result))


class App:
    def __init__(self, window: tk.Tk, scanner=scan_ports, worker=run_job):
        self.window, self.scanner, self.worker = window, scanner, worker
        self.root = Path(os.environ.get("LOCALAPPDATA") or Path.home()) / "AgentDesk/Flasher/Backups"
        self.events = queue.Queue()
        self.ports: list[Port] = []
        self.detected: engine.Device | None = None
        self.current = False
        self.backup: Path | None = None
        self.lines: list[str] = []
        self.busy = False
        self.manual = tk.BooleanVar(value=False)
        self.stage, self.percent, self.started = "connect", 0, 0.0
        self.step, self.step_state = 0, "idle"
        self.closing_hint = False
        self.scale = max(0.8, min(window.winfo_fpixels("1i") / 96,
                                  (window.winfo_screenheight() - 98) / 614,
                                  (window.winfo_screenwidth() - 30) / 780))
        px = self.px
        window.title(f"Agent Desk  ·  固件刷写工具  v{engine.VERSION}")
        window.configure(bg=PAPER)
        window.geometry(f"{px(780)}x{px(614)}")
        window.minsize(px(702), px(565))
        window.protocol("WM_DELETE_WINDOW", self.quit)
        window.bind("<F5>", lambda _: self.refresh() if not self.busy else None)
        self._layout()
        self.log(f"Agent Desk Flasher v{engine.VERSION}  ·  固件 v{engine.FIRMWARE}  ·  esptool 5.6.0")
        self.refresh()
        self.poll_id = window.after(65, self._pump)

    def px(self, value):
        return round(self.scale * value)

    def font(self, size=14, bold=False, family="Microsoft YaHei UI"):
        return (family, -self.px(size), "bold" if bold else "normal")

    def label(self, parent, text, size=14, color=INK, bold=False, **options):
        return tk.Label(parent, text=text, font=self.font(size, bold), fg=color, bd=0,
                        bg=options.pop("bg", parent["bg"]), padx=0, pady=0, **options)

    def button(self, parent, title, action, primary=False):
        btn = tk.Button(parent, text=title, command=action, relief="flat", overrelief="flat",
                        bg=BLUE if primary else PALE, activebackground="#1846bb" if primary else "#dce8ff",
                        fg=WHITE if primary else BLUE, activeforeground=WHITE if primary else BLUE,
                        font=self.font(15 if primary else 13, True), bd=0, padx=self.px(14),
                        pady=self.px(10 if primary else 6), cursor="hand2", highlightthickness=0,
                        disabledforeground="#f2f5f9" if primary else "#8c9bb1", takefocus=True)
        btn.bind("<Return>", lambda _: btn.invoke())
        return btn

    def card(self, parent, pad=18):
        return tk.Frame(parent, bg=WHITE, highlightbackground=LINE, highlightthickness=1,
                        padx=self.px(pad), pady=self.px(pad - 2))

    def _layout(self):
        px, win = self.px, self.window
        body = tk.Frame(win, bg=PAPER)
        body.pack(fill="both", expand=True, padx=px(24), pady=px(18))
        head = tk.Frame(body, bg=PAPER)
        head.pack(fill="x", pady=(0, px(16)))
        logo = tk.Canvas(head, width=px(46), height=px(46), bg=BLUE, highlightthickness=0)
        logo.pack(side="left", padx=(0, px(13)))
        for y, row in enumerate(PIXEL):
            for x, c in enumerate(row):
                if c == " ":
                    continue
                logo.create_rectangle(px(5 + x * 3), px(6 + y * 3), px(8 + x * 3), px(9 + y * 3),
                                      fill=WHITE if c == "#" else "#173f9f", width=0)
        title = tk.Frame(head, bg=PAPER)
        title.pack(side="left")
        self.label(title, "Agent Desk", 23, INK, True).pack(anchor="w")
        self.label(title, f"{engine.BOARD}   /   ESP32-S3", 13, MUTED).pack(anchor="w")
        self.label(head, f"固件  v{engine.FIRMWARE}", 14, BLUE, True, bg="#e1eaff").pack(
            side="right", ipadx=px(13), ipady=px(6))

        device = self.card(body, 16)
        device.pack(fill="x", pady=(0, px(12)))
        self.label(device, "设备端口", 14, INK, True).pack(side="left", padx=(0, px(14)))
        self.manual_btn = tk.Checkbutton(device, variable=self.manual, text="手动连接",
                                         bg=WHITE, fg=MUTED, activebackground=WHITE,
                                         cursor="hand2", font=self.font(13), bd=0,
                                         command=self.toggle_manual)
        self.manual_btn.pack(side="right", padx=(px(14), 0))
        self.rescan = self.button(device, "刷新", self.refresh)
        self.rescan.pack(side="right", padx=(px(10), 0))
        style = ttk.Style(win)
        style.theme_use("clam")
        style.configure("Port.TCombobox", padding=px(6), arrowsize=px(15),
                        bordercolor=LINE, arrowcolor=MUTED, background=WHITE, relief="flat")
        style.map("Port.TCombobox", fieldbackground=[("readonly", "#f9fbff")],
                  foreground=[("readonly", INK)], selectbackground=[("readonly", "#f9fbff")],
                  selectforeground=[("readonly", INK)])
        win.option_add("*TCombobox*Listbox.font", self.font(14))
        self.combo = ttk.Combobox(device, state="readonly", style="Port.TCombobox",
                                  font=self.font(14), width=20)
        self.combo.pack(side="left", fill="x", expand=True)
        self.combo.bind("<<ComboboxSelected>>", lambda _: self.selected())

        pane = self.card(body, 20)
        pane.pack(fill="x", pady=(0, px(12)))
        status = tk.Frame(pane, bg=WHITE)
        status.pack(fill="x")
        self.action = self.button(status, "检测设备", self.primary, True)
        self.action.configure(width=12)
        self.action.pack(side="right", padx=(px(12), 0))
        self.summary = self.label(status, "", 20, INK, True, anchor="w")
        self.summary.pack(fill="x", pady=(0, px(4)))
        self.hint = self.label(status, "", 13, MUTED, anchor="nw", justify="left", height=2)
        self.hint.pack(fill="x")
        self.hint.bind("<Configure>", lambda e: self.hint.configure(wraplength=e.width))
        self.rail = tk.Canvas(pane, height=px(58), highlightthickness=0, bg=WHITE)
        self.rail.pack(fill="x", pady=(px(8), px(6)))
        self.rail.bind("<Configure>", lambda _: self.draw_rail())
        foot = tk.Frame(pane, bg=WHITE)
        foot.pack(fill="x")
        self.install = self.button(foot, "完整重装…", self.full_install)
        self.install.pack(side="right")
        self.status = self.label(foot, "", 13, MUTED, anchor="w")
        self.status.pack(side="left", expand=True, fill="x")

        logbox = self.card(body, 16)
        logbox.pack(fill="both", expand=True)
        tools = tk.Frame(logbox, bg=WHITE)
        tools.pack(fill="x", pady=(0, px(9)))
        self.label(tools, "操作日志", 14, INK, True).pack(side="left")
        self.copied = self.label(tools, "", 12, GREEN)
        self.copied.pack(side="left", padx=px(10))
        self.button(tools, "复制日志", self.copy).pack(side="right")
        self.button(tools, "打开备份", self.open_backups).pack(side="right", padx=px(8))
        scroll = ttk.Scrollbar(logbox)
        scroll.pack(side="right", fill="y")
        self.text = tk.Text(logbox, height=3, width=25, bg="#f6f8fc", fg="#354662",
                            relief="flat", bd=0, font=self.font(13), wrap="char",
                            spacing1=px(2), spacing3=px(2), padx=px(11), pady=px(6),
                            cursor="xterm", state="disabled", yscrollcommand=scroll.set)
        self.text.pack(side="left", fill="both", expand=True)
        for key, color in (("error", RED), ("ok", GREEN), ("time", "#71809a")):
            self.text.tag_configure(key, foreground=color)
        scroll.config(command=self.text.yview)

    def draw_rail(self):
        canvas, px = self.rail, self.px
        w = canvas.winfo_width()
        canvas.delete("all")
        gap = px(12)
        for i, title in enumerate(LABELS):
            x1, x2 = round(w*i/4) + (gap if i else 0), round(w*(i+1)/4)
            active = i == self.step
            finished = i < self.step
            col = GREEN if finished else (RED if self.step_state == "error" else BLUE)
            if not finished and not active:
                col = MUTED
            canvas.create_text(x1, px(12), anchor="w", font=self.font(13, True),
                               text=f"0{i+1}   {title}", fill=col)
            y = px(34)
            canvas.create_rectangle(x1, y, x2, y+px(6), fill="#e6ecf4", width=0)
            part = 1 if finished else (self.percent / 100 if active else 0)
            if active and self.step_state == "error":
                part = 1
            if part:
                canvas.create_rectangle(x1, y, x1 + (x2-x1)*part, y+px(6), fill=col, width=0)

    def log(self, line: str, tag=""):
        for item in redact(line).splitlines():
            if not item.strip():
                continue
            stamp = datetime.now().strftime("%H:%M:%S")
            self.lines.append(f"{stamp}  {item}")
            self.text.configure(state="normal")
            self.text.insert("end", f"{stamp}   ", "time")
            self.text.insert("end", item + "\n", tag)
            self.text.configure(state="disabled")
            self.text.see("end")

    def copy(self):
        try:
            self.window.clipboard_clear()
            self.window.clipboard_append("\n".join(self.lines))
            self.copied.configure(text="已复制")
        except tk.TclError:
            self.copied.configure(text="剪贴板不可用")
        self.window.after(2600, lambda: self.copied.configure(text=""))

    def open_backups(self):
        directory = self.backup or self.root
        if not directory.is_dir():
            messagebox.showinfo("本地备份", f"还没有备份。刷写前会自动保存到\n{self.root}", parent=self.window)
            return
        try:
            os.startfile(directory)
        except OSError as exc:
            self.log(f"无法打开备份目录 · {exc}", "error")

    @property
    def port(self) -> str:
        index = self.combo.current()
        return self.ports[index].name if 0 <= index < len(self.ports) else ""

    def refresh(self):
        if self.busy:
            return
        old = self.port
        try:
            self.ports = self.scanner()
        except Exception as exc:
            self.ports = []
            self.log(f"端口扫描失败 · {exc}", "error")
        self.combo["values"] = [f"{p.name}    {p.description}" for p in self.ports]
        names = [p.name for p in self.ports]
        preferred = [p.name for p in self.ports if p.native]
        if old in names:
            self.combo.current(names.index(old))
        elif len(preferred) == 1:
            self.combo.current(names.index(preferred[0]))
        elif len(names) == 1:
            self.combo.current(0)
        else:
            self.combo.set("选择开发板端口" if names else "未发现串口")
        self.log("可用端口 · " + (" / ".join(names) or "未发现"))
        self.selected()

    def toggle_manual(self):
        self.selected()
        if self.manual.get():
            self.log("手动连接 · 每次检测或写入前，按住 BOOT，短按 RST 后松开 BOOT。")

    def selected(self):
        self.combo.selection_clear()
        self.detected = None
        self.current = False
        self.step, self.percent, self.step_state = 0, 0, "idle"
        self.draw_rail()
        if self.port:
            title = "准备检测设备"
            hint = ("按住 BOOT，短按 RST，松开 BOOT 后再点检测。"
                    if self.manual.get() else "请先关闭下载工具、桥接和串口监视器。\n检测会短暂重启屏幕，不会写入固件。")
        else:
            title, hint = "等待连接", "用 USB 数据线连接屏幕，点击刷新，再选择对应的 COM 端口。"
        self.summary.configure(text=title, fg=INK)
        self.hint.configure(text=hint)
        self.status.configure(text="默认仅更新应用，保留设置。检测通过后才能写入。")
        self.controls()

    def controls(self):
        self.combo.configure(state="disabled" if self.busy else "readonly")
        for control in (self.rescan, self.manual_btn):
            control.configure(state="disabled" if self.busy else "normal")
        dev = self.detected
        allowed = bool(self.port) and not self.busy
        action = "备份并升级" if dev and dev.compatible else "检测设备"
        if dev and self.current:
            action = "重新检测"
        self.action.configure(text="处理中…" if self.busy else action,
                              state="normal" if allowed else "disabled", bg=BLUE if allowed else "#98abca")
        full = dev and dev.capacity == engine.FLASH_SIZE and not self.busy
        self.install.configure(state="normal" if full else "disabled")

    def primary(self):
        if self.busy or not self.port:
            return
        dev = self.detected
        if not dev or not dev.compatible or self.current:
            self.start("probe")
            return
        manual = "\n手动模式下，请先让屏幕再次进入下载模式。" if self.manual.get() else ""
        if messagebox.askokcancel("确认升级", f"{dev.label}\n\n请确认这块屏幕是 {engine.BOARD}。"
                                  f"\n程序将先备份，再更新至 v{engine.FIRMWARE}，保留设备设置。"
                                  f"\n开始后请勿断电或拔线。{manual}", default="cancel", parent=self.window):
            self.start("upgrade")

    def full_install(self):
        dev = self.detected
        if self.busy or not dev or dev.capacity != engine.FLASH_SIZE:
            return
        prompt = f"{dev.label}\n仅限 {engine.BOARD} 4 MB 新板或整机恢复。"
        prompt += "\n此操作会备份并覆盖全部固件、分区和设备设置。\n普通升级请取消。"
        if self.manual.get():
            prompt += "\n手动模式下，请再次进入下载模式。"
        answer = simpledialog.askstring("完整重装 · 会清空所有数据", prompt + "\n\n确认重装请输入「重装」",
                                        parent=self.window)
        if answer == "重装":
            self.start("install")

    def start(self, mode):
        if self.busy:
            return
        self.busy = True
        self.closing_hint = False
        self.step, self.percent, self.started = 0, 0, time.monotonic()
        self.step_state, self.stage = "running", "connect"
        self.controls()
        self.draw_rail()
        self.summary.configure(text="正在连接设备", fg=INK)
        self.hint.configure(text="正在校验内置固件，请保持 USB 连接。")
        verb = {"probe": "只读检测", "upgrade": "保留设置升级", "install": "完整重装"}[mode]
        self.log(f"{verb} · {self.port} · " + ("手动连接" if self.manual.get() else "自动连接"))
        self.status.configure(text="正在准备…")
        args = (self.events, self.root, self.port, mode, self.detected if mode != "probe" else None,
                self.manual.get())
        try:
            threading.Thread(target=self.worker, args=args, name="esp32-worker", daemon=False).start()
        except (RuntimeError, OSError) as exc:
            self.events.put(("error", ("后台任务无法启动，请检查应用权限。", str(exc), False)))

    def _drain(self):
        while True:
            try:
                kind, data = self.events.get_nowait()
            except queue.Empty:
                break
            if kind == "log":
                self.log(data)
            elif kind == "backup":
                self.backup = data
            elif kind == "phase":
                self.stage, text = data
                self.step, self.percent = STEPS[self.stage], 0
                self.summary.configure(text=LABELS[self.step], fg=INK)
                self.hint.configure(text=text)
                self.draw_rail()
            elif kind == "progress":
                self.percent = data
                self.draw_rail()
            elif kind == "error":
                hint, detail, wrote = data
                self.busy = False
                self.detected = None
                self.step_state = "error"
                self.draw_rail()
                self.summary.configure(text=LABELS[self.step] + "未完成", fg=RED)
                self.hint.configure(text=hint)
                self.status.configure(text="请保留备份，重新检测后重试。" if wrote else "未写入固件，可复制日志排查。")
                self.log(detail, "error")
                self.log(hint, "error")
                self.controls()
            elif kind == "done":
                self.finish(data)
        if self.busy:
            elapsed = int(time.monotonic() - self.started)
            progress = f"{self.percent}%    ·    " if self.step else ""
            state = "完成后可关闭窗口" if self.closing_hint else LABELS[self.step]
            self.status.configure(text=f"{state}    ·    {progress}已用 {elapsed // 60:02d}:{elapsed % 60:02d}")

    def _pump(self):
        self._drain()
        self.poll_id = self.window.after(65, self._pump)

    def finish(self, result: engine.Result):
        self.busy = False
        dev = result.device
        if result.mode == "probe":
            self.detected = dev
            self.current = result.skipped
            self.step = 1 if dev.compatible else 0
            self.step_state = "idle" if dev.compatible else "error"
            title = "设备检查通过" if dev.compatible else "分区不匹配"
            hint = dev.label
            if dev.compatible:
                hint += "\n升级只写入应用区 0x10000。请确认实际板型为 JC4827W543C。"
            else:
                hint += ("\n已禁用升级。仅在确认是同型号新板或需要重装时，才选完整重装。"
                         if dev.capacity == engine.FLASH_SIZE else "\n已禁用写入。请确认板型和原分区。")
            status = "手动模式下，写入前请再次进入下载模式。" if self.manual.get() else "检测结束，尚未写入任何固件。"
            if self.current:
                title = f"已是 v{engine.FIRMWARE}"
                hint = dev.label + "\n应用区摘要与内置固件一致，无需重复刷写。"
                status = "未改动设备数据。确认屏幕正常启动后即可打开桥接。"
        else:
            self.detected = None
            self.step, self.step_state = 4, "done"
            title = "已是当前版本" if result.skipped else "写入与校验完成"
            hint = f"固件 v{engine.FIRMWARE} 已通过逐字节回读校验。确认屏幕启动后即可打开桥接。"
            status = "已跳过重复写入，备份保存在本机。" if result.skipped else "已保存刷写前备份，可在下方打开。"
        if not result.reset_ok:
            status = "自动复位失败，请按一下 RST 再继续。"
        self.percent = 0
        self.draw_rail()
        self.summary.configure(text=title, fg=RED if self.step_state == "error" else GREEN)
        self.hint.configure(text=hint)
        self.status.configure(text=status)
        self.log(f"{title} · {status}", "error" if self.step_state == "error" else "ok")
        self.controls()

    def quit(self):
        if self.busy:
            self.closing_hint = True
        else:
            self.window.after_cancel(self.poll_id)
            self.window.destroy()
