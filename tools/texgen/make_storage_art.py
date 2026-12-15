#!/usr/bin/env python3
"""Art for workstream E storage and furniture: chests, beds, paintings, buckets.

Each block texture is drawn once as a function of texel position (x, y in
0..32, y down, north at the top) that names a palette ramp and a position on
it, then rendered twice:

  * 32px pixel art for game/assets/textures/blocks/: sampled at texel centres,
    the ramp position rounded (with a 2x2 ordered dither on gradients) to an
    entry of the shared palette.json, so the packer's palette check passes;
  * 128px painted versions for game/assets/textures/painted/: sampled at 8
    points per texel with the ramps interpolated smoothly; wood and cloth take
    their colour and grain from Ches's painted oak_planks and cloth layers, so
    a painted chest or bed sits next to painted planks and cloth without a seam
    in style.

The outermost ring of every face is one tone all round (rim, frame, bed post)
so the painted layers pass texgen.painted_source's wrap-edge check even though
each face is one object rather than a tile.

The water and lava bucket icons are the copper bucket of make_ore_art.py with
liquid in its open top, drawn at 512px and written at 128px (painted/) and
32px (blocks/) like the other item icons.

Deterministic, standard library + Pillow, no network:
    python3 tools/texgen/make_storage_art.py
It also appends the new stems to blocks/textures.json (layers, blocks, cutout,
painted) and painted/painted.json, only where missing.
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
N = 32  # pixel-art size
SIZE = 128  # painted size
SS = 8  # painted samples per texel before downscaling to 128 (4 per output pixel)

with open(os.path.join(BLOCKS, "palette.json"), encoding="utf-8") as f:
    PAL = json.load(f)["ramps"]

# Script-local ramps assembled from existing palette colours (dark -> light),
# for scenes that cross materials (sky, sunset). No new palette.json entries.
EXTRA = {
    "sky": ["2b7fd6", "5aacec", "8cb6ea", "a3d9f8", "d9eef3"],
    "dusk": ["ad2a7e", "d4509b", "f28374", "f59a22", "ffdc5a", "fff199"],
    "far_hill": ["892edc", "ad69d9", "d391ee"],
    "silhouette": ["0d2413", "163a1c", "1f5223", "2e6b2a"],
    "sail": ["a8a39c", "d2cec5", "e3e0d6", "f1efe7", "f7fbfd"],
}
RAMPS = dict(PAL)
RAMPS.update(EXTRA)
_ALL = {c for k, v in PAL.items() if k != "tint" for c in v}
for _k, _v in EXTRA.items():
    for _c in _v:
        assert _c in _ALL, f"{_k}: {_c} is not in palette.json"

BLOCK_STEMS = [
    "chest_top", "chest_side",
    "bed_red_top", "bed_blue_top", "bed_white_top",
    "bed_red_side", "bed_blue_side", "bed_white_side",
    "painting_meadow", "painting_sea", "painting_peaks", "painting_sunset",
]
ITEM_STEMS = ["water_bucket", "lava_bucket"]


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def hsh(x, y, seed=0):
    """Deterministic hash of a texel to [0, 1)."""
    n = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65536.0


BAYER = ((0.125, 0.625), (0.875, 0.375))


class Px:
    """Where a sample is: continuous texel coords and whether this is the pixel-art pass."""
    __slots__ = ("x", "y", "ix", "iy", "pixel")

    def __init__(self, x, y, pixel):
        self.x, self.y, self.pixel = x, y, pixel
        self.ix, self.iy = int(x), int(y)

    def dith(self, v):
        """Gradient value v -> dithered ramp index (pixel art) or v unchanged (painted)."""
        if not self.pixel:
            return v
        # Calm gradients: flat bands, with the 2x2 checker only in a narrow
        # transition between neighbouring steps.
        base = math.floor(v)
        f = v - base
        if f < 0.38:
            return base
        if f > 0.62:
            return base + 1
        return base + (1 if (f - 0.38) / 0.24 > BAYER[self.iy % 2][self.ix % 2] else 0)


# --- shared materials -------------------------------------------------------
# Each returns (ramp, value, mat): value is a position on the ramp in entries;
# mat names a painted layer whose colour (cloth, planks) or grain ("grain:")
# the painted pass uses.

def planks(p, top, height, seed, joints=True):
    """Horizontal oak boards like oak_planks: lit top row, dark seam row, grain streaks."""
    if not p.pixel:
        return ("oak_wood", 3.0, "oak_planks")
    b, r = divmod(p.iy - top, height)
    if r == height - 1:
        return ("oak_wood", 0, "oak_planks")
    joint = (b * 13 + seed * 7 + 5) % 26 + 3
    if joints and p.ix == joint:
        return ("oak_wood", 0, "oak_planks")
    v = 3
    if r == 0:
        v = 4
    elif r == height - 2:
        v = 2
    if hsh(p.ix // 3, p.iy, seed) < 0.14:
        v -= 1
    elif hsh(p.ix // 4, p.iy, seed + 9) < 0.08:
        v += 1
    return ("oak_wood", v, "oak_planks")


def cloth(p, ramp, seed):
    """The cloth weave: a 2x2 checker of two neighbouring steps with darker diagonal threads."""
    if not p.pixel:
        return (ramp, 2.5, ramp)
    v = 2 if ((p.ix // 2 + p.iy // 2) % 2 == 0) else 3
    if hsh((p.ix + p.iy) // 2, p.iy // 6, seed) < 0.12:
        v = 1
    return (ramp, v, ramp)


def ring(p):
    """Distance in whole texels from the face border (0 = outermost ring)."""
    return min(p.ix, p.iy, N - 1 - p.ix, N - 1 - p.iy)


def bevel(p, ramp, lit, shade, mat):
    top_left = min(p.ix, p.iy) <= min(N - 1 - p.ix, N - 1 - p.iy)
    return (ramp, lit if top_left else shade, mat)


# --- chest ------------------------------------------------------------------

def chest_rim(p):
    k = ring(p)
    if k == 0:
        return ("oak_bark", 1, "grain:oak_planks")
    if k == 1:
        return bevel(p, "oak_bark", 4, 2, "grain:oak_planks")
    return None


def chest_top(p):
    r = chest_rim(p)
    if r:
        return r
    ramp, v, mat = planks(p, 2, 7, 1)
    if p.ix == 2 or p.iy == 2:  # the rim's shadow on the lid
        v -= 1
    return (ramp, max(0, v), mat)


def chest_side(p):
    r = chest_rim(p)
    if r:
        return r
    x, y = p.ix, p.iy
    # latch: a hasp over the lid seam and a lock plate with a keyhole
    if 14 <= x <= 17 and 8 <= y <= 10 or 13 <= x <= 18 and 11 <= y <= 16:
        plate = 11 <= y
        x0, x1 = (13, 18) if plate else (14, 17)
        y0, y1 = (11, 16) if plate else (8, 10)
        if 15 <= x <= 16 and 13 <= y <= 14:
            return ("metal", 0, None)
        if x in (x0, x1) or y == y1 or (plate and y == y0 and x in (13, 18)) or (not plate and y == y0):
            if x == x0 or y == y0:
                return ("gold", 2, None)
            return ("gold", 0, None)
        if x == x0 + 1 or y == y0 + (0 if plate else 1):
            return ("gold", 5, None)
        if x == x1 - 1 or y == y1 - 1:
            return ("gold", 2, None)
        return ("gold", 4, None)
    if y == 9:
        return ("oak_bark", 3, "grain:oak_planks")
    if y == 10:
        return ("oak_bark", 2, "grain:oak_planks")
    if y == 11:  # the lid seam
        return ("oak_bark", 0, None)
    if y == 12:
        return ("oak_bark", 4, "grain:oak_planks")
    if y == 13:
        return ("oak_bark", 3, "grain:oak_planks")
    if y < 9:
        ramp, v, mat = planks(p, 2, 8, 2, joints=False)
    else:
        ramp, v, mat = planks(p, 14, 8, 3)
    if p.ix == 2 or p.iy == 2:
        v -= 1
    return (ramp, max(0, v), mat)


# --- beds -------------------------------------------------------------------

def bed_top(colour):
    ramp = "cloth_" + colour

    def f(p):
        x, y = p.ix, p.iy
        if ring(p) == 0:  # the bed frame around the mattress
            return ("oak_bark", 2, "grain:oak_planks")
        if y <= 8:  # sheet with the pillow on it
            in_pillow = 3 <= x <= 28 and 2 <= y <= 7 and not ((x in (3, 28)) and (y in (2, 7)))
            if in_pillow:
                if not p.pixel:
                    v = 3.6 - (y - 2) * 0.45 - (x - 3) * 0.02
                    if x in (3, 28):
                        v -= 0.8
                    return ("cloth_white", max(0.5, v), "cloth_white")
                if y == 7 or x == 28:
                    return ("cloth_white", 1, "cloth_white")
                if y == 2 or x == 3:
                    return ("cloth_white", 4, "cloth_white")
                if y == 6:
                    return ("cloth_white", 2, "cloth_white")
                return ("cloth_white", 3, "cloth_white")
            if y == 8 and 4 <= x <= 29:  # pillow shadow
                return ("cloth_white", 0, "cloth_white")
            return ("cloth_white", 1 if x > 1 else 2, "cloth_white")
        # the blanket: a folded-back band, a stitched hem, then the weave
        if y == 9:
            return (ramp, 4, ramp)
        if y in (10, 11):
            return (ramp, 3, ramp)
        if y == 12:
            if not p.pixel:
                return (ramp, 3.4 if x % 3 != 0 else 2.2, ramp)
            return (ramp, 4 if x % 3 == 1 else 2, ramp)
        if y == 13:
            return (ramp, 0, ramp)
        r, v, m = cloth(p, ramp, 4)
        if x == 30 or y == 30:
            v = min(v, 1) if p.pixel else 1.2
        elif x == 1:
            v = 3 if p.pixel else 3.2
        return (r, v, m)
    return f


def bed_side(colour):
    ramp = "cloth_" + colour

    def bottom_half(p, y):
        x = p.ix
        if y >= 24:  # the wooden frame, with posts at the corners
            if x <= 2 or x >= 29:
                return ("oak_bark", {0: 2, 1: 4, 2: 3, 29: 3, 30: 1, 31: 2}[x], "grain:oak_planks")
            if y == 24:
                return ("oak_wood", 4, "oak_planks")
            if y == 30:
                return ("oak_wood", 1, "oak_planks")
            if y == 31:
                return ("oak_bark", 2, "grain:oak_planks")
            v = 3 if p.pixel else 3.0
            if p.pixel and hsh(x // 3, y, 5) < 0.18:
                v = 2
            return ("oak_wood", v, "oak_planks")
        # the blanket edge hanging over the frame
        if y == 16:
            return (ramp, 4, ramp)
        if y == 17:
            return (ramp, 3, ramp)
        if y == 21:  # hem stitches
            if not p.pixel:
                return (ramp, 3.4 if x % 3 != 0 else 2.2, ramp)
            return (ramp, 4 if x % 3 == 1 else 2, ramp)
        if y == 22:
            return (ramp, 1, ramp)
        if y == 23:
            return (ramp, 0, ramp)
        return cloth(p, ramp, 6)

    def f(p):
        # Only rows 16..31 show on the half-height bed. The top half mirrors
        # them so the face still meets itself at the wrap edges.
        y = p.iy if p.iy >= 16 else 31 - p.iy
        return bottom_half(p, y)
    return f


# --- paintings --------------------------------------------------------------

def frame(p):
    k = ring(p)
    if k == 0:
        return ("dark_oak_wood", 1, "grain:oak_planks")
    if k == 1:
        return bevel(p, "dark_oak_wood", 4, 2, "grain:oak_planks")
    return None


def inset(p, res):
    """The frame's shadow on the canvas along the top and left."""
    ramp, v, mat = res
    if p.ix == 2 or p.iy == 2:
        v = max(0, v - 1)
    return (ramp, v, mat)


