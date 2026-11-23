# Quiet Desk V3.1

给 JC4827W543C 电容触控板和 30 × 20 × 4.2 mm 腔体喇叭的四件卡扣式桌搭外壳。USB-C 供电，屏幕向后倾斜 12°，整机约 130 × 64 × 100 mm（宽 × 深 × 高）。

![V3.1 CAD 装配](preview/assembly.png)

## V3.0 到 V3.1

- 底部两组通风口打通了原先残留的 0.5 mm 内壁。每组有三个 4.67 mm 槽，槽之间留 1.2 mm 筋，合计有效开口约 50.4 mm²。
- PCB 安装耳下的长桥式托台改为约 50° 上升的斜托臂。定位销仍为 2.7 mm，主板孔距为 113 × 62 mm，玻璃正面预留 0.3 mm。
- 前框和后盖保留宽卡臂，锁头改为 4.2 mm，对应释放窗为 4.8 mm。底座插脚和孔同步改为窄矩形。前框、机身、后盖、底座请采用同一版 V3.1。
- USB-C 侧孔改为斜肩，保留 14 × 12 mm 包络并将孔顶平桥缩到 4.8 mm。几何检查通过居中的 10.5 × 6.0 mm 插头试样。较厚的插头尾套需要用试配件确认。

[机身内部和开孔预览](preview/main-shell.png)

## 打印文件

| STL | 数量 | 摆放面 |
| --- | ---: | --- |
| [01 前框](stl/01-front-frame.stl) | 1 | 玻璃侧朝打印板，卡臂朝上 |
| [02 机身](stl/02-main-shell.stl) | 1 | 后开口朝打印板 |
| [03 后盖](stl/03-rear-cover.stl) | 1 | 外观面朝打印板 |
| [04 楔形底座](stl/04-wedge-base.stl) | 1 | 桌面接触面朝打印板 |

STL 以毫米为单位，已按对应打印方向放在 Z=0。先用 [四销规](fit-check/pcb-four-pin-gauge.stl) 核对实际板子的四个安装孔，再用 [USB-C 孔规](fit-check/usb-portal-gauge.stl) 试插手头的插头。四销规只检查孔位与销径。装配图和再编辑用 [STEP](Quiet-Desk-V3.1.step) 或 `model.py`。

参考切片采用本机 Bambu Studio 的 **A1 mini、0.4 mm 喷嘴、Generic PETG、纹理 PEI 板、0.20 mm 层高**，使用 3 道墙和 15% 填充，关闭支撑。四件外壳共两盘，切片器估算约 4 小时 15 分钟、115 g。两个试配件约 32 分钟、8.5 g。[外壳参考切片](slice-reference/A1-mini-PETG-v3.1.gcode.3mf) · [试配参考切片](slice-reference/A1-mini-PETG-fit.gcode.3mf)

实际打印时核对机器、打印板、喷嘴、耗材及供料映射。换机器或材料时用 STL 和对应预设重新切片。

## 装配与验证

将板子套入机身的四个定位销，确认 USB-C 对准，再沿前框边缘均匀扣合。喇叭声面朝后盖声孔，接好线后从机身底部插入底座，最后扣后盖。拆盖时用塑料拨片从释放窗轻推卡臂。拆底座时先打开后盖，从内侧捏合插脚。

CAD 实体检查测得四件间六组静态干涉均为 0。名义板型、玻璃、喇叭包络和卡扣咬合已核对，六个 STL 均为闭合单体。以 PETG、0.4 mm 喷嘴和 0.20 mm 层高运行常规 FDM 检查，四件通过，机身最长桥接 4.8 mm。前框的 0.5 mm 局部间隙和前后卡扣下沿的短悬垂仍有提示，已生成参考刀路，实体试装、卡扣寿命与散热待验证。[检查数据](preview/validation.json)

在项目根目录使用 text-to-cad 0.11.13 重建及导出。

```powershell
cad run case/jc4827-desk-v3.1/model.py
cad run case/jc4827-desk-v3.1/verify.py
cad run case/jc4827-desk-v3.1/exports.py
```

[原版 V3.0](../jc4827-desk-v3/README.zh-CN.md) · [许可](LICENSE)
