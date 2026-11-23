"""Document the original Waveshare ESP32-S3-Touch-LCD-2.8 wiring proposal.

The manual DPDT selector keeps the radar load off BAT during USB charging, and
prevents the boost output from being paralleled with USB VBUS. This is a proposed
accessory harness, not a claim of physical validation or a board modification.
"""
from pathlib import Path
import json
from wiring_canvas import Figure, PALETTE as C

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs/hardware"
OUT.mkdir(exist_ok=True)

metadata = {
    "board": "Waveshare ESP32-S3-Touch-LCD-2.8, SKU 27690, no B/C suffix",
    "basis": "current official external-interface table and published schematic, not physically tested",
    "interfaces": {
        "J1_system_battery": {"1": "protected 1S battery P+", "2": "P-/GND"},
        "J6_UART": {"1": "RXD/GPIO44 <- radar TX via 1k", "2": "TXD/GPIO43 -> radar RX via 1k", "3": "3V3, NC", "4": "GND"},
        "J8": {"2": "USB VBus -> S1.1", "1_or_5": "GND"},
        "J9_speaker": {"1": "VOLN/L- -> speaker -", "2": "VOLP/L+ -> speaker +", "3": "VORP/R+, NC", "4": "VORN/R-, NC"},
        "J7_RTC": "NC; do not connect the system battery here",
    },
    "selector": {
        "type": "DPDT ON-OFF-ON, break-before-make; logical terminal numbering, verify continuity",
        "1": "USB VBus from J8.2", "2": "radar VCC/5V", "3": "boost OUT+",
        "4": "NC", "5": "protected battery P+ (same net as J1.1)", "6": "boost IN+",
        "USB": [[2, 1], [5, 4]], "OFF": [], "BAT": [[2, 3], [5, 6]],
    },
    "power": {
        "battery": "1S Li-ion/LiPo, 3.7V nominal, 4.2V full, with protection",
        "charging": "published schematic R7=82k; ETA6098 datasheet maps 82k to 2A; verify actual board and cell charge rating",
        "boost": "fixed 5V, continuous >=0.5A at 1S input, preferably UVLO; IN-/OUT- to common GND",
        "USB": "regulated 5V supply; 3A capacity recommended for charge plus system/radar load",
        "forbidden": "do not connect boost OUT+ back to board BAT, VBus or 3V3",
    },
    "firmware": {"radar": "separate UART: RX=44 TX=43 baud=256000 8N1; logs over native USB",
                 "published_power_pins": "GPIO7 BAT_Control holds system on; GPIO6 Key_BAT reads PWR; confirm with board-version demo",
                 "audio": "board PCM5101/APA2068 path, use left I2S channel for J9.1/2",
                 "display": "240x320 portrait / 320x240 landscape; existing 480x272 UI needs re-layout",
                 "touch": "V1 CST328, V2 CST3530; choose matching demo/driver"},
    "sources": [
        "https://docs.waveshare.com/ESP32-S3-Touch-LCD-2.8",
        "https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-2.8/ESP32-S3-Touch-LCD-2.8.pdf",
        "https://www.eta-semi.com/wp-content/uploads/2022/03/ETA6098_V1.1.pdf",
        "https://www.hlktech.com/Goods-352.html",
    ],
}

d = Figure(2800, 2240)
d.text(65, 45, "微雪 ESP32-S3-Touch-LCD-2.8 · 雷达 / 喇叭 / 充电电池", 48, bold=True)
d.text(68, 116, "板载音频与充电管理 + LD2450 外接串口 + 电池升压 5V + 手动电源选择", 30, C["muted"])
d.rect(2100, 171, 630, 48, "#FFF0CB", radius=8)
d.text(2415, 182, "功能接线图 · 非实物排针位置 · 待实机验证", 23, "#855400", anchor="center")
d.text(68, 176, "适用原版 2.8（SKU 27690，无 B/C 后缀）；按 J 编号、针号和实物版本核对。", 26)
for x, key, label in [(70, "usb", "USB / 稳定 5V"), (520, "battery", "电池 3.0-4.2V"),
                      (1000, "uart", "UART 3.3V 电平"), (1500, "speaker", "喇叭差分输出"), (2010, "ground", "GND 全部共地")]:
    d.line([(x, 265), (x + 50, 265)], C[key], 5)
    d.text(x + 65, 248, label, 26)

