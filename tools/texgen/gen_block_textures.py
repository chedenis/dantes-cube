#!/usr/bin/env python3
"""Procedural pixel-art generator for Dante's Cube block textures.

Writes one tileable 32x32 RGBA PNG per texture stem into
game/assets/textures/blocks/. The PNGs are committed and are the source of
truth: an artist may repaint any of them by hand, after which that stem should
be left out of regeneration (pass the stems you want on the command line).

Every texture is original, built from tileable value noise, Voronoi cells and
hand-coded shapes with a fixed per-stem seed, so reruns are byte-identical.
Standard library only.

    python3 tools/texgen/gen_block_textures.py            # all stems
    python3 tools/texgen/gen_block_textures.py stone ash  # just these
"""

import math
import os
import random
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngio import write_png  # noqa: E402

N = 32  # texture size; 1 voxel = 1 m = 32 texels
OUT_DIR = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "game", "assets", "textures", "blocks"))


# ---------------------------------------------------------------- helpers ---

def hexpal(*codes):
    return [tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) for c in codes]


def grid(v=0.0):
    return [[v] * N for _ in range(N)]


def rng_for(stem):
    return random.Random(zlib.crc32(stem.encode()) ^ 0xDA17E5)


def smooth(t):
    return t * t * (3 - 2 * t)


