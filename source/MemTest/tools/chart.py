# -*- coding: utf-8 -*-
"""极简图表库（Pillow 实现）：柱状图、折线图、分组柱状图、热力图。
   不依赖 matplotlib；中文字体用 Windows 自带的微软雅黑。"""
import os
from PIL import Image, ImageDraw, ImageFont

FONT_CANDIDATES = [
    r"C:\Windows\Fonts\msyh.ttc",
    r"C:\Windows\Fonts\msyhbd.ttc",
    r"C:\Windows\Fonts\simhei.ttf",
    r"C:\Windows\Fonts\arial.ttf",
]

def font(size, bold=False):
    for p in FONT_CANDIDATES:
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size)
            except Exception:
                continue
    return ImageFont.load_default()

BG = (255, 255, 255)
FG = (40, 40, 40)
GRID = (225, 228, 232)
PALETTE = [
    (62, 118, 190), (231, 129, 60), (96, 160, 96), (196, 84, 84),
    (140, 110, 190), (86, 170, 178), (200, 160, 60), (120, 120, 130),
]

def _nice_max(v):
    if v <= 0:
        return 1.0
    import math
    e = 10 ** int(math.floor(math.log10(v)))
    for m in (1, 1.2, 1.5, 2, 2.5, 3, 4, 5, 6, 8, 10):
        if v <= m * e:
            return m * e
    return 10 * e

def _axes(d, w, h, ml, mr, mt, mb, xmax, ymax, title, xlabel, ylabel, title_size=34):
    d.rectangle([0, 0, w, h], fill=BG)
    d.text((ml, 14), title, font=font(title_size, True), fill=FG)
    # y 轴网格
    steps = 5
    for i in range(steps + 1):
        y = mt + (h - mt - mb) * i / steps
        d.line([(ml, int(y)), (w - mr, int(y))], fill=GRID)
        v = ymax * (steps - i) / steps
        d.text((ml - 60, int(y) - 9), f"{v:,.0f}", font=font(18), fill=(110, 110, 110))
    d.line([(ml, mt), (ml, h - mb)], fill=(150, 150, 150))
    d.line([(ml, h - mb), (w - mr, h - mb)], fill=(150, 150, 150))
    if xlabel:
        d.text((w / 2 - 40, h - mb + 12), xlabel, font=font(20), fill=(90, 90, 90))
    if ylabel:
        d.text((12, mt - 2), ylabel, font=font(20), fill=(90, 90, 90))

def bar_h(path, title, labels, values, unit="", xlabel="", color=None, width=1600, barh=44):
    n = len(values)
    h = max(420, 150 + n * barh)
    img = Image.new("RGB", (width, h), BG)
    d = ImageDraw.Draw(img)
    ml, mr, mt, mb = 340, 180, 70, 60
    vmax = _nice_max(max(values) if values else 1)
    _axes(d, width, h, ml, mr, mt, mb, n, vmax, title, xlabel, "", 30)
    for i, (lab, v) in enumerate(zip(labels, values)):
        y = mt + 14 + i * ((h - mt - mb - 20) / max(n, 1))
        bh = max(12, (h - mt - mb) / max(n, 1) - 10)
        x2 = ml + (width - ml - mr) * (v / vmax)
        c = color if color else PALETTE[i % len(PALETTE)]
        d.rectangle([ml, y, x2, y + bh], fill=c)
        d.text((ml - 320, y + bh / 2 - 11), str(lab), font=font(19), fill=FG)
        d.text((x2 + 8, y + bh / 2 - 11), f"{v:,.1f}{unit}", font=font(18), fill=(60, 60, 60))
    img.save(path)
    return path

def bar_v(path, title, labels, values, unit="", ylabel="", color=None, width=1600, height=760):
    n = len(values)
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    ml, mr, mt, mb = 110, 40, 80, 170
    vmax = _nice_max(max(values) if values else 1)
    _axes(d, width, height, ml, mr, mt, mb, n, vmax, title, "", ylabel, 30)
    slot = (width - ml - mr) / max(n, 1)
    bw = slot * 0.62
    for i, (lab, v) in enumerate(zip(labels, values)):
        x = ml + slot * i + (slot - bw) / 2
        y2 = height - mb - (height - mt - mb) * (v / vmax)
        c = color if color else PALETTE[i % len(PALETTE)]
        d.rectangle([x, y2, x + bw, height - mb], fill=c)
        d.text((x + bw / 2 - 6 * len(f"{v:,.0f}") / 2, y2 - 26), f"{v:,.1f}", font=font(17), fill=(60, 60, 60))
        # 旋转标签（简化为竖排）
        t = img.rotate(0)
        for k, ch in enumerate(str(lab)[:16]):
            d.text((x + bw / 2 - 8, height - mb + 10 + k * 17), ch, font=font(16), fill=FG)
    img.save(path)
    return path

