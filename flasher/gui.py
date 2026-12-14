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
from tkinter import filedialog, messagebox, simpledialog, ttk

from flasher import editor, engine, packages
from flasher.images import BAUDS, TITLES, Plan, size_text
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
            expected: engine.Device | None, manual: bool, plan: Plan | None = None,
            baud: int = 115200, factory=EspLink):
    job = engine.Job(lambda key, value: out.put((key, value)), root)
    try:
        result = job.run(factory(job), port, mode, expected, manual, plan, baud)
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
        self.plan: Plan | None = None
        self.input_file: Path | None = None
        self.load_failed = False
        self.file_task = ""
        self.backup: Path | None = None
        self.lines: list[str] = []
        self.busy = False
        self.manual = tk.BooleanVar(value=False)
        self.stage, self.percent, self.started = "connect", 0, 0.0
        self.step, self.step_state = 0, "idle"
        self.closing_hint = False
        self.scale = max(0.8, min(window.winfo_fpixels("1i") / 96,
                                  (window.winfo_screenheight() - 98) / 698,
                                  (window.winfo_screenwidth() - 30) / 852))
        px = self.px
        window.title(f"Agent Desk  ·  固件刷写工具  v{engine.VERSION}")
        window.configure(bg=PAPER)
        window.geometry(f"{px(852)}x{px(698)}")
        window.minsize(px(770), px(640))
        window.protocol("WM_DELETE_WINDOW", self.quit)
        window.bind("<F5>", lambda _: self.refresh() if not self.busy else None)
        window.bind("<Control-o>", lambda _: self.pick_file())
        window.bind("<Control-s>", lambda _: self.save_plan())
        window.bind("<Control-r>", lambda _: self.reload())
        self._layout()
        self.log(f"Agent Desk Flasher v{engine.VERSION}  ·  ESP32-S3  ·  esptool 5.6.0")
        self.show_plan()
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
        self.label(title, f"ESP32-S3   /   固件刷写工具  v{engine.VERSION}", 13, MUTED).pack(anchor="w")
        self.use_default = self.button(head, "使用内置固件", lambda: self.set_plan(None))
        self.use_default.pack(side="right")
        self.export = self.button(head, "保存方案…", self.save_plan)
        self.export.pack(side="right", padx=px(8))
        self.restore = self.button(head, "恢复备份…", self.pick_backup)
        self.restore.pack(side="right")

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
        self.baud = ttk.Combobox(device, state="readonly", style="Port.TCombobox",
                                 font=self.font(14), values=BAUDS, width=8)
        self.baud.current(0)
        self.baud.pack(side="right")
        self.baud.bind("<<ComboboxSelected>>", lambda _: self.selected())
        self.label(device, "波特率", 13, MUTED).pack(side="right", padx=(px(14), px(8)))
        self.combo = ttk.Combobox(device, state="readonly", style="Port.TCombobox",
                                  font=self.font(14), width=20)
        self.combo.pack(side="left", fill="x", expand=True)
        self.combo.bind("<<ComboboxSelected>>", lambda _: self.selected())

        source = self.card(body, 16)
        source.pack(fill="x", pady=(0, px(12)))
        self.customize = self.button(source, "自定义地址…", self.edit_plan)
        self.customize.pack(side="right")
        self.browse = self.button(source, "选择固件…", self.pick_file)
        self.browse.pack(side="right", padx=px(9))
        self.reload_btn = self.button(source, "重新载入", self.reload)
        self.source_title = self.label(source, "", 15, INK, True, anchor="w")
        self.source_title.pack(fill="x")
        self.source_details = self.label(source, "", 13, MUTED, anchor="w")
        self.source_details.pack(fill="x", pady=(px(3), 0))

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
        self.backup_btn = self.button(foot, "仅备份", self.only_backup)
        self.backup_btn.pack(side="right", padx=px(8))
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

    def show_plan(self):
        if self.load_failed:
            title, details = "未载入固件", "请重新选择有效文件，或明确切换回内置固件。"
        elif self.plan:
            plan = self.plan
            first = plan.parts[0]
            title = plan.label
            if len(plan.parts) > 1 and self.input_file:
                title += f" · {self.input_file.name}"
            if len(title) > 48:
                title = title[:31] + "…" + title[-14:]
            location = f"0x{first.address:X}"
            if len(plan.parts) > 1:
                location = "分段写入"
            digest = f"方案 {plan.token[:12]}" if len(plan.parts) > 1 else f"SHA-256 {first.digest[:12]}"
            details = f"{location}    ·    {size_text(plan.total)}    ·    {digest}"
        else:
            title = f"内置固件   ·   Agent Desk v{engine.FIRMWARE}"
            details = f"{engine.BOARD}   /   选择本地 BIN、ZIP 或 JSON 即可切换"
        self.source_title.configure(text=title, fg=RED if self.load_failed else INK)
        self.source_details.configure(text=details)

    def set_plan(self, plan: Plan | None, source: Path | None = None):
        if self.busy:
            return
        self.plan, self.load_failed = plan, False
        self.input_file = source
        self.show_plan()
        self.selected()
        if plan:
            self.log(f"已载入{plan.label} · {size_text(plan.total)}")
            for p in plan.parts:
                self.log(f"0x{p.address:X}  {p.name}  ·  SHA-256 {p.digest[:16]}…")
        else:
            self.log(f"已选择内置 Agent Desk v{engine.FIRMWARE}。")

    def _file_op(self, path: Path, saving=False):
        if self.busy:
            return
        plan, events = self.plan, self.events
        self.busy, self.file_task = True, ("保存方案" if saving else "载入固件")
        self.controls()
        self.status.configure(text=f"正在{self.file_task}，请稍候…")

        def work():
            try:
                if saving:
                    packages.save(path, plan)
                    events.put(("saved", path))
                else:
                    events.put(("loaded", (packages.load(path), path)))
            except Exception as exc:
                events.put(("file_error", (path, str(exc))))

        try:
            threading.Thread(target=work, name="firmware-io", daemon=False).start()
        except (RuntimeError, OSError) as exc:
            self.events.put(("file_error", (path, str(exc))))

    def pick_file(self):
        if not self.busy:
            path = filedialog.askopenfilename(parent=self.window, title="打开 BIN、方案 ZIP 或 JSON",
                                               filetypes=editor.FILE_TYPES)
            if path:
                self._file_op(Path(path))

    def reload(self):
        if self.input_file and not self.busy:
            self._file_op(self.input_file)

    def pick_backup(self):
        if not self.busy:
            path = filedialog.askopenfilename(parent=self.window, title="选择原备份目录的 backup.json",
                                               initialdir=self.root if self.root.exists() else None,
                                               filetypes=[("设备备份", "backup.json")])
            if path:
                if Path(path).name.lower() != "backup.json":
                    messagebox.showerror("恢复备份", "请选择原目录中的 backup.json。", parent=self.window)
                    return
                self._file_op(Path(path))

    def save_plan(self):
        if self.busy or self.plan is None or self.plan.kind == "restore":
            return
        suffix = editor.save_format(self, self.plan)
        if not suffix:
            return
        folder = None
        if suffix == ".json":
            try:
                folder = os.path.commonpath([str(p.source.parent) for p in self.plan.parts])
            except ValueError:
                messagebox.showerror("无法保存 JSON", "文件位于不同的盘符，请使用 ZIP。", parent=self.window)
                return
        path = filedialog.asksaveasfilename(parent=self.window, title="保存刷写方案", initialdir=folder,
                                            initialfile=f"ESP32-S3-{self.plan.token[:8]}{suffix}",
                                            defaultextension=suffix, filetypes=[("刷写方案", "*" + suffix)])
        if path:
            self._file_op(Path(path), saving=True)

    def edit_plan(self):
        if self.busy:
            return
        result = editor.Editor(self, self.plan).run()
        if result:
            self.set_plan(result)

    def only_backup(self):
        if self.busy or not self.detected:
            return
        dev = self.detected
        if messagebox.askokcancel("只读备份", f"{dev.label}\n\n备份整片 Flash 到本机，不会写入设备。"
                                  "\n备份可能包含私密设置，请妥善保管。", parent=self.window):
            self.start("backup")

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
        if self.load_failed:
            title, hint = "请选择有效固件", "上次载入失败，已暂停检测和刷写。"
        elif self.port:
            title = "准备检测设备"
            hint = ("按住 BOOT，短按 RST，松开 BOOT 后再点检测。"
                    if self.manual.get() else "请先关闭下载工具、桥接和串口监视器。\n检测会短暂重启屏幕，不会写入固件。")
        else:
            title, hint = "等待连接", "用 USB 数据线连接屏幕，点击刷新，再选择对应的 COM 端口。"
        self.summary.configure(text=title, fg=INK)
        self.hint.configure(text=hint)
        self.status.configure(text="先检测，再核对设备与写入范围。" if self.plan or self.load_failed
                              else "默认仅更新应用，保留设置。检测通过后才能写入。")
        self.controls()

    def controls(self):
        self.combo.configure(state="disabled" if self.busy else "readonly")
        self.baud.configure(state="disabled" if self.busy else "readonly")
        for control in (self.rescan, self.manual_btn, self.restore, self.browse, self.customize, self.reload_btn):
            control.configure(state="disabled" if self.busy else "normal")
        self.use_default.configure(state="normal" if not self.busy and (self.plan or self.load_failed) else "disabled")
        self.export.configure(state="normal" if not self.busy and self.plan and self.plan.kind != "restore"
                              else "disabled")
        dev = self.detected
        allowed = bool(self.port) and not self.busy and not self.load_failed
        action = "备份并升级" if dev and dev.compatible else "检测设备"
        if dev and self.plan:
            action = {"app": "备份并升级", "merged": "备份并重装", "custom": "备份并写入",
                      "restore": "备份并恢复"}[self.plan.kind]
        if dev and self.current:
            action = "重新检测"
        self.action.configure(text="处理中…" if self.busy else action,
                              state="normal" if allowed else "disabled", bg=BLUE if allowed else "#98abca")
        self.backup_btn.configure(state="normal" if dev and allowed else "disabled")
        full = dev and dev.capacity == engine.FLASH_SIZE and allowed and not self.plan
        self.install.configure(state="normal" if full else "disabled")
        if self.input_file and not self.reload_btn.winfo_manager():
            self.reload_btn.pack(side="right", before=self.source_title)
        elif not self.input_file and self.reload_btn.winfo_manager():
            self.reload_btn.pack_forget()
        if self.plan and self.install.winfo_manager():
            self.install.pack_forget()
        elif not self.plan and not self.install.winfo_manager():
            self.install.pack(side="right", before=self.backup_btn)

    def primary(self):
        if self.busy or not self.port or self.load_failed:
            return
        dev = self.detected
        if not dev or (not self.plan and not dev.compatible) or self.current:
            self.start("probe")
            return
        if self.plan:
            if editor.confirm(self, self.plan, dev):
                self.start("external")
            return
        manual = "\n手动模式下，请先让屏幕再次进入下载模式。" if self.manual.get() else ""
        if messagebox.askokcancel("确认升级", f"{dev.label}\n\n请确认这块屏幕是 {engine.BOARD}。"
                                  f"\n程序将先备份，再更新至 v{engine.FIRMWARE}，保留设备设置。"
                                  f"\n开始后请勿断电或拔线。{manual}", default="cancel", parent=self.window):
            self.start("upgrade")

    def full_install(self):
        dev = self.detected
        if self.busy or self.plan or self.load_failed or not dev or dev.capacity != engine.FLASH_SIZE:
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
        if self.busy or self.load_failed:
            return
        self.busy = True
        self.closing_hint = False
        self.step, self.percent, self.started = 0, 0, time.monotonic()
        self.step_state, self.stage = "running", "connect"
        self.controls()
        self.draw_rail()
        self.summary.configure(text="正在连接设备", fg=INK)
        self.hint.configure(text="正在核对任务信息，请保持 USB 连接。")
        verb = {"probe": "只读检测", "upgrade": "保留设置升级", "install": "完整重装",
                "external": "外部方案", "backup": "只读备份"}[mode]
        self.log(f"{verb} · {self.port} · {self.baud.get()} · " + ("手动连接" if self.manual.get() else "自动连接"))
        self.status.configure(text="正在准备…")
        args = (self.events, self.root, self.port, mode, self.detected if mode != "probe" else None,
                self.manual.get(), self.plan, int(self.baud.get()))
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
            elif kind in ("loaded", "saved", "file_error"):
                operation = self.file_task
                self.file_task, self.busy = "", False
                if kind == "loaded":
                    plans, path = data
                    chosen = editor.choose(self, plans)
                    if chosen:
                        self.set_plan(chosen, path)
                    else:
                        self.status.configure(text="取消载入，仍使用之前的方案。")
                elif kind == "saved":
                    self.log(f"已保存并校验方案 · {data.name}", "ok")
                    if data.suffix.lower() == ".json":
                        self.input_file = data
                        self.show_plan()
                        self.status.configure(text="已保存 JSON。重新编译后点击「重新载入」。")
                    else:
                        self.status.configure(text="已保存 ZIP，可直接在另一台电脑上导入。")
                else:
                    path, data = data
                    if operation == "载入固件":
                        self.input_file = path
                        self.plan, self.load_failed = None, True
                        self.show_plan()
                        self.selected()
                        self.summary.configure(text="固件载入失败", fg=RED)
                        self.hint.configure(text=redact(data))
                    self.status.configure(text=f"{operation}失败，详情见操作日志。")
                    self.log(f"{operation}失败 · {data}", "error")
                self.controls()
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
        if self.busy and not self.file_task:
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
            eligible = bool(self.plan or dev.compatible)
            self.step = 1 if eligible else 0
            self.step_state = "idle" if eligible else "error"
            title = "设备检查通过" if eligible else "分区不匹配"
            hint = dev.label
            if self.plan:
                hint += f"\n{TITLES[self.plan.kind]} · {len(self.plan.parts)} 个写入区域。请确认实际板型和固件来源。"
            elif dev.compatible:
                hint += "\n升级只写入应用区 0x10000。请确认实际板型为 JC4827W543C。"
            else:
                hint += ("\n已禁用升级。仅在确认是同型号新板或需要重装时，才选完整重装。"
                         if dev.capacity == engine.FLASH_SIZE else "\n已禁用写入。请确认板型和原分区。")
            status = "手动模式下，写入前请再次进入下载模式。" if self.manual.get() else "检测结束，尚未写入任何固件。"
            if self.current:
                title = "所选内容已一致" if self.plan else f"已是 v{engine.FIRMWARE}"
                hint = dev.label + "\n目标区域与固件摘要一致，无需重复刷写。"
                status = "未改动设备数据。确认屏幕正常启动后即可打开桥接。"
        elif result.mode == "backup":
            self.detected = None
            self.step, self.step_state = 2, "idle"
            title = "设备备份完成"
            hint = dev.label + "\n原始镜像已保存并校验，没有写入设备。"
            status = "点击「打开备份」查看原始镜像和 backup.json。"
        else:
            self.detected = None
            self.step, self.step_state = 4, "done"
            title = "已是当前版本" if result.skipped else "写入与校验完成"
            hint = ("所选区域已通过逐字节回读校验，请确认设备启动状态。" if self.plan else
                    f"固件 v{engine.FIRMWARE} 已通过逐字节回读校验。确认屏幕启动后即可打开桥接。")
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