def value_noise(rng, period):
    """Tileable value noise with `period` lattice cells across the tile."""
    lat = [[rng.random() for _ in range(period)] for _ in range(period)]
    out = grid()
    s = period / N
    for y in range(N):
        fy = y * s
        y0 = int(fy)
        ty = smooth(fy - y0)
        for x in range(N):
            fx = x * s
            x0 = int(fx)
            tx = smooth(fx - x0)
            a = lat[y0 % period][x0 % period]
            b = lat[y0 % period][(x0 + 1) % period]
            c = lat[(y0 + 1) % period][x0 % period]
            d = lat[(y0 + 1) % period][(x0 + 1) % period]
            out[y][x] = (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty
    return out


def fbm(rng, periods=(4, 8, 16), weights=(0.55, 0.3, 0.15)):
    out = grid()
    for p, wgt in zip(periods, weights):
        n = value_noise(rng, p)
        for y in range(N):
            for x in range(N):
                out[y][x] += n[y][x] * wgt
    return normalize(out)


def normalize(g):
    lo = min(min(r) for r in g)
    hi = max(max(r) for r in g)
    span = (hi - lo) or 1.0
    return [[(v - lo) / span for v in r] for r in g]


def wrapd(a, b):
    d = abs(a - b) % N
    return min(d, N - d)


def voronoi(rng, count, jitter_min=0.0):
    """Tileable Voronoi: returns (f1, f2, cell index, points) grids."""
    pts = [(rng.uniform(0, N), rng.uniform(0, N)) for _ in range(count)]
    f1, f2, cell = grid(), grid(), [[0] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            ds = sorted((math.hypot(wrapd(x + 0.5, px), wrapd(y + 0.5, py)), i) for i, (px, py) in enumerate(pts))
            f1[y][x], cell[y][x] = ds[0]
            f2[y][x] = ds[1][0]
    return f1, f2, cell, pts


def emboss(h, strength=1.0):
    """Directional light from the top-left on a height field, -1..1."""
    out = grid()
    for y in range(N):
        for x in range(N):
            out[y][x] = (h[(y - 1) % N][(x - 1) % N] - h[(y + 1) % N][(x + 1) % N]) * strength
    return out


BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def shade(pal, v, x, y, dither=0.5):
    """Pick a palette entry for v in 0..1 with ordered dithering."""
    t = v * (len(pal) - 1) + (BAYER[y % 4][x % 4] / 16.0 - 0.5) * dither
    return pal[max(0, min(len(pal) - 1, int(round(t))))]


def paint(pal, g, dither=0.5):
    return [[shade(pal, max(0.0, min(1.0, g[y][x])), x, y, dither) for x in range(N)] for y in range(N)]


def put(img, x, y, c):
    img[y % N][x % N] = c


def to_rgba(img):
    """None marks a transparent texel (cutout blocks such as leaves); a 4-tuple
    keeps its own alpha (translucent water)."""
    return [[(0, 0, 0, 0) if c is None else (c if len(c) == 4 else (c[0], c[1], c[2], 255)) for c in row]
            for row in img]


def mix(c1, c2, t):
    return tuple(int(round(a + (b - a) * t)) for a, b in zip(c1, c2))


# ------------------------------------------------------------- materials ---

STONE = hexpal("2b2a2e", "3d3c41", "504f55", "64636a", "7a7980", "93929a")
DEEP = hexpal("15171f", "1f2330", "2a2f40", "363c50", "454c62", "586079")
DIRT = hexpal("2e1d13", "3f2818", "52341f", "654229", "7a5334", "8f6743")
GRASS = hexpal("1f3315", "2b471b", "385a21", "476e29", "5a8432", "729b3e")
SAND = hexpal("8a7550", "a08a5e", "b59f6e", "c7b27f", "d6c391", "e3d3a6")
HELLROCK = hexpal("1d0c0b", "2c1210", "3d1814", "501f18", "64281d", "7a3324")
OBSIDIAN = hexpal("08060c", "110c18", "1a1325", "251b33", "342646", "4a3962")
ASH = hexpal("3a3735", "4a4643", "5b5653", "6d6864", "807b76", "958f89")
EMBER = hexpal("7a1d0a", "c2410f", "f07a1a", "ffc04a")
BRIM_ROCK = hexpal("231a0c", "33260f", "463412", "5a4317")
SULFUR = hexpal("6b6012", "978a18", "c2b425", "dcd23f", "eeea78", "fbfbc4")
BONE = hexpal("4d4232", "7d6f58", "a89a7e", "cbbf9f", "e6dcbf", "f7f0da")
BONE_GAP = hexpal("120c08", "1c140d", "281c12")
LAVA = hexpal("2a0603", "5e0d04", "a3200a", "e04d10", "ff8a1e", "ffc548", "fff1a0")
COAL = hexpal("0b0b0d", "17171a", "25252a", "3a3a42")
IRON = hexpal("4e2a1a", "7a432a", "a5623f", "c98a63", "e3b394")
GOLD = hexpal("5a3d07", "8c630c", "c29416", "eec633", "fff07a", "fffbe0")
GARNET = hexpal("2a0410", "52091e", "800f2c", "b01c3c", "dd4a5e", "ff9aa2")
HELLFIRE = hexpal("5c0a00", "a81e00", "ec5a00", "ffa21a", "ffe066", "fffbe6")


def gen_stone(rng, pal=STONE):
    h = fbm(rng, (4, 8, 16), (0.45, 0.33, 0.22))
    strata = value_noise(rng, 4)
    f1, f2, _, _ = voronoi(rng, 6)
    lit = emboss(h, 0.7)
    g = grid()
    for y in range(N):
        for x in range(N):
            edge = f2[y][x] - f1[y][x]
            v = 0.5 + 0.3 * h[y][x] + lit[y][x] + 0.08 * math.sin(2 * math.pi * (x + 6 * strata[y][x]) / 16)
            if edge < 0.6:
                v = 0.0  # hairline fracture
            elif edge < 1.2:
                v -= 0.15
            g[y][x] = v
    return paint(pal, g, dither=0.7)


def gen_deepstone(rng, banded=True):
    h = fbm(rng, (4, 8, 16), (0.4, 0.35, 0.25))
    warp = value_noise(rng, 4)
    f1, f2, _, _ = voronoi(rng, 5)
    lit = emboss(h, 1.8)
    g = grid()
    for y in range(N):
        for x in range(N):
            band = math.sin(2 * math.pi * (y + 5 * warp[y][x]) / 8) if banded else 0.0
            v = 0.4 + 0.3 * h[y][x] + 0.14 * band + lit[y][x]
            if f2[y][x] - f1[y][x] < 0.8:
                v = 0.02
            g[y][x] = v
    img = paint(DEEP, g)
    # sparse cold mica glints
    for _ in range(5):
        put(img, rng.randrange(N), rng.randrange(N), (118, 132, 168))
    return img


def gen_dirt(rng):
    h = fbm(rng, (4, 8, 16), (0.35, 0.35, 0.3))
    g = [[0.25 + 0.55 * v for v in r] for r in h]
    img = paint(DIRT, g, dither=0.8)
    for _ in range(9):  # pebbles
        x, y = rng.randrange(N), rng.randrange(N)
        light = rng.random() < 0.6
        base = DIRT[4] if light else DIRT[1]
        put(img, x, y, base)
        put(img, x + 1, y, base)
        put(img, x, y + 1, DIRT[5] if light else DIRT[2])
        put(img, x + 1, y + 1, DIRT[0])
    for _ in range(3):  # root threads
        x, y = rng.randrange(N), rng.randrange(N)
        for _ in range(rng.randint(3, 6)):
            put(img, x, y, (104, 78, 52))
            x += rng.choice((-1, 0, 1))
            y += 1
    return img


def gen_grass_top(rng):
    h = fbm(rng, (4, 8), (0.6, 0.4))
    img = paint(GRASS, [[0.2 + 0.45 * v for v in r] for r in h], dither=0.9)
    for _ in range(70):  # blades: a lit tip over a shadowed root
        x, y = rng.randrange(N), rng.randrange(N)
        tone = rng.randint(3, 5)
        put(img, x, y, GRASS[tone])
        put(img, x, y + 1, GRASS[tone - 2])
    for _ in range(3):  # dry sprigs
        put(img, rng.randrange(N), rng.randrange(N), (150, 140, 70))
    return img


def gen_grass_side(rng):
    img = gen_dirt(random.Random(rng.random()))
    top = gen_grass_top(random.Random(rng.random()))
    fringe = value_noise(rng, 8)
    for x in range(N):
        depth = 3 + int(fringe[0][x] * 4)
        if rng.random() < 0.18:
            depth += rng.randint(2, 4)  # a hanging tuft
        for y in range(depth):
            img[y][x] = top[y][x] if y < depth - 1 else GRASS[1]
        img[depth][x] = DIRT[0]  # shadow under the turf
        img[0][x] = GRASS[rng.randint(3, 5)]
    return img


def gen_sand(rng):
    warp = value_noise(rng, 4)
    h = fbm(rng, (8, 16), (0.5, 0.5))
    g = grid()
    for y in range(N):
        for x in range(N):
            ripple = math.sin(2 * math.pi * (y + 0.25 * x + 4 * warp[y][x]) / 8)
            g[y][x] = 0.5 + 0.22 * ripple + 0.25 * (h[y][x] - 0.5)
    img = paint(SAND, g, dither=1.0)
    for _ in range(14):
        put(img, rng.randrange(N), rng.randrange(N), rng.choice((SAND[0], SAND[5], (150, 120, 90))))
    return img


def gen_hellrock(rng):
    h = fbm(rng)
    f1, f2, cell, _ = voronoi(rng, 6)
    slab = [rng.random() for _ in range(6)]
    lit = emboss(h, 2.0)
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            edge = f2[y][x] - f1[y][x]
            if edge < 0.7:
                img[y][x] = (196, 58, 20) if h[y][x] > 0.45 else (138, 34, 14)  # smouldering seam
            elif edge < 1.5:
                img[y][x] = (92, 26, 16)
            else:
                v = 0.25 + 0.3 * slab[cell[y][x]] + 0.3 * h[y][x] + lit[y][x]
                img[y][x] = shade(HELLROCK, max(0.0, min(1.0, v)), x, y)
    return img


def gen_obsidian(rng):
    f1, f2, cell, pts = voronoi(rng, 5)
    tone = [rng.uniform(0.15, 0.55) for _ in pts]
    h = fbm(rng, (8, 16), (0.6, 0.4))
    g = grid()
    for y in range(N):
        for x in range(N):
            px, py = pts[cell[y][x]]
            # facet gradient: lighter toward the top-left of each shard
            dx = ((x + 0.5 - px + N / 2) % N) - N / 2
            dy = ((y + 0.5 - py + N / 2) % N) - N / 2
            v = tone[cell[y][x]] - 0.025 * (dx + dy) + 0.1 * h[y][x]
            if f2[y][x] - f1[y][x] < 1.0:
                v = 0.85 if (x + y) % 3 else 0.6  # glassy ridge
            g[y][x] = v
    img = paint(OBSIDIAN, g, dither=0.3)
    for _ in range(4):
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, (190, 170, 235))
        put(img, x + 1, y + 1, OBSIDIAN[5])
    return img


def gen_ash(rng):
    h = fbm(rng, (4, 8, 16), (0.4, 0.3, 0.3))
    img = paint(ASH, [[0.15 + 0.7 * v for v in r] for r in h], dither=1.0)
    for _ in range(16):
        put(img, rng.randrange(N), rng.randrange(N), ASH[0] if rng.random() < 0.7 else (24, 22, 21))
    for _ in range(5):  # embers
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, EMBER[rng.randint(1, 3)])
        if rng.random() < 0.5:
            put(img, x + 1, y, EMBER[0])
    return img


