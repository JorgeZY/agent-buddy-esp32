#!/usr/bin/env python3
"""Render native 480x272 Codex/Claude state GIFs through the LVGL simulator.

Run with bridge/.venv/Scripts/python.exe from the project root. Each state lasts
24 deterministic 180 ms frames, including the idle blink at frame 15. Frames
remain at their original resolution; a shared palette and no dithering keep
the pixel artwork sharp and prevent palette flicker between frames.
"""

import argparse
from collections import Counter
from pathlib import Path
import subprocess
import tempfile

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
STATES = ("thinking", "working", "waiting", "done", "error", "idle", "offline")
PROVIDERS = (("codex", 1), ("claude", 2))
SIZE = (480, 272)
FRAME_MS = 180
FRAMES_PER_STATE = 24


def shared_palette(frames):
    """Keep every source color when possible, otherwise quantize all frames."""
    colors = Counter()
    for frame in frames:
        colors.update({rgb: count for count, rgb in frame.getcolors(SIZE[0] * SIZE[1])})
    if len(colors) <= 256:
        entries = list(colors)
        entries.extend([entries[-1]] * (256 - len(entries)))
        palette = Image.new("P", (1, 1))
        palette.putpalette([channel for rgb in entries for channel in rgb])
        return palette

    # Build the palette from all source pixels, without resizing the UI.
    atlas = Image.new("RGB", (SIZE[0], SIZE[1] * len(frames)))
    for index, frame in enumerate(frames):
        atlas.paste(frame, (0, index * SIZE[1]))
    palette = atlas.quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                             dither=Image.Dither.NONE)
    atlas.close()
    return palette


def render_provider(binary, directory, session):
    frames = []
    snapshot = directory / "frame.ppm"
    for state in STATES:
        for frame in range(FRAMES_PER_STATE):
            command = [
                str(binary), "--headless", "--fixture",
                str(ROOT / "fixtures/multi-agent-demo.json"),
                "--session", str(session), "--state", state,
                "--animation-frame", str(frame), "--snapshot", str(snapshot),
            ]
            result = subprocess.run(command, capture_output=True, text=True,
                                    encoding="utf-8", errors="replace", timeout=30)
            if result.returncode:
                raise RuntimeError(
                    f"Render failed for session {session}, {state}, frame {frame}:\n"
                    f"{result.stdout}{result.stderr}"
                )
            with Image.open(snapshot) as image:
                if image.size != SIZE or image.format != "PPM":
                    raise RuntimeError(f"Expected 480x272 PPM, got {image.size} {image.format}")
                frames.append(image.convert("RGB"))
        print(f"Rendered session {session}: {state}", flush=True)
    return frames


def save_gif(frames, destination):
    palette = shared_palette(frames)
    indexed = [frame.quantize(palette=palette, dither=Image.Dither.NONE)
               for frame in frames]
    # Disposal 1 lets GIF retain the unchanged dashboard and encode small
    # animation rectangles. Identical offline frames become one longer hold.
    indexed[0].save(destination, save_all=True, append_images=indexed[1:],
                    duration=FRAME_MS, loop=0, disposal=1, optimize=True,
                    comment=b"Native LVGL UI; thinking working waiting done error idle offline; 180ms/frame")
    palette.close()
    for frame in indexed:
        frame.close()

    with Image.open(destination) as gif:
        if gif.size != SIZE:
            raise RuntimeError(f"Unexpected GIF size: {gif.size}")
        total_ms = 0
        for index in range(gif.n_frames):
            gif.seek(index)
            total_ms += gif.info.get("duration", 0)
        expected_ms = len(frames) * FRAME_MS
        if total_ms != expected_ms:
            raise RuntimeError(f"GIF duration is {total_ms} ms, expected {expected_ms} ms")
    print(f"Saved {destination} ({destination.stat().st_size / 1024:.0f} KiB, "
          f"{total_ms / 1000:.2f}s)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/agent-buddy-sim.exe")
    parser.add_argument("--out", type=Path, default=ROOT / "docs/animations")
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file():
        parser.error(f"Simulator binary not found: {binary}")
    output = args.out.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="agent-buddy-animations-") as temporary:
        for provider, session in PROVIDERS:
            frames = render_provider(binary, Path(temporary), session)
            try:
                save_gif(frames, output / f"{provider}-states.gif")
            finally:
                for frame in frames:
                    frame.close()


if __name__ == "__main__":
    main()
