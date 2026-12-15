#!/usr/bin/env python3
"""Redraws item icons that were easy to mix up in the inventory (thread
"Catalog unclear item icons", 2026-12-15):

  * dyes (all eight): a small glazed jar of pigment with a drip down the
    front, instead of a recoloured lump that read as a gem (blue dye next to
    azurite, green dye next to jade);
  * milk_bucket: milk heaped over the rim and running down the side, so it is
    not the empty copper bucket at a glance;
  * leather: a tanned sheet with a curled corner and stitching;
  * rabbit_hide: a small soft pelt, cream fur with ears and a white tail tuft
    (it was the leather shape in a lighter brown).

Drawn at 512 px, reduced with premultiplied alpha to 128 px (painted/) and
32 px (blocks/), like the other icon scripts. Only rewrites PNGs: the layers
are already registered in textures.json and painted.json.

    python3 tools/texgen/make_icon_clarity_art.py
"""
import math
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from prepare_icons import bleed, resize_premultiplied, update_json  # noqa: E402
import make_husbandry_art as husbandry  # noqa: E402  (dye ramps)

ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures"))
PAINTED = os.path.join(ASSETS, "painted")
BLOCKS = os.path.join(ASSETS, "blocks")
S = 512

DYES = dict(husbandry.DYES)
DYES["blue"] = ["0c1e5a", "16349a", "2a56d0", "5a86ec", "9ab8f8"]
OUTLINE = (40, 30, 44)
CERAMIC = ["6e6458", "a49888", "d4c8b4", "eee6d4", "fffaf0"]


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def ramp_at(ramp, t):
    t = min(1.0, max(0.0, t)) * (len(ramp) - 1)
    i = min(int(t), len(ramp) - 2)
    a, b = hexc(ramp[i]), hexc(ramp[i + 1])
    f = t - i
    return tuple(int(round(a[k] + (b[k] - a[k]) * f)) for k in range(3))


def shaded_ellipse(img, box, ramp, base=0.55, light=(0.3, 0.28), spread=0.6):
    """An ellipse shaded from the top-left light to a darker rim."""
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    px = img.load()
    for y in range(int(y0), int(y1) + 1):
        for x in range(int(x0), int(x1) + 1):
            nx, ny = (x + 0.5 - (x0 + w / 2)) / (w / 2), (y + 0.5 - (y0 + h / 2)) / (h / 2)
            if nx * nx + ny * ny > 1.0 or not (0 <= x < S and 0 <= y < S):
                continue
            d = math.hypot((x - x0) / w - light[0], (y - y0) / h - light[1])
            px[x, y] = ramp_at(ramp, base + 0.4 - d * spread) + (255,)


def dye_jar(ramp):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # Outline first (body, neck, rim), then the glazed body.
    d.ellipse((92, 182, 420, 488), fill=OUTLINE + (255,))
    d.rounded_rectangle((150, 120, 362, 250), 40, fill=OUTLINE + (255,))
    shaded_ellipse(img, (108, 198, 404, 472), ramp, 0.5)
    # Ceramic rim and the pigment inside it.
    d.rounded_rectangle((166, 134, 346, 236), 30, fill=ramp_at(CERAMIC, 0.75) + (255,))
    d.rounded_rectangle((166, 200, 346, 236), 12, fill=ramp_at(CERAMIC, 0.45) + (255,))
    d.ellipse((182, 142, 330, 196), fill=OUTLINE + (255,))
    shaded_ellipse(img, (192, 148, 320, 190), ramp, 0.62, (0.35, 0.3), 0.5)
    # A drip of pigment running over the rim and down the front.
    d.rounded_rectangle((300, 160, 340, 330), 20, fill=OUTLINE + (255,))
    d.rounded_rectangle((308, 168, 332, 318), 12, fill=ramp_at(ramp, 0.7) + (255,))
    d.ellipse((292, 296, 348, 352), fill=OUTLINE + (255,))
    d.ellipse((300, 304, 340, 344), fill=ramp_at(ramp, 0.7) + (255,))
    # Glaze highlight, top-left.
    d.ellipse((150, 250, 196, 318), fill=(255, 252, 240, 255))
    return img