def sky(p, top_v, bottom_v, y0, y1):
    t = max(0.0, min(1.0, (p.y - y0) / max(1.0, y1 - y0)))
    return ("sky", p.dith(top_v + (bottom_v - top_v) * t), None)


def disc(p, cx, cy, r):
    return math.hypot(p.x - cx, p.y - cy) <= r


def sun(p, cx, cy, r):
    if not disc(p, cx, cy, r):
        return None
    lit = (p.x - cx) + (p.y - cy) < 0
    return ("gold_petals", 3 if lit else 2, None)


def cloud(p, cx, cy):
    """Three puffs, flat underneath, lit on top."""
    for (dx, dy, r) in ((-2.2, 0.4, 1.9), (0.3, -0.6, 2.4), (2.7, 0.5, 1.7)):
        if disc(p, cx + dx, cy + dy, r) and p.y <= cy + 1.6:
            return ("snow", 5 if p.y < cy - 0.2 else 3, None)
    return None


def painting(scene):
    def f(p):
        r = frame(p)
        if r:
            return r
        return inset(p, scene(p))
    return f


FLOWERS = [(6, 22, "red_petals"), (12, 26, "gold_petals"), (19, 21, "cloth_white"), (24, 25, "red_petals"),
           (8, 28, "petal_pink"), (27, 21, "gold_petals"), (17, 27, "red_petals"), (4, 25, "cloth_white"),
           (22, 28, "gold_petals"), (13, 22, "petal_pink")]


