"""Draw the proposed split-hardware wiring as an editable SVG and a matching PNG.

GPIO numbers are a project assignment, not physical header positions. The drawing
targets Waveshare SKU 29318 and a MAX98357A breakout with an accessible SD pin.
Run with bridge/.venv/Scripts/python.exe tools/draw_split_wiring.py.
"""
from html import escape
from pathlib import Path
import json
import math

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs/hardware"
OUT.mkdir(parents=True, exist_ok=True)
W, H = 2400, 1800

COLORS = {
    "bg": "#F5F7F9", "paper": "#FFFFFF", "ink": "#1D2C3B", "muted": "#607285",
    "edge": "#CAD5DF", "spi": "#2466C1", "touch": "#8252B9", "radar": "#208161",
    "audio": "#168898", "power": "#D44B45", "v33": "#B4750E", "gnd": "#556372",
    "speaker": "#AD477D", "chip": "#EAF0F5", "amber": "#FFF0CB",
}
FONT_PATH = Path("C:/Windows/Fonts/msyh.ttc")
BOLD_PATH = Path("C:/Windows/Fonts/msyhbd.ttc")
MONO_PATH = Path("C:/Windows/Fonts/consola.ttf")
FONTS = {}


def font(size, bold=False, mono=False):
    key = (size, bold, mono)
    if key not in FONTS:
        path = MONO_PATH if mono else BOLD_PATH if bold else FONT_PATH
        FONTS[key] = ImageFont.truetype(str(path), size)
    return FONTS[key]


class Drawing:
    def __init__(self):
        self.image = Image.new("RGB", (W, H), COLORS["bg"])
        self.draw = ImageDraw.Draw(self.image)
        self.elements = []

    def rect(self, x, y, width, height, fill, stroke=None, radius=0, thickness=2):
        self.draw.rounded_rectangle((x, y, x + width, y + height), radius=radius,
                                    fill=fill, outline=stroke, width=thickness)
        self.elements.append(f'<rect x="{x}" y="{y}" width="{width}" height="{height}" rx="{radius}" fill="{fill}" stroke="{stroke or "none"}" stroke-width="{thickness}"/>')

    def text(self, x, y, text, size=28, fill=None, bold=False, mono=False, anchor="left"):
        fill = fill or COLORS["ink"]
        selected = font(size, bold, mono)
        box = self.draw.textbbox((0, 0), text, font=selected)
        width = self.draw.textlength(text, font=selected)
        left = x - width if anchor == "right" else x - width / 2 if anchor == "center" else x
        assert left >= 0 and left + width <= W, (text, left, width)
        self.draw.text((left, y - box[1]), text, font=selected, fill=fill)
        family = "Consolas, monospace" if mono else "Microsoft YaHei, Noto Sans CJK SC, sans-serif"
        alignment = "end" if anchor == "right" else "middle" if anchor == "center" else "start"
        self.elements.append(f'<text x="{x}" y="{y}" dominant-baseline="text-before-edge" text-anchor="{alignment}" font-family="{family}" font-size="{size}" font-weight="{700 if bold else 400}" fill="{fill}">{escape(text)}</text>')

    def line(self, points, color, width=4, arrow=None, dashed=False):
        if dashed:
            for a, b in zip(points, points[1:]):
                length = math.dist(a, b)
                for offset in range(0, int(length), 18):
                    end = min(offset + 10, length)
                    p = tuple(a[i] + (b[i] - a[i]) * offset / length for i in range(2))
                    q = tuple(a[i] + (b[i] - a[i]) * end / length for i in range(2))
                    self.draw.line((p, q), fill=color, width=width)
        else:
            self.draw.line(points, fill=color, width=width, joint="curve")
        coords = " ".join(f"{x},{y}" for x, y in points)
        self.elements.append(f'<polyline points="{coords}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linejoin="round" stroke-linecap="round" {"stroke-dasharray=\"10 8\"" if dashed else ""}/>')
        if arrow in ("end", "both"):
            self.arrow(points[-2], points[-1], color)
        if arrow in ("start", "both"):
            self.arrow(points[1], points[0], color)

    def arrow(self, start, end, color):
        angle = math.atan2(end[1] - start[1], end[0] - start[0])
        wings = [(end[0] - 13 * math.cos(angle + offset), end[1] - 13 * math.sin(angle + offset)) for offset in (-0.45, 0.45)]
        points = [end, *wings]
        self.draw.polygon(points, fill=color)
        self.elements.append('<polygon points="' + " ".join(f"{x:.1f},{y:.1f}" for x, y in points) + f'" fill="{color}"/>')

    def dot(self, x, y, color, radius=6):
        self.draw.ellipse((x - radius, y - radius, x + radius, y + radius), fill=color)
        self.elements.append(f'<circle cx="{x}" cy="{y}" r="{radius}" fill="{color}"/>')

    def panel(self, x, y, width, height, title, subtitle):
        self.rect(x + 5, y + 6, width, height, "#E6EBF0", radius=14)
        self.rect(x, y, width, height, COLORS["paper"], COLORS["edge"], radius=14)
        self.text(x + 28, y + 24, title, 34, bold=True)
        self.text(x + 28, y + 75, subtitle, 24, COLORS["muted"])

    def port(self, x, y, label, color, side):
        self.dot(x, y, color)
        self.text(x + 20 if side == "left" else x - 20, y - 15,
                  label, 28, color, mono=True, anchor="left" if side == "left" else "right")


