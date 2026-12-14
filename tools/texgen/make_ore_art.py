#!/usr/bin/env python3
"""Painted-set art for the later ores (copper, azurite, jade) and their items.

There are no Midjourney paintings for these yet, so this derives them from
art that exists, in the painted style:

  * painted ore layers (128px): the painted host rock (stone or deepstone)
    with the ore lumps of the 32px pixel-art layer laid over it, smoothly
    upscaled, so an ore block shows the same rock as the wall around it;
  * item icons: Ches's painted iron ingot, garnet and coal recoloured through
    a ramp by luminance (copper ingot, azurite, jade, blue dye), plus a
    painted-looking copper bucket drawn here. Each icon is written at 128px
    to painted/ and at 32px to blocks/, and listed like prepare_icons.py does.

Run after gen_block_textures.py has written the 32px ore layers:
    python3 tools/texgen/make_ore_art.py
A real painting later replaces any of these (prepare_icons.py / prepare_painted.py).
"""

import json
import math
import os
import sys

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from prepare_icons import bleed, resize_premultiplied, update_json  # noqa: E402

ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures"))
PAINTED = os.path.join(ASSETS, "painted")
BLOCKS = os.path.join(ASSETS, "blocks")
SIZE = 128

ORES = {"copper_ore": "stone", "azurite_ore": "deepstone", "jade_ore": "stone"}

# Dark -> light ramps for recolouring (warm highlights, cool shadows).
RAMPS = {
    "copper": ["2a0e06", "6b2a12", "b2552a", "e08a4c", "ffc694", "fff0de"],
    "azurite": ["070b2e", "15287a", "2449b8", "4a7ce6", "9cbcff", "eef4ff"],
    "jade": ["06261a", "125a37", "238a55", "4fbf7d", "a6ecbe", "f0fff4"],
    "dye": ["0b1648", "1c3594", "2f58cc", "5a8af0", "a8c6ff", "f2f6ff"],
}
ICONS = {  # item: (source painted icon, ramp, contrast)
    "copper_ingot": ("iron_ingot", "copper", 1.05),
    "azurite": ("garnet", "azurite", 1.0),
    "jade": ("garnet", "jade", 0.8),  # polished: smoothed and squashed below (shape differs from garnet)
    "blue_dye": ("coal", "dye", 1.25),
}


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def ramp_at(ramp, t):
    t = max(0.0, min(1.0, t)) * (len(ramp) - 1)
    i = min(int(t), len(ramp) - 2)
    f = t - i
    a, b = hexc(ramp[i]), hexc(ramp[i + 1])
    return tuple(round(a[k] + (b[k] - a[k]) * f) for k in range(3))


def recolour(img, ramp, contrast):
    img = img.convert("RGBA")
    px = img.load()
    w, h = img.size
    lums = [0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2] for c in (px[x, y] for y in range(h) for x in range(w)) if c[3] > 0]
    lo, hi = min(lums), max(lums)
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a == 0:
                continue
            t = (0.2126 * r + 0.7152 * g + 0.0722 * b - lo) / max(1.0, hi - lo)
            t = 0.5 + (t - 0.5) * contrast
            px[x, y] = ramp_at(RAMPS[ramp], t) + (a,)
    return img


