#!/usr/bin/env python3
"""Pixel art for the food plants (docs/food.md, "Melons, pumpkins and sugar
cane"): the sugar cane, melon and pumpkin blocks, the shared melon / pumpkin
stem stages, and item icons for bone meal, melon slices, seeds, sugar, cake and
pumpkin pie.

Same rules as make_food_art.py (whose canvas and shading helpers this uses):
32x32, shared palette, shaded as volumes lit from the top-left with a darker
rim on the shadow side, quantised to ramps that lean cool in the shadows and
warm in the highlights. Plants are full colour, not tinted, like the crops.

    python3 tools/texgen/make_plant_art.py                 # write the PNGs, merge ramps into palette.json
    python3 tools/texgen/make_plant_art.py --sheet OUT.png # also render a contact sheet (needs Pillow)

Run it after gen_block_textures.py (which rewrites palette.json from its own
ramps) and make_food_art.py; it adds its ramps (named plant_*) back.
"""

import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_block_textures as g  # noqa: E402
import make_food_art as f  # noqa: E402
from pngio import write_png  # noqa: E402

N = f.N
OUT_DIR = g.OUT_DIR
hexpal, tone, CUTE = g.hexpal, g.tone, g.CUTE
Canvas, ellipse, capsule, fill = f.Canvas, f.ellipse, f.capsule, f.fill

# ------------------------------------------------------------------ ramps ---
PLANT_RAMPS = {
    # melon rind: deep green with pale stripes
    # (deeper than the CUTE grass so a melon stands out on a lawn)
    "plant_melon": tone(hexpal("0a2410", "103418", "184620", "20582a", "2c6c32", "3c823c"), lift=0.04, sat=1.2, gamma=0.95),
    "plant_melon_stripe": tone(hexpal("3a6a1e", "4e7e26", "64942e", "7caa3a", "98c04c", "b6d66c"), lift=0.04, sat=1.1, gamma=0.95),
    "plant_melon_flesh": tone(hexpal("7a0e1c", "a81a2a", "d0303c", "ec5250", "f87e70", "ffb0a0"), **CUTE),
    "plant_seed": tone(hexpal("140c08", "24160e", "3a2416", "523622"), **CUTE),
    "plant_pumpkin": tone(hexpal("6a2206", "98360a", "c4520e", "e27218", "f49630", "fcbc5c"), **CUTE),
    "plant_pumpkin_seed": tone(hexpal("8a7650", "b09a6c", "d2bc8c", "ead8aa", "f8eccc"), **CUTE),
    "plant_cane": tone(hexpal("2a4a14", "3e661c", "567f26", "70982e", "8cb03c", "aac858"), **CUTE),
    "plant_cane_node": tone(hexpal("4a5a1c", "6a7a2a", "8e9a3c", "b0b856"), **CUTE),
    "plant_stem": tone(hexpal("1e4210", "2c5a18", "3e7420", "548e2a", "70a836", "8ec048"), **CUTE),
    "plant_stem_ripe": tone(hexpal("5a4410", "7c5e16", "9e7a20", "bc962c", "d4b03e", "e8ca5c"), **CUTE),
    "plant_sugar": hexpal("a8b4c8", "c8d2e0", "e2e8f0", "f4f6fa", "ffffff"),
    "plant_powder": hexpal("a8a29a", "c6c0b4", "dcd8cc", "eeeae0", "faf8f2"),
}
R = f.R  # the food canvas looks ramps up here
R.update(PLANT_RAMPS)
R.update({"crop_leaf": g.CROP_LEAF, "oak_bark": g.OAK_BARK, "bone": g.BONE})


def opaque(fn):
    """Fill every texel: fn(x, y) -> (ramp, step)."""
    cv = Canvas()
    for y in range(N):
        for x in range(N):
            ramp, step = fn(x, y)
            cv.set(x, y, ramp, step)
    return cv


def lit(x, y):
    """-1 (bottom right) .. +1 (top left): the face's light gradient."""
    return 1.0 - (x + y) / (N - 1)