d = Drawing()
d.text(65, 48, "Agent Buddy · 分体硬件接线图", 49, bold=True)
d.text(67, 116, "ESP32-S3 N16R8  +  微雪 3.5″ ST7796S / FT6336U  +  LD2450  +  MAX98357A", 29, COLORS["muted"])
d.rect(1835, 48, 495, 48, COLORS["amber"], radius=8)
d.text(2082, 59, "建议引脚分配 · 尚未实机验证", 25, "#855400", anchor="center")
d.text(68, 165, "按模块丝印和 GPIO 编号接线；图中端口位置不是实物排针顺序。", 26)

for x, key, label in [(70, "spi", "屏幕 SPI"), (380, "touch", "触摸 I²C"), (690, "radar", "雷达 UART"),
                      (1000, "audio", "音频 / 使能"), (1340, "power", "+5V"), (1560, "v33", "+3.3V"), (1810, "gnd", "GND 共地")]:
    d.line([(x, 229), (x + 48, 229)], COLORS[key], 5)
    d.text(x + 62, 213, label, 26)

# Functional module outlines deliberately do not imitate physical header order.
LCD = (65, 290, 545, 865)
MCU = (1050, 290, 400, 865)
RADAR = (1840, 290, 490, 315)
AMP = (1840, 650, 490, 385)
d.panel(*LCD, "3.5″ 电容触摸屏模块", "Waveshare 29318 · 15P 配套线")
d.panel(*MCU, "ESP32-S3", "DevKitC-1 · N16R8")
d.panel(*RADAR, "HLK-LD2450 雷达", "5V 供电 · 串口电平 3.3V")
d.panel(*AMP, "MAX98357A 功放", "5V 供电 · I²S 数字输入")

d.rect(95, 412, 310, 60, "#1B2D3E", radius=5)
d.text(250, 424, "480 × 320 横屏", 27, "#BCE9DA", anchor="center")
d.text(430, 428, "SPI", 25, COLORS["spi"], bold=True)

screen_signals = [
    ("SCLK", 12, 515), ("MOSI", 11, 557), ("LCD_CS", 10, 599),
    ("LCD_D/C", 9, 641), ("LCD_RST", 14, 683), ("LCD_BL", 21, 725),
]
touch_signals = [("TP_SDA", 8, 827), ("TP_SCL", 7, 869), ("TP_INT", 16, 911), ("TP_RST", 15, 953)]

for name, gpio, y in screen_signals:
    color = COLORS["spi"]
    d.port(610, y, name, color, "right")
    d.port(1050, y, f"GPIO{gpio}", color, "left")
    d.line([(1050, y), (610, y)], color, arrow="end")

d.line([(95, 779), (576, 779)], COLORS["edge"], 2)
d.text(95, 789, "FT6336U 触摸", 23, COLORS["touch"], bold=True)
for name, gpio, y in touch_signals:
    color = COLORS["touch"]
    d.port(610, y, name, color, "right")
    d.port(1050, y, f"GPIO{gpio}", color, "left")
    if name == "TP_INT":
        d.line([(610, y), (1050, y)], color, arrow="end")
    else:
        d.line([(1050, y), (610, y)], color, arrow="both" if name in ("TP_SDA", "TP_SCL") else "end")