def meadow(p):
    x, y = p.x, p.y
    near = 19.0 + 1.6 * math.sin(x * 0.24 + 1.0)
    far = 14.5 + 1.8 * math.sin(x * 0.33 + 2.2)
    if y >= near:
        for fx, fy, fr in FLOWERS:
            dx, dy = abs(p.ix - fx), abs(p.iy - fy)
            if dx + dy == 0:
                return ("gold_petals", 2, None) if fr != "gold_petals" else ("dry", 2, None)
            if dx + dy == 1:
                top = len(RAMPS[fr]) - 1
                lit = p.iy < fy or p.ix < fx
                return (fr, top if lit else top - 1, None)
        v = 4.6 - (y - near) * 0.22
        if p.pixel and hsh(p.ix, p.iy // 2, 3) < 0.12:
            v -= 1  # tufts
        return ("grass", p.dith(max(1.0, v)), None)
    if y >= far:
        return ("pine_leaf", p.dith(4.4 - (y - far) * 0.3), None)
    s = sun(p, 8, 7, 2.6) or cloud(p, 21, 7)
    return s or sky(p, 1.4, 3.0, 2, 15)


def sea(p):
    x, y = p.x, p.y
    # sailboat: hull, mast, sail, jib and a red pennant
    if 20 <= p.iy <= 22:
        half = {20: 6, 21: 5, 22: 4}[p.iy]
        if 17.5 - half <= x < 17.5 + half:
            return ("stained", 4 if p.iy == 20 else 2 if p.iy == 21 else 1, None)
    if p.ix == 17 and 9 <= p.iy <= 19:
        return ("oak_bark", 1, None)
    if 8 <= p.iy <= 9 and 18 <= p.ix <= 19 - (p.iy - 8):
        return ("red_petals", 1, None)
    if 10 <= p.iy <= 19 and 18 <= x < 18 + (y - 9) * 0.62:
        return ("sail", 4 if p.ix == 18 else 3 if p.iy < 16 else 2, None)
    if 12 <= p.iy <= 19 and 16.0 - (y - 11) * 0.5 <= x < 17:
        return ("sail", 2, None)
    if y >= 15:
        if p.iy == 23 and 14 <= p.ix <= 21:  # the boat's shadow on the water
            return ("water", 0, None)
        v = 2.6 - (y - 15) * 0.11
        crest = (p.iy - 16) % 4 == 0 and (p.ix + p.iy * 2) % 7 < 3
        if crest:
            return ("water", 3, None)
        return ("water", p.dith(max(0.0, v)), None)
    s = sun(p, 7, 7, 2.6) or cloud(p, 23, 6)
    return s or sky(p, 1.4, 3.0, 2, 15)


PEAKS = [(11.5, 5.0, 1.15), (22.5, 9.0, 1.0)]  # (x, top y, slope)


def peaks(p):
    x, y = p.x, p.y
    # foreground hill with two little pines
    hill = 24.5 + 1.2 * math.sin(x * 0.3 + 0.5)
    for tx, ty in ((6, 22), (26, 23)):
        if ty <= p.iy <= ty + 4 and abs(p.ix - tx) <= (p.iy - ty + 1) // 2:
            return ("pine_leaf", 3 if p.ix <= tx and p.iy < ty + 3 else 1, None)
    if y >= hill:
        return ("grass", p.dith(4.2 - (y - hill) * 0.25), None)
    best = None
    for px_, top, slope in PEAKS:
        ridge = top + abs(x - px_) * slope
        if y >= ridge and (best is None or ridge < best[0]):
            best = (ridge, px_, top)
    if best:
        ridge, px_, top = best
        left = x < px_
        if y < top + 3.4 + 1.3 * abs((x * 0.6) % 2.0 - 1.0):  # a zigzag snow line
            return ("snow", 5 if left else 3, None)
        return ("stone", p.dith((4.3 if left else 2.3) - (y - top) * 0.04), None)
    far = 13.0 + 2.2 * math.sin(x * 0.5)
    if y >= far:
        return ("clay", 4, None)
    c = cloud(p, 22, 4.5)
    return c or sky(p, 1.4, 3.0, 2, 16)


def sunset(p):
    x, y = p.x, p.y
    near = 23.0 + 2.3 * math.sin(x * 0.22 + 2.0)
    far = 19.0 + 1.7 * math.sin(x * 0.36 + 0.4)
    if y >= near:
        if y < near + 1 and p.iy == int(near):
            return ("ember", 2, None)  # warm rim light along the ridge
        return ("silhouette", p.dith(2.4 - (y - near) * 0.25), None)
    if y >= far:
        return ("far_hill", p.dith(1.4 - (y - far) * 0.12), None)
    if disc(p, 15.5, 19.5, 5.2):
        return ("gold", 5, None)
    if (p.iy == 8 and 4 <= p.ix <= 12) or (p.iy == 11 and 18 <= p.ix <= 27) or (p.iy == 14 and 6 <= p.ix <= 11):
        return ("coral_red", 5, None)  # thin lit cloud streaks
    t = max(0.0, min(1.0, (y - 2) / 17.0))
    return ("dusk", p.dith(0.7 + t * 2.4), None)


TEXTURES = {
    "chest_top": chest_top,
    "chest_side": chest_side,
    "bed_red_top": bed_top("red"),
    "bed_blue_top": bed_top("blue"),
    "bed_white_top": bed_top("white"),
    "bed_red_side": bed_side("red"),
    "bed_blue_side": bed_side("blue"),
    "bed_white_side": bed_side("white"),
    "painting_meadow": painting(meadow),
    "painting_sea": painting(sea),
    "painting_peaks": painting(peaks),
    "painting_sunset": painting(sunset),
}


# --- rendering --------------------------------------------------------------

def ramp_colour(ramp, v):
    r = RAMPS[ramp]
    v = max(0.0, min(len(r) - 1.0, float(v)))
    i = min(int(v), len(r) - 2) if len(r) > 1 else 0
    if len(r) == 1:
        return hexc(r[0])
    f = v - i
    a, b = hexc(r[i]), hexc(r[i + 1])
    return tuple(a[k] + (b[k] - a[k]) * f for k in range(3))


def render_pixel(fn):
    img = Image.new("RGBA", (N, N))
    px = img.load()
    for y in range(N):
        for x in range(N):
            ramp, v, _ = fn(Px(x + 0.5, y + 0.5, True))
            n = len(RAMPS[ramp])
            i = max(0, min(n - 1, int(round(v))))
            px[x, y] = hexc(RAMPS[ramp][i]) + (255,)
    return img


_PAINT = {}


def painted_layer(name):
    """A painted layer as (pixels, mean luminance)."""
    if name not in _PAINT:
        im = Image.open(os.path.join(PAINTED, name + ".png")).convert("RGB")
        px = im.load()
        lum = [0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2] for c in (px[x, y] for y in range(SIZE) for x in range(SIZE))]
        _PAINT[name] = (px, sum(lum) / len(lum))
    return _PAINT[name]


