#!/usr/bin/env python3
"""Pixel-art generator for Dante's Cube block textures (16x16).

Writes one tileable 16x16 RGBA PNG per texture stem into
game/assets/textures/blocks/, plus palette.json (the shared palette every
texture must use). The PNGs are committed and are the source of truth: an
artist may repaint any of them by hand within the palette.

Art rules (docs/textures.md):
  * one resolution (16x16) and one shared palette; every ramp shades with a hue
    shift: shadows lean blue/purple, highlights lean yellow;
  * one light, from the top-left: lit edges on top/left, shadows bottom/right;
  * deliberate clusters of 2+ pixels, no noise filters, no lone bright pixels;
  * common blocks are calm (neighbouring ramp steps only); ores, flowers and
    functional blocks get the strong contrast;
  * grass, leaves, vines and water are greyscale and tinted at runtime;
  * cute and bright on the surface, darker with depth.

Standard library only; every stem has a fixed seed, so reruns are identical.

    python3 tools/texgen/gen_block_textures.py            # all stems
    python3 tools/texgen/gen_block_textures.py stone ash  # just these
"""

import colorsys
import json
import os
import random
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngio import write_png  # noqa: E402

N = 16
OUT_DIR = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "game", "assets", "textures", "blocks"))
CLEAR = None  # transparent texel

# ---------------------------------------------------------------- palette ---

PALETTE = {}  # ramp name -> list of RGB, dark to light


def _hue_toward(h, target, amount):
    d = ((target - h + 0.5) % 1.0) - 0.5
    return (h + d * amount) % 1.0


def ramp(name, hue, sat, lights, shift=1.0):
    """A shading ramp with hue-shifted ends: dark steps lean toward blue-violet
    (cooler), light steps toward yellow (warmer); saturation eases off at both
    ends so shadows don't go muddy."""
    out = []
    n = len(lights)
    for i, l in enumerate(lights):
        t = i / (n - 1) if n > 1 else 0.5  # 0 = darkest
        h = hue / 360.0
        if t < 0.5:
            h = _hue_toward(h, 250 / 360, (0.5 - t) * 0.35 * shift)
        else:
            h = _hue_toward(h, 52 / 360, (t - 0.5) * 0.3 * shift)
        s = sat * (0.8 + 0.4 * (1 - abs(t - 0.55) * 1.6))
        r, g, b = colorsys.hls_to_rgb(h, l, max(0.0, min(1.0, s)))
        out.append((round(r * 255), round(g * 255), round(b * 255)))
    PALETTE[name] = out
    return out


def grey(name, lights):
    out = [(round(l * 255),) * 3 for l in lights]
    PALETTE[name] = out
    return out


# Tinted materials: neutral greys, coloured by the renderer (see TINTS).
TINT_G = grey("tint", [0.36, 0.48, 0.6, 0.72, 0.84])

# Overworld: bright, soft, friendly.
DIRT = ramp("dirt", 28, 0.42, [0.26, 0.34, 0.42, 0.5, 0.58])
SAND = ramp("sand", 44, 0.5, [0.6, 0.68, 0.75, 0.82, 0.88])
CLAY = ramp("clay", 208, 0.16, [0.5, 0.58, 0.66, 0.73, 0.8])
STONE = ramp("stone", 215, 0.07, [0.3, 0.4, 0.49, 0.57, 0.65])
OAK_BARK = ramp("oak_bark", 26, 0.36, [0.2, 0.28, 0.36, 0.44, 0.52])
OAK = ramp("oak", 34, 0.48, [0.38, 0.47, 0.56, 0.64, 0.72])
PINE_BARK = ramp("pine_bark", 14, 0.32, [0.18, 0.25, 0.32, 0.39, 0.46])
PINE = ramp("pine", 42, 0.5, [0.5, 0.58, 0.66, 0.73, 0.8])
MOSS = ramp("moss", 100, 0.42, [0.3, 0.38, 0.46, 0.55])
PETAL_RED = ramp("petal_red", 352, 0.7, [0.35, 0.47, 0.58, 0.7])
PETAL_GOLD = ramp("petal_gold", 46, 0.85, [0.45, 0.56, 0.66, 0.78])
STEM = ramp("stem", 110, 0.4, [0.28, 0.38, 0.48])

# Town materials.
BRICK = ramp("brick_stone", 220, 0.08, [0.32, 0.42, 0.51, 0.6, 0.68])
SANDSTONE = ramp("sandstone", 40, 0.45, [0.48, 0.57, 0.66, 0.74, 0.81])
PLASTER = ramp("plaster", 40, 0.2, [0.68, 0.76, 0.83, 0.89, 0.94])
BEAM = ramp("beam", 22, 0.3, [0.14, 0.2, 0.26, 0.32])
STRAW = ramp("straw", 44, 0.55, [0.35, 0.45, 0.55, 0.64, 0.73])
TERRACOTTA = ramp("terracotta", 14, 0.55, [0.3, 0.39, 0.48, 0.56, 0.64])
SHINGLE = ramp("shingle", 30, 0.18, [0.28, 0.36, 0.44, 0.52])
SLATE = ramp("slate", 225, 0.18, [0.16, 0.22, 0.28, 0.35])
STAINED = ramp("stained", 12, 0.45, [0.22, 0.29, 0.36, 0.43, 0.5])
BLACKWOOD = ramp("blackwood", 330, 0.18, [0.1, 0.15, 0.2, 0.25, 0.3])
BLACK_BARK = ramp("blackwood_bark", 320, 0.14, [0.07, 0.11, 0.15, 0.19])
GLASS = ramp("glass", 195, 0.4, [0.62, 0.78, 0.92])
METAL = ramp("metal", 220, 0.1, [0.12, 0.2, 0.3, 0.42, 0.55])
FLAME = ramp("flame", 32, 1.0, [0.45, 0.55, 0.65, 0.8], shift=0.6)
SOUL = ramp("soul", 168, 0.65, [0.25, 0.4, 0.55, 0.75], shift=0.3)
BRONZE = ramp("bronze", 38, 0.6, [0.25, 0.35, 0.46, 0.58, 0.7])
TWINE = ramp("twine", 18, 0.45, [0.22, 0.3, 0.38])
CLOTH_RED = ramp("cloth_red", 356, 0.55, [0.3, 0.38, 0.46, 0.54])
CLOTH_BLUE = ramp("cloth_blue", 222, 0.5, [0.28, 0.36, 0.44, 0.52])
CLOTH_WHITE = ramp("cloth_white", 40, 0.15, [0.66, 0.74, 0.82, 0.89])

