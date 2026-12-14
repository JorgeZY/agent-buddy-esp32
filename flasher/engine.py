# SPDX-License-Identifier: MIT
"""Firmware and device safety checks, independent of the GUI and serial transport."""
from __future__ import annotations

import hashlib
import json
import os
import re
import sys
import tempfile
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from typing import Callable, Literal, Protocol

from flasher.images import (APP_SIZE, BAUDS, FLASH_SIZE, MAX_FLASH, OFFSET, TABLE, TABLE_SIZE,
                            Blocked, Part, Plan, sha, size_text)

VERSION = "0.4.0"
FIRMWARE = "0.3.0"
BOARD = "JC4827W543C"
APP = "agent_desk_device.ino.bin"
FULL = "agent_desk_device.ino.merged.bin"
APP_SHA = "56f1568736146d6e94e7d2e4b7a8ab2ea4c2113ef16df565aaf4fbd944a5592f"
FULL_SHA = "93ec2123d59b9108549373b47807100f76ae9cee9091a0f262063f89f9a04a81"
TABLE_SHA = "aaae2888c5a6a348004b5b436f47abb25ae32e72d9003902955a998eda723edd"
Mode = Literal["probe", "upgrade", "install", "external", "backup"]


def firmware_root() -> Path:
    if getattr(sys, "frozen", False):
        return Path(sys._MEIPASS) / "images"
    if directory := os.environ.get("AGENT_DESK_BUILD_IMAGES"):
        return Path(directory)
    return Path(__file__).resolve().parents[1] / ".tools/arduino/desk-binaries"


def load_firmware(directory: Path | None = None) -> tuple[bytes, bytes]:
    root = directory or firmware_root()
    try:
        app, full = (root / APP).read_bytes(), (root / FULL).read_bytes()
    except OSError as exc:
        raise Blocked(f"未能读取内置固件，请完整解压发行包。{exc}") from exc
    if (sha(app) != APP_SHA or sha(full) != FULL_SHA or len(full) != FLASH_SIZE
            or not 0 < len(app) <= APP_SIZE or full[OFFSET:OFFSET + len(app)] != app
            or sha(full[TABLE:TABLE + TABLE_SIZE]) != TABLE_SHA):
        raise Blocked("固件大小、分区或 SHA-256 不符。请从 GitHub Release 重新下载。")
    return app, full


@dataclass(frozen=True)
class Device:
    port: str
    mac: str
    capacity: int
    layout: str
    plan_token: str = ""

    @property
    def compatible(self) -> bool:
        return self.layout == TABLE_SHA

    @property
    def label(self) -> str:
        return f"{self.port} · ESP32-S3 · {self.capacity // 1048576} MB · 尾号 {self.mac[-5:]}"

    def check(self, mode: Mode) -> None:
        if self.capacity < FLASH_SIZE:
            raise Blocked("Flash 小于 4 MB，无法使用本版固件。")
        if self.capacity not in (FLASH_SIZE, 2 * FLASH_SIZE, 4 * FLASH_SIZE, MAX_FLASH):
            raise Blocked("Flash 容量不受支持，支持 4、8、16 或 32 MiB。")
        if mode == "upgrade" and not self.compatible:
            raise Blocked("分区表与 Agent Desk 不符，已停止升级。请先确认板型和原分区。")
        if mode == "install" and self.capacity != FLASH_SIZE:
            raise Blocked("完整重装仅适用于 4 MB 版 JC4827W543C。")


@dataclass(frozen=True)
class Result:
    device: Device
    mode: Mode
    skipped: bool = False
    reset_ok: bool = True


class Transport(Protocol):
    def connect(self, port: str, manual: bool) -> tuple[str, int]: ...
    def read(self, address: int, size: int) -> bytes: ...
    def digest(self, address: int, size: int) -> str: ...
    def write(self, address: int, data: bytes) -> None: ...
    def verify(self, address: int, data: bytes) -> None: ...
    def close(self, reset: bool) -> None: ...