def milk_bucket():
    img = Image.open(os.path.join(PAINTED, "copper_bucket.png")).convert("RGBA").resize((S, S), Image.LANCZOS)
    d = ImageDraw.Draw(img)
    milk = ["b8bccc", "dcdee8", "f0f0f6", "ffffff"]
    top = 0.30 * S
    # Milk heaped over the rim.
    d.ellipse((S * 0.17, top - 0.12 * S, S * 0.83, top + 0.08 * S), fill=(150, 150, 168, 255))
    shaded_ellipse(img, (S * 0.19, top - 0.10 * S, S * 0.81, top + 0.06 * S), milk, 0.6, (0.3, 0.2), 0.5)
    # Two drips down the front.
    for (x, length, w) in ((0.36, 0.30, 0.07), (0.60, 0.18, 0.06)):
        x0, x1 = S * (x - w / 2), S * (x + w / 2)
        d.rounded_rectangle((x0 - 6, top - 10, x1 + 6, top + length * S + 6), 30, fill=(150, 150, 168, 255))
        d.rounded_rectangle((x0, top - 4, x1, top + length * S), 24, fill=hexc(milk[2]) + (255,))
        d.rectangle((x0 + 6, top, x0 + 14, top + length * S - 20), fill=(255, 255, 255, 255))
    return img


def leather():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    brown = ["3e2210", "6a3c1e", "8e5a30", "b07a46", "d0a06a"]
    sheet = [(70, 120), (420, 80), (450, 380), (120, 440)]
    d.polygon([(x + (12 if x > 256 else -12), y + (12 if y > 256 else -12)) for x, y in sheet], fill=OUTLINE + (255,))
    d.polygon(sheet, fill=ramp_at(brown, 0.55) + (255,))
    d.polygon([(70, 120), (420, 80), (300, 200), (100, 240)], fill=ramp_at(brown, 0.7) + (255,))
    # Curled bottom-right corner showing the paler underside.
    d.polygon([(450, 380), (300, 420), (360, 300)], fill=ramp_at(brown, 0.95) + (255,))
    d.line([(450, 380), (300, 420), (360, 300), (450, 380)], fill=OUTLINE + (255,), width=12)
    # Stitches round the edge.
    for i in range(10):
        t = i / 10
        x, y = 110 + (380 - 110) * t, 150 - 35 * t
        d.line([(x, y), (x + 18, y - 2)], fill=ramp_at(brown, 0.98) + (255,), width=10)
        x, y = 130 + (140 - 130) * t, 170 + 230 * t
        d.line([(x, y), (x + 2, y + 18)], fill=ramp_at(brown, 0.98) + (255,), width=10)
    return img


def rabbit_hide():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    fur = ["6e6050", "a08e76", "c8b496", "e2d2b6", "f6ecda"]
    # Ears, then the round pelt, then the white tail tuft.
    for (x0, x1) in ((150, 230), (282, 362)):
        d.ellipse((x0 - 12, 40, x1 + 12, 270), fill=OUTLINE + (255,))
        d.ellipse((x0, 52, x1, 258), fill=ramp_at(fur, 0.6) + (255,))
        d.ellipse((x0 + 22, 84, x1 - 22, 230), fill=(232, 170, 170, 255))
    d.ellipse((80, 170, 432, 470), fill=OUTLINE + (255,))
    shaded_ellipse(img, (94, 184, 418, 456), fur, 0.5)
    # Fur strokes and a scalloped edge.
    for i in range(14):
        a = i / 14 * math.tau
        x, y = 256 + math.cos(a) * 140, 320 + math.sin(a) * 118
        d.line([(x, y), (x + math.cos(a) * 26, y + math.sin(a) * 22)], fill=ramp_at(fur, 0.15) + (255,), width=10)
    for (x, y) in ((190, 300), (250, 360), (310, 290), (210, 400), (330, 380)):
        d.line([(x, y), (x + 20, y - 24)], fill=ramp_at(fur, 0.95) + (255,), width=10)
    d.ellipse((330, 360, 430, 460), fill=OUTLINE + (255,))
    d.ellipse((342, 372, 418, 448), fill=(255, 252, 246, 255))
    return img


def main():
    icons = {f"{c}_dye": dye_jar(r) for c, r in DYES.items()}
    icons["milk_bucket"] = milk_bucket()
    small = {"leather": leather(), "rabbit_hide": rabbit_hide()}
    for item, img in icons.items():
        a = img.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
        big = resize_premultiplied(img, 128)
        big.save(os.path.join(PAINTED, item + ".png"))
        resize_premultiplied(img, 32).save(os.path.join(BLOCKS, item + ".png"))
        del a
    for item, img in small.items():
        resize_premultiplied(img, 32).save(os.path.join(BLOCKS, item + ".png"))
    update_json(os.path.join(PAINTED, "painted.json"), ["layers", "cutout"], list(icons))
    print(f"wrote {len(icons) + len(small)} icons")


if __name__ == "__main__":
    main()