def painted_ore(ore, host):
    rock = Image.open(os.path.join(PAINTED, host + ".png")).convert("RGBA")
    small = Image.open(os.path.join(BLOCKS, ore + ".png")).convert("RGBA")
    base = Image.open(os.path.join(BLOCKS, host + ".png")).convert("RGBA")
    # Lump mask: texels where the 32px ore layer differs from its host rock.
    mask = Image.new("L", small.size, 0)
    mp, sp, bp = mask.load(), small.load(), base.load()
    for y in range(small.size[1]):
        for x in range(small.size[0]):
            if sum(abs(sp[x, y][k] - bp[x, y][k]) for k in range(3)) > 24:
                mp[x, y] = 255
    # Tile 3x3 before scaling and blurring so the lumps wrap seamlessly.
    def tiled(im):
        t = Image.new(im.mode, (im.size[0] * 3, im.size[1] * 3))
        for j in range(3):
            for i in range(3):
                t.paste(im, (i * im.size[0], j * im.size[1]))
        return t
    k = SIZE // small.size[0]
    big_mask = tiled(mask).resize((SIZE * 3, SIZE * 3), Image.BICUBIC).filter(ImageFilter.GaussianBlur(k * 0.6))
    big_mask = big_mask.point(lambda v: max(0, min(255, (v - 70) * 3)))
    big_ore = tiled(small).resize((SIZE * 3, SIZE * 3), Image.LANCZOS).filter(ImageFilter.GaussianBlur(k * 0.35))
    box = (SIZE, SIZE, SIZE * 2, SIZE * 2)
    big_mask, big_ore = big_mask.crop(box), big_ore.crop(box)
    # Soft shadow under the lumps (light from the top-left), then the lumps.
    shadow = big_mask.filter(ImageFilter.GaussianBlur(k * 0.5)).point(lambda v: v * 0.45)
    out = rock.copy()
    dark = Image.new("RGBA", rock.size, (12, 10, 18, 255))
    sh = Image.new("L", rock.size, 0)
    sh.paste(shadow, (k // 2, k // 2))
    out = Image.composite(dark, out, sh)
    out = Image.composite(big_ore, out, big_mask)
    return out.convert("RGB")


def polished(img):
    """A smooth oval cabochon from a faceted gem: blurred facets, squashed to 3/4 height.
    Jade must not read as a green garnet (red and green look alike to many players)."""
    a = img.getchannel("A")
    rgb = bleed(img.copy()).convert("RGB").filter(ImageFilter.GaussianBlur(5))
    out = rgb.convert("RGBA")
    out.putalpha(a)
    w, h = out.size
    squashed = out.resize((w, h * 3 // 4), Image.LANCZOS)
    canvas = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    canvas.paste(squashed, (0, h // 8))
    # a soft highlight at the top-left keeps it glossy
    px = canvas.load()
    for y in range(h):
        for x in range(w):
            r, g, b, al = px[x, y]
            if al == 0:
                continue
            d = math.hypot((x - w * 0.36) / (w * 0.16), (y - h * 0.36) / (h * 0.09))
            if d < 1.0:
                f = 0.55 * (1 - d)
                px[x, y] = (round(r + (240 - r) * f), round(g + (255 - g) * f), round(b + (244 - b) * f), al)
    a = canvas.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    canvas.putalpha(a)
    return canvas


def copper_bucket():
    s = SIZE * 4  # draw large, then resize down for soft edges
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    top, bot = 0.30 * s, 0.86 * s
    for y in range(s):
        for x in range(s):
            fy = (y - top) / (bot - top)
            if 0.0 <= fy <= 1.0:
                half = (0.30 - 0.07 * fy) * s
                dx = (x - s / 2) / half
                if abs(dx) <= 1.0:
                    # round body: lit from the top-left, rim band, darker base band
                    t = 0.62 - 0.38 * dx + 0.18 * (1 - fy) - 0.12 * dx * dx
                    if fy < 0.07:
                        t += 0.2
                    elif 0.62 < fy < 0.68:
                        t -= 0.25
                    if fy > 0.94:
                        t -= 0.3
                    px[x, y] = ramp_at(RAMPS["copper"], t) + (255,)
            # inside of the open top: an ellipse
            ex, ey = (x - s / 2) / (0.30 * s), (y - top) / (0.06 * s)
            if ex * ex + ey * ey <= 1.0:
                inner = ex * ex + ey * ey <= 0.72
                px[x, y] = ramp_at(RAMPS["copper"], 0.18 if inner else 0.8) + (255,)
            # handle: an arc above the bucket
            hx, hy = (x - s / 2) / (0.27 * s), (y - top) / (0.24 * s)
            r = math.hypot(hx, hy)
            if hy < 0 and 0.93 <= r <= 1.04 and px[x, y][3] == 0:
                px[x, y] = ramp_at(RAMPS["copper"], 0.35 + 0.3 * (1 - hy)) + (255,)
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    a = img.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    img.putalpha(a)
    return bleed(img)


def main():
    for ore, host in ORES.items():
        painted_ore(ore, host).save(os.path.join(PAINTED, ore + ".png"))
    icons = {}
    for item, (src, ramp, contrast) in ICONS.items():
        icons[item] = recolour(Image.open(os.path.join(PAINTED, src + ".png")), ramp, contrast)
    icons["jade"] = polished(icons["jade"])
    icons["copper_bucket"] = copper_bucket()
    for item, img in icons.items():
        img = bleed(img.copy())
        img.save(os.path.join(PAINTED, item + ".png"))
        resize_premultiplied(img, 32).save(os.path.join(BLOCKS, item + ".png"))
    update_json(os.path.join(PAINTED, "painted.json"), ["layers"], list(ORES) + list(icons))
    update_json(os.path.join(PAINTED, "painted.json"), ["cutout"], list(icons))
    print(f"wrote {len(ORES)} painted ores and {len(icons)} icons")


if __name__ == "__main__":
    main()
