# SPDX-License-Identifier: MIT
"""Local file / address editor and explicit confirmation for destructive operations."""
from __future__ import annotations

import tkinter as tk
from pathlib import Path
from tkinter import filedialog, simpledialog, ttk

from flasher import packages
from flasher.images import MAX_FLASH, MAX_PARTS, Blocked, Part, Plan, TITLES, address, size_text

FILE_TYPES = [("固件、方案或备份", "*.bin *.zip *.json"), ("BIN 镜像", "*.bin"),
              ("方案包 / 发行包", "*.zip"), ("分区清单 / 备份", "*.json")]
INK, MUTED, BLUE, RED, WHITE = "#17263e", "#576880", "#285bd9", "#b8392f", "#ffffff"


def _dialog(app, title, width):
    win = tk.Toplevel(app.window)
    win.withdraw()
    win.title(title)
    win.configure(bg=WHITE)
    win.transient(app.window)
    win.resizable(False, False)
    win.protocol("WM_DELETE_WINDOW", win.destroy)
    win.bind("<Escape>", lambda _: win.destroy())
    body = tk.Frame(win, bg=WHITE, width=app.px(width), padx=app.px(22), pady=app.px(19))
    body.pack(fill="both", expand=True)
    tk.Frame(body, width=app.px(width - 44), height=1, bg=WHITE).pack()
    return win, body


def _show(app, win):
    win.update_idletasks()
    root = app.window
    width, height = win.winfo_reqwidth(), win.winfo_reqheight()
    x = root.winfo_rootx() + (root.winfo_width() - width) // 2
    y = root.winfo_rooty() + (root.winfo_height() - height) // 2
    win.geometry(f"{x:+d}{y:+d}")
    win.deiconify()
    win.grab_set()
    win.wait_window()


def choose(app, plans: list[Plan]) -> Plan | None:
    if len(plans) == 1:
        return plans[0]
    win, body = _dialog(app, "选择刷写方式", 520)
    result = []
    app.label(body, "发行包中有两种镜像", 19, INK, True).pack(anchor="w")
    app.label(body, "选择后还需要检测设备并确认，当前不会写入。", 13, MUTED).pack(
        anchor="w", pady=(app.px(4), app.px(10)))

    def pick(plan):
        result.append(plan)
        win.destroy()

    for plan in plans:
        part = plan.parts[0]
        row = app.card(body, 14)
        row.pack(fill="x", pady=app.px(5))
        is_app = plan.kind == "app"
        app.button(row, TITLES[plan.kind], lambda p=plan: pick(p), is_app).pack(side="right")
        app.label(row, "更新应用，保留设置" if is_app else "从起始地址覆盖，可能清空设置",
                  14, INK if is_app else RED, True).pack(anchor="w")
        app.label(row, f"0x{part.address:X}   ·   {size_text(len(part.data))}", 13, MUTED).pack(anchor="w")
    app.button(body, "取消", win.destroy).pack(side="right", pady=(app.px(12), 0))
    _show(app, win)
    return result[0] if result else None


def save_format(app, plan: Plan) -> str | None:
    if any(part.source is None for part in plan.parts):
        return ".zip"
    win, body = _dialog(app, "保存刷写方案", 550)
    result = []
    app.label(body, "选择保存方式", 19, INK, True).pack(anchor="w", pady=(0, app.px(8)))

    def pick(suffix):
        result.append(suffix)
        win.destroy()

    for suffix, title, hint in (
        (".zip", "固定版本，适合换电脑", "包含所有已选 BIN、地址和校验值。"),
        (".json", "跟随本地编译，适合反复更新", "保存相对路径和地址，重新打开时读取新 BIN。"),
    ):
        row = app.card(body, 14)
        row.pack(fill="x", pady=app.px(5))
        app.button(row, "保存 " + suffix[1:].upper(), lambda s=suffix: pick(s), suffix == ".zip").pack(side="right")
        app.label(row, title, 14, INK, True).pack(anchor="w")
        app.label(row, hint, 13, MUTED).pack(anchor="w")
    app.label(body, "JSON 请放在所有 BIN 的共同上级目录。", 13, MUTED).pack(side="left", pady=(app.px(12), 0))
    app.button(body, "取消", win.destroy).pack(side="right", pady=(app.px(12), 0))
    _show(app, win)
    return result[0] if result else None


def _table(app, parent, rows):
    frame = tk.Frame(parent, bg=WHITE)
    frame.pack(fill="x", pady=(app.px(12), app.px(10)))
    bar = ttk.Scrollbar(frame)
    bar.pack(side="right", fill="y")
    style = ttk.Style(parent)
    style.configure("Images.Treeview", rowheight=app.px(34), font=app.font(13), background=WHITE,
                    fieldbackground=WHITE, foreground=INK, bordercolor="#dce4ee")
    style.configure("Images.Treeview.Heading", font=app.font(13, True), padding=app.px(6),
                    foreground=MUTED, background="#f2f5fa")
    style.map("Images.Treeview", background=[("selected", "#e2edff")], foreground=[("selected", BLUE)])
    rows_view = ttk.Treeview(frame, columns=("address", "name", "size", "digest"),
                             height=rows, show="headings", selectmode="browse", style="Images.Treeview",
                             yscrollcommand=bar.set)
    for key, heading, width in (("address", "起始地址", 113), ("name", "文件名", 265),
                                ("size", "文件大小", 110), ("digest", "SHA-256 前缀", 146)):
        rows_view.heading(key, text=heading, anchor="w")
        rows_view.column(key, width=app.px(width), stretch=key == "name", anchor="w")
    bar.configure(command=rows_view.yview)
    rows_view.pack(fill="x", expand=True)
    return rows_view