# Ores: the strong contrast lives here; each ore also has its own shape.
COAL = ramp("coal", 230, 0.08, [0.08, 0.14, 0.22])
IRON = ramp("iron", 24, 0.5, [0.35, 0.46, 0.58, 0.7])
GOLD = ramp("gold", 46, 0.9, [0.42, 0.55, 0.68, 0.82])
GARNET = ramp("garnet", 340, 0.7, [0.3, 0.44, 0.58, 0.8])

# Deep: cold and dim.
DEEP = ramp("deepstone", 228, 0.16, [0.13, 0.19, 0.25, 0.31, 0.37])

# Hell: grim, dark, with hot accents.
HELLROCK = ramp("hellrock", 6, 0.42, [0.1, 0.14, 0.19, 0.24, 0.3])
EMBER = ramp("ember", 18, 0.9, [0.35, 0.47, 0.6], shift=0.6)
OBSIDIAN = ramp("obsidian", 268, 0.3, [0.06, 0.1, 0.15, 0.22, 0.34])
ASH = ramp("ash", 30, 0.06, [0.18, 0.24, 0.3, 0.36])
BRIM_ROCK = ramp("brimstone_rock", 38, 0.35, [0.11, 0.16, 0.21, 0.26])
SULFUR = ramp("sulfur", 54, 0.7, [0.38, 0.5, 0.64, 0.78])
BONE = ramp("bone", 44, 0.25, [0.3, 0.45, 0.6, 0.73, 0.84])
BONE_GAP = ramp("bone_gap", 20, 0.3, [0.06, 0.1])
LAVA = ramp("lava", 16, 0.95, [0.2, 0.36, 0.5, 0.62, 0.74], shift=0.7)
HELLFIRE = ramp("hellfire", 24, 1.0, [0.42, 0.55, 0.7, 0.86], shift=0.6)

# Default runtime tints (biome colours replace these later). The renderer
# multiplies: out = texel * tint / mid, with mid = 153 (the middle grey step).
TINTS = {
    "grass": (124, 196, 82),
    "foliage": (96, 176, 72),
    "pine": (70, 138, 92),
    "water": (64, 140, 214),
}
TINT_MID = 153

# --------------------------------------------------------------- drawing ---


def rng_for(stem):
    return random.Random(zlib.crc32(stem.encode()) ^ 0xDA17E5)


def canvas(c):
    return [[c] * N for _ in range(N)]


def put(img, x, y, c):
    img[y % N][x % N] = c


def hline(img, x0, x1, y, c):
    for x in range(x0, x1):
        put(img, x, y, c)


def vline(img, x, y0, y1, c):
    for y in range(y0, y1):
        put(img, x, y, c)


def rect(img, x0, y0, w, h, c):
    for y in range(y0, y0 + h):
        for x in range(x0, x0 + w):
            put(img, x, y, c)


SHAPES = {
    "dot2": [(0, 0), (1, 0)],
    "tall2": [(0, 0), (0, 1)],
    "sq": [(0, 0), (1, 0), (0, 1), (1, 1)],
    "l3": [(0, 0), (1, 0), (0, 1)],
    "bar3": [(0, 0), (1, 0), (2, 0)],
    "blob5": [(0, 0), (1, 0), (2, 0), (0, 1), (1, 1)],
    "blob6": [(0, 0), (1, 0), (0, 1), (1, 1), (2, 1), (1, 2)],
    "blob7": [(1, 0), (2, 0), (0, 1), (1, 1), (2, 1), (1, 2), (2, 2)],
    "lump9": [(1, 0), (2, 0), (0, 1), (1, 1), (2, 1), (3, 1), (0, 2), (1, 2), (2, 2), (1, 3), (2, 3)],
}


def cluster(img, x, y, shape, r, base, lit=True, shadow_out=None):
    """Paint a pixel cluster from ramp r at step `base`, lit from the top-left:
    pixels with an open top/left side get base+1, open bottom/right get base-1.
    shadow_out paints the texels just below/right outside the shape."""
    pts = SHAPES[shape] if isinstance(shape, str) else shape
    cells = {((x + dx) % N, (y + dy) % N) for dx, dy in pts}
    for cx, cy in cells:
        step = base
        if lit:
            top_open = ((cx, (cy - 1) % N) not in cells) or (((cx - 1) % N, cy) not in cells)
            bottom_open = ((cx, (cy + 1) % N) not in cells) and (((cx + 1) % N, cy) not in cells)
            if top_open and not bottom_open:
                step = base + 1
            elif bottom_open and not top_open:
                step = base - 1
        img[cy][cx] = r[max(0, min(len(r) - 1, step))]
    if shadow_out is not None:
        for cx, cy in cells:
            for ox, oy in ((1, 0), (0, 1), (1, 1)):
                p = ((cx + ox) % N, (cy + oy) % N)
                if p not in cells:
                    img[p[1]][p[0]] = shadow_out
    return cells


def _wrapd(a, b):
    d = abs(a - b) % N
    return min(d, N - d)


def scatter(img, rng, shapes, r, steps, count, min_gap=2):
    """Place `count` deliberate clusters at well-spaced positions."""
    placed = []
    tries = 0
    while len(placed) < count and tries < 400:
        tries += 1
        x, y = rng.randrange(N), rng.randrange(N)
        if any(_wrapd(x, px) + _wrapd(y, py) < min_gap + 2 for px, py in placed):
            continue
        placed.append((x, y))
        cluster(img, x, y, rng.choice(shapes), r, rng.choice(steps))
    return placed