def bevel(x, y, s):
    """One step lighter on the top and left edge, one darker on the bottom and right."""
    if x == 0 or y == 0:
        return s + 1
    if x == N - 1 or y == N - 1:
        return s - 1
    return s


# ----------------------------------------------------------------- blocks ---

def melon_side():
    """Dark green rind with wavy pale stripes running top to bottom."""
    def px(x, y):
        wob = round(1.2 * math.sin(y * 0.45 + x * 0.1))
        u = (x + wob) % 8
        stripe = u in (3, 4)
        if stripe:
            return "plant_melon_stripe", bevel(x, y, 1 + (1 if u == 3 else 0))
        return "plant_melon", bevel(x, y, 2 + (1 if u in (1, 2) else 0) - (1 if u == 7 else 0))
    return opaque(px)


def melon_top():
    """Stripes meeting at a small stem scar in the middle."""
    c = 15.5

    def px(x, y):
        dx, dy = x - c, y - c
        a = math.atan2(dy, dx)
        r = math.hypot(dx, dy)
        u = (a / (2 * math.pi) * 8 + r * 0.04) % 1.0
        stripe = 0.35 < u < 0.65
        base = 2
        if r < 2.2:
            return "plant_stem", 2 if dx + dy > 0 else 3
        if stripe:
            return "plant_melon_stripe", bevel(x, y, 1 + (1 if 0.43 < u < 0.57 else 0))
        return "plant_melon", bevel(x, y, base)
    return opaque(px)


def pumpkin_side():
    """Orange with deep ribs every 8 texels, each rib rounded toward the light."""
    def px(x, y):
        u = (x + 2) % 8
        if u == 0:
            s = 1  # the groove
        else:
            # each rib is a small cylinder: lit on its left, darker on its right
            t = (u - 0.5) / 7.0
            s = 4 - round(t * 2.2)
        if y < 2 or y > N - 3:  # the top and bottom curve away
            s -= 1
        return "plant_pumpkin", bevel(x, y, s)
    return opaque(px)


def pumpkin_top():
    """Ribs running in to a stubby brown stalk."""
    c = 15.5

    def px(x, y):
        dx, dy = x - c, y - c
        r = math.hypot(dx, dy)
        if max(abs(dx), abs(dy)) < 2.6:
            s = 3 if dx + dy < 0 else 2
            if max(abs(dx), abs(dy)) > 1.6:
                s -= 1
            return "oak_bark", s
        a = math.atan2(dy, dx)
        u = (a / (2 * math.pi) * 10) % 1.0
        s = 1 if u < 0.12 else 4 - round(u * 2)
        s -= 1 if r > 14 else 0
        return "plant_pumpkin", bevel(x, y, s)
    return opaque(px)


def sugar_cane():
    """Three jointed reeds with a few long leaves (cutout)."""
    rng = random.Random(41)
    cv = Canvas()
    for sx, off in ((6, 3), (15, 0), (24, 6)):
        for y in range(N):
            node = (y + off) % 8 == 0
            for ox in range(3):
                if node:
                    cv.set(sx + ox, y, "plant_cane_node", 3 if ox == 0 else (2 if ox == 1 else 1))
                else:
                    cv.set(sx + ox, y, "plant_cane", 5 if ox == 0 else (4 if ox == 1 else 2))
        for k in range(2):  # leaves from the joints
            y0 = (8 * (k + 1) - off) % N + rng.randint(0, 2)
            side = 1 if (k + sx) % 2 else -1
            x0 = sx + (3 if side > 0 else -1)
            for i in range(7):
                x = x0 + side * i
                y = y0 - i // 2 + (i * i) // 14
                cv.set(x, y, "crop_leaf", 4 if i < 3 else 3)
                if 1 <= i <= 4:
                    cv.set(x, y + 1, "crop_leaf", 2)
    return cv


