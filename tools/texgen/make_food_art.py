#!/usr/bin/env python3
"""Pixel art for food and hunger: food item icons, the campfire block and the
HUD food-bar icon.

Everything is 32x32 pixel art in the shared palette (like `apple`): each
shape is shaded as a smooth volume lit from the top-left, then quantised to
its ramp, with a darker rim on the shadow side so it reads at small sizes.
Raw meats are pink and red, cooked ones browned; raw and cooked also differ
in value, not just hue (colourblind-safe).

    python3 tools/texgen/make_food_art.py                 # write the PNGs, merge ramps into palette.json
    python3 tools/texgen/make_food_art.py --sheet OUT.png # also render a contact sheet (needs Pillow)
    python3 tools/texgen/make_food_art.py --hud-cpp       # print the food-bar icon as C++ for combat_hud.cpp

gen_block_textures.py rewrites palette.json from its own ramps; run this
script after it so the food ramps (named food_*) are added back.

Campfire: `campfire_side` keeps all of its picture in the bottom 14 rows
(7/16 of the face), so a box about 7/16 m tall (planar uvs: sides sample the
bottom rows) or a Cross sprite both show the whole fire at the right height.
`campfire_top` is the pile seen from above, for a box's +Y face.
"""

import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_block_textures as g  # noqa: E402
from pngio import write_png  # noqa: E402

N = 32
OUT_DIR = g.OUT_DIR
hexpal, tone, CUTE = g.hexpal, g.tone, g.CUTE

# ------------------------------------------------------------------ ramps ---
# Dark -> light, cool shadows and warm highlights (hexpal), bright overworld tone.
FOOD_RAMPS = {
    "food_raw_red": tone(hexpal("4a0c16", "7c1626", "a82a3a", "d04a56", "ec7c80", "f8b0aa"), **CUTE),
    "food_raw_pink": tone(hexpal("6a2a30", "9a4450", "c66470", "e08a90", "f0b0ae", "fad4cc"), **CUTE),
    "food_raw_dark": tone(hexpal("3c0c14", "621a24", "882a32", "ac4246", "c86660", "e09486"), **CUTE),
    "food_skin": tone(hexpal("7a5450", "a87870", "cc9c8e", "e4bcaa", "f2d6c2", "fcece0"), **CUTE),
    "food_fat": tone(hexpal("8a6a64", "b8958c", "d8b8aa", "ecd4c4", "f8eade", "fff8f0"), **CUTE),
    "food_seared": tone(hexpal("2a1208", "4a2010", "6e3418", "934d24", "b66c34", "d49050"), **CUTE),
    "food_roast": tone(hexpal("4a2208", "7a3e10", "a8601c", "cc8430", "e4a84c", "f4cc7a"), **CUTE),
    "food_mahogany": tone(hexpal("2c0c08", "4e1a0e", "742c14", "9a4420", "bc6430", "d88c48"), **CUTE),
    "food_fish": tone(hexpal("1e3248", "34526c", "507490", "7a9cb2", "a8c4d2", "dcecf0"), **CUTE),
    "food_crab_raw": tone(hexpal("10202a", "1c3440", "2a4a52", "3c6062", "567a74", "7c9a8c"), **CUTE),
    "food_crab": tone(hexpal("5a0c08", "92200e", "c43c16", "e8622a", "f8944c", "ffc884"), **CUTE),
    "food_bread": tone(hexpal("5a2c0c", "8a4a16", "b46e24", "d49238", "ecb858", "f8dc94"), **CUTE),
    "food_crumb": tone(hexpal("b49060", "d0ae78", "e4c890", "f2dcaa", "faecc8"), **CUTE),
    "food_potato": tone(hexpal("3e2614", "5c3a1e", "7c5228", "9a6c38", "b48a4c", "cca868"), **CUTE),
    "food_butter": tone(hexpal("b88a10", "e0b424", "f4d64c", "fcee94"), **CUTE),
    "food_stew": tone(hexpal("4a1a08", "74300e", "9c4a16", "c06a24", "dc8c3a", "f0b060"), **CUTE),
    "food_carrot": tone(hexpal("8a2c04", "c4500a", "ec7a18", "fca848"), **CUTE),
    "food_herb": tone(hexpal("1c4a14", "2e7020", "48982c", "74c040"), **CUTE),
    "food_steam": hexpal("c8ccd4", "e0e4ea", "f4f6f8", shift=False),
}
R = dict(FOOD_RAMPS)
R.update({"apple": g.APPLE, "gold": g.GOLD, "bone": g.BONE, "oak_bark": g.OAK_BARK, "oak_wood": g.OAK_WOOD,
          "oak_leaf": g.OAK_LEAF, "flame": g.FLAME, "ember": g.EMBER})

# ---------------------------------------------------------------- canvas ---
L = (-0.52, -0.62, 0.59)  # light from the top-left, toward the viewer
_LN = math.sqrt(sum(c * c for c in L))
L = tuple(c / _LN for c in L)