d.text(95, 1010, "MISO、3V3：不接", 25, COLORS["muted"])
d.text(95, 1050, "SD_CS 接屏幕 VCC（本图不使用 TF 卡）", 23, COLORS["muted"])
d.text(95, 1096, "VCC → 外置 3.3V", 24, COLORS["v33"], bold=True)
d.text(380, 1096, "GND → 公共地", 24, COLORS["gnd"], bold=True)

# An unused chip graphic occupies only the gap between the two port columns.
d.rect(1207, 627, 86, 126, COLORS["chip"], COLORS["edge"], radius=3)
for y in range(642, 750, 18):
    d.line([(1195, y), (1205, y)], COLORS["edge"], 3)
    d.line([(1295, y), (1305, y)], COLORS["edge"], 3)
d.text(1250, 661, "S3", 29, COLORS["muted"], bold=True, anchor="center")
d.text(1250, 702, "Wi-Fi", 18, COLORS["muted"], anchor="center")
d.text(1250, 1017, "16MB Flash / 8MB PSRAM", 22, COLORS["muted"], anchor="center")
d.text(1250, 1056, "5V → 外置 +5V", 26, COLORS["power"], anchor="center", bold=True)
d.text(1250, 1097, "GND → 公共地", 26, COLORS["gnd"], anchor="center")

for name, gpio, y, direction in [("TX", 18, 460, "rx"), ("RX", 17, 507, "tx")]:
    color = COLORS["radar"]
    d.port(1450, y, f"GPIO{gpio}", color, "right")
    d.port(1840, y, name, color, "left")
    d.line([(1840, y), (1450, y)] if direction == "rx" else [(1450, y), (1840, y)], color, arrow="end")
d.text(1645, 409, "UART1 · 256000 / 8N1", 23, COLORS["radar"], anchor="center")
d.text(1870, 556, "VCC → +5V", 25, COLORS["power"], bold=True)
d.text(2070, 556, "GND → 公共地", 25, COLORS["gnd"], bold=True)

audio_signals = [("BCLK", 4, 805), ("LRC / LRCLK", 5, 850), ("DIN", 6, 895), ("SD / EN", 2, 940)]
for name, gpio, y in audio_signals:
    color = COLORS["audio"]
    d.port(1450, y, f"GPIO{gpio}", color, "right")
    d.port(1840, y, name, color, "left")
    d.line([(1450, y), (1840, y)], color, arrow="end")
d.text(1645, 746, "GPIO2 高电平：使能 / 左声道", 22, COLORS["audio"], anchor="center")
d.text(1870, 985, "VIN → +5V", 25, COLORS["power"], bold=True)
d.text(2070, 985, "GND → 公共地", 25, COLORS["gnd"], bold=True)

d.rect(1840, 1100, 490, 108, COLORS["paper"], COLORS["edge"], radius=12)
d.text(2085, 1119, "8Ω / 2W 喇叭", 30, bold=True, anchor="center")
d.text(2085, 1164, "两端分别接 OUT+、OUT−，均不接地", 23, COLORS["speaker"], anchor="center")
for x, label in [(1980, "OUT+"), (2190, "OUT−")]:
    d.dot(x, 1035, COLORS["speaker"])
    d.text(x, 1049, label, 22, COLORS["speaker"], mono=True, anchor="center")
    d.line([(x, 1035), (x, 1100)], COLORS["speaker"], 4, arrow="end")
d.text(68, 1193, "未画出的模块脚：GAIN 不接；ESP32 的 3V3 保留，不与屏幕稳压输出并接。", 25, COLORS["muted"])

# Power is a separate, fully labeled network to keep signal paths readable.
d.rect(65, 1254, 2265, 265, COLORS["paper"], COLORS["edge"], radius=14)
d.text(95, 1274, "供电连接", 31, bold=True)
d.text(430, 1280, "一个外置 5V / 2A 电源；各模块的 GND 全部相连。", 27)