d.panel(900, 350, 1000, 900, "ESP32-S3-Touch-LCD-2.8", "板载 PCM5101 / 功放 / ETA6098 充电管理", 42)
d.panel(70, 350, 500, 235, "USB 5V 电源", "建议 5V / 3A，接板上 Type-C")
d.port(570, 475, "USB +5V", C["usb"], inside="left")
d.port(900, 475, "J2  USB-C", C["usb"])
d.line([(570, 475), (900, 475)], C["usb"], 5, arrow=True)
d.text(735, 432, "供电 + 板载充电", 23, C["usb"], anchor="center")

d.rect(1000, 690, 800, 135, "#EEF3F8", radius=10)
d.text(1400, 711, "16MB Flash / 8MB PSRAM · 横屏 320 × 240", 28, C["board"], anchor="center")
d.text(1400, 756, "V1 触摸 CST328；V2 触摸 CST3530", 26, C["muted"], anchor="center")
d.text(1400, 796, "屏幕、功放和充电电路均在板上", 24, C["muted"], anchor="center")

d.panel(70, 760, 500, 330, "单节保护锂电池 · 1S", "标称 3.7V / 满电 4.2V", 32)
d.port(570, 920, "P+", C["battery"], inside="left")
d.port(900, 920, "J1.1  BAT+", C["battery"])
d.line([(570, 920), (900, 920)], C["battery"], 5, arrow=True)
d.dot(740, 920, C["battery"])
d.line([(740, 920), (740, 1540), (900, 1540)], C["battery"], 5, arrow=True)
d.text(755, 1200, "电池 P+ 分支", 23, C["battery"])
d.port(570, 1000, "P- / GND", C["ground"], inside="left")
d.line([(570, 1000), (665, 1000)], C["ground"], 4)
d.text(665, 1028, "GND", 23, C["ground"], anchor="right")
d.port(900, 1000, "J1.2  GND", C["ground"])
d.line([(815, 1000), (900, 1000)], C["ground"], 4)
d.text(815, 1028, "GND", 23, C["ground"])
d.text(100, 1044, "须允许实板充电电流（公开图约 2A）", 22, C["battery"])
d.text(945, 861, "J1：系统 BAT，1.25mm 2P 配套线", 26, C["battery"], bold=True)
d.text(945, 1064, "J7 是 RTC 电池口；本方案不接 J7。", 25, C["muted"])
d.text(945, 1112, "主电池可与 USB 同时接：使用板载充电电路。", 25, C["muted"])

d.panel(2220, 350, 510, 350, "8Ω / 2W 2030 喇叭", "使用 J9 配套 1.25mm 4P 喇叭线", 32)
for y, board_pin, speaker_pin in [(530, "J9.2 VOLP / L+", "+"), (610, "J9.1 VOLN / L-", "-")]:
    d.port(1900, y, board_pin, C["speaker"], inside="left", size=27)
    d.port(2220, y, speaker_pin, C["speaker"])
    d.line([(1900, y), (2220, y)], C["speaker"], 4, arrow=True)
d.text(2248, 653, "J9.3 / J9.4 另一声道：悬空", 24, C["speaker"])
d.text(2220, 726, "喇叭两端不接 GND，左右声道不并联。", 25, C["speaker"])

d.panel(2220, 850, 510, 450, "HLK-LD2450 雷达", "256000 baud / 8N1 · 3.3V 串口")
uart = [(1020, "J6.1 RXD / GPIO44", "TX", True), (1090, "J6.2 TXD / GPIO43", "RX", False)]
for y, board_pin, radar_pin, toward_board in uart:
    d.port(1900, y, board_pin, C["uart"], inside="left", size=26)
    d.port(2220, y, radar_pin, C["uart"])
    d.line([(2220, y), (1900, y)] if toward_board else [(1900, y), (2220, y)], C["uart"], 4, arrow=True)
    d.rect(2038, y - 9, 48, 18, stroke=C["uart"], thickness=2)
    d.text(2062, y - 46, "1kΩ", 23, C["uart"], anchor="center")