def gen_brimstone(rng):
    h = fbm(rng)
    img = paint(BRIM_ROCK, h, dither=0.8)
    for _ in range(14):  # sulfur dust
        put(img, rng.randrange(N), rng.randrange(N), SULFUR[1])
    # Clusters of four-faceted sulfur prisms, lit from the top-left.
    facet_tone = {(True, True): 5, (False, True): 3, (True, False): 2, (False, False): 1}
    cells = [(gx, gy) for gy in range(3) for gx in range(3)]
    for gx, gy in cells:
        if rng.random() < 0.15:
            continue
        cx, cy = gx * 11 + rng.randint(1, 9), gy * 11 + rng.randint(1, 9)
        for _ in range(2):
            px, py = cx + rng.randint(-2, 2), cy + rng.randint(-2, 2)
            rx, ry = rng.choice((1, 2, 2)), rng.choice((3, 4, 4, 5))
            for oy in range(-ry - 1, ry + 2):
                for ox in range(-rx - 1, rx + 2):
                    d = abs(ox) / (rx + 0.5) + abs(oy) / (ry + 0.5)
                    if d <= 1.0:
                        tone = facet_tone[(ox <= 0, oy <= 0)]
                        put(img, px + ox, py + oy, SULFUR[tone] if d < 0.8 else SULFUR[0])
            put(img, px - 1, py - ry + 1, SULFUR[5])  # tip glint
    return img


