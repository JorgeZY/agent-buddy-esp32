# SPDX-License-Identifier: MIT
"""Synthetic ESP32-S3 image containers for offline tests. Never flash these."""
from functools import cache, reduce
import hashlib
from operator import xor
import struct

from flasher.images import FLASH_SIZE, OFFSET, SECTOR, TABLE, TABLE_SIZE


def _image(length: int, app: bool) -> bytes:
    # A single data segment and no executable code. Keep the segment checksum
    # and appended digest valid to exercise the production parser.
    header = bytearray(24)
    header[0:4] = bytes([0xE9, 1, 2, 0x20])  # ESP, one segment, DIO, 4 MiB
    header[12] = 9  # ESP32-S3
    header[17:19] = b"\xff\xff"
    header[23] = 1
    payload = (b"\x32\x54\xcd\xab" if app else b"").ljust(length - 80, b"\0")
    segment = struct.pack("<II", 0x3C000020 if app else 0x3FC88000, len(payload))
    body = bytes(header) + segment + payload + bytes(15) + bytes([reduce(xor, payload, 0xEF)])
    return body + hashlib.sha256(body).digest()


@cache
def sample_images() -> tuple[bytes, bytes]:
    """Return a test application and a 4 MiB flash snapshot, created in memory."""
    rows = (
        (1, 2, 0x9000, 0x5000, b"nvs"),
        (1, 0, 0xE000, 0x2000, b"otadata"),
        (0, 16, OFFSET, 0x300000, b"app0"),
        (1, 130, 0x310000, 0xF0000, b"data"),
    )
    table = b"".join(struct.pack("<HBBII16sI", 0x50AA, *row, 0) for row in rows)
    table += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(table, usedforsecurity=False).digest()
    app = _image(0x110000, app=True)  # larger than a 1 MiB app partition
    full = bytearray(b"\xff" * FLASH_SIZE)
    full[:SECTOR] = _image(SECTOR, app=False)
    full[TABLE:TABLE + TABLE_SIZE] = table.ljust(TABLE_SIZE, b"\xff")
    full[0xE000:OFFSET] = bytes(OFFSET - 0xE000)
    full[OFFSET:OFFSET + len(app)] = app
    return app, bytes(full)
