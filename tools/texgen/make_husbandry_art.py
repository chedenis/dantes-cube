#!/usr/bin/env python3
"""Art for animal husbandry (workstream J): wool cloth colours, dyes, egg and milk.

  * cloth_<colour> blocks (32px pixel art): cloth_white's three shades mapped
    onto a new five-step palette ramp per colour (added to palette.json), so
    the packer's palette check still holds. Painted 128px versions are the
    painted cloth_white recoloured through the same ramp by luminance.
  * item icons (128px in painted/, 32px in blocks/): the dyes are the painted
    blue dye recoloured; the egg and the milk bucket are drawn here (the milk
    bucket is the painted copper bucket with milk in it).

Idempotent: re-running rewrites the files and re-registers the layers in
blocks/textures.json (cloth layers before the first variant layer, i.e. after
the last registered block; icons appended in content.dcc item order), so it is
also the way to repair textures.json after a merge.
    python3 tools/texgen/make_husbandry_art.py
"""
import json
import math
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from prepare_icons import bleed, resize_premultiplied, update_json  # noqa: E402

ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures"))
PAINTED = os.path.join(ASSETS, "painted")
BLOCKS = os.path.join(ASSETS, "blocks")
SIZE = 128

# New cloth colours (white, red and blue exist). Five steps, dark to light,
# cool shadows and warm highlights like the rest of the palette.
CLOTH = {
    "yellow": ["8a5a0c", "b88414", "dcae22", "f0cc4a", "f8e48c"],
    "pink": ["9c3a64", "c45a86", "e07ea4", "f0a2c0", "f8c8da"],
    "purple": ["3c1a6e", "5c2a98", "7e44bc", "a06cd6", "c49ae8"],
    "green": ["1e4a1c", "2e6a2a", "468c3a", "68ac52", "98cc7c"],
    "black": ["16141c", "24222c", "34323e", "48464f", "605e66"],
}
# Dyes: every wool colour has one (blue_dye exists already).
DYES = {
    "white": ["8c887e", "b8b4aa", "dcd8ce", "f0ede6", "fffdf8"],
    "red": ["4a0410", "8a071c", "ca151c", "e8503c", "ffa080"],
    "yellow": CLOTH["yellow"],
    "pink": CLOTH["pink"],
    "purple": CLOTH["purple"],
    "green": CLOTH["green"],
    "black": ["08080c", "141418", "222228", "34343c", "505058"],
}
ITEMS = ["egg", "milk_bucket"] + [f"{c}_dye" for c in DYES] + ["fried_egg"]


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def ramp_at(ramp, t):
    t = max(0.0, min(1.0, t)) * (len(ramp) - 1)
    i = min(int(t), len(ramp) - 2)
    f = t - i
    a, b = hexc(ramp[i]), hexc(ramp[i + 1])
    return tuple(round(a[k] + (b[k] - a[k]) * f) for k in range(3))


def lum(c):
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def recolour(img, ramp, contrast=1.0):
    img = img.convert("RGBA")
    px = img.load()
    w, h = img.size
    lums = [lum(px[x, y]) for y in range(h) for x in range(w) if px[x, y][3] > 0]
    lo, hi = min(lums), max(lums)
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a == 0:
                continue
            t = (lum((r, g, b)) - lo) / max(1.0, hi - lo)
            t = 0.5 + (t - 0.5) * contrast
            px[x, y] = ramp_at(ramp, t) + (a,)
    return img


def pixel_cloth(ramp):
    """cloth_white's shades, darkest to lightest, become ramp steps 1..3."""
    src = Image.open(os.path.join(BLOCKS, "cloth_white.png")).convert("RGBA")
    texels = [src.getpixel((x, y)) for y in range(src.size[1]) for x in range(src.size[0])]
    shades = sorted({p[:3] for p in texels if p[3] == 255}, key=lum)
    steps = {s: hexc(ramp[min(4, 1 + i)]) for i, s in enumerate(shades)}
    out = src.copy()
    px = out.load()
    for y in range(out.size[1]):
        for x in range(out.size[0]):
            p = px[x, y]
            px[x, y] = steps[p[:3]] + (255,)
    return out