def fruit_stem(stage):
    """A melon / pumpkin vine: a sprout, then a taller stalk with broad leaves;
    the ripe stem (stage 3) has turned golden and leans over (cutout)."""
    cv = Canvas()
    ripe = stage == 3
    ramp = "plant_stem_ripe" if ripe else "plant_stem"
    height = (6, 12, 18, 22)[stage]
    x = 15.0
    top = (15, N - 1)
    for i in range(height):
        # the ripe stem bows over toward its fruit
        x = 15 + (max(0.0, i - height * 0.45) * 0.45 if ripe else 0.0)
        y = N - 1 - i
        cv.set(int(round(x)), y, ramp, 4 if i % 4 else 3)
        cv.set(int(round(x)) + 1, y, ramp, 2)
        top = (int(round(x)), y)
    # leaves: broad, lobed, alternating sides
    leaves = [(N - 4, -1), (N - 9, 1), (N - 14, -1), (N - 18, 1)][: 1 + stage]
    for y0, side in leaves:
        if y0 < top[1]:
            continue
        rx = 4.2 if stage else 3.0
        cx = 15.5 + side * (rx + 0.5)
        ellipse(cv, cx, y0 - 1, rx, 2.6 if stage else 2.0, "crop_leaf", rot=side * -18, dome=0.6)
        for i in range(4):  # the vein
            cv.set(int(round(15 + side * (1 + i * 1.3))), y0 - 1, "crop_leaf", 1)
    # a curly tendril on the bigger stems
    if stage >= 2:
        tx, ty = top
        for i, (dx, dy) in enumerate(((1, 0), (2, -1), (3, -1), (3, 0), (2, 1))):
            cv.set(tx + 2 + dx, ty + 3 + dy, ramp, 3)
    if ripe:  # a little flower where the fruit set
        tx, ty = top
        for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            cv.set(tx + dx, ty - 1 + dy, "food_butter", 2 if dx + dy < 0 else 1)
        cv.set(tx, ty - 1, "plant_pumpkin", 3)
    return cv


# ------------------------------------------------------------------ items ---

