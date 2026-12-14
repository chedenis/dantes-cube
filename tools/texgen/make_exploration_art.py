#!/usr/bin/env python3
"""Item icons for the exploration items (workstream P): paper, compass, clock,
map and spyglass.

There are no paintings for these yet, so they are drawn here in the painted
icon style (soft shapes, light from the top left, warm highlights and cool
shadows). Each icon is written at 128px to painted/ and at 32px to blocks/,
then registered in textures.json (item layers, cutout, painted) and
painted.json. Re-running is safe: registration is idempotent.

    python3 tools/texgen/make_exploration_art.py

A real painting later replaces any of these (prepare_icons.py).
"""

import json
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from prepare_icons import bleed, resize_premultiplied, update_json  # noqa: E402

ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures"))
PAINTED = os.path.join(ASSETS, "painted")
BLOCKS = os.path.join(ASSETS, "blocks")
SIZE = 128
S = SIZE * 4  # drawn large, then resized down for soft edges

# Item order matches game/assets/data/content.dcc (icon layers follow item ids).
ITEMS = ["paper", "compass", "clock", "map", "spyglass"]


def c(h, a=255):
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)


def canvas():
    return Image.new("RGBA", (S, S), (0, 0, 0, 0))


def shaded_disc(img, cx, cy, r, dark, mid, light):
    """A disc lit from the top left: dark rim at the bottom right, light at the top left."""
    px = img.load()
    for y in range(int(cy - r) - 1, int(cy + r) + 2):
        for x in range(int(cx - r) - 1, int(cx + r) + 2):
            d = math.hypot(x - cx, y - cy)
            if d > r:
                continue
            t = 0.5 + 0.5 * ((cx - x) + (cy - y)) / (2 * r)  # 1 at the top left
            col = mid
            if t > 0.62:
                col = light
            elif t < 0.38:
                col = dark
            px[x, y] = col