class Canvas:
    """Texels are (ramp name, step) or None (see-through)."""

    def __init__(self):
        self.px = [[None] * N for _ in range(N)]

    def set(self, x, y, ramp, step):
        if 0 <= x < N and 0 <= y < N:
            n = len(R[ramp])
            self.px[y][x] = (ramp, max(0, min(n - 1, int(step))))

    def get(self, x, y):
        return self.px[y][x] if 0 <= x < N and 0 <= y < N else None

    def rgba(self):
        return [[(0, 0, 0, 0) if c is None else R[c[0]][c[1]] + (255,) for c in row] for row in self.px]


def level(nx, ny, nz, ramp, bias=0.0, gain=1.0):
    i = nx * L[0] + ny * L[1] + nz * L[2]
    t = max(0.0, min(1.0, (i + 0.2) / 1.15 * gain + bias))
    return int(round(t * (len(R[ramp]) - 1)))


def fill(cv, inside, normal, ramp, bias=0.0, gain=1.0, rim=True, step_fn=None):
    """Shade every texel where inside(x, y) (texel centres) with normal(x, y)."""
    mask = set()
    for y in range(N):
        for x in range(N):
            if inside(x + 0.5, y + 0.5):
                mask.add((x, y))
    for (x, y) in mask:
        nx, ny, nz = normal(x + 0.5, y + 0.5)
        s = level(nx, ny, nz, ramp, bias, gain)
        if step_fn:
            s = step_fn(x, y, s)
        if rim and any((x + dx, y + dy) not in mask for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
            shadow = nx * L[0] + ny * L[1] < 0.05
            s = min(s, 0 if shadow else 1) if shadow else min(s, 2)
        cv.set(x, y, ramp, s)
    return mask


def ellipse(cv, cx, cy, rx, ry, ramp, rot=0.0, dome=1.0, clip=None, **kw):
    c, s = math.cos(math.radians(rot)), math.sin(math.radians(rot))

    def local(x, y):
        dx, dy = x - cx, y - cy
        return (dx * c + dy * s) / rx, (-dx * s + dy * c) / ry

    def inside(x, y):
        u, v = local(x, y)
        return u * u + v * v <= 1.0 and (clip is None or clip(x, y))

    def normal(x, y):
        u, v = local(x, y)
        r2 = min(0.999, u * u + v * v)
        nz = math.sqrt(1 - r2) ** dome
        # back to screen space
        nx, ny = u * c - v * s, u * s + v * c
        ln = math.sqrt(nx * nx + ny * ny + nz * nz)
        return nx / ln, ny / ln, nz / ln

    return fill(cv, inside, normal, ramp, **kw)


def capsule(cv, ax, ay, bx, by, r, ramp, **kw):
    def closest(x, y):
        vx, vy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((x - ax) * vx + (y - ay) * vy) / (vx * vx + vy * vy or 1)))
        return x - (ax + t * vx), y - (ay + t * vy)

    def inside(x, y):
        dx, dy = closest(x, y)
        return dx * dx + dy * dy <= r * r

    def normal(x, y):
        dx, dy = closest(x, y)
        u, v = dx / r, dy / r
        nz = math.sqrt(max(0.001, 1 - u * u - v * v))
        return u, v, nz

    return fill(cv, inside, normal, ramp, **kw)


def line(cv, pts, ramp, step):
    for (x, y) in pts:
        cv.set(x, y, ramp, step)


def recolour(cv, mask, ramp, delta=0, cond=None):
    for (x, y) in mask:
        c = cv.get(x, y)
        if c and (cond is None or cond(x, y)):
            n = len(R[ramp])
            frac = c[1] / (len(R[c[0]]) - 1)
            cv.set(x, y, ramp, round(frac * (n - 1)) + delta)


def darken(cv, x, y, by=1):
    c = cv.get(x, y)
    if c:
        cv.set(x, y, c[0], c[1] - by)


# ------------------------------------------------------------------ items ---