def draw_bone(img, mask, rng, x0, y0, ang, length):
    dx, dy = math.cos(ang), math.sin(ang)
    nx, ny = -dy, dx
    pts = []
    for i in range(int(length * 2) + 1):
        t = i / 2
        cx, cy = x0 + dx * t, y0 + dy * t
        knob = 1.6 if (t < 1.5 or t > length - 1.5) else 0.9
        for oy in range(-3, 4):
            for ox in range(-3, 4):
                if ox * ox + oy * oy <= knob * knob + 0.6:
                    pts.append((cx + ox, cy + oy, ox * nx + oy * ny))
    for px, py, side in pts:
        xi, yi = int(math.floor(px)) % N, int(math.floor(py)) % N
        tone = 4 if side < -0.4 else (2 if side > 0.6 else 3)
        img[yi][xi] = BONE[tone]
        mask[yi][xi] = True


def draw_skull(img, mask, cx, cy):
    for y in range(-4, 5):
        for x in range(-4, 5):
            d = x * x + (y * 1.15) ** 2
            if d <= 18:
                tone = 4 if x + y < -2 else (2 if x + y > 3 else 3)
                put(img, cx + x, cy + y, BONE[tone])
                mask[(cy + y) % N][(cx + x) % N] = True
    for ex in (-2, 1):  # eye sockets
        for e in ((0, 0), (1, 0), (0, 1), (1, 1)):
            put(img, cx + ex + e[0], cy + e[1], BONE_GAP[0])
    put(img, cx, cy + 3, BONE_GAP[1])  # nasal notch


