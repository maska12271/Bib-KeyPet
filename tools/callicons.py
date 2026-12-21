#!/usr/bin/env python3
"""The call screen's icons (ui/call_icons.c) from FontAwesome 5 Free (the copy LVGL ships, SIL OFL 1.1 / CC BY 4.0):
the handset to answer, the same handset turned to hang up, a cross to silence, a phone to hand the call over.
Each is drawn once here as an A8 picture (8 x 8 samples a pixel), so the board does no work and the glyph can be turned.
Usage: python tools/callicons.py   (needs fontTools and numpy)"""
import math, os
import numpy as np
from fontTools.ttLib import TTFont
from fontTools.pens.basePen import BasePen

ROOT = os.path.join(os.path.dirname(__file__), "..")
FONT = os.path.join(ROOT, "third_party/lvgl/scripts/built_in_font/FontAwesome5-Solid+Brands+Regular.woff")
ICONS = [  # name, code point, size in px, turn in degrees (clockwise), mirrored, tilt, how much of the size it fills
    ("icon_answer", 0xF095, 72, 0, True, 0, 0.77),
    ("icon_answer_l2", 0xF095, 72, 0, True, -14, 0.77),  # as it shakes while ringing
    ("icon_answer_l1", 0xF095, 72, 0, True, -7, 0.77),
    ("icon_answer_r1", 0xF095, 72, 0, True, 7, 0.77),
    ("icon_answer_r2", 0xF095, 72, 0, True, 14, 0.77),
    ("icon_hang_up", 0xF095, 74, 135, True),
    ("icon_silence", 0xF00D, 36, 0, False),
    ("icon_to_phone", 0xF3CD, 58, 0, False),
]
SS = 8


class Flat(BasePen):  # outlines as closed polygons, curves cut into short lines
    def __init__(self, gs):
        super().__init__(gs)
        self.polys, self.cur = [], []

    def _moveTo(self, p): self.cur = [p]
    def _lineTo(self, p): self.cur.append(p)

    def _qCurveToOne(self, c, p):
        a = self.cur[-1]
        for i in range(1, 9):
            t = i / 8
            self.cur.append(((1 - t) ** 2 * a[0] + 2 * (1 - t) * t * c[0] + t * t * p[0], (1 - t) ** 2 * a[1] + 2 * (1 - t) * t * c[1] + t * t * p[1]))

    def _curveToOne(self, c1, c2, p):
        a = self.cur[-1]
        for i in range(1, 11):
            t, u = i / 10, 1 - i / 10
            self.cur.append(tuple(u ** 3 * a[k] + 3 * u * u * t * c1[k] + 3 * u * t * t * c2[k] + t ** 3 * p[k] for k in (0, 1)))

    def _closePath(self):
        if len(self.cur) > 2: self.polys.append(self.cur)
        self.cur = []

    _endPath = _closePath


def draw(font, code, size, turn, mirror, tilt=0, fill=0.92):
    gs = font.getGlyphSet()
    pen = Flat(gs)
    gs[font.getBestCmap()[code]].draw(pen)
    a = math.radians(turn)
    pts = []
    for poly in pen.polys:  # y down, mirrored, turned about the origin; fitted afterwards
        q = []
        for x, y in poly:
            x, y = (-x if mirror else x), -y
            q.append((x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a)))
        pts.append(np.array(q))
    allp = np.concatenate(pts)
    lo, hi = allp.min(0), allp.max(0)
    scale = size * fill / (hi - lo).max()
    mid = (lo + hi) / 2
    c, s = math.cos(math.radians(tilt)), math.sin(math.radians(tilt))
    pts = [(p - mid) * scale @ np.array([[c, s], [-s, c]]) + size / 2 for p in pts]
    n = size * SS
    sy, sx = np.mgrid[0:n, 0:n]
    sx = (sx + 0.5) / SS
    sy = (sy + 0.5) / SS
    wind = np.zeros((n, n), np.int16)
    for p in pts:
        x0, y0 = p[:, 0], p[:, 1]
        x1, y1 = np.roll(x0, -1), np.roll(y0, -1)
        for ax, ay, bx, by in zip(x0, y0, x1, y1):
            if ay == by: continue
            lo_y, hi_y = min(ay, by), max(ay, by)
            r0, r1 = int(math.ceil(lo_y * SS - 0.5)), int(math.ceil(hi_y * SS - 0.5))
            r0, r1 = max(r0, 0), min(r1, n)
            if r0 >= r1: continue
            ys = sy[r0:r1, :1]
            xi = ax + (ys - ay) * (bx - ax) / (by - ay)
            wind[r0:r1] += np.where(sx[r0:r1] < xi, 1 if by > ay else -1, 0).astype(np.int16)
    cov = (wind != 0).reshape(size, SS, size, SS).mean((1, 3))
    return (cov * 255 + 0.5).astype(np.uint8)


def main():
    font = TTFont(FONT)
    out = ['/* Made by tools/callicons.py from FontAwesome 5 Free (third_party/lvgl/scripts/built_in_font, SIL OFL 1.1 / CC BY 4.0):',
           '   the call screen\'s icons as A8 pictures. Do not edit. */', '#include "call_icons.h"', '']
    hdr = ['/* The call screen\'s icons (tools/callicons.py makes call_icons.c), A8: tint them with image_recolor */',
           '#pragma once', '#include "lvgl.h"', '']
    for name, code, size, *how in ICONS:
        a = draw(font, code, size, *how)
        rows = [", ".join(str(v) for v in a[y]) for y in range(size)]
        out.append(f"static const uint8_t {name}_px[{size * size}] = {{\n    " + ",\n    ".join(rows) + "\n};")
        out.append(f"const lv_image_dsc_t {name} = {{.header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, "
                   f".w = {size}, .h = {size}, .stride = {size}}}, .data_size = {size * size}, .data = {name}_px}};\n")
        hdr.append(f"extern const lv_image_dsc_t {name};")
    open(os.path.join(ROOT, "ui/call_icons.c"), "w", newline="\n").write("\n".join(out))
    open(os.path.join(ROOT, "ui/call_icons.h"), "w", newline="\n").write("\n".join(hdr) + "\n")


if __name__ == "__main__":
    main()