def paper():
    img = canvas()
    d = ImageDraw.Draw(img)
    sheet = [(0.24 * S, 0.14 * S), (0.80 * S, 0.20 * S), (0.76 * S, 0.88 * S), (0.20 * S, 0.82 * S)]
    d.polygon([(x + 0.03 * S, y + 0.03 * S) for x, y in sheet], fill=c("a8946e"))  # shadow side
    d.polygon(sheet, fill=c("f6ecd2"))
    d.polygon([sheet[0], (0.52 * S, 0.17 * S), (0.48 * S, 0.85 * S), sheet[3]], fill=c("fff8e6"))
    for i in range(5):
        y0 = 0.32 + 0.1 * i
        d.line([(0.30 * S, (y0 + 0.006) * S), (0.70 * S, (y0 + 0.045) * S)], fill=c("cbb894"), width=S // 64)
    return img


def compass():
    img = canvas()
    cx = cy = S / 2
    shaded_disc(img, cx, cy, 0.40 * S, c("5b5f6b"), c("9aa0ad"), c("dfe3ea"))  # iron case
    shaded_disc(img, cx, cy, 0.31 * S, c("d9d2c0"), c("f2ecdc"), c("fffaf0"))  # face
    d = ImageDraw.Draw(img)
    for k in range(4):  # tick marks
        a = k * math.pi / 2
        x0, y0 = cx + math.cos(a) * 0.24 * S, cy + math.sin(a) * 0.24 * S
        x1, y1 = cx + math.cos(a) * 0.29 * S, cy + math.sin(a) * 0.29 * S
        d.line([(x0, y0), (x1, y1)], fill=c("6b6455"), width=S // 48)
    # The needle: a red tip toward the top right and a pale tail (never red against green).
    a = -math.pi / 4
    tip = (cx + math.cos(a) * 0.25 * S, cy + math.sin(a) * 0.25 * S)
    tail = (cx - math.cos(a) * 0.25 * S, cy - math.sin(a) * 0.25 * S)
    side = (math.cos(a + math.pi / 2) * 0.05 * S, math.sin(a + math.pi / 2) * 0.05 * S)
    d.polygon([tip, (cx + side[0], cy + side[1]), (cx - side[0], cy - side[1])], fill=c("d6453d"))
    d.polygon([tail, (cx + side[0], cy + side[1]), (cx - side[0], cy - side[1])], fill=c("7f8796"))
    shaded_disc(img, cx, cy, 0.035 * S, c("6b5a2e"), c("b99a4e"), c("f0d68a"))
    return img


def clock():
    img = canvas()
    cx = cy = S / 2
    shaded_disc(img, cx, cy, 0.40 * S, c("8a5a14"), c("d9a531"), c("ffe48a"))  # gold case
    # Face: the day half (sky and sun) on top, the night half (navy and moon) below.
    px = img.load()
    r = 0.30 * S
    for y in range(int(cy - r), int(cy + r) + 1):
        for x in range(int(cx - r), int(cx + r) + 1):
            if math.hypot(x - cx, y - cy) <= r:
                px[x, y] = c("8fd0f5") if y < cy else c("2b3a73")
    d = ImageDraw.Draw(img)
    d.ellipse([cx - 0.09 * S, cy - 0.24 * S, cx + 0.09 * S, cy - 0.06 * S], fill=c("ffd84a"))  # sun
    d.ellipse([cx - 0.07 * S, cy + 0.08 * S, cx + 0.07 * S, cy + 0.22 * S], fill=c("f3f1e6"))  # moon
    d.ellipse([cx - 0.02 * S, cy + 0.06 * S, cx + 0.10 * S, cy + 0.19 * S], fill=c("2b3a73"))  # its shadow
    d.line([(cx - r, cy), (cx + r, cy)], fill=c("8a5a14"), width=S // 64)
    shaded_disc(img, cx, cy - 0.40 * S - 0.01 * S, 0.06 * S, c("8a5a14"), c("d9a531"), c("ffe48a"))  # crown
    return img


def map_icon():
    img = canvas()
    d = ImageDraw.Draw(img)
    lo, hi = 0.14 * S, 0.86 * S
    d.rectangle([lo + 0.03 * S, lo + 0.03 * S, hi + 0.03 * S, hi + 0.03 * S], fill=c("8a7650"))
    d.rectangle([lo, lo, hi, hi], fill=c("e9d9ad"))
    inner = [lo + 0.06 * S, lo + 0.06 * S, hi - 0.06 * S, hi - 0.06 * S]
    d.rectangle(inner, fill=c("6fb1e0"))  # sea
    land = [(0.24, 0.30), (0.46, 0.22), (0.70, 0.30), (0.76, 0.52), (0.62, 0.74), (0.38, 0.72), (0.24, 0.56)]
    d.polygon([(x * S, y * S) for x, y in land], fill=c("8cc56a"))
    hills = [(0.40, 0.36), (0.58, 0.34), (0.64, 0.50), (0.48, 0.58), (0.36, 0.50)]
    d.polygon([(x * S, y * S) for x, y in hills], fill=c("5f9e4a"))
    d.ellipse([0.54 * S, 0.44 * S, 0.62 * S, 0.52 * S], fill=c("fff4d6"))  # you are here
    d.ellipse([0.565 * S, 0.465 * S, 0.595 * S, 0.495 * S], fill=c("d6453d"))
    d.rectangle([lo, lo, hi, hi], outline=c("b39a63"), width=S // 40)
    return img


def spyglass():
    img = canvas()
    d = ImageDraw.Draw(img)
    a = -math.pi / 4  # the eyepiece bottom left, the lens top right
    ux, uy = math.cos(a), math.sin(a)
    nx, ny = -uy, ux

    def tube(t0, t1, w, dark, mid, light):
        cx, cy = S / 2, S / 2
        p0 = (cx + ux * t0 * S, cy + uy * t0 * S)
        p1 = (cx + ux * t1 * S, cy + uy * t1 * S)
        for f, col in ((1.0, dark), (0.66, mid), (0.25, light)):
            hw = w * S * f
            off = (1.0 - f) * w * S  # highlights shift toward the top-left edge
            q = [(p0[0] + nx * (hw - off), p0[1] + ny * (hw - off)), (p1[0] + nx * (hw - off), p1[1] + ny * (hw - off)),
                 (p1[0] - nx * (hw + off * 0.2), p1[1] - ny * (hw + off * 0.2)),
                 (p0[0] - nx * (hw + off * 0.2), p0[1] - ny * (hw + off * 0.2))]
            d.polygon(q, fill=col)

    tube(-0.40, -0.10, 0.07, c("6b2a12"), c("b2552a"), c("e08a4c"))   # eyepiece
    tube(-0.12, 0.20, 0.095, c("6b2a12"), c("b2552a"), c("ffc694"))   # middle
    tube(0.18, 0.40, 0.12, c("6b2a12"), c("b2552a"), c("e08a4c"))     # objective
    end = (S / 2 + ux * 0.40 * S, S / 2 + uy * 0.40 * S)
    r = 0.10 * S
    d.ellipse([end[0] - r, end[1] - r, end[0] + r, end[1] + r], fill=c("4b6e8a"))
    d.ellipse([end[0] - r * 0.5, end[1] - r * 0.7, end[0] + r * 0.1, end[1] - r * 0.1], fill=c("cfe8f5"))
    return img


def finish(img):
    img = img.filter(ImageFilter.GaussianBlur(1.2)).resize((SIZE, SIZE), Image.LANCZOS)
    a = img.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    img.putalpha(a)
    return bleed(img)


def register(stems):
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for key in ("layers", "cutout", "painted"):
        lst = spec.setdefault(key, [])
        for s in stems:
            if s not in lst:
                lst.append(s)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2)
        f.write("\n")
    update_json(os.path.join(PAINTED, "painted.json"), ["layers", "cutout"], stems)


def main():
    makers = {"paper": paper, "compass": compass, "clock": clock, "map": map_icon, "spyglass": spyglass}
    for item in ITEMS:
        img = finish(makers[item]())
        img.save(os.path.join(PAINTED, item + ".png"), optimize=True)
        resize_premultiplied(img, 32).save(os.path.join(BLOCKS, item + ".png"), optimize=True)
    register(ITEMS)
    print(f"wrote {len(ITEMS)} exploration icons")


if __name__ == "__main__":
    main()