def bevel_rect(img, x0, y0, w, h, r, base, gap):
    """A lit slab: top/left edge base+1, bottom/right edge base-1, 1px gap
    colour along its bottom and right."""
    iw, ih = w - 1, h - 1
    rect(img, x0, y0, iw, ih, r[base])
    hline(img, x0, x0 + iw, y0, r[base + 1])
    vline(img, x0, y0, y0 + ih, r[base + 1])
    hline(img, x0 + 1, x0 + iw, y0 + ih - 1, r[base - 1])
    vline(img, x0 + iw - 1, y0 + 1, y0 + ih, r[base - 1])
    hline(img, x0, x0 + w, y0 + h - 1, gap)
    vline(img, x0 + w - 1, y0, y0 + h, gap)


# ------------------------------------------------------------ overworld ---

def gen_stone(rng, r=STONE, cracks=2):
    img = canvas(r[2])
    scatter(img, rng, ["blob5", "blob6", "l3", "sq"], r, [1, 3], 5)
    for _ in range(cracks):  # short fractures, lit on their upper lip
        x, y = rng.randrange(N), rng.randrange(N)
        for i in range(3):
            put(img, x + i, y + i // 2, r[1])
            put(img, x + i, y + i // 2 - 1, r[3])
    return img


def gen_dirt(rng):
    img = canvas(DIRT[2])
    scatter(img, rng, ["blob5", "l3", "sq", "blob6"], DIRT, [1, 3], 6)
    for _ in range(2):  # pebbles: a lit pair over its shadow
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, DIRT[4])
        put(img, x + 1, y, DIRT[3])
        put(img, x, y + 1, DIRT[1])
        put(img, x + 1, y + 1, DIRT[1])
    return img


def gen_grass_top(rng):
    img = canvas(TINT_G[2])
    scatter(img, rng, ["blob5", "l3", "sq"], TINT_G, [1, 3], 6, min_gap=1)
    for _ in range(9):  # blade tips: lit tip over its shadow
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, TINT_G[3])
        put(img, x, y + 1, TINT_G[1])
    return img


FRINGE = [3, 4, 3, 2, 3, 4, 5, 4, 3, 3, 4, 3, 2, 3, 4, 3]  # turf depth per column


def gen_grass_side(rng):
    """Dirt with a greyscale turf lip. Alpha is the tint mask: 255 = tinted
    turf, 0 = untinted dirt (the block itself stays opaque)."""
    dirt = gen_dirt(rng_for("dirt"))
    img = [[(c[0], c[1], c[2], 0) for c in row] for row in dirt]
    for x in range(N):
        d = FRINGE[x]
        for y in range(d):
            g = TINT_G[4] if y == 0 else (TINT_G[3] if y < d - 1 else TINT_G[1])
            if y == 1 and x % 3 == 1:
                g = TINT_G[2]
            img[y][x] = (g[0], g[1], g[2], 255)
        c = DIRT[0]
        img[d][x] = (c[0], c[1], c[2], 0)  # shadow under the turf
    return img


def gen_sand(rng):
    img = canvas(SAND[2])
    for row in range(4):  # wind ripples: short lit dashes over their shadow
        y = row * 4 + rng.randrange(2)
        x = rng.randrange(N)
        w = rng.choice((4, 5, 6))
        hline(img, x, x + w, y, SAND[3])
        hline(img, x + 1, x + w + 1, y + 1, SAND[1])
    return img


def gen_gravel(rng):
    img = canvas(STONE[1])
    pebbles = [STONE, STONE, STONE, CLAY, DIRT]
    placed = 0
    tries = 0
    taken = set()
    while placed < 14 and tries < 500:  # packed pebbles at irregular spacing
        tries += 1
        x, y = rng.randrange(N), rng.randrange(N)
        shape = rng.choice(["sq", "blob6", "l3", "blob7"])
        cells = {((x + dx) % N, (y + dy) % N) for dx, dy in SHAPES[shape]}
        ring = {((cx + ox) % N, (cy + oy) % N) for cx, cy in cells for ox in (-1, 0, 1) for oy in (-1, 0, 1)}
        if ring & taken:
            continue
        taken |= cells
        r = rng.choice(pebbles)
        cluster(img, x, y, shape, r, 2 + rng.randrange(2) - (1 if r is DIRT else 0), shadow_out=STONE[0])
        placed += 1
    return img


def gen_clay(rng):
    img = canvas(CLAY[2])
    for y in (3, 8, 13):
        x = rng.randrange(N)
        hline(img, x, x + rng.choice((5, 6, 7)), y, CLAY[1])
        hline(img, x + 2, x + 5, y - 1, CLAY[3])
    return img


def gen_cobblestone(rng, mossy=False):
    img = canvas(STONE[0])
    stones = [(0, 0, 6, 5), (6, 0, 5, 4), (11, 0, 5, 5), (0, 5, 4, 5), (4, 4, 6, 6), (10, 5, 6, 4),
              (0, 10, 6, 6), (6, 10, 5, 6), (11, 9, 5, 7)]
    for x0, y0, w, h in stones:
        base = 2 + rng.choice((0, 0, 1))
        for y in range(y0, y0 + h - 1):
            for x in range(x0, x0 + w - 1):
                if (x in (x0, x0 + w - 2)) and (y in (y0, y0 + h - 2)):
                    continue  # rounded corner
                step = base + (1 if (y == y0 or x == x0) else 0) - (1 if (y == y0 + h - 2 or x == x0 + w - 2) else 0)
                put(img, x, y, STONE[step])
    if mossy:
        for x, y, shape in ((1, 4, "bar3"), (9, 8, "blob5"), (4, 14, "bar3"), (12, 3, "l3")):
            cluster(img, x, y, shape, MOSS, 2)
    return img