def save_backup(root: Path, device: Device, data: bytes) -> Path:
    """A new directory for every attempt. Check persisted data before allowing erase."""
    if len(data) != device.capacity:
        raise Blocked("备份长度异常，已停止写入。")
    root.mkdir(parents=True, exist_ok=True)
    now = datetime.now().astimezone()
    directory = Path(tempfile.mkdtemp(prefix=now.strftime("%Y%m%d-%H%M%S-"), dir=root))
    binary = directory / "flash-0x0.bin"
    digest = sha(data)
    manifest = dict(created=now.isoformat(), chip="ESP32-S3", mac=device.mac,
                    capacity=device.capacity, offset=0, length=len(data),
                    partition_sha256=device.layout, sha256=digest)
    with binary.open("xb") as out:
        out.write(data)
        out.flush()
        os.fsync(out.fileno())
    if sha(binary.read_bytes()) != digest:
        raise Blocked("备份文件回读校验失败，已停止写入。请检查本地磁盘和权限。")
    with (directory / "backup.json").open("x", encoding="utf-8") as out:
        json.dump(manifest, out, indent=2)
        out.flush()
        os.fsync(out.fileno())
    return directory


class Job:
    """One operation on an exclusive connection. Never reconnect midway through a write."""

    def __init__(self, emit: Callable[[str, object], None], backup_root: Path,
                 image_dir: Path | None = None):
        self.emit = emit
        self.backup_root, self.image_dir = backup_root, image_dir
        self.stage = "connect"
        self.started_write = False
        self.verified = False
        self.backup: Path | None = None
        self.baud = 115200
        self._base, self._span, self._total = 0, 1, 1
        self._progress = -1

    def log(self, line: str):
        self.emit("log", line)

    def phase(self, stage: str, text: str):
        self.stage, self._progress = stage, -1
        self._base, self._span, self._total = 0, 1, 1
        self.emit("phase", (stage, text))
        self.log(text)

    def progress(self, current: int, total: int):
        percent = min(100, int((self._base + self._span * current / max(1, total)) * 100 / self._total))
        if percent > self._progress and self.stage in ("backup", "write", "verify"):
            self._progress = percent
            self.emit("progress", percent)

    def _read(self, link: Transport, start: int, size: int, base: int, total: int) -> bytes:
        # Limit per-transfer memory use and timeouts on larger flash chips.
        chunks = []
        for pos in range(0, size, FLASH_SIZE):
            count = min(FLASH_SIZE, size - pos)
            self._base, self._span, self._total = base + pos, count, total
            chunk = link.read(start + pos, count)
            if len(chunk) != count:
                raise Blocked("设备返回的长度不符，请检查连接。")
            chunks.append(chunk)
        return b"".join(chunks)

    def _backup(self, link: Transport, device: Device) -> bytes:
        self.phase("backup", f"正在备份 {size_text(device.capacity)} 原固件和设置，请保持 USB 连接")
        data = self._read(link, 0, device.capacity, 0, device.capacity)
        if sha(data[TABLE:TABLE + TABLE_SIZE]) != device.layout:
            raise Blocked("读取长度或分区表发生变化，请检查 USB 连接后重新检测。")
        if hashlib.md5(data, usedforsecurity=False).hexdigest() != link.digest(0, len(data)):
            raise Blocked("设备与备份的摘要不符，已停止刷写。请检查 USB 连接。")
        self.backup = save_backup(self.backup_root, device, data)
        self.emit("backup", self.backup)
        self.log(f"备份已保存并校验 · {self.backup.name} / flash-0x0.bin")
        return data

    def _apply(self, link: Transport, saved: bytes, parts: tuple[Part, ...], external: bool) -> bool:
        regions = []
        for p in parts:
            # esptool erases full sectors. Preserve bytes not named in an external plan.
            tail = saved[p.address + len(p.data):p.end] if external else b""
            regions.append((p.address, p.data + tail))
        changes = [(addr, data) for addr, data in regions if saved[addr:addr + len(data)] != data]
        if changes:
            self.phase("write", f"正在写入 {len(changes)} 个区域，请勿断电或拔线")
            self._total = sum(len(data) for _, data in changes)
            for i, (addr, data) in enumerate(changes, 1):
                self._span = len(data)
                self.log(f"写入 {i}/{len(changes)} · 0x{addr:X} · {size_text(len(data))}")
                self.started_write = True
                link.write(addr, data)
                self._base += len(data)
        else:
            self.log("目标范围与固件完全一致，跳过擦写。")
        self.phase("verify", "正在校验所有目标区域，请保持 USB 连接")
        total = sum(len(data) for _, data in regions)
        base = 0
        for addr, data in regions:
            link.verify(addr, data)
            if self._read(link, addr, len(data), base, total) != data:
                raise Blocked(f"0x{addr:X} 写入后回读与固件不一致。请保留备份。")
            base += len(data)
        self.verified = True
        self.log("设备摘要及逐字节回读校验通过。")
        return not changes

    def run(self, link: Transport, port: str, mode: Mode,
            expected: Device | None = None, manual: bool = False,
            plan: Plan | None = None, baud: int = 115200) -> Result:
        if (mode not in ("probe", "upgrade", "install", "external", "backup")
                or not re.fullmatch(r"COM[1-9]\d{0,4}", port)):
            raise Blocked("请选择设备管理器中实际出现的 COM 端口。")
        if baud not in BAUDS:
            raise Blocked("波特率不受支持。")
        self.baud = baud
        if mode != "probe" and (not expected or expected.port != port):
            raise Blocked("串口已变化，请重新检测设备。")
        if (mode == "external" and not plan) or (plan and mode in ("upgrade", "install")):
            raise Blocked("固件与刷写方式不一致，请重新选择。")
        token = plan.token if plan else ""
        if expected and expected.plan_token != token:
            raise Blocked("刷写方案已变化，请重新检测。")
        if plan:
            parts = plan.parts
            self.log(f"{plan.label} · 方案 SHA-256 {token[:12]}")
        elif mode != "backup":
            app, full = load_firmware(self.image_dir)
            parts = (Part(0, FULL, full),) if mode == "install" else (Part(OFFSET, APP, app),)
            self.log(f"内置固件 v{FIRMWARE} · SHA-256 校验通过 · {parts[0].digest[:12]}")
        self.phase("connect", f"正在连接 {port}，屏幕可能会短暂重启")
        skipped = False
        reset_ok = True
        try:
            mac, capacity = link.connect(port, manual)
            self.phase("inspect", "正在读取并核对芯片与分区")
            table = link.read(TABLE, TABLE_SIZE)
            if len(table) != TABLE_SIZE:
                raise Blocked("未读到完整分区表，请重新检测。")
            device = Device(port, mac, capacity, sha(table), token)
            self.log(device.label)
            if expected and expected != device:
                raise Blocked("设备身份或分区已变化。请重新检测并确认目标屏幕。")
            device.check(mode)
            if plan and mode != "backup":
                plan.check(table, capacity, mac, getattr(link, "revision", None))
                self.log("所选方案与目标范围检查通过。")
            if mode == "backup":
                self._backup(link, device)
            elif mode == "probe":
                if plan or device.compatible:
                    skipped = all(link.digest(p.address, len(p.data)) ==
                                  hashlib.md5(p.data, usedforsecurity=False).hexdigest() for p in parts)
                    self.log("设备与所选内容" + ("完全一致。" if skipped else "存在差异。"))
            else:
                saved = self._backup(link, device)
                skipped = self._apply(link, saved, parts, plan is not None)
        finally:
            # Do not try to boot potentially partial firmware after an interrupted write.
            reset = not self.started_write or self.verified
            try:
                link.close(reset)
            except Exception as exc:
                reset_ok = False
                self.log(f"复位或释放串口失败：{exc}。请手动按 RST。")
        return Result(device, mode, skipped, reset_ok)