d.port(1900, 1170, "J6.4 GND", C["ground"], inside="left")
d.port(2220, 1170, "GND", C["ground"])
d.line([(1900, 1170), (2220, 1170)], C["ground"], 4)
d.port(2220, 1220, "VCC / 5V", C["usb"])
d.text(2248, 1262, "雷达不接 J6.3 的 3V3；其余脚不接。", 22, C["muted"])

d.port(1730, 1250, "", C["usb"])
d.text(1700, 1200, "J8.2 VBus / USB 5V", 27, C["usb"], mono=True, anchor="right")
d.line([(1730, 1250), (1730, 1400)], C["usb"], 5, arrow=True)
d.text(1770, 1295, "仅插 USB 时有 5V", 23, C["usb"])

d.panel(70, 1420, 500, 410, "单节锂电 → 5V 升压", "输出固定 5V，连续能力 ≥0.5A", 32)
d.text(100, 1544, "输入覆盖 2.7-4.2V，带欠压保护优先", 22, C["muted"])
d.port(570, 1620, "IN+", C["battery"], inside="left")
d.port(570, 1730, "OUT+ / 5V", C["usb"], inside="left")
d.text(100, 1780, "IN-、OUT- 都接公共 GND", 25, C["ground"], bold=True)

d.panel(900, 1400, 1000, 440, "S1 · 双刀双掷 6脚电源选择", "ON-OFF-ON；先断后合，详见开关接线图", 33)
d.port(1730, 1400, "", C["usb"])
d.text(1760, 1434, "1: VBus", 24, C["usb"], mono=True)
d.port(900, 1540, "5 <- 电池 P+", C["battery"], size=26)
d.port(900, 1620, "6 -> 升压 IN+", C["battery"], size=26)
d.line([(900, 1620), (570, 1620)], C["battery"], 5, arrow=True)
d.port(900, 1730, "3 <- 升压 OUT+", C["usb"], size=26)
d.line([(570, 1730), (900, 1730)], C["usb"], 5, arrow=True)
d.port(1900, 1560, "2 -> 雷达 VCC", C["usb"], inside="left", size=26)
d.line([(1900, 1560), (2110, 1560), (2110, 1220), (2220, 1220)], C["usb"], 5, arrow=True)
d.text(1290, 1598, "USB: 2-1, 5-4 (4空)", 24, C["ink"])
d.text(1290, 1650, "OFF: 两组均断开", 24, C["ink"])
d.text(1290, 1702, "BAT: 2-3, 5-6", 24, C["ink"])
d.text(1290, 1754, "4：悬空；地线始终共地", 24, C["muted"])
d.text(930, 1801, "S1 只切雷达；主板仍使用板载 PWR 按键。", 24, C["muted"])

d.text(68, 1900, "上电前确认", 32, bold=True)
notes = [
    "① USB 模式：插 USB 且 S1 拨 USB，可充电并运行；电池模式：拔 USB 后 S1 拨 BAT。",
    "② 一节 3.7V / 满电 4.2V 保护电池；公开图 R7=82kΩ，约 2A 充电设置，须确认电池允许此电流。",
    "③ 升压 OUT+ 只进 S1.3，不接回 VBus、BAT 或 3V3；J1 极性先测量，不按线色猜。",
    "④ 关机时 S1 拨 OFF，避免雷达耗电；软件需适配 UART、电源保持及 320×240 横屏布局。",
]
for i, line in enumerate(notes):
    d.text(68, 1950 + i * 45, line, 27)
d.text(68, 2150, "按官网外接接口及公开原理图绘制，未经实机验证。S1 数字为本图逻辑端号；接线前测通断，并核对实板 J1/J6/J9。", 24, C["muted"])
d.save(OUT / "waveshare-28-wiring", "微雪2.8寸板接LD2450、喇叭和充电电池的详细接线图", metadata)

