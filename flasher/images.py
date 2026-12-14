# SPDX-License-Identifier: MIT
"""Validate immutable ESP32-S3 flash plans independently of the UI or a serial port."""
from __future__ import annotations

import hashlib
import re
import struct
from dataclasses import dataclass, field
from functools import cached_property
from pathlib import Path
from typing import Literal

from esptool.bin_image import LoadFirmwareImage

SECTOR = 0x1000
TABLE, TABLE_SIZE = 0x8000, 0xC00
OFFSET, APP_SIZE, FLASH_SIZE = 0x10000, 0x300000, 0x400000
MAX_FLASH = 32 * 1024 * 1024
MAX_PARTS = 32
BAUDS = (115200, 230400, 460800, 921600)
Kind = Literal["app", "merged", "custom", "restore"]
TITLES = {"app": "应用升级", "merged": "合并镜像", "custom": "自定义地址", "restore": "恢复备份"}


class Blocked(Exception):
    """An actionable user-facing error. The caller must never continue the job."""


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def address(text: str) -> int:
    """Flash Download Tool uses hexadecimal with or without the 0x prefix."""
    if not re.fullmatch(r"(?:0[xX])?[0-9a-fA-F]{1,8}", text.strip()):
        raise Blocked("请填写十六进制地址，例如 0x10000。")
    value = int(text.strip(), 16)
    if value % SECTOR or value >= MAX_FLASH:
        raise Blocked("地址必须小于 0x2000000，且按 0x1000 对齐。")
    return value


def size_text(size: int) -> str:
    if size < 1024:
        return f"{size} B"
    if size < 1024 * 1024:
        return f"{size / 1024:.1f} KiB"
    return f"{size / (1024 * 1024):.2f} MiB"


@dataclass(frozen=True)
class Partition:
    start: int
    size: int
    is_app: bool
    name: str
    flags: int


def partitions(data: bytes, capacity: int) -> tuple[Partition, ...]:
    """Read the ESP-IDF partition table without invoking external scripts."""
    if len(data) < TABLE_SIZE:
        raise Blocked("分区表不完整。")
    data = data[:TABLE_SIZE]
    entries = []
    for pos in range(0, len(data) - 31, 32):
        block = data[pos:pos + 32]
        if block == b"\xff" * 32:
            if data[pos:].strip(b"\xff"):
                raise Blocked("分区表尾部包含无效数据。")
            break
        if block[:2] == b"\xeb\xeb":
            digest = hashlib.md5(data[:pos], usedforsecurity=False).digest()
            if (block[2:16] != b"\xff" * 14 or block[16:] != digest
                    or data[pos + 32:].strip(b"\xff")):
                raise Blocked("分区表 MD5 校验失败。")
            break
        magic, kind, subtype, start, size, label, flags = struct.unpack("<HBBII16sI", block)
        if magic != 0x50AA:
            raise Blocked("未找到有效的 ESP-IDF 分区表，请确认使用默认地址 0x8000。")
        # Primary bootloader/table pseudo-partitions may be declared by ESP-IDF.
        if (kind, subtype, start, size) in ((2, 0, 0, TABLE), (3, 0, TABLE, SECTOR)):
            continue
        if (not size or start < TABLE + SECTOR or start % SECTOR or size % SECTOR
                or start + size > capacity or (kind == 0 and start % 0x10000)):
            raise Blocked(f"分区 0x{start:X} 的地址或大小不合法，或超出 Flash 容量。")
        name = label.split(b"\x00", 1)[0].decode("utf-8", "replace")
        entries.append(Partition(start, size, kind == 0, name, flags))
    else:
        raise Blocked("分区表缺少校验项或结束标记。")
    entries.sort(key=lambda item: item.start)
    if not any(p.is_app for p in entries):
        raise Blocked("未找到应用分区，不能按应用方式升级。")
    if any(a.start + a.size > b.start for a, b in zip(entries, entries[1:])):
        raise Blocked("分区表有重叠，已停止。")
    return tuple(entries)


@dataclass(frozen=True)
class Header:
    length: int
    is_app: bool
    flash_size: int
    minimum: int
    maximum: int

    def validate(self, capacity: int, revision: int | None):
        if not self.is_app and self.flash_size > capacity:
            raise Blocked("引导程序声明的 Flash 容量大于实际设备。")
        if revision is not None and not self.minimum <= revision <= self.maximum:
            raise Blocked("镜像与当前芯片修订版本不兼容。")