def _insert(tree, number, part):
    name = part.name if len(part.name) <= 31 else part.name[:16] + "…" + part.name[-12:]
    tree.insert("", "end", iid=str(number), values=(
        f"0x{part.address:X}", name, size_text(len(part.data)), part.digest[:12]))


class Editor:
    def __init__(self, app, initial: Plan | None):
        self.app = app
        self.parts = list(initial.parts) if initial and initial.kind in ("app", "custom") else []
        self.active_row = None
        self.result = None
        self.win, body = _dialog(app, "自定义刷写地址", 744)
        top = tk.Frame(body, bg=WHITE)
        top.pack(fill="x")
        app.button(top, "添加 BIN…", self.add).pack(side="right")
        app.label(top, "自定义地址", 19, INK, True).pack(anchor="w")
        app.label(top, "可一次选多个文件。选中一行可修改地址，确认前不会写入。", 13, MUTED).pack(
            anchor="w", pady=(app.px(3), 0))
        self.tree = _table(app, body, 6)
        self.tree.bind("<<TreeviewSelect>>", self.selection)
        self.tree.bind("<Delete>", lambda _: self.remove())
        self.tree.bind("<Double-1>", lambda _: self.field.focus_set())
        tools = tk.Frame(body, bg=WHITE)
        tools.pack(fill="x")
        app.label(tools, "十六进制地址", 13, MUTED).pack(side="left")
        self.value = tk.StringVar()
        self.field = tk.Entry(tools, font=app.font(14, False, "Consolas"), width=13, bd=1,
                              relief="solid", bg="#f9fbff", fg=INK, textvariable=self.value)
        self.field.pack(side="left", ipady=app.px(6), padx=app.px(10))
        self.field.bind("<Return>", lambda _: self.edit())
        self.update_btn = app.button(tools, "修改地址", self.edit)
        self.update_btn.pack(side="left")
        self.replace_btn = app.button(tools, "替换文件…", self.replace)
        self.replace_btn.pack(side="left", padx=app.px(8))
        self.remove_btn = app.button(tools, "移除", self.remove)
        self.remove_btn.pack(side="right")
        self.notice = app.label(body, "", 13, MUTED, anchor="w", justify="left",
                                wraplength=app.px(675), height=2)
        self.notice.pack(fill="x", pady=app.px(8))
        bottom = tk.Frame(body, bg=WHITE)
        bottom.pack(fill="x")
        self.total = app.label(bottom, "", 13, MUTED)
        self.total.pack(side="left")
        self.use = app.button(bottom, "使用方案", self.apply, True)
        self.use.pack(side="right")
        app.button(bottom, "取消", self.win.destroy).pack(side="right", padx=app.px(10))
        self.redraw()

    def run(self):
        _show(self.app, self.win)
        return self.result

    def redraw(self, focus=0):
        self.active_row = None
        self.tree.delete(*self.tree.get_children())
        for number, part in enumerate(self.parts):
            _insert(self.tree, number, part)
        if self.parts:
            index = str(min(focus, len(self.parts) - 1))
            self.tree.selection_set(index)
            self.tree.see(index)
        self.selection()
        size = sum(len(p.data) for p in self.parts)
        self.total.configure(text=f"共 {len(self.parts)} 个文件    ·    {size_text(size)}")
        self.use.configure(state="normal" if self.parts else "disabled")

    def selection(self, event=None):
        row = self.tree.selection()
        index = int(row[0]) if row else None
        if event and index == self.active_row:
            return
        if index != self.active_row and not self.edit():
            self.tree.selection_set(str(self.active_row))
            self.field.focus_set()
            return
        self.active_row = index
        for button in (self.update_btn, self.remove_btn, self.replace_btn):
            button.configure(state="normal" if row else "disabled")
        if row:
            part = self.parts[int(row[0])]
            self.value.set(f"0x{part.address:X}")
            self.notice.configure(text=f"{part.name}\n占用扇区  0x{part.address:X}  –  0x{part.end - 1:X}", fg=MUTED)
        else:
            self.value.set("")
            self.notice.configure(text="十六进制地址按 0x1000 对齐。引导程序通常为 0x0，分区表为 0x8000，应用为 0x10000。", fg=MUTED)

    def _error(self, exc):
        self.notice.configure(text=str(exc), fg=RED)

    def add(self):
        if not self.edit():
            return
        paths = filedialog.askopenfilenames(parent=self.win, title="添加一个或多个 BIN",
                                            filetypes=[("BIN 文件", "*.bin")])
        if not paths:
            return
        proposed = list(self.parts)
        try:
            if len(paths) + len(proposed) > MAX_PARTS:
                raise Blocked("最多添加 32 个文件。")
            total = sum(len(p.data) for p in proposed)
            for selected in paths:
                path = Path(selected)
                data = packages.read_bin(path)
                total += len(data)
                if total > MAX_FLASH:
                    raise Blocked("文件总量超过 32 MiB。")
                start = packages.suggest(path.name, data)
                if start is None or any(p.address == start for p in proposed):
                    value = simpledialog.askstring("设置起始地址", f"{path.name}\n请输入十六进制地址",
                                                   parent=self.win)
                    if value is None:
                        return
                    start = address(value)
                proposed.append(Part(start, path.name, data, path))
            self.parts = proposed
            self.redraw(len(proposed) - 1)
        except (OSError, Blocked) as exc:
            self._error(exc)

    def edit(self):
        i = self.active_row
        if i is None:
            return True
        p = self.parts[i]
        try:
            self.parts[i] = Part(address(self.value.get()), p.name, p.data, p.source)
        except Blocked as exc:
            self._error(exc)
            return False
        current = self.parts[i]
        self.tree.set(str(i), "address", f"0x{current.address:X}")
        self.value.set(f"0x{current.address:X}")
        self.notice.configure(text=f"{p.name}\n占用扇区  0x{current.address:X}  –  0x{current.end - 1:X}", fg=MUTED)
        return True

    def replace(self):
        if not (row := self.tree.selection()) or not self.edit():
            return
        selected = filedialog.askopenfilename(parent=self.win, title="保留地址，替换文件",
                                               filetypes=[("BIN 文件", "*.bin")])
        if selected:
            path, i = Path(selected), int(row[0])
            try:
                data = packages.read_bin(path)
                if len(data) + sum(len(p.data) for n, p in enumerate(self.parts) if n != i) > MAX_FLASH:
                    raise Blocked("文件总量超过 32 MiB。")
                self.parts[i] = Part(self.parts[i].address, path.name, data, path)
                self.redraw(i)
            except (OSError, Blocked) as exc:
                self._error(exc)

    def remove(self):
        if row := self.tree.selection():
            i = int(row[0])
            self.parts.pop(i)
            self.redraw(i)

    def apply(self):
        if not self.edit():
            return
        try:
            self.result = Plan("custom", tuple(self.parts))
        except Blocked as exc:
            self._error(exc)
            return
        self.win.destroy()


