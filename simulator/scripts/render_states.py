#!/usr/bin/env python3
"""Render all states through LVGL. PNG output uses only the Python standard library."""
import argparse
import struct
import subprocess
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STATES = ("thinking", "working", "waiting", "done", "error", "idle", "offline")


def png(path, width, height, rgb):
    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))
    scanlines = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(scanlines, 9)) + chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/agent-buddy-sim")
    parser.add_argument("--output", type=Path, default=ROOT / "screenshots")
    parser.add_argument("--session", type=int, choices=(1, 2, 3), default=1)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    frames = []
    for state in (*STATES, "details"):
        path = output / f"{state}.ppm"
        command = [str(args.binary.resolve()), "--headless", "--session", str(args.session), "--animation-frame", "2", "--state", state if state != "details" else "working", "--snapshot", str(path)]
        if state == "details":
            command.append("--details")
        subprocess.run(command, check=True)
        with path.open("rb") as file:
            if file.readline() != b"P6\n" or file.readline() != b"480 272\n" or file.readline() != b"255\n":
                raise SystemExit(f"Unexpected PPM header: {path}")
            rgb = file.read()
        if len(rgb) != 480 * 272 * 3 or len(set(rgb)) < 8:
            raise SystemExit(f"Empty or truncated render: {path}")
        png(output / f"{state}.png", 480, 272, rgb)
        frames.append(rgb)
    grid = bytearray(960 * 1088 * 3)
    for i, frame in enumerate(frames):
        for y in range(272):
            start = (((i // 2) * 272 + y) * 960 + (i % 2) * 480) * 3
            grid[start:start + 480 * 3] = frame[y * 480 * 3:(y + 1) * 480 * 3]
    png(output / "states.png", 960, 1088, grid)
    print(f"Rendered seven states and full details: {output / 'states.png'}")


if __name__ == "__main__":
    main()