d.rect(95, 1343, 245, 100, "#FFF0ED", radius=8)
d.text(217, 1361, "5V / 2A", 30, COLORS["power"], bold=True, anchor="center")
d.text(217, 1408, "稳压直流电源", 23, COLORS["power"], anchor="center")
d.line([(340, 1375), (1650, 1375)], COLORS["power"], 5, arrow="end")
d.text(1350, 1336, "+5V → ESP32 的 5V、雷达 VCC、功放 VIN", 27, COLORS["power"], anchor="center")
d.dot(545, 1375, COLORS["power"])
d.line([(545, 1375), (545, 1454), (680, 1454)], COLORS["power"], 4, arrow="end")
d.rect(680, 1415, 385, 79, "#FFF5E0", COLORS["v33"], radius=7)
d.text(872, 1429, "5V → 3.3V 稳压模块", 27, COLORS["v33"], bold=True, anchor="center")
d.text(872, 1465, "固定 3.3V 输出，额定 ≥1A", 21, COLORS["v33"], anchor="center")
d.line([(1065, 1454), (1645, 1454)], COLORS["v33"], 5, arrow="end")
d.text(1360, 1414, "+3.3V → 仅屏幕 VCC", 27, COLORS["v33"], anchor="center")
d.rect(1755, 1414, 535, 80, "#EEF2F5", radius=8)
d.text(2022, 1428, "GND 共地", 28, COLORS["gnd"], bold=True, anchor="center")
d.text(2022, 1467, "电源 / 稳压 / ESP32 / 屏幕 / 雷达 / 功放", 21, COLORS["gnd"], anchor="center")

d.text(67, 1555, "连接前注意", 30, bold=True)
d.text(67, 1603, "① 屏幕按 3.3V 电源 / 逻辑接线，屏幕 3V3 脚悬空；雷达和功放接 5V。", 27)
d.text(67, 1648, "② 外置 5V 排针供电与普通 USB 供电二选一；烧录时先断开外置 5V，避免电源并接。", 27)
d.text(67, 1693, "③ 所有 GPIO 均为 3.3V 信号；功放 SD 高电平选择左声道，固件需按此引脚表配置。", 27)
d.text(67, 1745, "方案范围：微雪 29318 独立屏模块；不是微雪 ESP32-S3-Touch-LCD-3.5 一体板。", 23, COLORS["muted"])

pinmap = {
    "board": "ESP32-S3-DevKitC-1 N16R8",
    "screen": "Waveshare 29318 ST7796S/FT6336U, 15P interface",
    "screen_gpio": {name: gpio for name, gpio, _ in screen_signals + touch_signals},
    "radar_gpio": {"RADAR_TX_to_MCU_RX": 18, "RADAR_RX_from_MCU_TX": 17},
    "amplifier_gpio": {name: gpio for name, gpio, _ in audio_signals},
    "power": {"5V": ["ESP32 5V", "LD2450 VCC", "MAX98357A VIN", "3.3V regulator IN"],
              "external_3V3": ["LCD VCC", "LCD SD_CS (unused TF deselect)"],
              "GND": ["all module GNDs"], "LCD_3V3": "NC", "LCD_MISO": "NC", "MAX_GAIN": "NC"},
    "status": "proposed assignment, not yet hardware tested; firmware changes required",
    "sources": [
        "https://www.waveshare.com/wiki/3.5inch_Capacitive_Touch_LCD",
        "https://files.waveshare.com/wiki/3.5inch%20Capacitive%20Touch%20LCD/3.5inch_Capacitive_Touch_LCD_Schematic.pdf",
        "https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/",
        "https://www.hlktech.com/Goods-352.html",
        "https://learn.adafruit.com/adafruit-max98357-i2s-class-d-mono-amp/pinouts",
    ],
}
gpio_values = list(pinmap["screen_gpio"].values()) + list(pinmap["radar_gpio"].values()) + list(pinmap["amplifier_gpio"].values())
assert len(gpio_values) == len(set(gpio_values)) == 16
assert not set(gpio_values) & {0, 3, 19, 20, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 43, 44, 45, 46, 48}
(OUT / "split-wiring-pinmap.json").write_text(json.dumps(pinmap, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
svg = '\n'.join([
    f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" role="img">',
    '<title>Agent Buddy 分体硬件建议接线图</title>',
    '<desc>ESP32-S3 N16R8 接微雪29318屏幕、LD2450雷达、MAX98357A功放和8欧喇叭。GPIO为建议配置，非实物排针位置，供电和数据电平分别标注。</desc>',
    '<metadata>' + escape(json.dumps(pinmap, ensure_ascii=False)) + '</metadata>',
    f'<rect width="{W}" height="{H}" fill="{COLORS["bg"]}"/>',
    *d.elements,
    '</svg>',
])
(OUT / "split-wiring.svg").write_text(svg + "\n", encoding="utf-8")
d.image.save(OUT / "split-wiring.png", optimize=True)
print(f"Created {OUT / 'split-wiring.png'} ({W}x{H})")
print(f"Created {OUT / 'split-wiring.svg'}")
print("Checked: 16 unique GPIO assignments; reserved/USB/flash pins avoided.")
