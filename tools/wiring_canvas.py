"""Small shared SVG/PNG drawing primitives for project wiring references."""
from html import escape
from pathlib import Path
import json
import math

from PIL import Image, ImageDraw, ImageFont

PALETTE = {
    "bg": "#F5F7F9", "paper": "#FFFFFF", "ink": "#1D2C3B", "muted": "#607285",
    "edge": "#CAD5DF", "usb": "#CC5544", "battery": "#AD7415", "ground": "#536274",
    "uart": "#208161", "speaker": "#A84A83", "board": "#2863B2", "soft": "#EAF0F5",
}
_FONTS = {}


def font(size, bold=False, mono=False):
    key = (size, bold, mono)
    if key not in _FONTS:
        filename = "consola.ttf" if mono else "msyhbd.ttc" if bold else "msyh.ttc"
        _FONTS[key] = ImageFont.truetype(str(Path("C:/Windows/Fonts") / filename), size)
    return _FONTS[key]


class Figure:
    def __init__(self, width, height):
        self.width, self.height = width, height
        self.image = Image.new("RGB", (width, height), PALETTE["bg"])
        self.draw = ImageDraw.Draw(self.image)
        self.svg = []

    def rect(self, x, y, w, h, fill=None, stroke=None, radius=0, thickness=2):
        fill = fill or PALETTE["paper"]
        self.draw.rounded_rectangle((x, y, x + w, y + h), radius=radius, fill=fill, outline=stroke, width=thickness)
        self.svg.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{radius}" fill="{fill}" stroke="{stroke or "none"}" stroke-width="{thickness}"/>')

    def text(self, x, y, value, size=28, color=None, bold=False, mono=False, anchor="left"):
        color = color or PALETTE["ink"]
        selected = font(size, bold, mono)
        bbox = self.draw.textbbox((0, 0), value, font=selected)
        width = self.draw.textlength(value, font=selected)
        left = x - width if anchor == "right" else x - width / 2 if anchor == "center" else x
        assert 0 <= left and left + width <= self.width, (value, left, width)
        assert y >= 0 and y + bbox[3] - bbox[1] <= self.height, value
        self.draw.text((left, y - bbox[1]), value, font=selected, fill=color)
        family = "Consolas, monospace" if mono else "Microsoft YaHei, Noto Sans CJK SC, sans-serif"
        align = "end" if anchor == "right" else "middle" if anchor == "center" else "start"
        self.svg.append(f'<text x="{x}" y="{y}" dominant-baseline="text-before-edge" text-anchor="{align}" font-family="{family}" font-size="{size}" font-weight="{700 if bold else 400}" fill="{color}">{escape(value)}</text>')

    def line(self, points, color=None, width=4, arrow=False):
        color = color or PALETTE["edge"]
        self.draw.line(points, fill=color, width=width, joint="curve")
        coords = " ".join(f"{x},{y}" for x, y in points)
        self.svg.append(f'<polyline points="{coords}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linecap="round" stroke-linejoin="round"/>')
        if arrow:
            a, b = points[-2:]
            angle = math.atan2(b[1] - a[1], b[0] - a[0])
            wings = [(b[0] - 14 * math.cos(angle + offset), b[1] - 14 * math.sin(angle + offset)) for offset in (-0.45, 0.45)]
            polygon = [b, *wings]
            self.draw.polygon(polygon, fill=color)
            self.svg.append('<polygon points="' + " ".join(f"{x:.1f},{y:.1f}" for x, y in polygon) + f'" fill="{color}"/>')

    def dot(self, x, y, color, radius=6):
        self.draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=color)
        self.svg.append(f'<circle cx="{x}" cy="{y}" r="{radius}" fill="{color}"/>')

    def panel(self, x, y, w, h, title, subtitle="", title_size=34):
        self.rect(x + 5, y + 6, w, h, "#E6EBF0", radius=14)
        self.rect(x, y, w, h, stroke=PALETTE["edge"], radius=14)
        self.text(x + 28, y + 24, title, title_size, bold=True)
        if subtitle:
            self.text(x + 28, y + 79, subtitle, 25, PALETTE["muted"])

    def port(self, x, y, label, color, inside="right", size=28):
        self.dot(x, y, color)
        self.text(x + 20 if inside == "right" else x - 20, y - 15, label,
                  size, color, mono=label.isascii(), anchor="left" if inside == "right" else "right")

    def save(self, stem, title, metadata):
        stem = Path(stem)
        stem.parent.mkdir(parents=True, exist_ok=True)
        payload = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.width}" height="{self.height}" viewBox="0 0 {self.width} {self.height}" role="img">',
                   '<title>' + escape(title) + '</title>',
                   '<desc>功能接线图，非实物排针位置。按接口编号、丝印、极性及实物版本核对后连接。未经实机验证。</desc>',
                   '<metadata>' + escape(json.dumps(metadata, ensure_ascii=False)) + '</metadata>',
                   f'<rect width="{self.width}" height="{self.height}" fill="{PALETTE["bg"]}"/>', *self.svg, '</svg>']
        stem.with_suffix(".svg").write_text("\n".join(payload) + "\n", encoding="utf-8")
        self.image.save(stem.with_suffix(".png"), optimize=True)
        print(f"Created {stem.with_suffix('.png')} ({self.width}x{self.height})")
