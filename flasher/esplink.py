# SPDX-License-Identifier: MIT
"""Transport for the pinned Espressif esptool 5.6 API. One job at a time."""
from __future__ import annotations

import re
from contextlib import ExitStack
from dataclasses import dataclass

from esp_pylib.logger import EspLog, EspLogBase
from esptool import cmds
from serial.tools.list_ports import comports

from flasher.engine import Blocked, Job


@dataclass(frozen=True)
class Port:
    name: str
    description: str
    native: bool


def scan_ports() -> list[Port]:
    ports = []
    for info in comports():
        name = info.device.upper()
        if not re.fullmatch(r"COM[1-9]\d{0,4}", name):
            continue
        native = (info.vid, info.pid) == (0x303A, 0x1001)
        desc = "Espressif USB Serial/JTAG" if native else (info.description or "串口")
        desc = desc.removesuffix(f" ({name})")
        ports.append(Port(name, desc, native))
    return sorted(ports, key=lambda p: (not p.native, int(p.name[3:])))


class Reporter(EspLogBase):
    def __init__(self, job: Job):
        self.job = job

    def print(self, *args, **kwargs):
        text = " ".join(str(x) for x in args).strip()
        if text and text.strip("."):
            self.job.log(text)

    def warn(self, *args, **kwargs):
        self.print("⚠", *args)

    def err(self, *args, suggestion=None):
        self.print(*args)
        if suggestion:
            self.print(suggestion)

    error = err
    note = hint = print

    def debug(self, *args):
        pass

    def set_verbosity(self, mode):
        pass

    def progress_bar(self, cur_iter, total_iters, **kwargs):
        self.job.progress(cur_iter, total_iters)


class EspLink:
    def __init__(self, job: Job):
        self.job = job
        self.stack = ExitStack()
        self.esp = None

    def connect(self, port: str, manual: bool) -> tuple[str, int]:
        previous = EspLog.instance
        self.stack.callback(setattr, EspLog, "instance", previous)
        EspLog.set_logger(Reporter(self.job))
        rom = self.stack.enter_context(cmds.connect_esp(
            port=port, chip="auto", initial_baud=115200, connect_attempts=3,
            before="no-reset" if manual else "default-reset",
        ))
        if rom.CHIP_NAME != "ESP32-S3":
            raise Blocked(f"连接的是 {rom.CHIP_NAME}，请选择 ESP32-S3 端口。")
        if (rom.secure_download_mode or rom.get_secure_boot_enabled()
                or rom.get_flash_encryption_enabled()):
            raise Blocked("设备启用了安全下载、安全启动或 Flash 加密。请使用原厂授权的固件流程。")
        mac = bytes(rom.read_mac())
        if len(mac) != 6 or mac in (b"\xff" * 6, bytes(6)):
            raise Blocked("无法确认芯片身份，请检查串口并重新检测。")
        self.esp = rom
        self.revision = rom.get_chip_revision()
        self.esp = cmds.run_stub(rom)
        if not self.esp.IS_STUB:
            raise Blocked("无法启动 ESP32-S3 内存中的烧录程序，请检查下载模式。")
        # Never automatically resume writing to a different device on a reused COM port.
        self.esp.WRITE_FLASH_ATTEMPTS = 1
        if self.job.baud != 115200:
            self.esp.change_baud(self.job.baud)
        cmds.attach_flash(self.esp)
        size = cmds.detect_flash_size(self.esp)
        if not size:
            raise Blocked("无法识别 Flash 容量，已停止。请确认板型和供电。")
        return mac.hex(":").upper(), cmds.flash_size_bytes(size)

    def read(self, address: int, size: int) -> bytes:
        return cmds.read_flash(self.esp, address, size)

    def digest(self, address: int, size: int) -> str:
        return self.esp.flash_md5sum(address, size)

    def write(self, address: int, data: bytes):
        cmds.write_flash(self.esp, [(address, data)], compress=True, flash_size="keep")

    def verify(self, address: int, data: bytes):
        cmds.verify_flash(self.esp, [(address, data)], flash_size="keep")

    def close(self, reset: bool):
        try:
            if reset and self.esp is not None:
                cmds.reset_chip(self.esp)
        finally:
            self.stack.close()