def gen_bark(rng, r):
    img = canvas(r[2])
    for x in range(0, N, 4):  # furrows: dark line with a lit ridge beside it
        off = rng.randrange(N)
        for y in range(N):
            if (y + off) % 7 != 5:
                put(img, x + ((y + off) // 7) % 2, y, r[0])
                put(img, x + 2, y, r[3] if (y + off) % 7 < 4 else r[2])
    for _ in range(2):
        cluster(img, rng.randrange(N), rng.randrange(N), "tall2", r, 1)
    return img


def gen_log_end(rng, bark, wood):
    img = canvas(wood[2])
    for y in range(N):
        for x in range(N):
            ring = max(abs(x - 7.5), abs(y - 7.5))
            if ring > 6.5:
                img[y][x] = bark[2] if (x + y) % 3 else bark[1]
            elif int(ring) in (2, 5):
                img[y][x] = wood[1]
            elif int(ring) in (3, 6):
                img[y][x] = wood[3]
    for x, y in ((7, 7), (8, 7), (7, 8), (8, 8)):
        img[y][x] = wood[1]  # pith
    for x in range(10, 14):  # drying check
        img[8][x] = wood[0]
    return img


def gen_planks(rng, r):
    """Four 4-px boards, staggered joints, lit top edge, dark gap below. Every
    wood type uses this layout, so the woods read as one family."""
    img = canvas(r[2])
    joints = [3, 11, 6, 14]
    for b in range(4):
        y0 = b * 4
        hline(img, 0, N, y0, r[3])
        hline(img, 0, N, y0 + 3, r[0])
        j = joints[b]
        vline(img, j, y0, y0 + 3, r[0])
        put(img, j + 1, y0, r[4])
        gx = (j + 5) % N  # one grain streak per board
        hline(img, gx, gx + 3, y0 + 2, r[1])
    return img


def gen_planks_vertical(r):
    img = canvas(r[2])
    for x in range(0, N, 4):
        vline(img, x, 0, N, r[3])
        vline(img, x + 3, 0, N, r[0])
    vline(img, 6, 3, 6, r[1])
    vline(img, 10, 9, 12, r[1])
    return img


def gen_leaves(rng, needles=False):
    img = canvas(CLEAR)
    for gy in range(0, N, 4):
        for gx in range(0, N, 4):
            if needles:
                x, y = gx + rng.randrange(2), gy + rng.randrange(2)
                for i in range(3):
                    put(img, x + i, y + i, TINT_G[3 if i < 2 else 2])
                put(img, x + 2, y, TINT_G[1])
                put(img, x + 3, y + 1, TINT_G[1])
            else:
                x, y = gx + rng.randrange(2) - 1, gy + rng.randrange(2) - 1
                cluster(img, x, y, "blob5", TINT_G, 2 + rng.randrange(2))
    for y in range(N):  # shadowed back layer, with a few see-through gaps
        for x in range(N):
            if img[y][x] is CLEAR and (x * 7 + y * 3 + (5 if needles else 0)) % 9 >= 2:
                img[y][x] = TINT_G[0]
    return img


def gen_tall_grass(rng):
    img = canvas(CLEAR)
    for x, h, lean in ((2, 10, 0), (4, 13, 1), (7, 9, 0), (9, 14, -1), (12, 11, 1), (14, 8, 0)):
        for i in range(h):
            xx = x + (lean if i > h * 2 // 3 else 0)
            put(img, xx, N - 1 - i, TINT_G[1 + min(3, i * 4 // h)])
    return img


def gen_vines(rng):
    img = canvas(CLEAR)
    for x in (2, 7, 12):
        xx = x
        for y in range(N - rng.randrange(4)):
            put(img, xx, y, TINT_G[2])
            if y % 3 == 1:
                cluster(img, xx + 1, y, "l3", TINT_G, 3)
            if y % 5 == 4:
                xx += rng.choice((-1, 1))
    return img


def gen_water(rng):
    img = canvas(TINT_G[2])
    for row in range(4):  # gentle swells: lit crest over a cool trough
        y = row * 4
        x = rng.randrange(N)
        hline(img, x, x + 6, y, TINT_G[3])
        hline(img, x + 2, x + 5, y + 1, TINT_G[1])
    return img


def gen_flower(rng, petals):
    img = canvas(CLEAR)
    vline(img, 7, 7, N, STEM[1])
    for x, y in ((6, 11), (5, 10), (8, 13), (9, 12)):
        put(img, x, y, STEM[2])
    for x, y in ((6, 2), (7, 2), (5, 3), (8, 3), (5, 4), (8, 4), (6, 5), (7, 5), (4, 4), (9, 4)):
        put(img, x, y, petals[2])
    for x, y in ((6, 2), (5, 3), (4, 4)):
        put(img, x, y, petals[3])
    for x, y in ((8, 4), (9, 4), (7, 5)):
        put(img, x, y, petals[1])
    centre = (GOLD[3], GOLD[1]) if petals is PETAL_RED else (PETAL_RED[1], PETAL_RED[0])
    for x, y in ((6, 3), (7, 3), (6, 4)):
        put(img, x, y, centre[0])
    put(img, 7, 4, centre[1])
    return img


# ----------------------------------------------------------------- ores ---
# Each ore has its own shape and value, so it reads without relying on hue
# (red-green safe), and none of them see through rock or glow.

def gen_coal_ore(rng):
    img = gen_stone(rng_for("stone"), cracks=0)
    for x, y in ((2, 2), (10, 4), (5, 9), (12, 12)):  # chunky dark lumps
        cluster(img, x, y, "blob6", COAL, 1, shadow_out=STONE[1])
        put(img, x + 1, y, COAL[2])
    return img


def gen_iron_ore(rng):
    img = gen_stone(rng_for("stone"), cracks=0)
    for x, y in ((2, 2), (10, 4), (5, 9), (12, 12)):  # rounded nodules in pairs
        cluster(img, x, y, "sq", IRON, 2, shadow_out=STONE[1])
        cluster(img, x + 2, y + 2, "dot2", IRON, 1)
    return img


def gen_gold_ore(rng):
    img = gen_deepstone(rng_for("deepstone"))
    for x, y in ((3, 3), (11, 2), (6, 10), (13, 11)):  # bright nuggets
        cluster(img, x, y, "l3", GOLD, 2, shadow_out=DEEP[0])
        put(img, x, y, GOLD[3])
    return img


def gen_garnet_ore(rng):
    img = gen_deepstone(rng_for("deepstone"))
    for x, y in ((2, 4), (10, 2), (7, 11), (13, 9)):  # faceted diamonds
        put(img, x + 1, y, GARNET[3])
        put(img, x, y + 1, GARNET[2])
        put(img, x + 1, y + 1, GARNET[2])
        put(img, x + 2, y + 1, GARNET[1])
        put(img, x + 1, y + 2, GARNET[0])
    return img


def gen_hellfire_ore(rng):
    img = gen_hellrock(rng_for("hellrock"))
    for x, y in ((2, 2), (10, 1), (6, 9), (13, 10)):  # upright shards, hot core
        vline(img, x + 1, y, y + 4, HELLFIRE[2])
        put(img, x + 1, y + 1, HELLFIRE[3])
        put(img, x, y + 2, HELLFIRE[1])
        put(img, x + 2, y + 3, HELLFIRE[0])
    return img


# ------------------------------------------------------------ deep, hell ---

def gen_deepstone(rng, banded=True):
    img = canvas(DEEP[2])
    if banded:
        for y, x0, w in ((4, rng.randrange(N), 9), (11, rng.randrange(N), 7)):  # broken bedding planes
            hline(img, x0, x0 + w, y, DEEP[1])
            hline(img, x0 + 1, x0 + w - 2, y - 1, DEEP[3])
    scatter(img, rng, ["blob5", "l3", "sq"], DEEP, [1, 3], 4)
    return img


def gen_hellrock(rng):
    img = canvas(HELLROCK[2])
    scatter(img, rng, ["blob6", "blob5", "l3"], HELLROCK, [1, 3], 5)
    x, y = rng.randrange(N), rng.randrange(N)
    for i in range(6):  # one smouldering seam
        put(img, x + i, y + i // 2, EMBER[0])
    return img


def gen_obsidian(rng):
    img = canvas(OBSIDIAN[1])
    scatter(img, rng, ["blob6", "blob7"], OBSIDIAN, [0, 2], 4)
    for x, y in ((3, 2), (11, 9)):  # glassy streaks
        put(img, x, y, OBSIDIAN[4])
        put(img, x + 1, y + 1, OBSIDIAN[3])
        put(img, x + 2, y + 2, OBSIDIAN[3])
    return img


def gen_ash(rng):
    img = canvas(ASH[1])
    scatter(img, rng, ["blob5", "l3", "sq"], ASH, [0, 2], 6, min_gap=1)
    x, y = rng.randrange(N), rng.randrange(N)  # one ember
    put(img, x, y, EMBER[1])
    put(img, x + 1, y, EMBER[0])
    return img


def gen_brimstone(rng):
    img = canvas(BRIM_ROCK[1])
    scatter(img, rng, ["blob5", "l3"], BRIM_ROCK, [0, 2], 4)
    for x, y in ((2, 3), (10, 6), (5, 12)):  # sulfur crystals, lit left facet
        vline(img, x, y, y + 3, SULFUR[2])
        vline(img, x + 1, y + 1, y + 3, SULFUR[1])
        put(img, x, y, SULFUR[3])
    return img


def gen_bone(rng, skull=False):
    img = canvas(BONE_GAP[0])
    for x, y, horiz in ((1, 2, True), (8, 6, False), (3, 10, True), (12, 12, True), (13, 1, False)):
        if horiz:
            hline(img, x, x + 5, y, BONE[3])
            hline(img, x, x + 5, y + 1, BONE[2])
            for ex in (x - 1, x + 5):
                put(img, ex, y, BONE[4])
                put(img, ex, y + 1, BONE[2])
                put(img, ex, y + 2, BONE[1])
        else:
            vline(img, x, y, y + 5, BONE[3])
            vline(img, x + 1, y, y + 5, BONE[2])
            for ey in (y - 1, y + 5):
                put(img, x - 1, ey, BONE[4])
                put(img, x + 2, ey, BONE[1])
    if skull:  # rare variant only, so it never forms a grid
        rect(img, 5, 1, 5, 4, BONE[3])
        hline(img, 5, 10, 1, BONE[4])
        put(img, 6, 3, BONE_GAP[0])
        put(img, 8, 3, BONE_GAP[0])
        hline(img, 6, 9, 5, BONE[1])
    return img


def gen_lava(rng):
    img = canvas(LAVA[2])
    for x, y, shape in ((1, 1, "lump9"), (8, 3, "blob7"), (3, 9, "blob6"), (11, 11, "lump9")):
        cluster(img, x, y, shape, LAVA, 3)
    for x, y in ((6, 0), (13, 7), (0, 13)):  # cooling crust
        cluster(img, x, y, "blob5", LAVA, 0, lit=False)
    return img


# ----------------------------------------------------------------- town ---

def gen_stone_bricks(rng, mossy=False, cracked=False):
    img = canvas(BRICK[0])
    for row in range(4):
        y0 = row * 4
        off = 0 if row % 2 == 0 else 4
        for bx in range(2):
            x0 = (off + bx * 8) % N
            base = 2 + (1 if (row + bx) % 3 == 0 else 0)
            for y in range(y0, y0 + 3):
                for x in range(x0, x0 + 7):
                    step = base + (1 if y == y0 else 0) - (1 if y == y0 + 2 else 0)
                    put(img, x, y, BRICK[step])
    if mossy:
        for x, y, shape in ((2, 3, "bar3"), (9, 7, "l3"), (5, 11, "blob5"), (13, 15, "bar3")):
            cluster(img, x, y, shape, MOSS, 2)
    if cracked:
        for x, y in ((3, 1), (11, 9)):
            put(img, x, y, BRICK[0])
            put(img, x + 1, y + 1, BRICK[0])
            put(img, x + 1, y, BRICK[3])
    return img


def gen_sandstone(rng):
    img = canvas(SANDSTONE[2])
    for course in range(2):
        y0 = course * 8
        hline(img, 0, N, y0, SANDSTONE[3])
        hline(img, 0, N, y0 + 7, SANDSTONE[0])
        hline(img, 0, N, y0 + 3, SANDSTONE[1])  # carved groove
        hline(img, 0, N, y0 + 4, SANDSTONE[3])
        j = 4 if course == 0 else 12
        vline(img, j, y0, y0 + 7, SANDSTONE[0])
        vline(img, j + 1, y0, y0 + 7, SANDSTONE[3])
    return img


def gen_plaster(rng):
    img = canvas(PLASTER[3])
    for x, y, shape in ((3, 4, "l3"), (11, 10, "dot2"), (7, 13, "dot2")):
        cluster(img, x, y, shape, PLASTER, 2, lit=False)
    return img


def gen_timber_frame(rng, cross=False):
    img = gen_plaster(rng_for("plaster"))
    for i in range(N):
        put(img, i, 0, BEAM[2])
        put(img, i, N - 1, BEAM[0])
        put(img, 0, i, BEAM[2])
        put(img, N - 1, i, BEAM[1])
    braces = [lambda t: (t, N - 1 - t)] + ([lambda t: (t, t)] if cross else [])
    for f in braces:
        for t in range(1, N - 1):
            x, y = f(t)
            put(img, x, y, BEAM[1])
            if x + 1 < N - 1:
                put(img, x + 1, y, BEAM[2])
    hline(img, 1, N - 1, 1, PLASTER[1])  # shadow under the top beam
    return img


def gen_flagstones(rng):
    img = canvas(DIRT[1])
    for x0, y0, w, h, base in ((0, 0, 9, 7, 3), (9, 0, 7, 9, 2), (0, 7, 6, 9, 2), (6, 9, 10, 7, 3), (6, 7, 3, 2, 2)):
        bevel_rect(img, x0, y0, w, h, BRICK, base, DIRT[1])
    return img


def gen_cobbled_road(rng):
    img = canvas(DIRT[0])
    for row in range(4):
        y0 = row * 4
        off = 0 if row % 2 == 0 else 2
        for i in range(4):
            x0 = (off + i * 4) % N
            base = 2 + ((row + i) % 2)
            for y in range(y0, y0 + 3):
                for x in range(x0, x0 + 3):
                    step = base + (1 if (x == x0 or y == y0) else 0) - (1 if (x == x0 + 2 and y == y0 + 2) else 0)
                    put(img, x, y, STONE[step])
    return img


def gen_dirt_path_top(rng):
    img = canvas(DIRT[3])
    scatter(img, rng, ["blob5", "l3"], DIRT, [2, 4], 4)
    for y in (4, 11):  # wheel ruts
        hline(img, 0, N, y, DIRT[2])
    return img


def gen_farmland_top(rng):
    img = canvas(DIRT[1])
    for row in range(4):
        y0 = row * 4
        hline(img, 0, N, y0, DIRT[3])
        hline(img, 0, N, y0 + 1, DIRT[2])
        hline(img, 0, N, y0 + 3, DIRT[0])
    return img


def gen_thatch(rng):
    img = canvas(STRAW[2])
    for row in range(4):
        y0 = row * 4
        for x in range(N):
            if (x + row) % 3 == 0:
                vline(img, x, y0, y0 + 3, STRAW[3])
            elif (x + row) % 3 == 2:
                put(img, x, y0 + 2, STRAW[1])
        hline(img, 0, N, y0 + 3, STRAW[0])
    return img


def gen_clay_tiles(rng):
    img = canvas(TERRACOTTA[2])
    for row in range(4):
        y0 = row * 4
        off = 0 if row % 2 == 0 else 2
        for i in range(4):
            x0 = (off + i * 4) % N
            vline(img, x0, y0, y0 + 3, TERRACOTTA[1])
            vline(img, x0 + 1, y0, y0 + 3, TERRACOTTA[3])
            put(img, x0 + 1, y0, TERRACOTTA[4])
        hline(img, 0, N, y0 + 3, TERRACOTTA[0])
    return img


def gen_wood_shingles(rng):
    img = canvas(SHINGLE[2])
    widths = [[5, 6, 5], [4, 7, 5], [6, 5, 5], [5, 5, 6]]
    for row in range(4):
        y0 = row * 4
        x = row * 2
        for w in widths[row]:
            vline(img, x, y0, y0 + 3, SHINGLE[0])
            hline(img, x + 1, x + w, y0, SHINGLE[3])
            x += w
        hline(img, 0, N, y0 + 3, SHINGLE[0])
    return img


def gen_slate_tiles(rng):
    img = canvas(SLATE[1])
    for row in range(4):
        y0 = row * 4
        off = 0 if row % 2 == 0 else 3
        for i in range(3):
            x0 = (off + i * 6) % N
            w = 6 if i < 2 else 4
            for x in range(x0, x0 + w - 1):
                put(img, x, y0, SLATE[3])
                put(img, x, y0 + 1, SLATE[2])
                put(img, x, y0 + 2, SLATE[2])
        hline(img, 0, N, y0 + 3, SLATE[0])
    return img


def gen_glass(rng):
    img = canvas(CLEAR)
    for i in range(N):
        put(img, i, 0, GLASS[2])
        put(img, 0, i, GLASS[2])
        put(img, i, N - 1, GLASS[0])
        put(img, N - 1, i, GLASS[0])
    for x, y in ((3, 5), (4, 4), (5, 3), (9, 12), (10, 11)):
        put(img, x, y, GLASS[1])
    return img


def gen_iron_bars(rng):
    img = canvas(CLEAR)
    for x in (1, 5, 9, 13):
        vline(img, x, 0, N, METAL[3])
        vline(img, x + 1, 0, N, METAL[1])
    for y in (0, 8):
        hline(img, 0, N, y, METAL[4])
        hline(img, 0, N, y + 1, METAL[1])
    return img


def gen_lantern(rng, fire):
    img = canvas(CLEAR)
    vline(img, 7, 1, 3, METAL[3])
    hline(img, 5, 11, 3, METAL[3])
    hline(img, 4, 12, 4, METAL[2])
    for y in range(5, 12):
        put(img, 4, y, METAL[3])
        put(img, 11, y, METAL[1])
        for x in range(5, 11):
            hot = 6 <= x <= 9 and 7 <= y <= 9
            put(img, x, y, fire[3] if hot else (fire[2] if 5 < x < 10 else fire[1]))
    hline(img, 4, 12, 12, METAL[2])
    hline(img, 5, 11, 13, METAL[0])
    return img


def gen_torch(rng):
    img = canvas(CLEAR)
    vline(img, 7, 7, N, OAK[2])
    vline(img, 8, 7, N, OAK[0])
    put(img, 7, 6, TWINE[1])
    put(img, 8, 6, TWINE[0])
    for x, y, s in ((7, 3, 2), (8, 3, 2), (7, 4, 3), (8, 4, 3), (7, 5, 3), (8, 5, 2), (7, 2, 1), (6, 4, 1), (9, 5, 1)):
        put(img, x, y, FLAME[s])
    return img


def gen_hay_bale(rng):
    img = canvas(STRAW[2])
    for y in range(N):
        for x in range(0, N, 3):
            put(img, x + (y // 4) % 2, y, STRAW[3] if y % 4 != 3 else STRAW[1])
    for x in (4, 11):
        vline(img, x, 0, N, TWINE[1])
        vline(img, x + 1, 0, N, TWINE[0])
    return img


def gen_hay_bale_top(rng):
    img = canvas(STRAW[1])
    for gy in range(0, N, 3):
        for gx in range(0, N, 3):
            cluster(img, gx + (gy // 3) % 2, gy, "dot2", STRAW, 3)
    for x in (4, 11):
        vline(img, x, 0, N, TWINE[1])
    return img


def gen_barrel(rng):
    img = canvas(OAK[2])
    for x in range(0, N, 4):
        vline(img, x, 0, N, OAK[1])
        vline(img, x + 1, 0, N, OAK[3])
    for y in (2, 12):
        hline(img, 0, N, y, METAL[3])
        hline(img, 0, N, y + 1, METAL[1])
    return img


def gen_barrel_top(rng):
    img = gen_planks(rng_for("oak_planks"), OAK)
    for y in range(N):
        for x in range(N):
            d = ((x - 7.5) ** 2 + (y - 7.5) ** 2) ** 0.5
            if d > 7.4:
                img[y][x] = OAK[1]
            elif d > 6.2:
                img[y][x] = METAL[3] if (x + y) < 15 else METAL[1]
    return img


def gen_crate(rng):
    img = gen_planks(rng_for("pine_planks"), PINE)
    for i in range(N):
        for c, x, y in ((PINE[4], i, 0), (PINE[3], i, 1), (PINE[1], i, N - 2), (PINE[0], i, N - 1),
                        (PINE[4], 0, i), (PINE[3], 1, i), (PINE[1], N - 2, i), (PINE[0], N - 1, i)):
            put(img, x, y, c)
    for t in range(2, N - 2):
        put(img, t, N - 1 - t, PINE[3])
        put(img, t + 1, N - 1 - t, PINE[1])
    return img


def gen_bell(rng):
    img = canvas(CLEAR)
    hline(img, 5, 11, 0, BEAM[2])
    vline(img, 7, 1, 3, METAL[2])
    for y in range(3, 13):
        half = 2 + (y - 3) // 3 + (1 if y >= 11 else 0)
        for x in range(8 - half, 8 + half):
            step = 3 if x < 7 else (2 if x < 9 else 1)
            put(img, x, y, BRONZE[step - (1 if y == 10 else 0)])
    hline(img, 3, 13, 13, BRONZE[4])
    put(img, 7, 14, METAL[1])
    put(img, 8, 14, METAL[1])
    return img


def gen_cloth(rng, r):
    img = canvas(r[2])
    for y in range(N):
        for x in range(N):
            if (x // 2 + y // 2) % 2 == 0 and (x + y) % 2 == 0:
                img[y][x] = r[3]
            elif (x // 2 + y // 2) % 2 == 1 and (x + y) % 2 == 1:
                img[y][x] = r[1]
    return img


def gen_ladder(rng):
    img = canvas(CLEAR)
    for x in (2, 12):
        vline(img, x, 0, N, OAK[3])
        vline(img, x + 1, 0, N, OAK[1])
    for y in (1, 5, 9, 13):
        hline(img, 4, 12, y, OAK[3])
        hline(img, 4, 12, y + 1, OAK[1])
    return img


def gen_door(rng, top):
    img = gen_planks_vertical(OAK)
    if top:
        for y in range(3, 9):
            for x in range(3, 13):
                if x in (3, 12, 7, 8) or y in (3, 8):
                    img[y][x] = OAK[1] if (x == 12 or y == 8) else OAK[3]
                else:
                    img[y][x] = CLEAR
    else:
        for y in (2, 12):
            hline(img, 1, 10, y, METAL[3])
            hline(img, 1, 10, y + 1, METAL[1])
        put(img, 12, 7, METAL[4])
        put(img, 12, 8, METAL[2])
    return img


def gen_trapdoor(rng):
    img = gen_planks(rng_for("oak_planks"), OAK)
    for i in range(N):
        put(img, i, 0, OAK[4])
        put(img, 0, i, OAK[4])
        put(img, i, N - 1, OAK[0])
        put(img, N - 1, i, OAK[0])
    for gx in (3, 10):
        for gy in (3, 10):
            rect(img, gx, gy, 3, 3, CLEAR)
    return img


# -------------------------------------------------------------- registry ---

GENERATORS = {
    # Core and surface.
    "stone": gen_stone,
    "dirt": gen_dirt,
    "grass_side": gen_grass_side,
    "grass_top": gen_grass_top,
    "sand": gen_sand,
    "hellrock": gen_hellrock,
    "oak_log": lambda rng: gen_bark(rng, OAK_BARK),
    "oak_log_top": lambda rng: gen_log_end(rng, OAK_BARK, OAK),
    "oak_planks": lambda rng: gen_planks(rng, OAK),
    "oak_leaves": lambda rng: gen_leaves(rng),
    "pine_log": lambda rng: gen_bark(rng, PINE_BARK),
    "pine_log_top": lambda rng: gen_log_end(rng, PINE_BARK, PINE),
    "pine_planks": lambda rng: gen_planks(rng, PINE),
    "pine_needles": lambda rng: gen_leaves(rng, needles=True),
    "gravel": gen_gravel,
    "clay": gen_clay,
    "cobblestone": gen_cobblestone,
    "mossy_cobblestone": lambda rng: gen_cobblestone(rng_for("cobblestone"), mossy=True),
    # Town.
    "stone_bricks": gen_stone_bricks,
    "mossy_stone_bricks": lambda rng: gen_stone_bricks(rng, mossy=True),
    "cracked_stone_bricks": lambda rng: gen_stone_bricks(rng, cracked=True),
    "sandstone": gen_sandstone,
    "plaster": gen_plaster,
    "timber_frame": gen_timber_frame,
    "timber_frame_cross": lambda rng: gen_timber_frame(rng, cross=True),
    "flagstones": gen_flagstones,
    "cobbled_road": gen_cobbled_road,
    "dirt_path_top": gen_dirt_path_top,
    "farmland_top": gen_farmland_top,
    "thatch": gen_thatch,
    "clay_tiles": gen_clay_tiles,
    "wood_shingles": gen_wood_shingles,
    "slate_tiles": gen_slate_tiles,
    "blackwood_log": lambda rng: gen_bark(rng, BLACK_BARK),
    "blackwood_log_top": lambda rng: gen_log_end(rng, BLACK_BARK, BLACKWOOD),
    "blackwood_planks": lambda rng: gen_planks(rng, BLACKWOOD),
    "stained_planks": lambda rng: gen_planks(rng, STAINED),
    "glass": gen_glass,
    "iron_bars": gen_iron_bars,
    "lantern": lambda rng: gen_lantern(rng, FLAME),
    "soul_lantern": lambda rng: gen_lantern(rng, SOUL),
    "torch": gen_torch,
    "hay_bale": gen_hay_bale,
    "hay_bale_top": gen_hay_bale_top,
    "barrel": gen_barrel,
    "barrel_top": gen_barrel_top,
    "crate": gen_crate,
    "bell": gen_bell,
    "cloth_red": lambda rng: gen_cloth(rng, CLOTH_RED),
    "cloth_blue": lambda rng: gen_cloth(rng, CLOTH_BLUE),
    "cloth_white": lambda rng: gen_cloth(rng, CLOTH_WHITE),
    # Worldgen.
    "deepstone": gen_deepstone,
    "deepstone_top": lambda rng: gen_deepstone(rng_for("deepstone"), banded=False),
    "coal_ore": gen_coal_ore,
    "iron_ore": gen_iron_ore,
    "gold_ore": gen_gold_ore,
    "garnet_ore": gen_garnet_ore,
    "obsidian": gen_obsidian,
    "ash": gen_ash,
    "brimstone": gen_brimstone,
    "bone": gen_bone,
    "lava": gen_lava,
    "hellfire_ore": gen_hellfire_ore,
    # Shaped blocks, plants and fluids.
    "tall_grass": gen_tall_grass,
    "flower_red": lambda rng: gen_flower(rng, PETAL_RED),
    "flower_gold": lambda rng: gen_flower(rng, PETAL_GOLD),
    "ladder": gen_ladder,
    "door_bottom": lambda rng: gen_door(rng, False),
    "door_top": lambda rng: gen_door(rng, True),
    "trapdoor": gen_trapdoor,
    "vines": gen_vines,
    "water": gen_water,
    # Variants, picked per voxel at runtime (textures.json "variants").
    "stone_v1": gen_stone,
    "stone_v2": lambda rng: gen_stone(rng, cracks=0),
    "dirt_v1": gen_dirt,
    "grass_top_v1": gen_grass_top,
    "sand_v1": gen_sand,
    "gravel_v1": gen_gravel,
    "deepstone_v1": gen_deepstone,
    "hellrock_v1": gen_hellrock,
    "ash_v1": gen_ash,
    "bone_v1": lambda rng: gen_bone(rng, skull=True),
}


def to_rgba(img):
    out = []
    for row in img:
        r = []
        for c in row:
            if c is None:
                r.append((0, 0, 0, 0))
            elif len(c) == 4:
                r.append(tuple(c))
            else:
                r.append((c[0], c[1], c[2], 255))
        out.append(r)
    return out


def write_palette():
    data = {
        "comment": "Shared palette: every texel of every block texture uses one of these colours "
                   "(pack_block_textures.py checks). Ramps run dark to light; shadows lean cool, "
                   "highlights warm. 'tints' are default runtime colours for greyscale tinted layers; "
                   "out = texel * tint / tintMid.",
        "ramps": {k: ["%02x%02x%02x" % c for c in v] for k, v in PALETTE.items()},
        "tints": {k: "%02x%02x%02x" % c for k, c in TINTS.items()},
        "tintMid": TINT_MID,
    }
    with open(os.path.join(OUT_DIR, "palette.json"), "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
        f.write("\n")


def main(argv):
    stems = argv[1:] or list(GENERATORS)
    unknown = [s for s in stems if s not in GENERATORS]
    if unknown:
        sys.exit(f"unknown stems: {', '.join(unknown)}")
    os.makedirs(OUT_DIR, exist_ok=True)
    for stem in stems:
        write_png(os.path.join(OUT_DIR, stem + ".png"), to_rgba(GENERATORS[stem](rng_for(stem))))
    write_palette()
    print(f"wrote {len(stems)} textures and palette.json")


if __name__ == "__main__":
    main(sys.argv)