def steak(cooked):
    cv = Canvas()
    meat, fat = ("food_seared", "food_roast") if cooked else ("food_raw_red", "food_fat")
    m = ellipse(cv, 16, 17, 13, 9.5, meat, rot=-18, dome=0.45)
    # fat cap along the upper-right edge
    c, s = math.cos(math.radians(-18)), math.sin(math.radians(-18))
    for (x, y) in m:
        dx, dy = x + 0.5 - 16, y + 0.5 - 17
        u, v = (dx * c + dy * s) / 13, (-dx * s + dy * c) / 9.5
        if u * u + v * v > 0.62 and v < -0.1 and u > -0.55:
            recolour(cv, [(x, y)], fat, 0)
    # marrow bone
    ellipse(cv, 11, 18, 3.2, 3.0, "bone", dome=0.6)
    for (x, y) in ((11, 18), (10, 18), (11, 17), (10, 17)):
        cv.set(x, y, "food_raw_dark" if not cooked else "food_mahogany", 2 if not cooked else 1)
    if cooked:  # grill marks
        for k in range(-3, 4):
            for t in range(-14, 15):
                x, y = 17 + k * 6 + t // 3, 17 + t
                if (x, y) in m and cv.get(x, y)[0] == meat:
                    cv.set(x, y, meat, 0)
    else:  # marbling
        for (x0, y0, dx, dy, n) in ((19, 14, 1, 1, 4), (22, 19, 1, -1, 3), (15, 22, 1, 0, 3), (24, 15, 0, 1, 2)):
            for i in range(n):
                x, y = x0 + dx * i, y0 + dy * (i // 2 if dx else i)
                if (x, y) in m and cv.get(x, y)[0] == meat:
                    cv.set(x, y, "food_fat", 3)
    return cv


def haunch(cooked):
    """A rabbit leg: rounded haunch with the bone end showing."""
    cv = Canvas()
    meat = "food_roast" if cooked else "food_raw_pink"
    capsule(cv, 20, 11, 26.5, 4.5, 1.8, "bone")
    for (cx, cy) in ((25.2, 3.6), (27.6, 6.0)):
        ellipse(cv, cx, cy, 2.3, 2.3, "bone", dome=0.8)
    m = ellipse(cv, 13.5, 19, 10, 7.5, meat, rot=-42, dome=0.8)
    if cooked:
        for (x, y) in ((9, 14), (10, 14), (9, 15), (8, 16)):  # glossy highlight
            if (x, y) in m:
                cv.set(x, y, meat, 5)
        for (x, y) in m:  # browned crisp edge toward the shadow
            if x + y > 38 and cv.get(x, y)[1] > 1:
                darken(cv, x, y)
    else:
        for (x, y) in ((10, 15), (9, 16), (11, 15)):
            cv.set(x, y, meat, 5)
        for i in range(5):  # sinew line
            x, y = 12 + i, 23 - i
            if (x, y) in m:
                cv.set(x, y, "food_fat", 3)
    return cv


def tbone(cooked):
    """Beef: a broad T-bone steak, the bone's T across one side, fat on the rim."""
    cv = Canvas()
    meat, fat = ("food_seared", "food_roast") if cooked else ("food_raw_red", "food_fat")
    m = ellipse(cv, 16, 16.5, 13.5, 10.5, meat, rot=12, dome=0.4)
    for (x, y) in m:  # fat rim on the lower-right edge
        dx, dy = x + 0.5 - 16, y + 0.5 - 16.5
        if (dx / 13.5) ** 2 + (dy / 10.5) ** 2 > 0.72 and dx + dy > 2:
            recolour(cv, [(x, y)], fat, 0)
    # the T: a stem down the middle and a bar along the top
    capsule(cv, 14, 9, 13, 23, 1.3, "bone", rim=False)
    capsule(cv, 8, 10.5, 21, 8, 1.2, "bone", rim=False)
    if cooked:  # grill marks, cut short by the bone
        for k in range(-2, 3):
            for t in range(-11, 12):
                x, y = 19 + k * 5 + t // 3, 16 + t
                if (x, y) in m and cv.get(x, y)[0] == meat:
                    cv.set(x, y, meat, 0)
    else:  # marbling either side of the bone
        for (x0, y0, dx, dy, n) in ((19, 13, 1, 1, 4), (22, 19, 1, -1, 3), (6, 18, 1, 0, 3), (9, 21, 1, 0, 2)):
            for i in range(n):
                x, y = x0 + dx * i, y0 + dy * (i // 2 if dx else i)
                if (x, y) in m and cv.get(x, y)[0] == meat:
                    cv.set(x, y, "food_fat", 3)
    return cv


def chop(cooked):
    """Mutton: a rib chop, a round eye of meat in a thick fat collar on a long rib bone."""
    cv = Canvas()
    meat = "food_roast" if cooked else "food_raw_dark"
    fat = "food_crumb" if cooked else "food_fat"
    capsule(cv, 17, 14, 27, 4, 1.6, "bone")  # the rib
    ellipse(cv, 26.5, 4.5, 2.2, 2.2, "bone", dome=0.8)
    ellipse(cv, 13, 19, 11, 9, fat, rot=-30, dome=0.6)
    m = ellipse(cv, 12, 20, 7.5, 6, meat, rot=-30, dome=0.8)
    if cooked:
        for (x, y) in m:  # browned crust toward the shadow
            if x + y > 36:
                darken(cv, x, y)
        for (x, y) in ((8, 17), (9, 17), (8, 18)):
            if (x, y) in m:
                cv.set(x, y, meat, 5)
    else:
        for (x, y) in ((8, 17), (9, 17), (8, 18)):
            if (x, y) in m:
                cv.set(x, y, meat, 5)
        for i in range(4):  # a vein of fat through the eye
            x, y = 10 + i, 22 - i // 2
            if (x, y) in m:
                cv.set(x, y, "food_fat", 3)
    return cv


def chicken(cooked):
    """Whole bird, drumsticks up."""
    cv = Canvas()
    meat = "food_roast" if cooked else "food_skin"
    body = ellipse(cv, 16, 21, 11.5, 8, meat, dome=0.8)
    for side in (-1, 1):
        capsule(cv, 16 + side * 10, 7, 16 + side * 12.5, 2.6, 1.3, "bone")
        ellipse(cv, 16 + side * 12.5 - 1.2, 1.9, 1.5, 1.5, "bone", dome=0.8)
        ellipse(cv, 16 + side * 12.5 + 1.2, 2.3, 1.5, 1.5, "bone", dome=0.8)
        ellipse(cv, 16 + side * 8.5, 12, 3.8, 5.6, meat, rot=side * 32, dome=0.9)
    for (x, y) in body:  # breast-bone crease
        if abs(x + 0.5 - 16) < 0.6 and 14 <= y <= 22 and cv.get(x, y)[1] > 1:
            darken(cv, x, y)
    hl = ((10, 17), (11, 16), (12, 16), (10, 18), (13, 16))
    for (x, y) in hl:
        cv.set(x, y, meat, 5)
    if not cooked:  # goose-bump dots
        for (x, y) in ((18, 18), (21, 20), (14, 23), (19, 24), (23, 17)):
            if cv.get(x, y):
                cv.set(x, y, "food_raw_pink", 3)
    return cv


def duck(cooked):
    """Whole bird in profile: long body, neck stub and a pointed tail."""
    cv = Canvas()
    meat = "food_mahogany" if cooked else "food_raw_dark"
    skin = "food_mahogany" if cooked else "food_raw_pink"
    b = -0.12 if cooked else 0.0
    capsule(cv, 9, 17, 6, 10.5, 3.0, skin, bias=b)
    body = ellipse(cv, 17, 19, 12.5, 8, meat, rot=-6, dome=0.8, bias=b)
    # pointed tail
    def tail(x, y):
        return 26 <= x <= 31 and abs(y - (15.5 - (x - 26) * 0.5)) <= 3.2 - (x - 26) * 0.55
    fill(cv, tail, lambda x, y: (0.4, -0.3, 0.85), meat, bias=b)
    ellipse(cv, 20, 21, 5.5, 4.0, skin if not cooked else meat, rot=-20, dome=0.9, bias=b)  # leg
    capsule(cv, 24.5, 23.5, 27.5, 26.5, 1.3, "bone")
    for (x, y) in ((11, 15), (12, 14), (13, 14), (14, 14), (10, 16)):
        cv.set(x, y, meat, 5)
    if not cooked:
        for (x, y) in body:  # pale skin over the back
            if cv.get(x, y)[0] == meat and y < 15 and cv.get(x, y)[1] >= 2:
                cv.set(x, y, "food_raw_pink", cv.get(x, y)[1])
    return cv


def fish(cooked, salmon=False):
    cv = Canvas()
    ramp = "food_roast" if cooked else "food_fish"
    if salmon:  # pink flesh raw, deep mahogany cooked (darker than cooked fish)
        ramp = "food_mahogany" if cooked else "food_raw_pink"
    # tail fan
    def tail(x, y):
        return 23 <= x <= 30 and abs(y - 17) <= 1.0 + (x - 23) * 0.95 and not (x > 28 and abs(y - 17) < 1.5)
    fill(cv, tail, lambda x, y: (0.35, (y - 17) / 8, 0.8), ramp, bias=-0.1)

    def body(x, y):
        t = (x - 3) / 22.0
        if not 0 <= t <= 1:
            return False
        half = 7.5 * math.sin(math.pi * t ** 0.8) + 0.3
        return abs(y - 17) <= half

    def bnormal(x, y):
        t = max(0.01, min(0.99, (x - 3) / 22.0))
        half = 7.5 * math.sin(math.pi * t ** 0.8) + 0.3
        v = (y - 17) / half
        u = (t - 0.45) * 0.9
        nz = math.sqrt(max(0.01, 1 - v * v * 0.85 - u * u))
        return u, v, nz

    b = fill(cv, body, bnormal, ramp)
    # dorsal fin
    for i in range(6):
        for j in range(3 - i // 2):
            cv.set(13 + i, 9 - j + i // 3, ramp, 1 if not cooked else 2)
    if cooked:
        for (x, y) in b:  # grill marks
            if (x + y) % 6 == 0 and 6 < x < 23 and cv.get(x, y)[1] > 1:
                cv.set(x, y, "food_seared", 1)
        eye = ("food_fat", 5)
    else:
        for (x, y) in b:  # pale belly
            if y >= 19 and cv.get(x, y)[0] == ramp and cv.get(x, y)[1] >= 2:
                cv.set(x, y, ramp, min(5, cv.get(x, y)[1] + 1))
        for x in range(8, 22):  # lateral stripe (silver on salmon)
            stripe = ("food_fish", 4) if salmon else ("food_raw_pink", 3)
            cv.set(x, 17, *stripe) if (x, 17) in b and x % 3 else None
        eye = ("food_crab_raw", 0)
    ellipse(cv, 8, 15, 1.6, 1.6, eye[0], rim=False, step_fn=lambda x, y, s: eye[1])
    cv.set(7, 14, "food_fat", 5)
    cv.set(3, 18, ramp, 0)  # mouth
    return cv


def crab(cooked):
    cv = Canvas()
    ramp = "food_crab" if cooked else "food_crab_raw"
    for side in (-1, 1):
        for k in range(3):  # legs
            ax, ay = 16 + side * 6, 20 + k * 2
            capsule(cv, ax, ay, 16 + side * (12 + k), 24 + k * 2.2, 1.0, ramp, bias=-0.05)
        capsule(cv, 16 + side * 6, 17, 16 + side * 10, 12, 1.4, ramp)  # arm
        ellipse(cv, 16 + side * 10.5, 9.5, 4.0, 3.4, ramp, rot=side * -25, dome=0.8)  # claw
        for i in range(3):  # pincer notch
            cv.px[7 + i][int(16 + side * (10.5 + 0.5 * side)) + (i * side) // 2] = None
        capsule(cv, 16 + side * 2.5, 15, 16 + side * 3, 11.5, 0.7, ramp)  # eye stalk
        cv.set(int(16 + side * 3 - (1 if side < 0 else 0)), 10, "food_crab_raw", 0)
    ellipse(cv, 16, 19, 9.5, 6.5, ramp, dome=0.9)
    for (x, y) in ((12, 16), (13, 15), (11, 17), (14, 15)):
        cv.set(x, y, ramp, 5)
    for x in (13, 16, 19):  # shell spots
        cv.set(x, 21, ramp, 1)
    return cv


def bread():
    cv = Canvas()
    m = ellipse(cv, 16, 19.5, 14, 9, "food_bread", rot=-8, dome=0.8, clip=lambda x, y: y < 27.5)
    for (x, y) in m:  # flat base
        if y == 27 or (y == 26 and cv.get(x, y)[1] > 1):
            cv.set(x, y, "food_bread", 1)
    for k in range(3):  # three diagonal scores showing crumb
        x0 = 8 + k * 7
        for i in range(5):
            x, y = x0 + i, 19 - i
            if (x, y) in m:
                cv.set(x, y, "food_crumb", 4 - (i == 0) - (i == 4))
                if (x, y + 1) in m:
                    cv.set(x, y + 1, "food_bread", 1)
    for (x, y) in ((6, 15), (7, 14), (8, 13), (7, 15)):
        cv.set(x, y, "food_bread", 5)
    return cv


def _bowl(cv, contents=None):
    """Wooden bowl; contents(cv, inner_mask) paints what is inside."""
    def body(x, y):
        return y >= 15 and ((x - 16) / 13.5) ** 2 + ((y - 15) / 11.5) ** 2 <= 1 and y < 27

    def bnormal(x, y):
        u = (x - 16) / 13.5
        v = (y - 15) / 11.5
        return u, v * 0.7, math.sqrt(max(0.02, 1 - u * u - v * v * 0.6))

    fill(cv, body, bnormal, "oak_wood")
    for x in range(12, 21):  # foot
        cv.set(x, 27, "oak_wood", 1)
        cv.set(x, 28, "oak_bark", 3 if x < 18 else 2)
    rim = ellipse(cv, 16, 15, 13.5, 4.6, "oak_wood", dome=0.5, bias=0.2)
    inner = set()
    for (x, y) in rim:
        if ((x + 0.5 - 16) / 12.0) ** 2 + ((y + 0.5 - 15.2) / 3.4) ** 2 <= 1:
            inner.add((x, y))
            # inside of the bowl: lit on the far (lower-right) wall
            t = (x + 0.5 - 16) / 12.0 + (y + 0.5 - 15.2) / 3.4
            cv.set(x, y, "oak_wood", 0 if t < -0.6 else 1 if t < 0.3 else 2)
    for (x, y) in rim - inner:  # turned lip highlight on top-left
        if y <= 14 and x < 16:
            cv.set(x, y, "oak_wood", 5)
    for x in range(4, 28, 5):  # wood grain rings on the body
        for y in range(19, 25):
            c = cv.get(x + (y - 19) // 3, y)
            if c and c[0] == "oak_wood" and c[1] > 1:
                cv.set(x + (y - 19) // 3, y, "oak_wood", c[1] - 1)
    if contents:
        contents(cv, inner)
    return cv


def bowl():
    return _bowl(Canvas())


def stew():
    def contents(cv, inner):
        for (x, y) in inner:
            if y >= 12:
                lit = (x - 16) / 12 + (y - 15) / 3.4
                cv.set(x, y, "food_stew", 4 - (lit > -0.3) - (lit > 0.6))
        rng = random.Random(7)
        for (x, y, r, s) in ((10, 14, "food_carrot", 2), (19, 15, "food_carrot", 2), (14, 16, "food_carrot", 1),
                             (22, 14, "food_crumb", 3), (13, 13, "food_crumb", 3), (17, 13, "food_crumb", 2)):
            for (dx, dy) in ((0, 0), (1, 0), (0, 1), (1, 1)):
                if (x + dx, y + dy) in inner:
                    cv.set(x + dx, y + dy, r, s + (dx == 0 and dy == 0))
        for (x, y) in ((8, 15), (16, 15), (21, 16), (24, 15), (12, 17), (18, 12)):
            if (x, y) in inner:
                cv.set(x, y, "food_herb", 2 + rng.randint(0, 1))
        for (x, y) in ((11, 14), (20, 13), (15, 17)):  # broth gloss
            if (x, y) in inner and cv.get(x, y)[0] == "food_stew":
                cv.set(x, y, "food_stew", 5)
        for k, x0 in enumerate((11, 17, 22)):  # steam wisps
            for i in range(6 - (k == 1)):
                x = x0 + (1 if (i + k) % 4 in (1, 2) else 0)
                y = 9 - i
                cv.set(x, y, "food_steam", 2 if i < 2 else 1 if i < 4 else 0)
    return _bowl(Canvas(), contents)


def baked_potato():
    cv = Canvas()
    m = ellipse(cv, 16, 19, 13, 8.5, "food_potato", rot=-12, dome=0.8)
    for (x, y) in ((21, 24), (9, 21), (24, 18)):  # eyes
        if (x, y) in m:
            darken(cv, x, y, 2)
    split = ellipse(cv, 15.5, 15.8, 8.5, 3.6, "food_crumb", rot=-12, dome=0.6, bias=0.15)
    for (x, y) in split:
        if cv.get(x, y)[1] <= 1:
            cv.set(x, y, "food_crumb", 2)
    for (x, y) in ((8, 17), (9, 18), (22, 14), (23, 13)):  # torn skin lips
        cv.set(x, y, "food_potato", 1)
    for y in range(13, 17):  # butter pat
        for x in range(14, 19):
            cv.set(x, y, "food_butter", 3 if (x < 16 and y < 15) else 2)
    for x in range(14, 19):
        cv.set(x, 17, "food_butter", 1)
    cv.set(19, 17, "food_butter", 2)
    cv.set(14, 13, "food_butter", 3)
    for (x, y) in ((6, 18), (7, 17)):
        cv.set(x, y, "food_potato", 5)
    return cv


def gilded_apple():
    """The apple's shape (gen_block_textures.gen_apple) under torn gold leaf."""
    cv = Canvas()
    cx, cy, r = 15.5, 18.5, 10.2
    for y in range(N):
        for x in range(N):
            dx, dy = x - cx, (y - cy) * 1.08
            dip = 2.2 * max(0.0, 1 - abs(dx) / 4) if dy < 0 else 0
            d = math.hypot(dx, dy)
            if d > r or (dy < -r + dip):
                continue
            lit = (dx + dy) / r
            t = 5 if lit < -0.95 else (4 if lit < -0.4 else (3 if lit < 0.25 else (2 if lit < 0.75 else 1)))
            if d > r - 1.2:
                t = min(t, 1) if lit > -0.2 else min(t, 2)
            # torn leaf edge: a wavy diagonal; gold above-left of it
            edge = dx * 0.55 + dy - 3.5 + 1.6 * math.sin(x * 1.3) + 1.0 * math.sin(y * 0.9 + 1)
            if edge < 0:
                cv.set(x, y, "gold", t)
            else:
                cv.set(x, y, "apple", t)
    for (x, y) in ((22, 20), (20, 24), (24, 17)):  # stray flakes on the red
        cv.set(x, y, "gold", 3)
        cv.set(x + 1, y, "gold", 2)
    for (x, y) in ((11, 13), (12, 12), (11, 12)):
        cv.set(x, y, "gold", 5)
    for i in range(6):  # stalk
        cv.set(16 + (i > 3), 12 - i, "oak_bark", 2 + (i % 2))
    for i in range(6):  # leaf, gilded too
        for j in range(-1, 2):
            w = 1 if 1 <= i <= 4 else 0
            if abs(j) <= w:
                cv.set(18 + i, 9 - i // 2 + j, "gold", 4 if j < 0 else 2)
    for (x, y, s) in ((5, 8, 5), (5, 7, 4), (5, 9, 4), (4, 8, 4), (6, 8, 4), (27, 26, 5), (26, 26, 3), (28, 26, 3),
                      (27, 25, 3), (27, 27, 3)):  # sparkles
        cv.set(x, y, "gold", s)
    return cv


# --------------------------------------------------------------- campfire ---

def campfire_side():
    """Bottom 14 rows: crossed logs, embers and flames. Rows 0..17 see-through."""
    cv = Canvas()
    # two logs crossing behind (diagonals), seen from the side
    capsule(cv, 4, 30, 25, 22.5, 2.3, "oak_bark")
    capsule(cv, 28, 30, 7, 22.5, 2.3, "oak_bark")
    for (x, y) in ((24, 22), (8, 22)):  # cut ends
        ellipse(cv, x + 0.5, y + 0.8, 2.0, 2.2, "oak_wood", dome=0.4, bias=0.1)
    # flames: three tongues, hottest in the middle
    def flame(cx, base, h, w):
        def inside(x, y):
            t = (base - y) / h
            if not 0 <= t <= 1:
                return False
            half = w * (1 - t) ** 0.7 * min(1.0, t * 3 + 0.4)
            return abs(x - cx - 1.2 * math.sin(t * 3.2)) <= half
        return inside

    tongues = [(16, 28.5, 11, 4.2), (11.5, 28.5, 8, 2.8), (20.5, 28.5, 8.5, 2.8)]
    for (cx, base, h, w) in tongues:
        ins = flame(cx, base, h, w)
        for y in range(18, 29):
            for x in range(N):
                if ins(x + 0.5, y + 0.5):
                    t = (base - y - 0.5) / h
                    core = abs(x + 0.5 - cx - 1.2 * math.sin(t * 3.2)) / max(0.6, w * (1 - t) ** 0.7)
                    s = 4 if core < 0.35 and t < 0.6 else 3 if core < 0.7 and t < 0.8 else 2 if t < 0.9 else 1
                    cv.set(x, y, "flame", s)
    # the front log, lying across, with its end grain on the left
    capsule(cv, 5, 28.5, 27, 28.5, 2.6, "oak_bark")
    for x in range(6, 27, 4):  # bark ridges
        for y in (27, 29):
            darken(cv, x + (y == 29), y)
    ellipse(cv, 4.8, 28.4, 2.3, 2.6, "oak_wood", dome=0.4, bias=0.15)
    cv.set(4, 28, "oak_wood", 1)
    # embers glowing at the foot of the fire
    for (x, y, s) in ((10, 26, 3), (13, 25, 2), (19, 25, 3), (22, 26, 2), (15, 26, 3), (17, 26, 2), (12, 31, 2),
                      (20, 31, 3), (8, 31, 1), (24, 31, 1)):
        cv.set(x, y, "ember", s)
    for y in range(18):
        cv.px[y] = [None] * N
    return cv


def campfire_top():
    """The pile from above: four logs crossed in a square, an ember bed and the flame tips."""
    cv = Canvas()
    logs = [((2, 6), (13, 14)), ((30, 8), (19, 14)), ((4, 27), (13, 19)), ((27, 29), (19, 19)),
            ((16, 1), (16, 11)), ((16, 31), (16, 21))]
    for ((ax, ay), (bx, by)) in logs:
        capsule(cv, ax, ay, bx, by, 2.5, "oak_bark")
        ellipse(cv, ax + 0.5, ay + 0.5, 2.2, 2.2, "oak_wood", dome=0.4, bias=0.1)  # cut end
        cv.set(int(ax), int(ay), "oak_wood", 1)
        for i in range(1, 4):  # charred inner ends
            t = 1 - i * 0.12
            darken(cv, int(ax + (bx - ax) * t), int(ay + (by - ay) * t), 2)
    for y in range(9, 24):  # ember bed and flames in the middle
        for x in range(9, 24):
            d = math.hypot(x - 16, y - 16)
            if d <= 5.0:
                cv.set(x, y, "flame", 4 if d < 1.6 else 3 if d < 3.0 else 2 if d < 4.2 else 1)
            elif d <= 6.2:
                cv.set(x, y, "ember", 1 + ((x + y) % 2))
    for (x, y, s) in ((11, 13, 3), (21, 18, 3), (14, 11, 2), (18, 21, 3), (12, 20, 2), (20, 12, 2)):
        cv.set(x, y, "ember", s)
    return cv


ICONS = {
    "raw_venison": lambda: steak(False),
    "cooked_venison": lambda: steak(True),
    "raw_rabbit": lambda: haunch(False),
    "roast_rabbit": lambda: haunch(True),
    "raw_chicken": lambda: chicken(False),
    "roast_chicken": lambda: chicken(True),
    "raw_duck": lambda: duck(False),
    "roast_duck": lambda: duck(True),
    "raw_fish": lambda: fish(False),
    "cooked_fish": lambda: fish(True),
    "raw_salmon": lambda: fish(False, salmon=True),
    "cooked_salmon": lambda: fish(True, salmon=True),
    "raw_crab": lambda: crab(False),
    "cooked_crab": lambda: crab(True),
    "bread": bread,
    "bowl": bowl,
    "harvest_stew": stew,
    "baked_potato": baked_potato,
    "gilded_apple": gilded_apple,
    "raw_beef": lambda: tbone(False),
    "steak": lambda: tbone(True),
    "raw_mutton": lambda: chop(False),
    "cooked_mutton": lambda: chop(True),
}
BLOCK_LAYERS = {"campfire_side": campfire_side, "campfire_top": campfire_top}

# ------------------------------------------------------------- HUD icon ---
# The food bar's bun, drawn like combat_hud.cpp's hearts: 9x8 texels, each one
# UI pixel (scaled by the HUD unit u), outlined by every texel next to it.
# Letters pick a colour; full uses all of them, empty draws every letter in
# kFoodEmpty, half fills the left half (x <= 4), like a half heart.
HUD_BUN = [
    "..cccc...",
    ".chhccc..",
    "chhcccscd",
    "chccccsdd",
    "cccccsddd",
    "ccccsdddd",
    "bbbbbbbbb",
    ".bbbbbbb.",
]
HUD_COLOURS = {  # letter: (r, g, b)
    "h": (255, 226, 150),  # highlight, top-left
    "c": (226, 150, 58),   # golden crust
    "s": (156, 84, 28),    # scored lines
    "d": (132, 70, 26),    # crust in shadow
    "b": (246, 214, 156),  # pale underside band
}
HUD_EMPTY = (58, 40, 30, 220)
HUD_OUTLINE = (24, 10, 12, 230)  # combat_hud.cpp kOutline


def hud_icon(fill_amount, scale=1):
    """RGBA rows (11x10: 9x8 plus the outline) for fill 0 empty, 1 half, 2 full."""
    w, h = 11, 10
    px = [[(0, 0, 0, 0)] * w for _ in range(h)]

    def on(x, y):
        return 0 <= x < 9 and 0 <= y < 8 and HUD_BUN[y][x] != "."

    for y in range(-1, 9):
        for x in range(-1, 10):
            if on(x, y):
                lit = fill_amount == 2 or (fill_amount == 1 and x <= 4)
                c = HUD_COLOURS[HUD_BUN[y][x]] + (255,) if lit else HUD_EMPTY
                px[y + 1][x + 1] = c
            elif on(x - 1, y) or on(x + 1, y) or on(x, y - 1) or on(x, y + 1):
                px[y + 1][x + 1] = HUD_OUTLINE
    return px


def hud_cpp():
    rows = ",\n".join(f'    "{r}"' for r in HUD_BUN)
    cols = "\n".join(f"constexpr u32 kBun_{k} = rgba({r}, {g_}, {b});" for k, (r, g_, b) in HUD_COLOURS.items())
    return (f"// 9x8 bread roll for the food bar (tools/texgen/make_food_art.py, HUD_BUN).\n"
            f"constexpr const char* kBun[8] = {{\n{rows},\n}};\n{cols}\n"
            f"constexpr u32 kBunEmpty = rgba{HUD_EMPTY};\n")


# ------------------------------------------------------------------ output ---

def merge_palette():
    path = os.path.join(OUT_DIR, "palette.json")
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    for name, ramp in FOOD_RAMPS.items():
        data["ramps"][name] = ["%02x%02x%02x" % c for c in ramp]
    with open(path, "w", encoding="utf-8") as f:
        f.write(json.dumps(data, indent=1) + "\n")


def render_all():
    return {stem: fn().rgba() for stem, fn in list(ICONS.items()) + list(BLOCK_LAYERS.items())}


def sheet(path, images):
    from PIL import Image, ImageDraw

    S = 6
    cell = N * S
    pad = 14
    names = list(ICONS) + list(BLOCK_LAYERS)
    cols = 6
    rows = (len(names) + cols - 1) // cols
    W = cols * (cell + pad) + pad
    H = rows * (cell + pad + 14) + pad + 360
    out = Image.new("RGBA", (W, H), (70, 84, 100, 255))
    d = ImageDraw.Draw(out)

    def img(px, scale):
        im = Image.new("RGBA", (len(px[0]), len(px)))
        im.putdata([c for row in px for c in row])
        return im.resize((len(px[0]) * scale, len(px) * scale), Image.NEAREST)

    for i, n in enumerate(names):
        x, y = pad + (i % cols) * (cell + pad), pad + (i // cols) * (cell + pad + 14)
        d.rectangle([x, y, x + cell - 1, y + cell - 1], fill=(92, 108, 126, 255))
        out.alpha_composite(img(images[n], S), (x, y))
        d.text((x, y + cell + 1), n, fill=(240, 240, 240, 255))
    y0 = pad + rows * (cell + pad + 14)
    # actual sizes (1x and 2x), like a hotbar
    d.text((pad, y0), "1x / 2x", fill=(240, 240, 240, 255))
    for i, n in enumerate(list(ICONS) + ["campfire_side"]):
        out.alpha_composite(img(images[n], 1), (pad + i * 36, y0 + 14))
        out.alpha_composite(img(images[n], 2), (pad + i * 68, y0 + 52))
    # HUD row: hearts (from combat_hud.cpp) and the food bar, 10 icons, 9 full + half, then empties
    heart = [".XX...XX.", "XXXX.XXXX", "XXXXXXXXX", "XXXXXXXXX", ".XXXXXXX.", "..XXXXX..", "...XXX...", "....X...."]

    def heart_px(fill_amount):
        px = [[(0, 0, 0, 0)] * 11 for _ in range(10)]
        on = lambda x, y: 0 <= x < 9 and 0 <= y < 8 and heart[y][x] == "X"  # noqa: E731
        for y in range(-1, 9):
            for x in range(-1, 10):
                if on(x, y):
                    red = fill_amount == 2 or (fill_amount == 1 and x <= 4)
                    c = (226, 48, 58, 255) if red else (58, 30, 36, 220)
                    if red and (x, y) in ((1, 1), (2, 1), (1, 2)):
                        c = (255, 160, 160, 255)
                    px[y + 1][x + 1] = c
                elif on(x - 1, y) or on(x + 1, y) or on(x, y - 1) or on(x, y + 1):
                    px[y + 1][x + 1] = HUD_OUTLINE
        return px

    u = 4
    hy = y0 + 130
    d.text((pad, hy - 14), "HUD at u=4: hearts (left), food bar (right): full, half, empty", fill=(240, 240, 240, 255))
    for k in range(10):
        f = 2 if k < 6 else 1 if k == 6 else 0
        out.alpha_composite(img(heart_px(f), u), (pad + k * 10 * u, hy))
        out.alpha_composite(img(hud_icon(f), u), (W // 2 + k * 10 * u, hy))
    for k, f in enumerate((2, 1, 0)):
        out.alpha_composite(img(hud_icon(f), 12), (pad + k * 150, hy + 60))
    out.save(path)


def main(argv):
    images = render_all()
    for stem, px in images.items():
        write_png(os.path.join(OUT_DIR, stem + ".png"), px)
    merge_palette()
    print(f"wrote {len(images)} textures and merged {len(FOOD_RAMPS)} ramps into palette.json")
    if "--hud-cpp" in argv:
        print(hud_cpp())
    if "--sheet" in argv:
        sheet(argv[argv.index("--sheet") + 1], images)


if __name__ == "__main__":
    main(sys.argv)