def inspect_image(data: bytes) -> Header:
    """Check ESP image type, segment checksum and any appended SHA-256 digest."""
    if len(data) < 48 or data[0] != 0xE9 or not 1 <= data[1] <= 16 or data[23] not in (0, 1):
        raise Blocked("文件缺少有效的 ESP 固件头。请确认选择的是已解压的 BIN。")
    if int.from_bytes(data[12:14], "little") != 9:
        raise Blocked("芯片型号不匹配。仅支持 ESP32-S3 固件。")
    try:
        image = LoadFirmwareImage("esp32s3", data)
        if image.checksum != image.calculate_checksum():
            raise Blocked("镜像段校验失败，文件可能已损坏。")
        if image.append_digest and image.calc_digest != image.stored_digest:
            raise Blocked("镜像末尾的 SHA-256 校验失败。")
        last = image.segments[-1]
        end = ((last.file_offs + 8 + len(last.data)) // 16 + 1) * 16
        length = end + (32 if image.append_digest else 0)
        if length > len(data):
            raise Blocked("固件已截断。")
        is_app = (data[32:36] == b"\x32\x54\xcd\xab"
                  or any(image.is_flash_addr(s.addr) for s in image.segments))
        minimum, maximum = image.min_rev_full, image.max_rev_full
        if maximum == 0 or (maximum == 65535 and not minimum and image.min_rev):
            minimum, maximum = image.min_rev * 100, 65535
        return Header(length, is_app, (1 << (data[3] >> 4)) * 1048576, minimum, maximum)
    except Blocked:
        raise
    except Exception as exc:
        raise Blocked("ESP 镜像不完整或段格式错误。") from exc


@dataclass(frozen=True)
class Part:
    address: int
    name: str
    data: bytes = field(repr=False)
    source: Path | None = field(default=None, repr=False, compare=False)

    def __post_init__(self):
        if type(self.address) is not int or self.address < 0 or self.address % SECTOR:
            raise Blocked("起始地址必须按 0x1000 对齐。")
        if not isinstance(self.data, bytes) or not 0 < len(self.data) <= MAX_FLASH:
            raise Blocked("BIN 文件为空或超过 32 MiB。")
        if (not self.name or any(c in self.name for c in "/\\:")
                or any(ord(c) < 32 or "\u202a" <= c <= "\u202e" or "\u2066" <= c <= "\u2069"
                       for c in self.name)):
            raise Blocked("文件名无效。")
        if self.end > MAX_FLASH:
            raise Blocked("写入范围超出 32 MiB。")

    @cached_property
    def digest(self) -> str:
        return sha(self.data)

    @property
    def end(self) -> int:
        return self.address + (len(self.data) + SECTOR - 1) // SECTOR * SECTOR

    @cached_property
    def header(self) -> Header:
        return inspect_image(self.data)

    def app_header(self) -> Header:
        if not self.header.is_app:
            raise Blocked(f"{self.name} 是引导程序或合并镜像，请选择应用 BIN。")
        if self.data[self.header.length:].strip(b"\xff\x00"):
            raise Blocked(f"{self.name} 存在无法识别的附加数据，不能作为独立应用。")
        return self.header


@dataclass(frozen=True)
class Plan:
    kind: Kind
    parts: tuple[Part, ...]
    restore_mac: str = ""
    restore_capacity: int = 0

    def __post_init__(self):
        if self.kind not in TITLES or not 1 <= len(self.parts) <= MAX_PARTS:
            raise Blocked("请选择 1 至 32 个 BIN 文件。")
        ordered = tuple(sorted(self.parts, key=lambda p: p.address))
        object.__setattr__(self, "parts", ordered)
        first = ordered[0]
        if any(a.end > b.address for a, b in zip(ordered, ordered[1:])):
            raise Blocked("写入范围或擦除扇区重叠，请修改地址。")
        if self.kind != "custom" and len(ordered) != 1:
            raise Blocked("此模式只能选择一个文件。")
        if self.kind == "app":
            if first.address != OFFSET:
                raise Blocked("应用升级的地址固定为 0x10000。其他分区请使用自定义地址。")
            first.app_header()
        elif self.kind == "merged":
            if (first.address or first.header.is_app or len(first.data) <= OFFSET
                    or first.header.length > TABLE):
                raise Blocked("请选择从 0x0 开始、含引导程序、分区表和应用的合并镜像。")
            self.merged_headers  # Also validate embedded application checksums at selection time.
        elif self.kind == "restore":
            if (first.address or not re.fullmatch(r"(?:[0-9A-F]{2}:){5}[0-9A-F]{2}", self.restore_mac)
                    or self.restore_capacity not in (FLASH_SIZE, 2*FLASH_SIZE, 4*FLASH_SIZE, MAX_FLASH)
                    or len(first.data) not in (FLASH_SIZE, self.restore_capacity) or not first.data.strip(b"\xff")):
                raise Blocked("备份为空、设备身份缺失或长度异常。")
        else:
            for part in ordered:
                if part.address == 0:
                    if part.header.is_app or part.end > TABLE:
                        raise Blocked("0x0 只能放引导程序。整包 BIN 请用合并镜像模式。")
                    if part.data[part.header.length:].strip(b"\xff\x00"):
                        raise Blocked("引导程序含有无法识别的附加数据。")
                elif part.address < TABLE:
                    raise Blocked("0x0000 至 0x7FFF 保留给 ESP32-S3 引导程序。")
                elif part.address == TABLE:
                    if len(part.data) > SECTOR or part.data[TABLE_SIZE:].strip(b"\xff"):
                        raise Blocked("0x8000 只能放一个分区表。")
                    partitions(part.data, MAX_FLASH)
                elif part.data[:2] == b"\xaa\x50":
                    raise Blocked("疑似分区表，默认分区表地址为 0x8000。")

    @cached_property
    def merged_headers(self) -> tuple[Header, ...]:
        part = self.parts[0]
        flash_size = min(MAX_FLASH, part.header.flash_size)
        layout = partitions(part.data[TABLE:TABLE + TABLE_SIZE], flash_size)
        headers = []
        for p in layout:
            payload = part.data[p.start:p.start + p.size]
            if p.flags & 1 and payload.strip(b"\xff"):
                raise Blocked("合并镜像中存在要求加密的分区，不能写入普通 BIN。")
            if not p.is_app or not payload.strip(b"\xff"):
                continue
            header = inspect_image(payload)
            if not header.is_app:
                raise Blocked(f"合并镜像中 0x{p.start:X} 不是有效应用。")
            headers.append(header)
        if not headers:
            raise Blocked("合并镜像没有可识别的应用。")
        return (part.header, *headers)

    @cached_property
    def token(self) -> str:
        parts = [f"{p.address:x}:{p.digest}" for p in self.parts]
        return sha("|".join([self.kind, self.restore_mac, str(self.restore_capacity), *parts]).encode())

    @property
    def label(self):
        source = self.parts[0].name if len(self.parts) == 1 else f"{len(self.parts)} 个文件"
        return f"{TITLES[self.kind]} · {source}"

    @property
    def total(self):
        return sum(len(p.data) for p in self.parts)

    def check(self, table: bytes, capacity: int, mac: str, revision: int | None = None) -> None:
        if not FLASH_SIZE <= capacity <= MAX_FLASH or self.parts[-1].end > capacity:
            raise Blocked("写入范围超出设备容量，支持 4 至 32 MiB 的 Flash。")
        if self.kind == "restore":
            if self.restore_mac != mac or self.restore_capacity != capacity:
                raise Blocked("备份的设备身份或容量不同，只能恢复到原设备。")
            return
        if self.kind == "merged":
            for image in self.merged_headers:
                image.validate(capacity, revision)
            return
        replacement = next((p.data for p in self.parts if p.address == TABLE), None)
        boot = self.parts[0] if self.parts[0].address == 0 else None
        layout = partitions(replacement or table, min(capacity, boot.header.flash_size) if boot else capacity)
        for part in self.parts:
            if part.address == 0:
                part.header.validate(capacity, revision)
                continue
            if part.address == TABLE:
                continue
            target = next((p for p in layout if p.start <= part.address and part.end <= p.start + p.size), None)
            if not target:
                raise Blocked(f"0x{part.address:X} 的写入范围没有落在单个有效分区内。")
            if target.flags & 1:
                raise Blocked("选中的分区要求加密，不能写入普通 BIN。")
            if target.is_app:
                if target.start != part.address:
                    raise Blocked("应用镜像必须从应用分区首地址写入。")
                part.app_header().validate(capacity, revision)
            elif self.kind == "app" or (len(part.data) >= 24 and part.data[0] == 0xE9
                                       and 1 <= part.data[1] <= 16 and part.data[23] in (0, 1)):
                raise Blocked(f"0x{part.address:X} 对应的是数据分区，不能写入应用。")
