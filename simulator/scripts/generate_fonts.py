#!/usr/bin/env python3
"""Reproducible LVGL subsets. Normal builds use the committed generated C files."""
import argparse
import hashlib
import json
import shutil
import subprocess
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONT_URL = "https://raw.githubusercontent.com/notofonts/noto-cjk/Sans2.004/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf"
FONT_HASH = "2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b"
PUNCTUATION = "，。！？：；、（）【】《》“”‘’—…·→"
FILTER_LABELS = ROOT / "src/agent_filter_labels.h"
HEADER_FONT_SIZE = 12
SESSION_FONT_NAME = "agent_session_cjk_16.c"
SESSION_FONT = {"charset": "GB2312 Han", "size": 16, "bpp": 2, "glyphs": 6763}


def characters():
    result = set(chr(cp) for cp in range(32, 127)) | set(PUNCTUATION)
    paths = sorted((ROOT / "src").glob("*.[ch]")) + sorted((ROOT / "fixtures").glob("*.json"))
    paths.append(ROOT / "fonts/extra.txt")
    paths.append(ROOT.parent / "bridge/desk_bridge.py")
    for path in paths:
        if path != FILTER_LABELS and path.exists():
            result.update(c for c in path.read_text(encoding="utf-8") if ord(c) >= 128)
    return sorted(result, key=ord)


def header_characters():
    glyphs = {c for c in FILTER_LABELS.read_text(encoding="utf-8") if ord(c) >= 128}
    status = "会话已连接已断线模拟中待处理提交中请求已结束发送失败请回到电脑运行待确认出错小队上下文"
    return sorted(glyphs | set(status + " C0123456789/<>"), key=ord)


def generate_font(converter, font, size, chars):
    target = ROOT / "fonts" / f"agent_font_{size}.c"
    ranges = ",".join(f"0x{ord(c):X}" for c in chars)
    subprocess.run(converter + ["--font", str(font), "--size", str(size), "--bpp", "4", "--format", "lvgl",
                               "--no-compress", "--no-kerning", "--range", ranges, "--output", str(target)], check=True)
    text = target.read_text(encoding="utf-8").replace(str(font), "NotoSansCJKsc-Regular.otf")
    target.write_text(text.replace(str(target), target.name).rstrip() + "\n", encoding="utf-8")


def generate_session_font(converter, font):
    # GB2312 areas 16–87 contain both levels of Chinese ideographs.
    symbols = "".join(sorted(bytes((lead, trail)).decode("gb2312", errors="ignore")
                             for lead in range(0xB0, 0xF8) for trail in range(0xA1, 0xFF)))
    if len(symbols) != SESSION_FONT["glyphs"]:
        raise SystemExit("Unexpected GB2312 ideograph count")
    target = ROOT / "fonts" / SESSION_FONT_NAME
    # One argument containing characters is short enough for Windows command lines.
    subprocess.run(converter + ["--font", str(font), "--size", str(SESSION_FONT["size"]),
                               "--bpp", str(SESSION_FONT["bpp"]), "--format", "lvgl", "--no-compress",
                               "--no-kerning", "--symbols", symbols, "--output", str(target)], check=True)
    generated = target.read_text(encoding="utf-8")
    options = " * Opts: GB2312 Han, 16 px, 2 bpp, uncompressed (see scripts/generate_fonts.py)"
    lines = [options if line.startswith(" * Opts:") else line for line in generated.splitlines()]
    target.write_text("\n".join(lines).rstrip() + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="check source and fixture coverage without network or Node")
    mode.add_argument("--session-font-only", action="store_true", help="regenerate only the session-title font")
    parser.add_argument("--converter", help="path to lv_font_conv 1.5.3")
    args = parser.parse_args()
    chars = characters()
    header_glyphs = header_characters()
    header_font = {"size": HEADER_FONT_SIZE, "codepoints": list(map(ord, header_glyphs))}
    manifest_path = ROOT / "fonts/coverage.json"
    if args.check:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        missing = set(map(ord, chars)) - set(manifest["codepoints"])
        if missing:
            raise SystemExit("Missing glyphs; regenerate fonts: " + " ".join(f"U+{cp:04X}" for cp in sorted(missing)))
        if manifest.get("header_font") != header_font:
            raise SystemExit("Header font coverage changed; regenerate fonts")
        if manifest.get("session_font") != SESSION_FONT or not (ROOT / "fonts" / SESSION_FONT_NAME).is_file():
            raise SystemExit("Session font coverage changed; regenerate fonts")
        print(f"Font source coverage OK: {len(chars)} regular glyphs and {len(header_glyphs)} header glyphs")
        return
    cache = ROOT / ".cache"
    cache.mkdir(exist_ok=True)
    font = cache / "NotoSansCJKsc-Regular.otf"
    if not font.exists():
        urllib.request.urlretrieve(FONT_URL, font)
    if hashlib.sha256(font.read_bytes()).hexdigest() != FONT_HASH:
        raise SystemExit("Unexpected source font SHA256")
    converter = (["node", args.converter] if args.converter and args.converter.endswith(".js") else
                 [args.converter] if args.converter else
                 ["npm", "exec", "--yes", "--package=lv_font_conv@1.5.3", "--", "lv_font_conv"])
    if not shutil.which(converter[0]):
        raise SystemExit("Install Node.js/npm or pass --converter PATH")
    generate_session_font(converter, font)
    if args.session_font_only:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        manifest["session_font"] = SESSION_FONT
        manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"Generated {SESSION_FONT['glyphs']} ideographs for session titles")
        return
    for size in (16, 24):
        generate_font(converter, font, size, chars)
    generate_font(converter, font, HEADER_FONT_SIZE, header_glyphs)
    manifest_path.write_text(json.dumps({"source": FONT_URL, "sha256": FONT_HASH, "converter": "lv_font_conv@1.5.3",
                                         "sizes": [16, 24], "bpp": 4, "codepoints": list(map(ord, chars)),
                                         "header_font": header_font, "session_font": SESSION_FONT},
                                        ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (ROOT / "fonts/corpus.txt").write_text("".join(chars) + "\n", encoding="utf-8")
    print(f"Generated regular fonts with {len(chars)} glyphs and a header font with {len(header_glyphs)} glyphs")


if __name__ == "__main__":
    main()