def describe_failure(job: Job, exc: BaseException) -> str:
    """Keep original diagnostics in the log and show a short next step in the UI."""
    detail = str(exc).lower()
    if job.started_write and not job.verified:
        if job.stage == "verify":
            return "未通过写后校验。保留备份，重新进入下载模式后再试。"
        return "写入中断。请保留备份，按住 BOOT 短按 RST 后松开 BOOT，再检测。"
    if isinstance(exc, Blocked):
        return str(exc)
    if job.stage == "backup" and isinstance(exc, OSError) and getattr(exc, "filename", None):
        return "本地备份失败，未写入固件。请检查磁盘空间与备份目录权限。"
    if any(s in detail for s in ("access is denied", "permissionerror", "permission denied", "拒绝访问")):
        return "访问被拒绝。请退出桥接和下载工具，若仍失败请联系 IT 核查权限。"
    if "could not open" in detail or "file not found" in detail or "cannot find" in detail:
        return "无法打开该串口。重新插拔数据线并刷新端口，检查是否被占用。"
    if job.stage == "connect":
        return "连接失败。按住 BOOT 短按 RST，再松开 BOOT，刷新后选手动连接。"
    if job.stage == "backup":
        return "备份失败，未写入固件。请检查 USB、备份目录及下方日志。"
    return "读取分区失败。请检查数据线与设备状态，再重新检测。"