def outline(img, mask, col):
    for y in range(N):
        for x in range(N):
            if not mask[y][x] and any(mask[(y + oy) % N][(x + ox) % N] for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                img[y][x] = col


def gen_bone(rng):
    h = fbm(rng, (4, 8), (0.6, 0.4))
    img = paint(BONE_GAP, h, dither=1.0)
    for _ in range(4):  # layers: each new one is outlined over the old
        mask = [[False] * N for _ in range(N)]
        for _ in range(3):
            draw_bone(img, mask, rng, rng.uniform(0, N), rng.uniform(0, N), rng.uniform(0, math.pi * 2), rng.uniform(6, 13))
        outline(img, mask, BONE[0])
    mask = [[False] * N for _ in range(N)]
    draw_skull(img, mask, rng.randrange(N), rng.randrange(N))
    outline(img, mask, BONE[0])
    return img


def gen_lava(rng):
    warp_a = value_noise(rng, 4)
    warp_b = value_noise(rng, 4)
    base = value_noise(rng, 8)
    detail = value_noise(rng, 16)
    f1, f2, _, _ = voronoi(rng, 6)
    g = grid()
    for y in range(N):
        for x in range(N):
            wx = int(x + 6 * (warp_a[y][x] - 0.5)) % N
            wy = int(y + 6 * (warp_b[y][x] - 0.5)) % N
            v = 0.65 * base[wy][wx] + 0.35 * detail[y][x]
            crust = f2[y][x] - f1[y][x]
            if v < 0.42 and crust > 1.2:
                v = 0.08 + v * 0.3  # cooling crust plate
            else:
                v = 0.45 + v * 0.6
            g[y][x] = v
    return paint(LAVA, normalize(g), dither=0.6)


def place_nodules(img, rng, pal, clusters, blob_range, glint=None, shape="round"):
    """Ore lumps with a dark rim, lit from the top-left."""
    mask = [[False] * N for _ in range(N)]
    tone = [[0.0] * N for _ in range(N)]
    for _ in range(clusters):
        cx, cy = rng.randrange(N), rng.randrange(N)
        for _ in range(rng.randint(*blob_range)):
            bx, by = cx + rng.randint(-4, 4), cy + rng.randint(-4, 4)
            r = rng.choice((1.0, 1.5, 1.5, 2.0))
            for oy in range(-3, 4):
                for ox in range(-3, 4):
                    if shape == "diamond":
                        inside = abs(ox) + abs(oy) <= r + 0.5
                    elif shape == "shard":
                        inside = abs(ox) * 2 + abs(oy) * 0.8 <= r * 2
                    else:
                        inside = ox * ox + oy * oy <= r * r + 0.5
                    if inside:
                        xi, yi = (bx + ox) % N, (by + oy) % N
                        mask[yi][xi] = True
                        tone[yi][xi] = max(tone[yi][xi], 0.75 - 0.18 * (ox + oy) / max(r, 1.0))
    outline(img, mask, pal[0])
    for y in range(N):
        for x in range(N):
            if mask[y][x]:
                img[y][x] = shade(pal[1:], max(0.0, min(1.0, tone[y][x] - 0.15)), x, y, 0.4)
    if glint:
        for y in range(N):
            for x in range(N):
                if mask[y][x] and not mask[(y - 1) % N][x] and not mask[y][(x - 1) % N] and rng.random() < 0.6:
                    img[y][x] = glint
    return mask


def gen_coal_ore(rng):
    img = gen_stone(rng_for("stone"))
    place_nodules(img, rng, COAL, 4, (2, 4), glint=(96, 96, 110))
    return img


def gen_iron_ore(rng):
    img = gen_stone(rng_for("stone"))
    place_nodules(img, rng, IRON, 4, (2, 3))
    return img


def gen_gold_ore(rng):
    img = gen_deepstone(rng_for("deepstone"))
    place_nodules(img, rng, GOLD, 5, (1, 3), glint=GOLD[5])
    return img


def gen_garnet_ore(rng):
    img = gen_deepstone(rng_for("deepstone"))
    place_nodules(img, rng, GARNET, 4, (1, 2), glint=(255, 214, 220), shape="diamond")
    return img


def gen_hellfire_ore(rng):
    img = gen_hellrock(rng_for("hellrock"))
    mask = place_nodules(img, rng, HELLFIRE, 4, (2, 3), glint=HELLFIRE[5], shape="shard")
    # heat halo on the surrounding rock
    for y in range(N):
        for x in range(N):
            if not mask[y][x] and any(mask[(y + oy) % N][(x + ox) % N] for ox in (-2, 0, 2) for oy in (-2, 0, 2)):
                img[y][x] = mix(img[y][x], (200, 60, 10), 0.35)
    return img


# ------------------------------------------------------------- overworld ---

OAK_BARK = hexpal("231910", "33251a", "463323", "5a432f", "6e553d", "84694d")
OAK_WOOD = hexpal("6e4c2a", "86603a", "9c7449", "b2895a", "c49d6c", "d6b382")
OAK_LEAF = hexpal("15270f", "1f3815", "2b4a1b", "3a5f22", "4d752c", "668f38")
PINE_BARK = hexpal("1e1210", "2f1b16", "43271d", "573427", "6c4431", "80553c")
PINE_WOOD = hexpal("8a6a3c", "a2804a", "b8965a", "cba96b", "dbbc7f", "e8cf98")
PINE_LEAF = hexpal("10241b", "1a3526", "254732", "315a3e", "3f6e4b", "52845b")
GRAVEL = hexpal("2e2b29", "47423e", "5f5954", "77706a", "8f8881", "a8a19a", "6d5e4d", "857160")
CLAY = hexpal("5d6168", "6d727a", "7d838c", "8c939c", "9ba3ab", "acb4bc")
COBBLE = hexpal("2a2826", "403d3a", "57534f", "6d6964", "86827c", "a09b94")
MORTAR = hexpal("231f1b", "2f2a24", "3c3630")
MOSS = hexpal("24381a", "34501f", "476a29", "5e8434")
TRANSPARENT = None


def gen_bark(rng, pal, plated=False):
    ridge = value_noise(rng, 8)
    fine = value_noise(rng, 16)
    breaks = value_noise(rng, 4)
    g = grid()
    for y in range(N):
        for x in range(N):
            # vertical ridges whose positions wander slowly down the trunk
            phase = x + 3.0 * breaks[y][x]
            r = math.sin(2 * math.pi * phase / (8 if plated else 5.333))
            v = 0.5 + 0.32 * r + 0.25 * (fine[y][x] - 0.5) + 0.15 * (ridge[y][x] - 0.5)
            if plated:  # scaly plates: horizontal cuts every few texels per column band
                band = int(phase // 8)
                if (y + band * 5) % 8 == 0:
                    v -= 0.45
                elif (y + band * 5) % 8 == 1:
                    v += 0.15
            g[y][x] = v
    img = paint(pal, g, dither=0.6)
    for _ in range(2 if plated else 3):  # knots and lichen flecks
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, pal[0])
        put(img, x + 1, y, pal[0])
        put(img, x, y - 1, pal[4])
    if not plated:
        for _ in range(6):
            put(img, rng.randrange(N), rng.randrange(N), (98, 112, 84))
    return img


def gen_log_end(rng, bark, wood):
    wob = value_noise(rng, 4)
    c = N / 2 - 0.5 + rng.uniform(-1.5, 1.5)
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            dx, dy = x - c, y - c
            # square-ish rings (the log is a square block) with a wobble
            r = (abs(dx) ** 3 + abs(dy) ** 3) ** (1 / 3) + 1.4 * (wob[y][x] - 0.5)
            if max(abs(x - 15.5), abs(y - 15.5)) > 13.5:
                img[y][x] = shade(bark, 0.25 + 0.5 * wob[y][x], x, y)  # bark rim
            elif max(abs(x - 15.5), abs(y - 15.5)) > 12.5:
                img[y][x] = bark[0]  # cambium line
            elif r < 1.2:
                img[y][x] = wood[0]  # pith
            else:
                ring = (r % 3.0) / 3.0
                v = 0.55 + 0.35 * math.cos(2 * math.pi * ring) * 0.5 + 0.25 * (1 - r / 14)
                img[y][x] = shade(wood, v if ring > 0.2 else 0.15, x, y, 0.3)
    for i in range(int(c), N - 3):  # a radial drying crack
        if rng.random() < 0.85:
            put(img, i, int(c) + (i - int(c)) // 4, wood[0])
    return img


def gen_planks(rng, wood):
    """Three wide boards of uneven width, each joined once and pegged."""
    edges = [0, 11, 21, N]
    img = [[None] * N for _ in range(N)]
    for b in range(3):
        top, bottom = edges[b], edges[b + 1]
        grain = value_noise(random.Random(rng.random()), 16)
        joint = rng.randrange(6, 26)
        tone = rng.uniform(-0.1, 0.1)
        knot = (rng.randrange(N), rng.randrange(top + 3, bottom - 3))
        for y in range(top, bottom):
            yy = y - top
            for x in range(N):
                kd = math.hypot(wrapd(x, knot[0]) * 0.6, y - knot[1])
                wave = 0.8 * math.exp(-kd * kd / 6)  # grain bends round the knot
                v = 0.55 + tone + 0.3 * (grain[(yy * 3) % N][(x // 3) % N] - 0.5)
                v += 0.12 * math.sin((yy + wave * 3) * 2.1 + x * 0.05 + b)
                if kd < 1.3:
                    v = 0.05
                if y == bottom - 1:
                    v = 0.0  # gap
                elif yy == 0:
                    v += 0.2
                img[y][x] = shade(wood, max(0.0, min(1.0, v)), x, y, 0.4)
            if y != bottom - 1:
                img[y][joint] = wood[0]
        for py in (top + 2, bottom - 4):  # pegs either side of the joint
            for px in (joint - 2, joint + 2):
                put(img, px, py, wood[0])
                put(img, px, py - 1, wood[1])
    return img


def gen_leaves(rng, pal, needles=False):
    img = [[TRANSPARENT] * N for _ in range(N)]
    shadow = value_noise(rng, 4)
    count = 150 if needles else 70
    for _ in range(count):
        x, y = rng.randrange(N), rng.randrange(N)
        depth = shadow[y][x]
        tone = 1 + int(depth * 4)
        if needles:  # short diagonal needle strokes
            dx = rng.choice((-1, 1))
            for i in range(rng.randint(3, 5)):
                put(img, x + i * dx, y + i, pal[min(5, tone + (1 if i == 0 else 0))])
        else:  # broad leaf: a small lit lozenge with a dark vein
            for oy in range(-2, 3):
                for ox in range(-1, 2):
                    if abs(ox) + abs(oy) <= 2:
                        lt = tone + (1 if ox + oy < 0 else 0) - (1 if ox + oy > 1 else 0)
                        put(img, x + ox, y + oy, pal[max(0, min(5, lt))])
            put(img, x, y, pal[max(0, tone - 1)])
    # dark fill under the canopy so only a few real holes stay transparent
    for y in range(N):
        for x in range(N):
            if img[y][x] is TRANSPARENT and shadow[y][x] > (0.3 if needles else 0.38):
                img[y][x] = pal[0]
    return img


def gen_gravel(rng):
    f1, f2, cell, pts = voronoi(rng, 30)
    col = [rng.choice((1, 2, 3, 4, 5, 6, 7)) for _ in pts]
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            c = cell[y][x]
            px, py = pts[c]
            dx = ((x + 0.5 - px + N / 2) % N) - N / 2
            dy = ((y + 0.5 - py + N / 2) % N) - N / 2
            if f2[y][x] - f1[y][x] < 0.8:
                img[y][x] = GRAVEL[0]
            else:
                base = GRAVEL[col[c]]
                lit = -0.12 * (dx + dy) / max(1.0, f1[y][x] + 1)
                img[y][x] = mix(base, (255, 255, 255) if lit > 0 else (0, 0, 0), min(0.35, abs(lit) + (0.2 if dx + dy > 2.5 else 0)))
    return img


def gen_clay(rng):
    h = fbm(rng, (4, 8, 16), (0.5, 0.3, 0.2))
    warp = value_noise(rng, 4)
    g = grid()
    for y in range(N):
        for x in range(N):
            g[y][x] = 0.5 + 0.18 * math.sin(2 * math.pi * (y + 4 * warp[y][x]) / 16) + 0.3 * (h[y][x] - 0.5)
    img = paint(CLAY, g, dither=1.0)
    for _ in range(4):  # rust-coloured inclusions
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, (140, 104, 78))
        put(img, x + 1, y, (120, 90, 70))
    return img


def gen_cobblestone(rng, mossy=False):
    f1, f2, cell, pts = voronoi(rng, 11)
    tone = [rng.uniform(0.3, 0.75) for _ in pts]
    h = fbm(rng, (8, 16), (0.5, 0.5))
    moss = fbm(random.Random(rng.random()), (4, 8), (0.7, 0.3))
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            c = cell[y][x]
            edge = f2[y][x] - f1[y][x]
            px, py = pts[c]
            dx = ((x + 0.5 - px + N / 2) % N) - N / 2
            dy = ((y + 0.5 - py + N / 2) % N) - N / 2
            if edge < 1.6:
                img[y][x] = shade(MORTAR, h[y][x], x, y)
                if mossy and moss[y][x] > 0.45:
                    img[y][x] = shade(MOSS, moss[y][x] * 0.8, x, y)
                continue
            # domed stone: lit toward the top-left, darker toward the rim
            v = tone[c] - 0.035 * (dx + dy) - 0.25 * max(0.0, 2.5 - edge) / 2.5 + 0.15 * (h[y][x] - 0.5)
            img[y][x] = shade(COBBLE, max(0.0, min(1.0, v)), x, y, 0.4)
            if mossy and moss[y][x] > 0.62 and dy < 1:
                img[y][x] = shade(MOSS, (moss[y][x] - 0.4) * 1.6, x, y)
    return img


def gen_tall_grass(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for _ in range(11):
        x = rng.randrange(2, N - 2)
        height = rng.randint(14, 30)
        lean = rng.uniform(-0.35, 0.35)
        for i in range(height):
            y = N - 1 - i
            xx = int(round(x + lean * i * i / height))
            if 0 <= xx < N:
                img[y][xx] = GRASS[min(5, 1 + i * 5 // height)]
    return img


def gen_flower(rng, petals, centre):
    img = [[TRANSPARENT] * N for _ in range(N)]
    stem_x = 15 + rng.randint(-1, 1)
    for y in range(14, N):
        img[y][stem_x] = GRASS[2] if y % 5 else GRASS[1]
    for i in range(4):  # two leaves on the stem
        img[24 - i][stem_x - 1 - i] = GRASS[4 - (i > 2)]
        img[27 - i][stem_x + 1 + i] = GRASS[3]
    cy = 10
    spin = rng.uniform(0, math.pi)
    for k in range(5):  # five round petals around the centre
        a = spin + k * 2 * math.pi / 5
        px, py = stem_x - 0.5 + 4.2 * math.cos(a), cy - 0.5 + 4.2 * math.sin(a)
        for oy in range(-4, 5):
            for ox in range(-4, 5):
                x, y = int(round(px)) + ox, int(round(py)) + oy
                d = (x - px) ** 2 + (y - py) ** 2
                if d <= 7.5 and 0 <= x < N and 0 <= y < N:
                    lit = (x - stem_x) + (y - cy)
                    tone = 0 if d > 5.5 else (3 if lit < -2 else (1 if lit > 3 else 2))
                    if img[y][x] is TRANSPARENT or tone > 0:
                        img[y][x] = petals[tone]
    for oy in (-1, 0):
        for ox in (-1, 0):
            img[cy + oy][stem_x + ox] = centre
    return img


# ------------------------------------------------------------ the sea ---

WATER = hexpal("0d2a4a", "123a63", "184b7a", "21608f", "2f77a6", "4c93bf", "7db4d6")
SEAWEED = hexpal("0d2410", "163a19", "1f5222", "2c6b2a", "3f8636", "5ca146")
CORAL = {
    "red": hexpal("4a0b12", "7c1420", "b02332", "d8434b", "f27a74", "ffb3a8"),
    "yellow": hexpal("4d3a06", "80620c", "b38c14", "dcb52a", "f2d45a", "fff0a0"),
    "blue": hexpal("08214d", "0f3a7a", "1958ad", "2b7bd6", "5aa2ec", "a3cff8"),
    "pink": hexpal("4d0d33", "7d1755", "ad2a7b", "d4509e", "ee86c0", "ffbfe0"),
}
WATER_ALPHA = 200  # mostly opaque: the floor shows through in shallows; depth reads from the floor colours


def gen_water(rng):
    """Translucent ripples: two warped noise layers and bright caustic lines."""
    a = value_noise(rng, 4)
    b = value_noise(rng, 8)
    f1, f2, _, _ = voronoi(rng, 10)
    img = grid()
    for y in range(N):
        for x in range(N):
            ripple = 0.55 * a[y][x] + 0.45 * b[(y + 3) % N][x]
            edge = f2[y][x] - f1[y][x]
            v = 0.25 + 0.5 * ripple + (0.25 if edge < 0.9 else 0.0)
            img[y][x] = v
    pal = paint(WATER, normalize(img), dither=0.4)
    return [[(c[0], c[1], c[2], WATER_ALPHA + (20 if img[y][x] > 0.8 else 0)) for x, c in enumerate(row)]
            for y, row in enumerate(pal)]


def gen_seaweed(rng):
    """Kelp ribbons swaying upward, cutout."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for k in range(5):
        x0 = 3 + k * 6 + rng.randint(-1, 1)
        phase = rng.uniform(0, 2 * math.pi)
        width = rng.choice((2, 2, 3))
        for y in range(N):
            cx = x0 + 2.2 * math.sin(phase + y * 2 * math.pi / N)  # one full sway per tile: tiles vertically
            for w in range(width):
                xx = int(round(cx)) + w
                tone = 2 + (1 if w == 0 else 0) + (1 if (y + k) % 7 == 0 else 0)
                put(img, xx, y, SEAWEED[min(5, tone)])
            if (y + k * 3) % 9 == 0:  # small leaf
                put(img, int(round(cx)) - 1, y, SEAWEED[4])
                put(img, int(round(cx)) + width, y + 1, SEAWEED[3])
    return img


def gen_coral_block(rng, pal):
    """Porous coral: round polyp cells with dark pores."""
    f1, f2, _, _ = voronoi(rng, 14)
    shadeg = value_noise(rng, 4)
    img = grid()
    for y in range(N):
        for x in range(N):
            v = 0.25 + 0.35 * min(1.0, f1[y][x] / 4.0) + 0.3 * shadeg[y][x]
            if f1[y][x] < 1.0:
                v = 0.0  # pore
            img[y][x] = v
    g = normalize(img)
    return paint(pal, [[0.1 + 0.75 * v for v in row] for row in g], dither=0.5)


def gen_coral_fan(rng, pal):
    """A branching fan on a short stem, cutout."""
    img = [[TRANSPARENT] * N for _ in range(N)]

    def branch(x, y, ang, length, depth):
        for i in range(length):
            xx = int(round(x + math.cos(ang) * i))
            yy = int(round(y - math.sin(ang) * i))
            for ox in (0, 1) if depth < 3 else (0,):
                if 0 <= xx + ox < N and 0 <= yy < N:
                    img[yy][xx + ox] = pal[min(5, 1 + depth + ox)]
        ex = x + math.cos(ang) * length
        ey = y - math.sin(ang) * length
        if depth < 4:
            for da in (-0.5, 0.5):
                branch(ex, ey, ang + da + rng.uniform(-0.2, 0.2), max(3, length - 2), depth + 1)
        else:  # polyp tip
            put(img, int(round(ex)), int(round(ey)), pal[5])

    branch(15.0, N - 1, math.pi / 2, 7, 0)
    return img


RED_PETALS = hexpal("5c0c12", "9a1620", "c92b32", "ec5a55")
GOLD_PETALS = hexpal("7a5a08", "c08f12", "e8bc2a", "fbe270")


GENERATORS = {
    # Registry order (world::registerCoreBlocks, then worldgen::registerWorldgenBlocks).
    "stone": gen_stone,
    "dirt": gen_dirt,
    "grass_side": gen_grass_side,
    "grass_top": gen_grass_top,
    "sand": gen_sand,
    "hellrock": gen_hellrock,
    "deepstone": gen_deepstone,
    "deepstone_top": lambda rng: gen_deepstone(rng_for("deepstone"), banded=False),  # +Y/-Y faces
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
    # Overworld (game content: registerSurfaceBlocks).
    "oak_log": lambda rng: gen_bark(rng, OAK_BARK),
    "oak_log_top": lambda rng: gen_log_end(rng, OAK_BARK, OAK_WOOD),
    "oak_planks": lambda rng: gen_planks(rng, OAK_WOOD),
    "oak_leaves": lambda rng: gen_leaves(rng, OAK_LEAF),
    "pine_log": lambda rng: gen_bark(rng, PINE_BARK, plated=True),
    "pine_log_top": lambda rng: gen_log_end(rng, PINE_BARK, PINE_WOOD),
    "pine_planks": lambda rng: gen_planks(rng, PINE_WOOD),
    "pine_needles": lambda rng: gen_leaves(rng, PINE_LEAF, needles=True),
    "gravel": gen_gravel,
    "clay": gen_clay,
    "cobblestone": gen_cobblestone,
    "mossy_cobblestone": lambda rng: gen_cobblestone(rng_for("cobblestone"), mossy=True),
    "tall_grass": gen_tall_grass,
    "flower_red": lambda rng: gen_flower(rng, RED_PETALS, (240, 210, 90)),
    "flower_gold": lambda rng: gen_flower(rng, GOLD_PETALS, (120, 70, 20)),
    # The sea (worldgen::registerWorldgenBlocks, world::registerFluidBlocks).
    "water": gen_water,
    "seaweed": gen_seaweed,
    **{f"coral_block_{c}": (lambda rng, p=p: gen_coral_block(rng, p)) for c, p in CORAL.items()},
    **{f"coral_fan_{c}": (lambda rng, p=p: gen_coral_fan(rng, p)) for c, p in CORAL.items()},
}


def main(argv):
    stems = argv[1:] or list(GENERATORS)
    unknown = [s for s in stems if s not in GENERATORS]
    if unknown:
        sys.exit(f"unknown stems: {', '.join(unknown)}")
    os.makedirs(OUT_DIR, exist_ok=True)
    for stem in stems:
        img = GENERATORS[stem](rng_for(stem))
        write_png(os.path.join(OUT_DIR, stem + ".png"), to_rgba(img))
        print(f"wrote {stem}.png")


if __name__ == "__main__":
    main(sys.argv)
