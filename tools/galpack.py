#!/usr/bin/env python3
"""Pack a picture into a «Gallery» blob (ui/gallery.h): what the Bib app sends and Bib keeps. The app (BibGallery.kt) does
the same on the phone; this is for the simulator's checks and for trying a photo without the app.

  python3 tools/galpack.py photo.jpg out.bibp [--long 2560] [--max 651264]
  python3 tools/galpack.py --demo page|photo|small out.bibp      a made-up picture (fine text, colours, a small one)
"""
import argparse
import io
import struct
import sys

from PIL import Image, ImageDraw, ImageFont, ImageOps

SCR, THUMB, TILE = 466, 112, 256
BLOB_MAX = 640 * 1024 - 4096


def jpeg(im, q):
    b = io.BytesIO()
    im.save(b, "JPEG", quality=q, optimize=False, progressive=False, subsampling=2)  # 4:2:0, baseline
    return b.getvalue()


def build(im, q):
    w, h = im.size
    side = min(w, h)
    thumb = im.crop(((w - side) // 2, (h - side) // 2, (w - side) // 2 + side, (h - side) // 2 + side)).resize((THUMB, THUMB), Image.LANCZOS)
    fit = min(SCR / w, SCR / h, 1.0)
    ov = im if fit == 1.0 else im.resize((max(1, round(w * fit)), max(1, round(h * fit))), Image.LANCZOS)
    tile = TILE if max(w, h) > SCR else 0
    cols, rows = ((w + TILE - 1) // TILE, (h + TILE - 1) // TILE) if tile else (0, 0)
    parts = [jpeg(thumb, 80), jpeg(ov, 82)]
    for r in range(rows):
        for c in range(cols):
            parts.append(jpeg(im.crop((c * TILE, r * TILE, min(w, c * TILE + TILE), min(h, r * TILE + TILE))), q))
    off = 20 + 8 * len(parts)
    head = struct.pack("<IHHHHHBBI", 0x50424942, w, h, ov.size[0], ov.size[1], tile, cols, rows, 0)
    table = b""
    for p in parts:
        table += struct.pack("<II", off, len(p))
        off += len(p)
    return head + table + b"".join(parts)


def pack(im, long_edge=2560, budget=BLOB_MAX):
    """As many pixels as fit the budget: a page of text keeps more of them than a busy photo."""
    im = ImageOps.exif_transpose(im).convert("RGB")
    while True:
        k = min(1.0, long_edge / max(im.size))
        cur = im if k == 1.0 else im.resize((round(im.size[0] * k), round(im.size[1] * k)), Image.LANCZOS)
        for q in (82, 74, 66):
            blob = build(cur, q)
            if len(blob) <= budget:
                return blob
        long_edge = int(max(cur.size) * 0.9)
        if long_edge < 200:
            sys.exit("cannot fit")


def demo(kind):
    if kind == "small":
        im = Image.new("RGB", (300, 200), (30, 90, 160))
        d = ImageDraw.Draw(im)
        d.ellipse((90, 40, 210, 160), fill=(240, 200, 40))
        return im
    if kind == "photo":  # colour: a gradient sky, hills, a sun, a few lines
        w, h = 1600, 1200
        im = Image.new("RGB", (w, h))
        d = ImageDraw.Draw(im)
        for y in range(h):
            d.line((0, y, w, y), fill=(40 + y // 10, 90 + y // 12, 200 - y // 8))
        d.ellipse((1100, 120, 1300, 320), fill=(255, 220, 80))
        for i, col in enumerate(((50, 120, 60), (30, 90, 45), (20, 60, 30))):
            pts = [(0, h)] + [(x, 700 + i * 140 + int(60 * ((x // 100 + i) % 3))) for x in range(0, w + 100, 100)] + [(w, h)]
            d.polygon(pts, fill=col)
        d.rectangle((0, 0, w - 1, h - 1), outline=(255, 255, 255), width=6)
        d.line((0, 0, w, h), fill=(255, 0, 0), width=4)  # a diagonal across tile seams
        return im
    # a page of small text: readable only when zoomed in
    w, h = 1240, 1754
    im = Image.new("RGB", (w, h), (250, 248, 240))
    d = ImageDraw.Draw(im)
    try:
        f = ImageFont.truetype("arial.ttf", 22)
        big = ImageFont.truetype("arialbd.ttf", 46)
    except OSError:
        f = big = ImageFont.load_default()
    d.text((80, 80), "Context-free grammar", fill=(0, 0, 0), font=big)
    for i in range(46):
        d.text((80, 190 + i * 33), f"{i + 1:02d}. A grammar G = (V, T, P, S) where S is the start symbol, line {i + 1}.", fill=(20, 20, 20), font=f)
    d.rectangle((40, 40, w - 40, h - 40), outline=(0, 0, 0), width=3)
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="+", help="[photo] out.bibp")
    ap.add_argument("--demo")
    ap.add_argument("--long", type=int, default=2560)
    ap.add_argument("--max", type=int, default=BLOB_MAX)
    a = ap.parse_args()
    a.out = a.paths[-1]
    im = demo(a.demo) if a.demo else Image.open(a.paths[0])
    blob = pack(im, a.long, a.max)
    open(a.out, "wb").write(blob)
    print(f"{a.out}: {len(blob)} bytes")


if __name__ == "__main__":
    main()
