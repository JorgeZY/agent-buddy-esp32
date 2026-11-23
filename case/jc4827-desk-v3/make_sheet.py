"""Quiet Desk V3 overview sheet; uses the generated CAD mesh renders unchanged."""
from pathlib import Path
import json

from PIL import Image, ImageChops, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
PREVIEW = HERE / 'preview'
PAPER = (243, 246, 244)
INK = '#333b3c'
TAUPE = '#797970'
LINE = '#cdd2cc'


def font(size, bold=False):
    return ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc' if bold else
                              'C:/Windows/Fonts/msyh.ttc', size)


def fmt(values):
    return ' × '.join(f'{v:g}' for v in values)


def main():
    data = json.loads((PREVIEW / 'parts.json').read_text(encoding='utf-8'))
    assert data['physical_fit_tested'] is False
    assert len(data['parts']) == 4
    count = sum(part['quantity'] for part in data['parts'].values())
    assert count == 4
    im = Image.new('RGB', (2400, 1600), PAPER)
    d = ImageDraw.Draw(im)
    def text(xy, value, size=28, fill=INK, bold=False):
        d.text(xy, value, font=font(size, bold), fill=fill)
    def put(name, box):
        src = Image.open(PREVIEW / name).convert('RGB')
        bounds = ImageChops.difference(src, Image.new('RGB', src.size, PAPER)).getbbox()
        if bounds:
            src = src.crop(bounds)
        src.thumbnail((box[2] - box[0], box[3] - box[1]), Image.Resampling.LANCZOS)
        im.paste(src, (box[0] + (box[2] - box[0] - src.width) // 2,
                       box[1] + (box[3] - box[1] - src.height) // 2))

    text((88, 62), 'QUIET DESK', 76, INK, True)
    text((92, 162), '简洁桌搭版 V3', 38, TAUPE)
    text((1720, 82), 'JC4827W543C', 34, INK, True)
    text((1720, 137), '4.3 寸触控屏  +  2030 喇叭', 27, TAUPE)
    text((1720, 182), 'USB 供电 / 四件卡扣装配', 25, TAUPE)
    d.line((88, 246, 2312, 246), fill=LINE, width=2)

    # One large product view dominates. Secondary views remain quiet and small.
    put('desk-cream.png', (100, 300, 1588, 1272))
    text((100, 1290), '暖灰米白', 30, INK, True)
    text((292, 1295), '圆角轮廓 · 隐藏式后盖 · 一体楔形底座', 26, TAUPE)
    d.line((1646, 292, 1646, 1342), fill=LINE, width=2)
    text((1710, 296), '石墨深灰', 29, INK, True)
    put('desk-graphite.png', (1704, 352, 2312, 782))
    text((1710, 840), '四件结构', 29, INK, True)
    text((1710, 890), '前框 / 机身 / 后盖 / 底座', 24, TAUPE)
    put('exploded.png', (1710, 938, 2312, 1302))

    d.line((88, 1380, 2312, 1380), fill=LINE, width=2)
    dims = [
        (88, '机身尺寸 · mm', fmt(data['body_envelope_mm'])),
        (710, '整机外包络 · mm（约）', fmt([round(v) for v in data['assembled_envelope_xyz_mm']])),
        (1352, '底座占地 · mm', fmt(data['base_footprint_mm'])),
        (1924, '屏幕倾角 / 打印件数', f"{data['tilt_degrees']:g}° / {count} 件"),
    ]
    for x, label, value in dims:
        text((x, 1410), label, 23, TAUPE)
        text((x, 1452), value, 34, INK, True)
    text((88, 1534), '工程首样，尚未实物试装。先打印试配件，再打印整套；屏幕画面仅用于外观展示。', 24, TAUPE)
    output = PREVIEW / 'design-sheet.png'
    im.save(output)
    print(output)


if __name__ == '__main__':
    main()