def lum(c):
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def render_painted(fn):
    big = N * SS
    img = Image.new("RGB", (big, big))
    out = img.load()
    for y in range(big):
        for x in range(big):
            ramp, v, mat = fn(Px((x + 0.5) / SS, (y + 0.5) / SS, False))
            c = ramp_colour(ramp, v)
            if mat:
                grain = mat.startswith("grain:")
                src, mean = painted_layer(mat[6:] if grain else mat)
                s = src[(x * SIZE) // big, (y * SIZE) // big]
                if grain:  # ramp colour with the painting's grain
                    k = 1.0 + 0.8 * (lum(s) / mean - 1.0)
                    c = tuple(ch * k for ch in c)
                else:  # the painting's colour, shaded like the ramp step
                    r = RAMPS[ramp]
                    mid = lum(ramp_colour(ramp, (len(r) - 1) / 2.0))
                    k = max(0.55, min(1.2, 1.0 + 0.6 * (lum(c) / max(1.0, mid) - 1.0)))
                    c = tuple(ch * k for ch in s)
            out[x, y] = tuple(max(0, min(255, round(ch))) for ch in c)
    img = img.filter(ImageFilter.GaussianBlur(SS * 0.12))
    return img.resize((SIZE, SIZE), Image.LANCZOS)


# --- bucket icons -----------------------------------------------------------

COPPER = ["2a0e06", "6b2a12", "b2552a", "e08a4c", "ffc694", "fff0de"]  # make_ore_art.py RAMPS["copper"]
WATER = ["123a86", "1d4c9c", "2f6cc4", "4f86d4", "8cb6ea", "e6f2ff"]
LAVA = ["7a100a", "c23a0f", "f0821a", "ff9e1e", "ffd54a", "fff2a0"]


def ramp_at(ramp, t):
    t = max(0.0, min(1.0, t)) * (len(ramp) - 1)
    i = min(int(t), len(ramp) - 2)
    f = t - i
    a, b = hexc(ramp[i]), hexc(ramp[i + 1])
    return tuple(round(a[k] + (b[k] - a[k]) * f) for k in range(3))


def bucket(liquid):
    """make_ore_art.copper_bucket with a slightly taller opening filled with water or lava."""
    s = SIZE * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    top, bot = 0.30 * s, 0.86 * s
    ery = 0.075 * s
    for y in range(s):
        for x in range(s):
            fy = (y - top) / (bot - top)
            if 0.0 <= fy <= 1.0:
                half = (0.30 - 0.07 * fy) * s
                dx = (x - s / 2) / half
                if abs(dx) <= 1.0:
                    t = 0.62 - 0.38 * dx + 0.18 * (1 - fy) - 0.12 * dx * dx
                    if fy < 0.07:
                        t += 0.2
                    elif 0.62 < fy < 0.68:
                        t -= 0.25
                    if fy > 0.94:
                        t -= 0.3
                    px[x, y] = ramp_at(COPPER, t) + (255,)
            ex, ey = (x - s / 2) / (0.30 * s), (y - top) / ery
            d = ex * ex + ey * ey
            if d <= 1.0:
                if d > 0.72:  # the lit rim
                    px[x, y] = ramp_at(COPPER, 0.8) + (255,)
                elif ey < -0.55 and d > 0.5:  # a sliver of inner wall at the back
                    px[x, y] = ramp_at(COPPER, 0.22) + (255,)
                elif liquid == "water":
                    t = 0.55 - 0.25 * ex + 0.15 * ey
                    if abs(ey + 0.15 + 0.35 * ex) < 0.12 and -0.6 < ex < 0.1:
                        t = 0.95  # glint
                    px[x, y] = ramp_at(WATER, t) + (255,)
                else:
                    t = 0.72 - 0.15 * ex + 0.08 * ey
                    for bx, by, br in ((-0.35, -0.1, 0.16), (0.3, 0.25, 0.13), (0.05, -0.3, 0.1)):
                        if math.hypot(ex - bx, (ey - by) * 0.45) < br:
                            t = 0.98  # bright bubbles
                    for cx, cy, cr in ((0.42, -0.15, 0.1), (-0.15, 0.35, 0.09)):
                        if math.hypot(ex - cx, (ey - cy) * 0.45) < cr:
                            t = 0.3  # cooling crust
                    px[x, y] = ramp_at(LAVA, t) + (255,)
            hx, hy = (x - s / 2) / (0.27 * s), (y - top) / (0.24 * s)
            r = math.hypot(hx, hy)
            if hy < 0 and 0.93 <= r <= 1.04 and px[x, y][3] == 0:
                px[x, y] = ramp_at(COPPER, 0.35 + 0.3 * (1 - hy)) + (255,)
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    a = img.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    img.putalpha(a)
    return bleed(img)


# --- registration -----------------------------------------------------------

def faces(stem):
    """Block name -> face stems in Face order (+X, -X, +Y, -Y, +Z, -Z). Block names are provisional."""
    if stem == "chest_top":
        return {"chest": ["chest_side", "chest_side", "chest_top", "chest_top", "chest_side", "chest_side"]}
    if stem.startswith("bed_") and stem.endswith("_top"):
        side = stem[:-4] + "_side"
        return {stem[:-4]: [side, side, stem, "oak_planks", side, side]}
    if stem.startswith("painting_"):
        return {stem: [stem] * 6}
    return {}


def register():
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for stem in BLOCK_STEMS + ITEM_STEMS:
        if stem not in spec["layers"]:
            spec["layers"].append(stem)
    for stem in BLOCK_STEMS:
        for name, fs in faces(stem).items():
            spec["blocks"].setdefault(name, fs)
    for key in ("cutout", "painted"):
        for stem in ITEM_STEMS:
            if stem not in spec[key]:
                spec[key].append(stem)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2, ensure_ascii=False)
        f.write("\n")
    update_json(os.path.join(PAINTED, "painted.json"), ["layers"], BLOCK_STEMS + ITEM_STEMS)
    update_json(os.path.join(PAINTED, "painted.json"), ["cutout"], ITEM_STEMS)


def main():
    for stem in BLOCK_STEMS:
        fn = TEXTURES[stem]
        render_pixel(fn).save(os.path.join(BLOCKS, stem + ".png"), optimize=True)
        render_painted(fn).save(os.path.join(PAINTED, stem + ".png"), optimize=True)
    for stem in ITEM_STEMS:
        img = bleed(bucket("water" if stem == "water_bucket" else "lava"))
        img.save(os.path.join(PAINTED, stem + ".png"), optimize=True)
        resize_premultiplied(img, N).save(os.path.join(BLOCKS, stem + ".png"), optimize=True)
    if "--no-register" not in sys.argv:
        register()
    print(f"wrote {len(BLOCK_STEMS)} block layers and {len(ITEM_STEMS)} icons (32px and painted)")


if __name__ == "__main__":
    main()
