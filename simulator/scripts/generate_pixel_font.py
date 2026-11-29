#!/usr/bin/env python3
"""Generate square-pixel interface lettering and split-flap clock numerals."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Each slash separates one row of a five by seven character cell.
PATTERNS = {
    " ": "00000/00000/00000/00000/00000/00000/00000",
    "!": "00100/00100/00100/00100/00100/00000/00100",
    '"': "01010/01010/01010/00000/00000/00000/00000",
    "#": "01010/01010/11111/01010/11111/01010/01010",
    "$": "00100/01111/10100/01110/00101/11110/00100",
    "%": "11001/11010/00100/00100/01000/10110/00110",
    "&": "01100/10010/10100/01000/10101/10010/01101",
    "'": "00100/00100/01000/00000/00000/00000/00000",
    "(": "00010/00100/01000/01000/01000/00100/00010",
    ")": "01000/00100/00010/00010/00010/00100/01000",
    "*": "00000/00100/10101/01110/10101/00100/00000",
    "+": "00000/00100/00100/11111/00100/00100/00000",
    ",": "00000/00000/00000/00000/00110/00100/01000",
    "-": "00000/00000/00000/11111/00000/00000/00000",
    ".": "00000/00000/00000/00000/00000/00110/00110",
    "/": "00001/00010/00010/00100/01000/01000/10000",
    "0": "01110/10001/10011/10101/11001/10001/01110",
    "1": "00100/01100/00100/00100/00100/00100/01110",
    "2": "01110/10001/00001/00010/00100/01000/11111",
    "3": "11110/00001/00001/01110/00001/00001/11110",
    "4": "00010/00110/01010/10010/11111/00010/00010",
    "5": "11111/10000/10000/11110/00001/00001/11110",
    "6": "01110/10000/10000/11110/10001/10001/01110",
    "7": "11111/00001/00010/00100/01000/01000/01000",
    "8": "01110/10001/10001/01110/10001/10001/01110",
    "9": "01110/10001/10001/01111/00001/00001/01110",
    ":": "00000/00110/00110/00000/00110/00110/00000",
    ";": "00000/00110/00110/00000/00110/00100/01000",
    "<": "00010/00100/01000/10000/01000/00100/00010",
    "=": "00000/00000/11111/00000/11111/00000/00000",
    ">": "01000/00100/00010/00001/00010/00100/01000",
    "?": "01110/10001/00001/00010/00100/00000/00100",
    "@": "01110/10001/10111/10101/10111/10000/01111",
    "A": "01110/10001/10001/11111/10001/10001/10001",
    "B": "11110/10001/10001/11110/10001/10001/11110",
    "C": "01111/10000/10000/10000/10000/10000/01111",
    "D": "11110/10001/10001/10001/10001/10001/11110",
    "E": "11111/10000/10000/11110/10000/10000/11111",
    "F": "11111/10000/10000/11110/10000/10000/10000",
    "G": "01111/10000/10000/10111/10001/10001/01111",
    "H": "10001/10001/10001/11111/10001/10001/10001",
    "I": "01110/00100/00100/00100/00100/00100/01110",
    "J": "00111/00010/00010/00010/00010/10010/01100",
    "K": "10001/10010/10100/11000/10100/10010/10001",
    "L": "10000/10000/10000/10000/10000/10000/11111",
    "M": "10001/11011/10101/10101/10001/10001/10001",
    "N": "10001/11001/11001/10101/10011/10011/10001",
    "O": "01110/10001/10001/10001/10001/10001/01110",
    "P": "11110/10001/10001/11110/10000/10000/10000",
    "Q": "01110/10001/10001/10001/10101/10010/01101",
    "R": "11110/10001/10001/11110/10100/10010/10001",
    "S": "01111/10000/10000/01110/00001/00001/11110",
    "T": "11111/00100/00100/00100/00100/00100/00100",
    "U": "10001/10001/10001/10001/10001/10001/01110",
    "V": "10001/10001/10001/10001/10001/01010/00100",
    "W": "10001/10001/10001/10101/10101/11011/10001",
    "X": "10001/10001/01010/00100/01010/10001/10001",
    "Y": "10001/10001/01010/00100/00100/00100/00100",
    "Z": "11111/00001/00010/00100/01000/10000/11111",
    "[": "01110/01000/01000/01000/01000/01000/01110",
    "\\": "10000/01000/01000/00100/00010/00010/00001",
    "]": "01110/00010/00010/00010/00010/00010/01110",
    "^": "00100/01010/10001/00000/00000/00000/00000",
    "_": "00000/00000/00000/00000/00000/00000/11111",
    "`": "01000/00100/00010/00000/00000/00000/00000",
    "k": "10000/10000/10010/10100/11000/10100/10010",
    "m": "00000/00000/11010/10101/10101/10101/10101",
    "{": "00010/00100/00100/01000/00100/00100/00010",
    "|": "00100/00100/00100/00100/00100/00100/00100",
    "}": "01000/00100/00100/00010/00100/00100/01000",
    "~": "00000/00000/01001/10110/00000/00000/00000",
}

# The time cards use wider silhouettes and fewer flourishes at display size.
CLOCK_PATTERNS = {
    **PATTERNS,
    "-": "00000/00000/00000/01110/00000/00000/00000",
    "0": "01110/10001/10001/10001/10001/10001/01110",
    "1": "00010/00110/01010/00010/00010/00010/00010",
    "5": "11111/10000/10000/11110/00001/10001/01110",
}


def generate(scale, first=32, end=127, patterns=PATTERNS):
    bitmap = []
    descriptors = ["    { .bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0 },"]
    for codepoint in range(first, end):
        character = chr(codepoint)
        rows = (patterns.get(character) or patterns[character.upper()]).split("/")
        assert len(rows) == 7 and all(len(row) == 5 for row in rows)
        start = len(bitmap)
        width, height = (0, 0) if character == " " else (5 * scale, 7 * scale)
        bits = [int(rows[y // scale][x // scale]) for y in range(height) for x in range(width)]
        for offset in range(0, len(bits), 8):
            byte = 0
            for bit, value in enumerate(bits[offset:offset + 8]):
                byte |= value << (7 - bit)
            bitmap.append(byte)
        descriptors.append(f"    {{ .bitmap_index = {start}, .adv_w = {6 * scale * 16}, .box_w = {width}, .box_h = {height}, .ofs_x = 0, .ofs_y = 0 }},")
    name = f"agent_pixel_{7 * scale}"
    data = "\n".join("    " + ", ".join(f"0x{byte:02x}" for byte in bitmap[i:i + 16]) + "," for i in range(0, len(bitmap), 16))
    return f"""