# Second sheet: an unambiguous six-terminal harness map, without pretending that
# mechanical drawing position determines the real switch's terminal numbering.
s = Figure(2200, 1500)
s.text(65, 48, "S1 六脚开关 · 每根线接到哪里", 48, bold=True)
s.text(68, 123, "双刀双掷 DPDT，ON-OFF-ON，先断后合。以下为逻辑端号，实际焊脚先测通断。", 29, C["muted"])
s.panel(780, 285, 690, 690, "两刀机械联动，电气独立", "2 和 5 是公共端；不要把 2 与 5 短接", 31)
left = [(460, 1, "主板 J8.2 VBus（USB 5V）", C["usb"], True),
        (650, 2, "LD2450 的 VCC / 5V", C["usb"], False),
        (840, 3, "升压模块 OUT+（5V）", C["usb"], True)]
right = [(460, 4, "悬空，不接任何线", C["muted"], False),
         (650, 5, "保护电池 P+（同 J1.1）", C["battery"], True),
         (840, 6, "升压模块 IN+", C["battery"], False)]
for y, terminal, description, color, inward in left:
    s.dot(890, y, color, 16)
    s.text(930, y - 23, str(terminal), 42, color, bold=True)
    s.text(85, y - 67, description, 29, color)
    s.line([(85, y), (874, y)] if inward else [(874, y), (85, y)], color, 5, arrow=True)
for y, terminal, description, color, inward in right:
    s.dot(1360, y, color, 16)
    s.text(1310, y - 23, str(terminal), 42, color, bold=True, anchor="right")
    s.text(1520, y - 67, description, 29, color)
    s.line([(2110, y), (1376, y)] if inward else [(1376, y), (2110, y)], color, 5, arrow=True)
s.text(1125, 573, "不画固定跳线", 27, C["muted"], anchor="center")
s.text(1125, 711, "连接由开关内部触点完成", 24, C["muted"], anchor="center")

s.rect(65, 1040, 2070, 294, stroke=C["edge"], radius=12)
s.text(95, 1066, "模式", 30, bold=True)
s.text(435, 1066, "第一刀（供雷达）", 30, bold=True)
s.text(1100, 1066, "第二刀（给升压模块输入）", 30, bold=True)
rows = [
    (1130, "USB", "2 接 1：雷达用 USB 5V", "5 接 4：4 悬空，升压无输入", C["usb"]),
    (1195, "OFF", "2 与 1/3 均断开", "5 与 4/6 均断开", C["muted"]),
    (1260, "BAT", "2 接 3：雷达用升压 5V", "5 接 6：电池给升压模块供电", C["battery"]),
]
for y, mode, first, second, color in rows:
    s.text(95, y, mode, 30, color, bold=True)
    s.text(435, y, first, 28)
    s.text(1100, y, second, 28)
s.text(68, 1380, "GND 永远共地，不经过开关。插 USB 充电时选 USB 档，关机收纳时选 OFF 档。", 28)
s.text(68, 1433, "拨杆朝向不等于通断关系：使用万用表确认公共端和三档状态，再按逻辑端号贴标接线。", 26, C["muted"])
s.save(OUT / "waveshare-28-switch-detail", "微雪2.8寸板雷达电源DPDT开关六端子接线详图", metadata)

# Check the intended power topology in every switch mode, not just labels.
for mode, edges in metadata["selector"].items():
    if mode not in ("USB", "OFF", "BAT"):
        continue
    adjacency = {i: set() for i in range(1, 7)}
    for a, b in edges:
        adjacency[a].add(b)
        adjacency[b].add(a)
    def connected(a, b):
        pending, visited = [a], set()
        while pending:
            value = pending.pop()
            if value == b:
                return True
            if value in visited:
                continue
            visited.add(value)
            pending.extend(adjacency[value] - visited)
        return False
    assert not connected(1, 3), "USB and boost outputs must never be paralleled"
    assert connected(2, 1) == (mode == "USB")
    assert connected(2, 3) == (mode == "BAT")
    assert connected(5, 6) == (mode == "BAT")
assert metadata["interfaces"]["J9_speaker"]["1"].startswith("VOLN")
(OUT / "waveshare-28-connection-map.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print("Checked: switch modes, USB/boost isolation, battery-charge load selection, and published connector pin map.")
