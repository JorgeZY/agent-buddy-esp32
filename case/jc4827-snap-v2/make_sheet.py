"""Create a Chinese design overview from the actual generated mesh previews."""
from pathlib import Path
import json

from PIL import Image, ImageChops, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
PREVIEW = HERE / 'preview'
PAPER = (243, 246, 244)
INK = '#243c41'
MUTED = '#667b7b'
MINT = '#4d9e8c'
LINE = '#c8d8d2'


def font(size, bold=False):
    path = 'C:/Windows/Fonts/msyhbd.ttc' if bold else 'C:/Windows/Fonts/msyh.ttc'
    return ImageFont.truetype(path, size)


def main():
    data = json.loads((PREVIEW / 'parts.json').read_text(encoding='utf-8'))
    assert data['physical_fit_tested'] is False
    im = Image.new('RGB', (2400, 1800), PAPER)
    d = ImageDraw.Draw(im)
    def text(xy, value, size=28, fill=INK, bold=False):
        d.text(xy, value, font=font(size, bold), fill=fill)
    def panel(box):
        d.rectangle(box, fill=PAPER, outline=LINE, width=2)
    def put(path, box):
        src = Image.open(path).convert('RGB')
        diff = ImageChops.difference(src, Image.new('RGB', src.size, PAPER))
        bounds = diff.getbbox()
        if bounds:
            src = src.crop(bounds)
        src.thumbnail((box[2] - box[0], box[3] - box[1]), Image.Resampling.LANCZOS)
        xy = (box[0] + (box[2] - box[0] - src.width) // 2,
              box[1] + (box[3] - box[1] - src.height) // 2)
        im.paste(src, xy)
        return xy, src.size
    def tag(n, x, y):
        d.rectangle((x, y, x + 40, y + 40), fill=MINT)
        text((x + 9, y + 2), str(n), 27, '#ffffff', True)
    def leader(points):
        d.line(points, fill=MINT, width=3)
        x, y = points[-1]
        d.ellipse((x-5, y-5, x+5, y+5), fill=MINT)

    # Header and a restrained pixel motif.
    for x, y in [(64, 62), (86, 62), (108, 62), (64, 84), (64, 106), (108, 106)]:
        d.rectangle((x, y, x + 15, y + 15), fill=MINT)
    text((152, 48), 'AGENT BUDDY', 58, INK, True)
    text((154, 125), '像素电视 · 卡扣外壳 V2', 37, MUTED)
    d.rectangle((1872, 64, 2336, 118), fill='#e1eee8')
    text((1900, 72), 'JC4827W543C / 4.3 寸触控', 25, INK, True)
    text((1878, 136), '参数化设计  ·  单位 mm  ·  工程首样', 24, MUTED)
    d.line((64, 202, 2336, 202), fill=INK, width=3)

    # Left: the assembled mesh and directly identified structural features.
    panel((64, 234, 1432, 1458))
    text((92, 258), '01  装配外观', 32, INK, True)
    text((92, 306), '米灰前框 / 深青机身 / 薄荷绿卡扣盖', 24, MUTED)
    put(PREVIEW / 'assembly-front.png', (352, 370, 1398, 1378))
    tag(1, 98, 396)
    text((98, 452), '前向独立雷达舱', 28, INK, True)
    text((98, 498), 'LD2450  44 × 15', 23, MUTED)
    text((98, 534), '舱盖可拆，模块沿槽滑入', 21, MUTED)
    leader([(316, 430), (520, 430), (837, 456)])
    tag(2, 98, 694)
    text((98, 750), '屏幕四孔定位', 28, INK, True)
    text((98, 796), 'PCB 耳座承力', 23, MUTED)
    text((98, 832), '前框避免压紧触控玻璃', 21, MUTED)
    leader([(318, 728), (410, 728), (502, 761)])
    tag(3, 98, 1078)
    text((98, 1134), '15° 卡扣底座', 28, INK, True)
    text((98, 1180), '底面 118 × 70', 23, MUTED)
    text((98, 1216), '加深底板，预留触控支承', 21, MUTED)
    leader([(318, 1112), (480, 1112), (685, 1262)])
    text((92, 1402), '像素台阶轮廓  ·  无螺丝装配  ·  释放窗便于拆卸', 24, MUTED)

    # Right: rear and exploded meshes; text describes hidden hardware clearly.
    panel((1460, 234, 2336, 808))
    text((1488, 258), '02  可拆后盖', 32, INK, True)
    put(PREVIEW / 'assembly-back.png', (1512, 318, 2048, 762))
    text((2055, 386), '2030 喇叭', 25, INK, True)
    text((2055, 430), '内侧卡槽固定', 22, MUTED)
    text((2055, 492), '603450 电池', 25, INK, True)
    text((2055, 536), '内置宽压桥', 22, MUTED)
    text((2055, 573), '卡扣作用于框架', 20, MUTED)
    text((2055, 608), '软包留隙不挤压', 20, MUTED)
    text((1492, 770), '背部声孔 / 散热缝 / 内部走线空间', 22, MUTED)

    panel((1460, 838, 2336, 1458))
    text((1488, 860), '03  卡扣拆装结构', 32, INK, True)
    put(PREVIEW / 'exploded.png', (1480, 928, 2036, 1418))
    text((2055, 970), '8 种零件', 32, INK, True)
    text((2055, 1017), '共打印 9 件', 26, MUTED)
    text((2055, 1083), '前框 / 机身 / 后盖', 21, MUTED)
    text((2055, 1122), '底座 / 雷达舱 / 舱盖', 21, MUTED)
    text((2055, 1161), '安装插销 × 2', 21, MUTED)
    text((2055, 1200), '电池宽压桥 × 1', 21, MUTED)
    text((2055, 1285), '右侧 P1 线缆侧仓', 22, INK, True)
    text((2055, 1325), '为插头和回弯留位', 21, MUTED)

    # Dimensions and prototype qualifications, separated from the visual panels.
    d.rectangle((64, 1490, 2336, 1618), fill='#e5eee9')
    text((92, 1510), '主体', 23, MUTED)
    text((92, 1550), '130 × 89.2 × 45', 33, INK, True)
    text((650, 1510), '外包络（含雷达舱、P1 侧仓；不含底座，未倾斜）', 23, MUTED)
    text((650, 1550), '146 × 115.2 × 45', 33, INK, True)
    text((1734, 1510), '打印顺序', 23, MUTED)
    text((1734, 1550), '先试配，再打印大件', 31, INK, True)
    d.rectangle((64, 1650, 76, 1748), fill=MINT)
    text((98, 1648), '工程首样：尚未完成实物打印与装配验证。', 27, INK, True)
    text((98, 1694), '先打印 fit-check；核对板孔、玻璃、P1 插头、雷达边缘及电池包络。建议普通 PETG，雷达前皮不用金属或导电填充耗材。', 23, MUTED)
    text((98, 1730), '尺寸依据公开资料与项目原模型；卡扣寿命、触控稳定性、温升和装壳后的雷达效果仍需首样测试。', 23, MUTED)
    output = PREVIEW / 'design-sheet.png'
    im.save(output)
    print(output)


if __name__ == '__main__':
    main()