static const uint8_t {name}_bitmap[] = {{
{data}
}};
static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[] = {{
{chr(10).join(descriptors)}
}};
static const lv_font_fmt_txt_cmap_t {name}_cmaps[] = {{
    {{ .range_start = {first}, .range_length = {end - first}, .glyph_id_start = 1,
       .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0,
       .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY }}
}};
static lv_font_fmt_txt_dsc_t {name}_descriptor = {{
    .glyph_bitmap = {name}_bitmap, .glyph_dsc = {name}_glyphs,
    .cmaps = {name}_cmaps, .kern_dsc = NULL, .kern_scale = 0,
    .cmap_num = 1, .bpp = 1, .kern_classes = 0, .bitmap_format = 0
}};
const lv_font_t {name} = {{
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = {7 * scale}, .base_line = 0,
    .subpx = LV_FONT_SUBPX_NONE, .underline_position = 0, .underline_thickness = {scale},
    .dsc = &{name}_descriptor, .fallback = NULL, .user_data = NULL
}};
"""


if __name__ == "__main__":
    content = '/* Project pixel lettering. Generated by scripts/generate_pixel_font.py. */\n#include "lvgl.h"\n'
    clock_font = generate(14, ord("-"), ord(":") + 1, patterns=CLOCK_PATTERNS)
    # The flip renderer projects the same pixels as the stationary 98px font.
    clock_rows = "const uint8_t agent_clock_digit_rows[10][7] = {\n"
    for digit in "0123456789":
        rows = ", ".join(f"0x{int(row[::-1], 2):02x}" for row in CLOCK_PATTERNS[digit].split("/"))
        clock_rows += f"    {{ {rows} }},\n"
    clock_rows += "};\n"
    (ROOT / "fonts/agent_pixel.c").write_text(
        content + generate(1) + generate(2) + clock_font + "\n" + clock_rows,
        encoding="utf-8",
    )
    print("Generated 7px / 14px pixel lettering and 98px clock digits (1bpp).")