def confirm(app, plan: Plan, device) -> bool:
    action, warning = {
        "app": ("升级", "仅更新应用区，不改变分区表。"),
        "merged": ("重装", "从 0x0 开始覆盖，原有固件和设置可能丢失。"),
        "custom": ("写入", "将覆盖表中列出的区域。请核对每一个地址与目标分区。"),
        "restore": ("恢复", "将用原设备的备份覆盖现有固件和设置。"),
    }[plan.kind]
    win, body = _dialog(app, "核对刷写范围", 744)
    app.label(body, TITLES[plan.kind], 19, INK, True).pack(anchor="w")
    app.label(body, device.label, 14, MUTED).pack(anchor="w", pady=(app.px(4), 0))
    tree = _table(app, body, max(1, min(6, len(plan.parts))))
    for number, part in enumerate(plan.parts):
        _insert(tree, number, part)
    app.label(body, warning, 14, RED if plan.kind != "app" else INK, True).pack(anchor="w")
    app.label(body, "确认板型和固件来源。程序会先备份，写入时请勿断电。", 13, MUTED).pack(
        anchor="w", pady=(app.px(6), app.px(12)))
    if app.manual.get():
        app.label(body, "手动连接模式，请再次进入下载模式。", 13, BLUE).pack(anchor="w", pady=(0, app.px(8)))
    result = []

    def submit():
        if plan.kind == "app" or typed.get() == action:
            result.append(True)
            win.destroy()

    row = tk.Frame(body, bg=WHITE)
    row.pack(fill="x")
    typed = tk.StringVar(win)
    trace = None
    primary = app.button(row, f"确认{action}", submit, True)
    primary.pack(side="right")
    cancel = app.button(row, "取消", win.destroy)
    cancel.pack(side="right", padx=app.px(10))
    if plan.kind != "app":
        def check_input(*_):
            ready = typed.get() == action
            primary.configure(state="normal" if ready else "disabled", bg=BLUE if ready else "#98abca")

        check_input()
        app.label(row, f"请输入「{action}」确认", 14, INK).pack(side="left")
        field = tk.Entry(row, textvariable=typed, font=app.font(14), width=12, bd=1, relief="solid")
        field.pack(side="left", padx=app.px(8), ipady=app.px(5))
        trace = typed.trace_add("write", check_input)
        field.focus_set()
    else:
        cancel.focus_set()
    try:
        _show(app, win)
    finally:
        if trace:
            typed.trace_remove("write", trace)
    return bool(result)