def melon_slice():
    """A wedge: red flesh with black seeds, a pale rind line and a green skin."""
    cv = Canvas()
    cx, cy, r = 16.0, 9.0, 18.0

    def inside(x, y):
        dx, dy = x - cx, y - cy
        if dy <= 0:
            return False
        ang = math.degrees(math.atan2(dy, dx))
        return math.hypot(dx, dy) <= r and 45 <= ang <= 135

    for y in range(N):
        for x in range(N):
            if not inside(x + 0.5, y + 0.5):
                continue
            d = math.hypot(x + 0.5 - cx, y + 0.5 - cy)
            if d > r - 2.2:
                cv.set(x, y, "plant_melon", 1 if x > cx else 2)
            elif d > r - 3.4:
                cv.set(x, y, "plant_melon_stripe", 4)
            else:
                s = 2 + (1 if x < cx - 2 else 0) - (1 if x > cx + 3 else 0) + (1 if d < 7 else 0)
                cv.set(x, y, "plant_melon_flesh", s)
    # outline on the cut edges (shadow side darker)
    for y in range(N):
        for x in range(N):
            c = cv.get(x, y)
            if c and c[0] == "plant_melon_flesh":
                if any(cv.get(x + dx, y + dy) is None for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                    cv.set(x, y, "plant_melon_flesh", 0 if x > cx else 1)
    for sx, sy in ((14, 17), (18, 18), (16, 22), (12, 21), (20, 22), (16, 13)):
        cv.set(sx, sy, "plant_seed", 0)
        cv.set(sx, sy + 1, "plant_seed", 1)
    cv.set(12, 13, "plant_melon_flesh", 4)
    cv.set(13, 13, "plant_melon_flesh", 4)
    return cv


def _seeds(ramp, spots, w=2, h=3):
    cv = Canvas()
    for sx, sy in spots:
        ellipse(cv, sx, sy, w, h, ramp, rot=20, dome=0.5)
    return cv


def melon_seeds():
    return _seeds("plant_seed", ((11, 12), (19, 10), (15, 19), (22, 20), (9, 22)), 1.8, 2.8)


def pumpkin_seeds():
    return _seeds("plant_pumpkin_seed", ((11, 12), (20, 11), (15, 20), (23, 21), (8, 22)), 2.4, 3.4)


def _heap(ramp, sparkle):
    """A small conical heap of powder or crystals."""
    cv = Canvas()
    ellipse(cv, 16, 21, 11, 7.5, ramp, dome=0.7, clip=lambda x, y: y < 27)
    ellipse(cv, 15, 17, 7, 6, ramp, dome=0.7)
    rng = random.Random(7)
    for _ in range(sparkle):
        x, y = rng.randint(8, 23), rng.randint(14, 25)
        if cv.get(x, y):
            cv.set(x, y, ramp, len(R[ramp]) - 1)
    return cv


def bone_meal():
    cv = _heap("plant_powder", 0)
    rng = random.Random(3)
    for _ in range(8):  # coarse bits of bone in the powder
        x, y = rng.randint(9, 23), rng.randint(15, 25)
        if cv.get(x, y) and cv.get(x + 1, y):
            cv.set(x, y, "bone", 4)
            cv.set(x + 1, y, "bone", 3)
    return cv


def sugar():
    """Three sugar cubes, two below and one on top: lit top, mid left, shaded right."""
    cv = Canvas()

    def cube(x0, y0, w=10):
        top = 4
        for y in range(y0, y0 + w + top):
            for x in range(x0, x0 + w + top):
                # a little oblique box: the top face is a parallelogram
                if y < y0 + top:
                    if x0 + (y0 + top - y) <= x < x0 + w + (y0 + top - y):
                        cv.set(x, y, "plant_sugar", 4 if x < x0 + w // 2 + top else 3)
                elif x < x0 + w:
                    cv.set(x, y, "plant_sugar", 2 if (x + y) % 5 else 3)
                elif x < x0 + w + (y0 + w + top - y) and x - (x0 + w) < top - max(0, y - (y0 + w)):
                    cv.set(x, y, "plant_sugar", 1)
        for x in range(x0, x0 + w):  # bottom edge
            cv.set(x, y0 + w + top - 1, "plant_sugar", 1)

    cube(3, 14)
    cube(16, 15)
    cube(10, 4)
    for x, y in ((6, 20), (19, 22), (13, 10)):  # glints
        cv.set(x, y, "plant_sugar", 4)
    return cv


def pumpkin_pie():
    """A round pie seen from above at an angle: crimped crust round an orange filling."""
    cv = Canvas()
    ellipse(cv, 16, 19, 13, 8.5, "food_bread", dome=0.5)  # the dish and crust
    ellipse(cv, 16, 18, 10, 6, "plant_pumpkin", dome=0.4, rim=False, bias=-0.3, gain=0.8)
    for k in range(18):  # crimps along the crust
        a = k / 18 * 2 * math.pi
        x, y = 16 + 11.6 * math.cos(a), 18.8 + 7.4 * math.sin(a)
        cv.set(int(x), int(y), "food_bread", 5 if math.sin(a) < 0 and math.cos(a) < 0.3 else 3)
    for y in range(26, 29):  # the side of the dish
        for x in range(5, 28):
            dx = (x - 16) / 12.5
            if dx * dx < 1 and cv.get(x, y) is None:
                cv.set(x, y, "oak_bark", 2 if x > 16 else 3)
    for x, y in ((11, 16), (12, 16), (12, 15)):  # a glossy highlight
        cv.set(x, y, "plant_pumpkin", 4)
    return cv


def cake():
    """A round frosted cake at an angle: sponge sides, white icing dripping over, a berry on top."""
    cv = Canvas()
    for y in range(15, 27):  # the sponge side
        for x in range(4, 29):
            dx = (x - 16) / 12.5
            if dx * dx < 1:
                cv.set(x, y, "food_crumb", 1 if x > 22 else 2 if x > 16 else 3)
    for x in range(5, 28):  # a jam layer through the middle
        dx = (x - 16) / 12.5
        if dx * dx < 1:
            cv.set(x, 21, "plant_melon_flesh", 2 if x > 16 else 3)
    ellipse(cv, 16, 26, 12.5, 3.5, "food_crumb", dome=0.2, clip=lambda x, y: y >= 26)  # rounded base
    ellipse(cv, 16, 15, 12.5, 6.5, "plant_sugar", dome=0.4, bias=0.2)  # the iced top
    for x, d in ((6, 3), (9, 2), (12, 4), (15, 2), (19, 3), (22, 2), (25, 3)):  # drips down the side
        for y in range(19, 19 + d):
            cv.set(x, y, "plant_sugar", 2 if x > 16 else 3)
    ellipse(cv, 16, 12, 2.6, 2.4, "plant_melon_flesh", dome=0.8)  # a berry on top
    cv.set(15, 11, "plant_melon_flesh", 5)
    return cv


BLOCK_LAYERS = {
    "sugar_cane": sugar_cane,
    "melon_side": melon_side,
    "melon_top": melon_top,
    "pumpkin_side": pumpkin_side,
    "pumpkin_top": pumpkin_top,
    "fruit_stem": lambda: fruit_stem(0),
    "fruit_stem_1": lambda: fruit_stem(1),
    "fruit_stem_2": lambda: fruit_stem(2),
    "fruit_stem_3": lambda: fruit_stem(3),
}
ICONS = {
    "bone_meal": bone_meal,
    "melon_slice": melon_slice,
    "melon_seeds": melon_seeds,
    "pumpkin_seeds": pumpkin_seeds,
    "sugar": sugar,
    "pumpkin_pie": pumpkin_pie,
    "cake": cake,
}
CUTOUT = ["sugar_cane", "fruit_stem", "fruit_stem_1", "fruit_stem_2", "fruit_stem_3"] + list(ICONS)


# ------------------------------------------------------------------ output ---

def merge_palette():
    path = os.path.join(OUT_DIR, "palette.json")
    with open(path, encoding="utf-8") as fh:
        data = json.load(fh)
    for name, ramp in PLANT_RAMPS.items():
        data["ramps"][name] = ["%02x%02x%02x" % c for c in ramp]
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(json.dumps(data, indent=1) + "\n")


def render_all():
    return {stem: fn().rgba() for stem, fn in list(BLOCK_LAYERS.items()) + list(ICONS.items())}


def sheet(path, images):
    from PIL import Image, ImageDraw

    S = 6
    cell = N * S
    pad = 14
    names = list(images)
    cols = 5
    rows = (len(names) + cols - 1) // cols
    W = cols * (cell + pad) + pad
    H = rows * (cell + pad + 14) + pad + 120
    out = Image.new("RGBA", (W, H), (70, 84, 100, 255))
    d = ImageDraw.Draw(out)

    def img(px, scale):
        im = Image.new("RGBA", (N, N))
        im.putdata([c for row in px for c in row])
        return im.resize((N * scale, N * scale), Image.NEAREST)

    for i, n in enumerate(names):
        x, y = pad + (i % cols) * (cell + pad), pad + (i // cols) * (cell + pad + 14)
        d.rectangle([x, y, x + cell - 1, y + cell - 1], fill=(92, 108, 126, 255))
        out.alpha_composite(img(images[n], S), (x, y))
        d.text((x, y + cell + 1), n, fill=(240, 240, 240, 255))
    y0 = pad + rows * (cell + pad + 14)
    # tiled blocks (3x3) and the icons at hotbar size
    for k, n in enumerate(("melon_side", "pumpkin_side")):
        for ty in range(3):
            for tx in range(3):
                out.alpha_composite(img(images[n], 1), (pad + k * 110 + tx * N, y0 + ty * N))
    for i, n in enumerate(ICONS):
        out.alpha_composite(img(images[n], 2), (pad + 240 + i * 70, y0 + 10))
    out.save(path)


def main(argv):
    images = render_all()
    for stem, px in images.items():
        write_png(os.path.join(OUT_DIR, stem + ".png"), px)
    merge_palette()
    print(f"wrote {len(images)} textures and merged {len(PLANT_RAMPS)} ramps into palette.json")
    if "--sheet" in argv:
        sheet(argv[argv.index("--sheet") + 1], images)


if __name__ == "__main__":
    main(sys.argv)