def line(path, title, series, xlabels, ylabel="", width=1600, height=800, logy=False):
    """series: list of (name, [values])"""
    import math
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    ml, mr, mt, mb = 120, 330, 80, 90
    allv = [v for _, ys in series for v in ys if v is not None]
    vmax = _nice_max(max(allv) if allv else 1)
    vmin = min(allv) if allv else 0
    _axes(d, width, height, ml, mr, mt, mb, len(xlabels), vmax, title, "", ylabel, 30)
    n = len(xlabels)
    xs = [ml + (width - ml - mr) * (i / max(n - 1, 1)) for i in range(n)]
    for i, x in enumerate(xs):
        d.text((x - 10, height - mb + 10), str(xlabels[i]), font=font(17), fill=(90, 90, 90))
    for si, (name, ys) in enumerate(series):
        c = PALETTE[si % len(PALETTE)]
        pts = []
        for i, v in enumerate(ys):
            if v is None:
                continue
            y = height - mb - (height - mt - mb) * (v / vmax)
            pts.append((xs[i], y))
        if len(pts) > 1:
            d.line(pts, fill=c, width=3)
        for p in pts:
            d.ellipse([p[0] - 4, p[1] - 4, p[0] + 4, p[1] + 4], fill=c)
        ly = mt + 10 + si * 26
        d.line([(width - mr + 20, ly + 8), (width - mr + 50, ly + 8)], fill=c, width=4)
        d.text((width - mr + 58, ly - 2), str(name)[:18], font=font(18), fill=FG)
    img.save(path)
    return path

def grouped(path, title, labels, series, unit="", ylabel="", width=1800, height=800):
    """series: list of (name, [values])"""
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    ml, mr, mt, mb = 110, 60, 120, 150
    allv = [v for _, ys in series for v in ys if v is not None]
    vmax = _nice_max(max(allv) if allv else 1)
    _axes(d, width, height, ml, mr, mt, mb, len(labels), vmax, title, "", ylabel, 30)
    n = len(labels)
    slot = (width - ml - mr) / max(n, 1)
    bw = slot * 0.8 / max(len(series), 1)
    for si, (name, ys) in enumerate(series):
        for i, v in enumerate(ys):
            if v is None:
                continue
            x = ml + slot * i + slot * 0.1 + bw * si
            y2 = height - mb - (height - mt - mb) * (v / vmax)
            d.rectangle([x, y2, x + bw - 3, height - mb], fill=PALETTE[si % len(PALETTE)])
        lx = ml + si * 230
        d.rectangle([lx, mt - 30, lx + 22, mt - 8], fill=PALETTE[si % len(PALETTE)])
        d.text((lx + 30, mt - 32), name, font=font(19), fill=FG)
    for i, lab in enumerate(labels):
        for k, ch in enumerate(str(lab)[:14]):
            d.text((ml + slot * i + slot * 0.3, height - mb + 10 + k * 16), ch, font=font(15), fill=FG)
    img.save(path)
    return path

def heatmap(path, title, row_labels, col_labels, matrix, unit="", width=1700, height=None, fmt="{:.0f}"):
    """matrix[r][c] 数值；None 表示无数据（灰）"""
    nr, nc = len(row_labels), len(col_labels)
    rh, ch_ = 46, 130
    height = height or (190 + nr * rh)
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    d.text((20, 16), title, font=font(30, True), fill=FG)
    ml, mt = 250, 175
    vals = [v for row in matrix for v in row if v is not None]
    vmin, vmax = (min(vals), max(vals)) if vals else (0, 1)
    for c, cl in enumerate(col_labels):
        s = str(cl)[:8]
        for k, ch in enumerate(s):
            d.text((ml + c * ch_ + ch_ / 2 - 7, mt - 95 + k * 17), ch, font=font(15), fill=FG)
    def color(v):
        if v is None:
            return (232, 232, 232)
        t = 0.0 if vmax == vmin else (v - vmin) / (vmax - vmin)
        r = int(60 + t * 195)
        g = int(150 - t * 110)
        b = int(210 - t * 150)
        return (r, g, b)
    for r, rl in enumerate(row_labels):
        y = mt + r * rh
        d.text((20, y + 12), str(rl)[:26], font=font(17), fill=FG)
        for c in range(nc):
            v = matrix[r][c]
            d.rectangle([ml + c * ch_, y, ml + (c + 1) * ch_ - 2, y + rh - 2], fill=color(v))
            if v is not None:
                d.text((ml + c * ch_ + 8, y + 12), fmt.format(v), font=font(15), fill=(20, 20, 20))
    img.save(path)
    return path