def egg():
    s = SIZE * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    cx, cy, rx, ry = s * 0.5, s * 0.54, s * 0.29, s * 0.37
    ramp = ["9a7a5e", "c8a482", "e8cba8", "f6e4c8", "fff6e8"]
    for y in range(s):
        for x in range(s):
            dx = (x - cx) / rx
            dy = (y - cy) / ry
            # Narrower at the top.
            dx /= 1.0 - 0.18 * max(0.0, -dy)
            d = dx * dx + dy * dy
            if d > 1.0:
                continue
            t = 0.75 - 0.45 * dx - 0.35 * dy - 0.25 * d
            # A few freckles.
            for fx, fy in ((0.15, 0.2), (-0.25, 0.45), (0.35, -0.1), (-0.05, -0.35), (0.3, 0.55)):
                if math.hypot(dx - fx, dy - fy) < 0.06:
                    t -= 0.35
            px[x, y] = ramp_at(ramp, t) + (255,)
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    img.putalpha(img.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return bleed(img)


def fried_egg():
    s = SIZE * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    white = ["c8bfae", "e6dfd0", "f6f1e6", "fffcf4"]
    yolk = ["c47a18", "e8a030", "f8c850", "ffe48a"]
    for y in range(s):
        for x in range(s):
            u, v = x / s - 0.5, y / s - 0.52
            ang = math.atan2(v, u)
            r = 0.36 + 0.05 * math.sin(ang * 3.0) + 0.03 * math.sin(ang * 5.0 + 1.0)
            d = math.hypot(u, v) / r
            if d > 1.0:
                continue
            yd = math.hypot(u + 0.04, v + 0.05) / 0.15
            if yd <= 1.0:
                px[x, y] = ramp_at(yolk, 0.95 - 0.5 * yd + 0.3 * (-(u + 0.04) - (v + 0.05)) / 0.15 * 0.5) + (255,)
            else:
                px[x, y] = ramp_at(white, 0.85 - 0.45 * d - 0.3 * (u + v)) + (255,)
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    img.putalpha(img.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return bleed(img)


def milk_bucket():
    img = Image.open(os.path.join(PAINTED, "copper_bucket.png")).convert("RGBA").resize((SIZE, SIZE), Image.LANCZOS)
    px = img.load()
    milk = ["c8ccd8", "e4e6ee", "f4f4f8", "ffffff"]
    top = 0.30 * SIZE
    for y in range(SIZE):
        for x in range(SIZE):
            ex, ey = (x + 0.5 - SIZE / 2) / (0.30 * SIZE), (y + 0.5 - top) / (0.06 * SIZE)
            d = ex * ex + ey * ey
            if d <= 0.72 and px[x, y][3] > 0:
                px[x, y] = ramp_at(milk, 0.95 - 0.5 * d - 0.2 * ex) + (255,)
    img.putalpha(img.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return bleed(img)


def register_blocks_json():
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    layers = spec["layers"]
    cloth = [f"cloth_{c}" for c in CLOTH]
    for stem in cloth + ITEMS:
        if stem in layers:
            layers.remove(stem)
    # Block layers end where the variant layers begin.
    first_variant = next(i for i, s in enumerate(layers) if s.endswith("_v1"))
    layers[first_variant:first_variant] = cloth
    # Icons for items that are not blocks go after everything, in item id order.
    content = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "data", "content.dcc"))
    order = [ln.split()[1].rstrip("]") for ln in open(content, encoding="utf-8") if ln.startswith("[item ")]
    layers.extend(sorted(ITEMS, key=lambda s: order.index(s) if s in order else 1 << 30))
    for stem in cloth:
        spec["blocks"][stem] = [stem] * 6
    for key in ("cutout", "painted"):
        spec[key] = spec.get(key, []) + [s for s in ITEMS if s not in spec.get(key, [])]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2)
        f.write("\n")

    pal_path = os.path.join(BLOCKS, "palette.json")
    with open(pal_path, encoding="utf-8") as f:
        pal = json.load(f)
    for c, ramp in CLOTH.items():
        pal["ramps"][f"cloth_{c}"] = ramp
    with open(pal_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(pal, f, indent=1)
        f.write("\n")


def main():
    for c, ramp in CLOTH.items():
        pixel_cloth(ramp).save(os.path.join(BLOCKS, f"cloth_{c}.png"))
        white = os.path.join(PAINTED, "cloth_white.png")
        if os.path.exists(white):
            recolour(Image.open(white), ramp, 0.9).convert("RGB").save(os.path.join(PAINTED, f"cloth_{c}.png"))
    icons = {"egg": egg(), "milk_bucket": milk_bucket(), "fried_egg": fried_egg()}
    blue = Image.open(os.path.join(PAINTED, "blue_dye.png"))
    for c, ramp in DYES.items():
        icons[f"{c}_dye"] = recolour(blue, ramp, 1.15)
    for item, img in icons.items():
        img = bleed(img.copy())
        img.save(os.path.join(PAINTED, item + ".png"))
        resize_premultiplied(img, 32).save(os.path.join(BLOCKS, item + ".png"))
    painted_cloth = [f"cloth_{c}" for c in CLOTH if os.path.exists(os.path.join(PAINTED, f"cloth_{c}.png"))]
    update_json(os.path.join(PAINTED, "painted.json"), ["layers"], painted_cloth + list(icons))
    update_json(os.path.join(PAINTED, "painted.json"), ["cutout"], list(icons))
    register_blocks_json()
    print(f"wrote {len(CLOTH)} cloth colours and {len(icons)} icons")


if __name__ == "__main__":
    main()
