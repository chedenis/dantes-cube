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

import colorsys
import json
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

COOL_HUE, WARM_HUE = 250 / 360, 52 / 360  # shadows lean blue-violet, highlights lean yellow
HUE_SHIFT_DEG = 7.0  # at most this many degrees toward those hues at the ends of a ramp


def _toward(h, target, amount):
    d = (target - h + 0.5) % 1.0 - 0.5
    step = HUE_SHIFT_DEG / 360 * amount
    return (h + max(-step, min(step, d))) % 1.0


def hexpal(*codes, shift=True):
    """A ramp, darkest first. With shift, the dark end is nudged toward a cool
    hue and the light end toward a warm one (hue-shifted shading); the
    lightness of every entry is kept, so the old look survives."""
    pal = [tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) for c in codes]
    if not shift or len(pal) < 4:
        return pal
    out = []
    n = len(pal) - 1
    for i, (r, g, b) in enumerate(pal):
        t = i / n
        h, l, sa = colorsys.rgb_to_hls(r / 255, g / 255, b / 255)
        if t < 0.5:
            h = _toward(h, COOL_HUE, 1 - 2 * t)
        else:
            h = _toward(h, WARM_HUE, 2 * t - 1)
        out.append(tuple(int(round(c * 255)) for c in colorsys.hls_to_rgb(h, l, sa)))
    return out


def tone(pal, lift=0.0, sat=1.0, gamma=1.0):
    """Art-direction knob: the surface is bright and friendly, the depths grim.

    lift raises the darkest shades toward white (softer shadows), sat scales
    saturation and gamma < 1 brightens the mid-tones.
    """
    out = []
    for r, g, b in pal:
        h, l, sa = colorsys.rgb_to_hls(r / 255, g / 255, b / 255)
        l = lift + (1 - lift) * (l ** gamma)
        sa = min(1.0, sa * sat)
        out.append(tuple(int(round(c * 255)) for c in colorsys.hls_to_rgb(h, min(1.0, l), sa)))
    return out


# Depth bands: cheerful overworld -> plain stone -> cold deep -> grim hell.
CUTE = dict(lift=0.16, sat=1.35, gamma=0.8)
WORKED = dict(lift=0.12, sat=1.25, gamma=0.85)  # town materials
STONY = dict(lift=0.05, sat=1.0, gamma=0.92)
GRIM = dict(lift=0.0, sat=0.9, gamma=1.08)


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
    """None marks a transparent texel (cutout blocks such as leaves)."""
    return [[(0, 0, 0, 0) if c is None else (c[0], c[1], c[2], 255) for c in row] for row in img]


def mix(c1, c2, t):
    return tuple(int(round(a + (b - a) * t)) for a, b in zip(c1, c2))


# ------------------------------------------------------------- materials ---

STONE = tone(hexpal("2b2a2e", "3d3c41", "504f55", "64636a", "7a7980", "93929a"), **STONY)
DEEP = tone(hexpal("15171f", "1f2330", "2a2f40", "363c50", "454c62", "586079"), **GRIM)
DIRT = tone(hexpal("2e1d13", "3f2818", "52341f", "654229", "7a5334", "8f6743"), **dict(CUTE, sat=1.1))
GRASS = tone(hexpal("1f3315", "2b471b", "385a21", "476e29", "5a8432", "729b3e", shift=False), **CUTE)
SAND = tone(hexpal("8a7550", "a08a5e", "b59f6e", "c7b27f", "d6c391", "e3d3a6"), **CUTE)
HELLROCK = hexpal("1d0c0b", "2c1210", "3d1814", "501f18", "64281d", "7a3324")
OBSIDIAN = hexpal("08060c", "110c18", "1a1325", "251b33", "342646", "4a3962")
ASH = tone(hexpal("3a3735", "4a4643", "5b5653", "6d6864", "807b76", "958f89"), **dict(GRIM, gamma=1.35))
EMBER = hexpal("7a1d0a", "c2410f", "f07a1a", "ffc04a")
BRIM_ROCK = hexpal("231a0c", "33260f", "463412", "5a4317")
SULFUR = hexpal("6b6012", "978a18", "c2b425", "dcd23f", "eeea78", "fbfbc4")
BONE = hexpal("4d4232", "7d6f58", "a89a7e", "cbbf9f", "e6dcbf", "f7f0da")
BONE_GAP = hexpal("120c08", "1c140d", "281c12")
LAVA = hexpal("2a0603", "5e0d04", "a3200a", "e04d10", "ff8a1e", "ffc548", "fff1a0")
COAL = tone(hexpal("0b0b0d", "17171a", "25252a", "3a3a42"), **STONY)
IRON = tone(hexpal("4e2a1a", "7a432a", "a5623f", "c98a63", "e3b394"), **STONY)
GOLD = hexpal("5a3d07", "8c630c", "c29416", "eec633", "fff07a", "fffbe0")
GARNET = hexpal("2a0410", "52091e", "800f2c", "b01c3c", "dd4a5e", "ff9aa2")
HELLFIRE = hexpal("5c0a00", "a81e00", "ec5a00", "ffa21a", "ffe066", "fffbe6")
# Later ores (workstream B). Copper: bright orange metal with verdigris flecks,
# round lumps (iron is the duller pink-tan). Azurite: deep blue lumps in
# deepstone. Jade: green crystal shards, few and single, in mountain stone.
COPPER = hexpal("4a1c0c", "86391a", "c2602c", "e88a48", "ffc08a")
VERDIGRIS = hexpal("2f6b5e", "4f9c86", "86cdb2")
AZURITE = hexpal("0a1240", "142a7a", "2346b4", "3f6fe0", "86acff", "d6e4ff")
JADE = hexpal("0d3b26", "17633d", "2a8f57", "4cbb78", "9ae5b0", "e2fbe9")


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
        for y in range(depth):
            TINT_MASKS.setdefault("grass_side", set()).add((x, y))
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


def gen_copper_ore(rng):
    img = gen_stone(rng_for("stone"))
    mask = place_nodules(img, rng, COPPER, 5, (2, 3), glint=COPPER[4])
    # a few verdigris flecks on the lumps' lower-right edges
    for y in range(N):
        for x in range(N):
            if mask[y][x] and not mask[(y + 1) % N][x] and rng.random() < 0.35:
                img[y][x] = VERDIGRIS[rng.randrange(1, 3)]
    return img


def gen_azurite_ore(rng):
    img = gen_deepstone(rng_for("deepstone"))
    place_nodules(img, rng, AZURITE, 5, (1, 3), glint=AZURITE[5])
    return img


def gen_jade_ore(rng):
    img = gen_stone(rng_for("stone"))
    place_nodules(img, rng, JADE, 3, (1, 2), glint=JADE[5], shape="shard")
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

OAK_BARK = tone(hexpal("231910", "33251a", "463323", "5a432f", "6e553d", "84694d"), **CUTE)
OAK_WOOD = tone(hexpal("6e4c2a", "86603a", "9c7449", "b2895a", "c49d6c", "d6b382"), **CUTE)
OAK_LEAF = tone(hexpal("15270f", "1f3815", "2b4a1b", "3a5f22", "4d752c", "668f38", shift=False), **CUTE)
PINE_BARK = tone(hexpal("1e1210", "2f1b16", "43271d", "573427", "6c4431", "80553c"), **dict(CUTE, sat=1.0))
PINE_WOOD = tone(hexpal("8a6a3c", "a2804a", "b8965a", "cba96b", "dbbc7f", "e8cf98"), **CUTE)
PINE_LEAF = tone(hexpal("10241b", "1a3526", "254732", "315a3e", "3f6e4b", "52845b", shift=False), **CUTE)
GRAVEL = tone(hexpal("2e2b29", "47423e", "5f5954", "77706a", "8f8881", "a8a19a", "6d5e4d", "857160"), **CUTE)
CLAY = tone(hexpal("5d6168", "6d727a", "7d838c", "8c939c", "9ba3ab", "acb4bc"), **CUTE)
COBBLE = tone(hexpal("2a2826", "403d3a", "57534f", "6d6964", "86827c", "a09b94"), **CUTE)
MORTAR = hexpal("231f1b", "2f2a24", "3c3630")
MOSS = tone(hexpal("24381a", "34501f", "476a29", "5e8434"), **CUTE)
TRANSPARENT = None
TINT_MASKS = {}  # stem -> texels the biome tint applies to (tint-mask layers)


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
    # dark fill under the canopy: leaves are opaque blocks (no see-through holes,
    # Ches 2026-12-14), so every gap between leaves reads as shaded foliage
    for y in range(N):
        for x in range(N):
            if img[y][x] is TRANSPARENT:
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


RED_PETALS = tone(hexpal("5c0c12", "9a1620", "c92b32", "ec5a55"), **CUTE)
GOLD_PETALS = tone(hexpal("7a5a08", "c08f12", "e8bc2a", "fbe270"), **CUTE)


# ----------------------------------------------------------------- towns ---

BRICK = tone(hexpal("2c2b2d", "47464a", "5c5b60", "706f75", "85848a", "9b9aa0"), **WORKED)
BRICK_MORTAR = hexpal("1e1d1f", "29282b", "333236")
SANDSTONE = tone(hexpal("7d6237", "977945", "ae8f55", "c3a466", "d3b779", "e2ca91"), **WORKED)
PLASTER = tone(hexpal("9d968a", "b2ab9f", "c3bdb1", "d2ccc0", "ded9ce", "e9e5dc"), **WORKED)
BEAM = tone(hexpal("17100c", "221812", "2e2119", "3b2b20", "4a3728"), **WORKED)
FLAG = tone(hexpal("3d3b38", "53504c", "67635e", "7b7771", "8e8a83", "a29e96"), **WORKED)
ROAD = tone(hexpal("45403a", "5c554d", "726a60", "887e72", "9e9385", "b3a898"), **WORKED)
ROAD_GROUT = hexpal("2a2117", "362b1f", "433627")
PATH = tone(hexpal("4a3522", "5e4430", "74573e", "886a4d", "9b7d5d", "ad9171"), **WORKED)
SOIL = tone(hexpal("1d130c", "2a1c12", "3a2719", "4b3421", "5c412a"), **WORKED)
STRAW = tone(hexpal("5e4519", "7a5c22", "98762e", "b2903b", "c8a84d", "dcc066"), **WORKED)
TERRACOTTA = tone(hexpal("4a1d12", "6b2a18", "8b3a20", "a84b29", "c25f36", "d77a4c"), **WORKED)
SHINGLE = tone(hexpal("2f2924", "433a32", "564b40", "6a5d4f", "7e705f", "928370"), **WORKED)
SLATE = tone(hexpal("16191f", "20252d", "2b313b", "373e4a", "444c5a", "535c6c"), **WORKED)
BLACK_BARK = hexpal("0c0809", "151012", "1f181a", "2a2124", "362b2e", "433639")
BLACK_WOOD = hexpal("1b1416", "261c1f", "322529", "3f2f33", "4c3a3e", "5b464a")
STAINED = tone(hexpal("3a1a10", "4d2416", "62301d", "773d25", "8b4b2e", "a05c39"), **WORKED)
GLASS = hexpal("8fb0bf", "b5d1dc", "d9edf3", "f4fbfd")
METAL = hexpal("16171a", "26282c", "393c42", "50545b", "6c7179", "8c929b")
FLAME = hexpal("8a2a05", "d4580c", "f59a22", "ffd25a", "fff4c4")
SOUL = hexpal("0d3a34", "17675a", "2fa38a", "6ee0c0", "d4fff1")
BRONZE = tone(hexpal("3a2408", "5e3c10", "86581a", "ad7a28", "d1a13e", "f0cd73"), **WORKED)
TWINE = tone(hexpal("3b1d0e", "5a2d15", "7a4220"), **WORKED)
CLOTH = {
    "red": tone(hexpal("3d0a0c", "5e1215", "7f1b1f", "9e2729", "b9393a"), **WORKED),
    "blue": tone(hexpal("0e1736", "16224d", "1f3066", "2b3f80", "3d5299"), **WORKED),
    "white": tone(hexpal("8e8a82", "a9a59c", "c2beb5", "d8d4cb", "ebe8e1"), **WORKED),
}


def course_layout(rng, rows, length_choices, offset_rows=True):
    """Rows of units: returns [(row_top, row_h, [(x0, w), ...])] wrapping on x."""
    out = []
    y = 0
    for r, h in enumerate(rows):
        x = rng.randrange(N) if not offset_rows else (0 if r % 2 == 0 else length_choices[0] // 2)
        units = []
        total = 0
        while total < N:
            w = rng.choice(length_choices)
            if total + w > N:
                w = N - total
            units.append(((x + total) % N, w))
            total += w
        out.append((y, h, units))
        y += h
    return out


def gen_masonry(rng, pal, mortar, rows, lengths, offset=True, rough=0.25, bevel=0.18):
    noise = fbm(rng, (8, 16), (0.5, 0.5))
    img = [[mortar[1]] * N for _ in range(N)]
    for top, h, units in course_layout(rng, rows, lengths, offset):
        for x0, w in units:
            tone = rng.uniform(0.35, 0.7)
            for yy in range(h - 1):
                for xx in range(w - 1):
                    x, y = (x0 + xx) % N, top + yy
                    v = tone + rough * (noise[y][x] - 0.5)
                    if yy == 0 or xx == 0:
                        v += bevel
                    elif yy == h - 2 or xx == w - 2:
                        v -= bevel
                    img[y][x] = shade(pal, max(0.0, min(1.0, v)), x, y, 0.5)
            for yy in range(h):
                img[top + yy][(x0 + w - 1) % N] = mortar[0]
            for xx in range(w):
                img[top + h - 1][(x0 + xx) % N] = mortar[0]
    return img


def gen_stone_bricks(rng):
    return gen_masonry(rng, BRICK, BRICK_MORTAR, [7, 9, 7, 9], [11, 13, 15, 18], offset=False)


def gen_mossy_stone_bricks(rng):
    img = gen_stone_bricks(rng_for("stone_bricks"))
    moss = fbm(rng, (4, 8, 16), (0.5, 0.3, 0.2))
    for y in range(N):
        for x in range(N):
            m = moss[y][x] + (0.25 if img[y][x] in BRICK_MORTAR else 0.0) + 0.15 * (y % 8) / 8
            if m > 0.78:
                img[y][x] = shade(MOSS, min(1.0, (m - 0.7) * 2.5), x, y)
    return img


def gen_cracked_stone_bricks(rng):
    img = gen_stone_bricks(rng_for("stone_bricks"))
    for _ in range(4):
        x, y = rng.randrange(N), rng.randrange(N)
        for _ in range(rng.randint(5, 11)):
            put(img, x, y, BRICK_MORTAR[0])
            put(img, x + 1, y, BRICK[1])
            x += rng.choice((-1, 0, 1, 1))
            y += rng.choice((0, 1, 1))
    for _ in range(3):  # chipped corners
        x, y = rng.randrange(N), rng.randrange(N)
        for ox in range(2):
            for oy in range(2):
                if img[(y + oy) % N][(x + ox) % N] not in BRICK_MORTAR:
                    put(img, x + ox, y + oy, BRICK[1])
    return img


def gen_sandstone(rng, pal=None):
    pal = pal or SANDSTONE
    noise = fbm(rng, (8, 16), (0.5, 0.5))
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            yy = y % 16
            v = 0.55 + 0.2 * (noise[y][x] - 0.5) + 0.08 * math.sin(y * 1.3)  # bedding lines
            if yy == 15:
                v = 0.05
            elif yy == 0:
                v += 0.22
            elif yy in (4, 11):
                v -= 0.15  # carved groove
            elif yy in (5, 12):
                v += 0.12
            joint = (x + (8 if (y // 16) % 2 else 0)) % 32
            if joint == 31:
                v = 0.05
            elif joint == 0:
                v += 0.18
            img[y][x] = shade(pal, max(0.0, min(1.0, v)), x, y, 0.5)
    return img


def gen_plaster(rng):
    h = fbm(rng, (4, 8, 16), (0.4, 0.35, 0.25))
    img = paint(PLASTER, [[0.45 + 0.45 * v for v in r] for r in h], dither=1.0)
    for _ in range(2):  # hairline cracks
        x, y = rng.randrange(N), rng.randrange(N)
        for _ in range(rng.randint(4, 8)):
            put(img, x, y, PLASTER[1])
            x += rng.choice((-1, 1))
            y += 1
    for _ in range(10):
        put(img, rng.randrange(N), rng.randrange(N), PLASTER[2])
    return img


def beam_px(rng_noise, x, y, along_x):
    g = rng_noise[y][(x // 3) % N] if along_x else rng_noise[(y // 3) % N][x]
    return BEAM[1 + int(g * 3.99)]


def gen_timber_frame(rng, cross=False):
    img = gen_plaster(rng_for("plaster"))
    grain = value_noise(rng, 16)
    beams = set()
    for x in range(N):
        for y in list(range(0, 3)) + list(range(N - 3, N)):
            img[y][x] = beam_px(grain, x, y, True)
            beams.add((x, y))
    for y in range(N):
        for x in list(range(0, 3)) + list(range(N - 3, N)):
            img[y][x] = beam_px(grain, x, y, False)
            beams.add((x, y))
    diagonals = [(1, 0)] + ([(-1, N - 1)] if cross else [])
    for slope, base in diagonals:
        for y in range(3, N - 3):
            cx = base + slope * (N - 1 - y)  # bottom-left to top-right
            for w in range(-1, 2):
                x = cx + w
                if 3 <= x < N - 3:
                    img[y][x] = beam_px(grain, x, y, False)
    for x, y in ((1, 1), (N - 2, 1), (1, N - 2), (N - 2, N - 2)):  # pegs
        img[y][x] = BEAM[0]
    for x in range(N):  # shadow the plaster under the top beam
        if img[3][x] in PLASTER:
            img[3][x] = PLASTER[0]
    return img


def gen_flagstones(rng):
    f1, f2, cell, pts = voronoi(rng, 7)
    tone = [rng.uniform(0.3, 0.75) for _ in pts]
    h = fbm(rng, (8, 16), (0.5, 0.5))
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            e = f2[y][x] - f1[y][x]
            if e < 1.3:
                img[y][x] = GRASS[1] if h[y][x] > 0.62 else DIRT[1]
            else:
                v = tone[cell[y][x]] + 0.25 * (h[y][x] - 0.5) + (0.15 if e < 2.3 and h[y][x] > 0.4 else 0)
                img[y][x] = shade(FLAG, max(0.0, min(1.0, v)), x, y, 0.5)
    return img


def gen_cobbled_road(rng):
    """Setts: small squared stones in staggered courses, worn round at the corners."""
    img = gen_masonry(rng, ROAD, ROAD_GROUT, [6, 7, 6, 7, 6], [6, 7, 8], offset=False, rough=0.3, bevel=0.2)
    src = [row[:] for row in img]
    for y in range(N):
        for x in range(N):
            if src[y][x] in ROAD_GROUT:
                continue
            gaps = sum(src[(y + oy) % N][(x + ox) % N] in ROAD_GROUT for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
            if gaps >= 2:
                img[y][x] = ROAD_GROUT[2]
    return img


def gen_dirt_path_top(rng):
    h = fbm(rng, (4, 8, 16), (0.4, 0.35, 0.25))
    img = paint(PATH, [[0.3 + 0.5 * v for v in r] for r in h], dither=1.0)
    for x in range(N):  # two faint wheel ruts
        for y in (9, 22):
            if rng.random() < 0.8:
                put(img, x, y + rng.choice((0, 0, 1)), PATH[1])
    for _ in range(10):
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, PATH[5])
        put(img, x + 1, y + 1, PATH[0])
    return img


def gen_farmland_top(rng):
    h = fbm(rng, (8, 16), (0.5, 0.5))
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            ridge = math.sin(2 * math.pi * (y + 1.0 * (h[y][x] - 0.5)) / 8)
            v = 0.5 + 0.35 * ridge + 0.2 * (h[y][x] - 0.5)
            img[y][x] = shade(SOIL, max(0.0, min(1.0, v)), x, y, 0.6)
    for _ in range(8):
        put(img, rng.randrange(N), rng.randrange(N), DIRT[4])
    return img


def gen_thatch(rng):
    img = [[STRAW[0]] * N for _ in range(N)]
    for row in range(4):
        top = row * 8
        for _ in range(70):  # straws hanging down from each course
            x = rng.randrange(N)
            length = rng.randint(6, 10)
            tone = rng.randint(2, 5)
            for i in range(length):
                y = top + i
                put(img, x + (i // 4 if rng.random() < 0.3 else 0), y, STRAW[max(1, tone - (1 if i > length - 3 else 0))])
        for x in range(N):
            put(img, x, top + 7, STRAW[0] if rng.random() < 0.7 else STRAW[1])
    return img


def gen_clay_tiles(rng):
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        row = y // 8
        yy = y % 8
        for x in range(N):
            xx = (x + (4 if row % 2 else 0)) % 8
            # each tile is a half pipe: light in the middle, dark at the sides
            v = 0.85 - 0.12 * abs(xx - 3.5) - 0.05 * yy
            if xx in (0, 7):
                v = 0.12
            if yy == 7:
                v = 0.0  # shadow under the next course
            img[y][x] = shade(TERRACOTTA, max(0.0, min(1.0, v + rng.uniform(-0.06, 0.06))), x, y, 0.4)
    return img


def gen_wood_shingles(rng):
    grain = value_noise(rng, 16)
    img = gen_masonry(rng, SHINGLE, BEAM, [8, 8, 8, 8], [5, 6, 7, 8], offset=False, rough=0.15, bevel=0.1)
    for y in range(N):
        for x in range(N):
            if img[y][x] in SHINGLE and grain[(x * 2) % N][y // 2] > 0.7:
                img[y][x] = SHINGLE[max(0, SHINGLE.index(img[y][x]) - 1)]
    return img


def gen_slate_tiles(rng):
    img = gen_masonry(rng, SLATE, hexpal("0a0b0e", "101217"), [6, 7, 6, 7, 6], [10, 11, 12], offset=False, rough=0.2, bevel=0.2)
    for _ in range(6):
        put(img, rng.randrange(N), rng.randrange(N), SLATE[5])
    return img


def gen_glass(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for i in range(N):
        for c in (0, N - 1):
            img[c][i] = GLASS[1]
            img[i][c] = GLASS[1]
    for start, length in ((6, 5), (10, 3), (20, 6), (24, 2)):  # diagonal sheen streaks
        for i in range(length):
            x, y = start + i, start + 8 - i
            if 1 <= x < N - 1 and 1 <= y < N - 1:
                img[y][x] = GLASS[3 if i % 2 == 0 else 2]
    img[2][2] = GLASS[3]
    return img


def gen_iron_bars(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for x0 in (3, 11, 19, 27):
        for y in range(N):
            img[y][x0] = METAL[4]
            img[y][x0 + 1] = METAL[2]
    for y0 in (0, 15, 30):
        for x in range(N):
            img[y0][x] = METAL[4] if img[y0][x] is TRANSPARENT else METAL[5]
            img[y0 + 1][x] = METAL[1]
    for x0 in (3, 11, 19, 27):  # rivets at joints
        img[15][x0] = METAL[5]
    return img


def gen_lantern(rng, fire, metal=None):
    METAL = metal or globals()["METAL"]
    img = [[TRANSPARENT] * N for _ in range(N)]
    for y in range(2, 8):  # hanging loop
        img[y][15] = METAL[3]
        img[y][16] = METAL[2]
    for x in range(10, 22):  # cap
        img[8][x] = METAL[2]
        img[9][x] = METAL[3]
    for x in range(12, 20):
        img[7][x] = METAL[1]
    for y in range(10, 26):
        for x in range(10, 22):
            if x in (10, 21) or x == 15 or x == 16:
                img[y][x] = METAL[3] if x != 21 else METAL[1]
            else:
                d = math.hypot((x - 15.5) / 5, (y - 18) / 8)
                img[y][x] = fire[max(0, min(4, int(4.6 - d * 4)))]
    for x in range(9, 23):  # base
        img[26][x] = METAL[3]
        img[27][x] = METAL[1]
    return img


def gen_torch(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for y in range(13, N):
        img[y][15] = OAK_WOOD[2]
        img[y][16] = OAK_WOOD[0]
    for y in range(11, 14):  # wrapped head
        img[y][15] = TWINE[1]
        img[y][16] = TWINE[0]
    for y in range(3, 12):
        for x in range(13, 19):
            d = math.hypot((x - 15.5) / 2.6, (y - 9) / (4.5 if y < 9 else 2.6))
            if d < 1.0:
                img[y][x] = FLAME[max(0, min(4, int(4.8 - d * 5)))]
    return img


def gen_hay_bale(rng):
    img = [[STRAW[1]] * N for _ in range(N)]
    for _ in range(170):
        x, y = rng.randrange(N), rng.randrange(N)
        length = rng.randint(3, 7)
        tone = rng.randint(2, 5)
        for i in range(length):
            put(img, x + i, y + (1 if i > length // 2 and rng.random() < 0.3 else 0), STRAW[tone])
    for x0 in (8, 23):
        for y in range(N):
            img[y][x0] = TWINE[2]
            img[y][x0 + 1] = TWINE[0]
    return img


def gen_hay_bale_top(rng):
    img = [[STRAW[0]] * N for _ in range(N)]
    for _ in range(230):  # cut straw ends: short strokes in every direction
        x, y = rng.randrange(N), rng.randrange(N)
        dx, dy = rng.choice(((1, 0), (0, 1), (1, 1), (1, -1)))
        tone = rng.randint(1, 5)
        for i in range(rng.randint(1, 3)):
            put(img, x + dx * i, y + dy * i, STRAW[tone])
    for x0 in (8, 23):
        for y in range(N):
            img[y][x0] = TWINE[1]
    return img


def gen_barrel(rng):
    grain = value_noise(rng, 16)
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            stave = x // 4
            xx = x % 4
            v = 0.55 + 0.12 * (grain[y // 2][(stave * 5) % N] - 0.5) * 3 + (0.12 if xx == 1 else 0) - (0.3 if xx == 3 else 0)
            img[y][x] = shade(OAK_WOOD, max(0.0, min(1.0, v)), x, y, 0.4)
    for y0 in (4, 25):
        for x in range(N):
            img[y0][x] = METAL[4]
            img[y0 + 1][x] = METAL[2]
            img[y0 + 2][x] = METAL[1]
        for x in range(2, N, 8):
            img[y0 + 1][x] = METAL[5]
    return img


def gen_barrel_top(rng):
    img = gen_planks(rng_for("oak_planks"), OAK_WOOD)
    for y in range(N):
        for x in range(N):
            d = math.hypot(x - 15.5, y - 15.5)
            if d > 15.5:
                img[y][x] = OAK_WOOD[1] if (x + y) % 4 else OAK_WOOD[0]  # stave ends
            elif d > 13.5:
                img[y][x] = METAL[3] if d < 14.5 else METAL[1]
    for x, y in ((15, 3), (15, 28), (3, 15), (28, 15)):
        img[y][x] = METAL[5]
    return img


def gen_crate(rng):
    img = gen_planks(rng_for("pine_planks"), PINE_WOOD)
    frame = [mix(c, (40, 26, 14), 0.25) for c in PINE_WOOD]
    for y in range(N):
        for x in range(N):
            edge = min(x, y, N - 1 - x, N - 1 - y)
            if edge < 4:
                v = 3 if edge == 0 else (2 if edge < 3 else 0)
                img[y][x] = frame[v]
    for y in range(4, N - 4):  # diagonal brace
        for w in range(-2, 2):
            x = N - 1 - y + w
            if 4 <= x < N - 4:
                img[y][x] = frame[1 if w == 1 else 3]
    for x, y in ((2, 2), (N - 3, 2), (2, N - 3), (N - 3, N - 3), (2, 15), (N - 3, 15)):
        img[y][x] = METAL[1]
    return img


def gen_bell(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for x in range(11, 21):  # yoke
        img[2][x] = BEAM[3]
        img[3][x] = BEAM[1]
    for y in range(4, 7):
        img[y][15] = METAL[3]
        img[y][16] = METAL[2]
    for y in range(7, 27):
        t = (y - 7) / 19
        half = 4 + 2.5 * t + 4.5 * t ** 3
        for x in range(N):
            dx = x - 15.5
            if abs(dx) <= half:
                v = 0.75 - 0.5 * abs(dx) / half - (0.25 if dx > 0 else 0)
                if y in (21, 22):
                    v -= 0.25  # sound bow ring
                img[y][x] = shade(BRONZE, max(0.0, min(1.0, v)), x, y, 0.4)
    for x in range(5, 27):
        if img[26][x] is not TRANSPARENT:
            img[26][x] = BRONZE[4] if x < 16 else BRONZE[2]
    for y in range(27, 30):  # clapper
        img[y][15] = METAL[2]
        img[y][16] = METAL[1]
    return img


def gen_cloth(rng, pal):
    h = fbm(rng, (8, 16), (0.6, 0.4))
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            weave = 0.12 if ((x // 2) + (y // 2)) % 2 else -0.12
            v = 0.55 + weave + 0.25 * (h[y][x] - 0.5)
            img[y][x] = shade(pal, max(0.0, min(1.0, v)), x, y, 0.3)
    return img


# Textures for shaped blocks (ladder, doors, trapdoor); registered elsewhere.

def gen_ladder(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for y in range(N):
        for x0 in (4, 25):
            img[y][x0] = OAK_WOOD[3]
            img[y][x0 + 1] = OAK_WOOD[2]
            img[y][x0 + 2] = OAK_WOOD[0]
    for y0 in (3, 11, 19, 27):
        for x in range(7, 25):
            img[y0][x] = OAK_WOOD[4]
            img[y0 + 1][x] = OAK_WOOD[1]
        img[y0][5] = METAL[2]
        img[y0][26] = METAL[2]
    return img


def gen_door(rng, top):
    img = [[None] * N for _ in range(N)]
    grain = value_noise(rng, 16)
    for y in range(N):
        for x in range(N):
            board = x // 8
            xx = x % 8
            v = 0.5 + 0.3 * (grain[(y // 3 + board * 7) % N][(x * 2) % N] - 0.5) + (0.15 if xx == 0 else 0) - (0.35 if xx == 7 else 0)
            img[y][x] = shade(OAK_WOOD, max(0.0, min(1.0, v)), x, y, 0.4)
    for y in range(N):
        for x in (0, 1, N - 2, N - 1):
            img[y][x] = OAK_WOOD[1]
    if top:
        img[0] = [OAK_WOOD[1]] * N
        img[1] = [OAK_WOOD[1]] * N
        for y in range(6, 20):  # four-pane window
            for x in range(6, 26):
                if x in (6, 15, 16, 25) or y in (6, 12, 13, 19):
                    img[y][x] = OAK_WOOD[0] if x in (6, 25) or y in (6, 19) else OAK_WOOD[2]
                else:
                    img[y][x] = TRANSPARENT
    else:
        img[N - 1] = [OAK_WOOD[1]] * N
        img[N - 2] = [OAK_WOOD[1]] * N
        for y0 in (5, 25):  # iron straps
            for x in range(2, 20):
                img[y0][x] = METAL[3]
                img[y0 + 1][x] = METAL[1]
        for y in range(10, 14):  # ring handle
            img[y][25] = METAL[4]
            img[y][24 if y in (11, 12) else 25] = METAL[3]
            img[y][26 if y in (11, 12) else 25] = METAL[2]
    return img


def gen_trapdoor(rng):
    img = gen_door(rng_for("door_bottom"), False)
    for y in range(N):
        for x in range(N):
            edge = min(x, y, N - 1 - x, N - 1 - y)
            if edge < 3:
                img[y][x] = OAK_WOOD[1] if edge < 2 else OAK_WOOD[0]
            elif 3 <= edge and (x % 10 in (6, 7, 8) and y % 10 in (6, 7, 8)):
                img[y][x] = TRANSPARENT  # grate holes
    return img


# ------------------------------------------------------------ the sea ---
# Drawn for the fluids work (water, reefs): same style as the rest of the set.

WATER = hexpal("1d4c9c", "2358ad", "4f86d4", "8cb6ea", shift=False)  # "Storybook" (Ches's pick)
LAGOON = hexpal("1f7f95", "2690a5", "2fa0b4", "5cc4cf", "a6e6e4", "e4f7f2", shift=False)  # tropical "Lagoon"
SEAWEED = hexpal("0d2410", "163a19", "1f5222", "2c6b2a", "3f8636", "5ca146")
CORAL = {
    "red": hexpal("4a0b12", "7c1420", "b02332", "d8434b", "f27a74", "ffb3a8"),
    "yellow": hexpal("4d3a06", "80620c", "b38c14", "dcb52a", "f2d45a", "fff0a0"),
    "blue": hexpal("08214d", "0f3a7a", "1958ad", "2b7bd6", "5aa2ec", "a3cff8"),
    "pink": hexpal("4d0d33", "7d1755", "ad2a7b", "d4509e", "ee86c0", "ffbfe0"),
}
WATER_ALPHA = 226  # near-opaque: the floor shows through only faintly in shallows
LAGOON_ALPHA = 212  # clearer tropical water


def _wave_crest(img, cx, cy, length, crest, lit):
    """A wave crest: flat top, dropped ends, lit middle; wraps around the tile."""
    for i in range(length):
        x = (cx + i) % N
        d = abs(i / (length - 1) - 0.45)
        dy = 0 if d < 0.2 else (1 if d < 0.4 else 2)
        img[(cy + dy) % N][x] = crest
        if d < 0.12:
            img[cy % N][x] = lit


def _water(stem, bands, slope, crests, crest, lit, alpha, foam=()):
    img = grid()
    for y in range(N):
        for x in range(N):
            v = (math.sin(2 * math.pi * (y / N + x / N * slope)) * 0.5
                 + math.sin(2 * math.pi * (x / N * 2 - y / N)) * 0.25)
            img[y][x] = bands[0] if v < -0.35 else (bands[1] if v < 0.3 else bands[2])
    for cx, cy, length in crests:
        _wave_crest(img, cx, cy, length, crest, lit)
    for fx, fy in foam:
        img[fy % N][fx % N] = LAGOON[5]
    ALPHA[stem] = {(x, y): alpha for y in range(N) for x in range(N)}
    return img


def gen_water(rng):
    """Storybook (Ches's pick): saturated cobalt in calm bands with chunky,
    staggered crest strokes. Tiles."""
    return _water("water", (WATER[0], WATER[1], WATER[1]), 0, ((2, 4, 13), (18, 12, 13), (2, 20, 13), (18, 28, 13)),
                  WATER[2], WATER[3], WATER_ALPHA)


def gen_water_lagoon(rng):
    """Lagoon, for tropical biomes: turquoise diagonal bands, pale crests and
    a few foam flecks; clearer than open water."""
    return _water("water_lagoon", LAGOON[0:3], 1, ((2, 5, 11), (18, 10, 9), (8, 19, 10), (23, 24, 9)),
                  LAGOON[3], LAGOON[4], LAGOON_ALPHA, foam=((5, 4), (21, 8), (12, 17), (28, 21), (17, 27)))


def gen_seaweed(rng):
    """Kelp ribbons swaying upward, cutout. One full sway per tile, so it stacks."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for k in range(5):
        x0 = 3 + k * 6 + rng.randint(-1, 1)
        phase = rng.uniform(0, 2 * math.pi)
        width = rng.choice((2, 2, 3))
        for y in range(N):
            cx = x0 + 2.2 * math.sin(phase + y * 2 * math.pi / N)
            for w in range(width):
                t = 2 + (1 if w == 0 else 0) + (1 if (y + k) % 7 == 0 else 0)
                put(img, int(round(cx)) + w, y, SEAWEED[min(5, t)])
            if (y + k * 3) % 9 == 0:  # small leaf
                put(img, int(round(cx)) - 1, y, SEAWEED[4])
                put(img, int(round(cx)) + width, y + 1, SEAWEED[3])
    return img


def gen_coral_block(rng, pal):
    """Porous coral: round polyp cells with dark pores, lit from the top-left."""
    f1, _, _, _ = voronoi(rng, 14)
    shadeg = value_noise(rng, 4)
    img = grid()
    for y in range(N):
        for x in range(N):
            v = 0.25 + 0.35 * min(1.0, f1[y][x] / 4.0) + 0.3 * shadeg[y][x]
            img[y][x] = 0.0 if f1[y][x] < 1.0 else v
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
        ex, ey = x + math.cos(ang) * length, y - math.sin(ang) * length
        if depth < 4:
            for da in (-0.5, 0.5):
                branch(ex, ey, ang + da + rng.uniform(-0.2, 0.2), max(3, length - 2), depth + 1)
        elif 0 <= int(round(ex)) < N and 0 <= int(round(ey)) < N:
            img[int(round(ey))][int(round(ex))] = pal[5]  # polyp tip

    branch(15.0, N - 1, math.pi / 2, 7, 0)
    return img


def gen_vines(rng):
    """Hanging strands with small lit leaves, cutout; tinted like foliage."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for k in range(6):
        x = 2 + k * 5 + rng.randint(0, 2)
        phase = rng.uniform(0, 2 * math.pi)
        for y in range(N):  # strands run the full height so vines stack
            xx = int(round(x + 1.2 * math.sin(phase + y * 2 * math.pi / N)))
            put(img, xx, y, OAK_LEAF[1])
            if (y + k * 5) % 6 == 0:  # a leaf: lit top-left, shadowed bottom-right
                side = -1 if (y // 6 + k) % 2 else 1
                for ox, oy, t in ((0, 0, 3), (side, 0, 4), (side, 1, 2), (2 * side, 0, 3), (side, -1, 5)):
                    put(img, xx + ox, y + oy, OAK_LEAF[t])
    return img


# ------------------------------------------------------------- biomes ---
# Surface blocks, woods and plants of the surface biomes (game::registerBiomeBlocks).
# Names follow the usual block-game names so local resource-pack mappings line up.

SNOW = tone(hexpal("7f90a6", "9dafc2", "b9c8d7", "d1dce6", "e4ecf2", "f4f8fb"), **CUTE)
PODZOL = tone(hexpal("24160c", "331f12", "432a18", "54361f", "654327", "775230"), **dict(CUTE, sat=1.0))
MUD = tone(hexpal("1c1511", "291f18", "372a20", "46372a", "554434", "65523f"), **dict(CUTE, sat=1.0))
RED_SAND = tone(hexpal("6a2c12", "873a18", "a24c20", "ba5f2b", "cf7539", "e08d4e"), **dict(CUTE, sat=0.9, lift=0.1))
TC = {
    "plain": tone(hexpal("57311f", "6c3e29", "804c34", "945b40", "a56b4e", "b57c5e"), **dict(WORKED, sat=0.9, lift=0.06)),
    "orange": tone(hexpal("6a3410", "864319", "a15523", "b8682e", "cb7c3c", "da914f"), **dict(WORKED, sat=0.9, lift=0.06)),
    "white": tone(hexpal("857469", "9c8a7e", "b19f92", "c4b2a5", "d3c3b6", "e0d3c7"), **dict(WORKED, sat=0.9, lift=0.06)),
    "brown": tone(hexpal("2c1b12", "3a251a", "4a3022", "593b2a", "684733", "78543d"), **dict(WORKED, sat=0.9, lift=0.06)),
}
BIRCH_BARK = tone(hexpal("1f1d1b", "3a3733", "8e8981", "b6b1a8", "d2cdc4", "e7e3dc"), **CUTE)
BIRCH_WOOD = tone(hexpal("957d50", "ab9360", "bea672", "ceb884", "dbc796", "e6d6a8"), **CUTE)
BIRCH_LEAF = tone(hexpal("203318", "2d4720", "3c5c29", "4f7234", "648a41", "7ca250", shift=False), **CUTE)
JUNGLE_BARK = tone(hexpal("281d0f", "3a2a16", "4d381e", "614827", "755930", "896b3b"), **CUTE)
JUNGLE_WOOD = tone(hexpal("6b4225", "835232", "99633f", "ae754d", "c0885e", "cf9b70"), **CUTE)
JUNGLE_LEAF = tone(hexpal("0f2d0b", "164211", "1f5817", "2a701f", "388829", "4ca035", shift=False), **CUTE)
ACACIA_BARK = tone(hexpal("2c2925", "403c37", "55504a", "6a645c", "7f786f", "948c82"), **CUTE)
ACACIA_WOOD = tone(hexpal("773215", "93401b", "ab5023", "c1612d", "d3743a", "e1894b"), **CUTE)
ACACIA_LEAF = tone(hexpal("1d2e0f", "2a4115", "38551b", "476921", "597d29", "6d9133", shift=False), **CUTE)
DARK_OAK_BARK = tone(hexpal("130d08", "1e150d", "2a1e13", "37281a", "443222", "533d2a"), **CUTE)
DARK_OAK_WOOD = tone(hexpal("2c1c0f", "3b2614", "4b3118", "5b3d1e", "6b4925", "7c562d"), **CUTE)
DARK_OAK_LEAF = tone(hexpal("0d1e09", "142c0d", "1c3b11", "254b16", "2f5b1c", "3c6d23", shift=False), **CUTE)
CHERRY_BARK = tone(hexpal("1d0f11", "2b171a", "3a2023", "492a2d", "583438", "684044"), **CUTE)
CHERRY_WOOD = tone(hexpal("865755", "9c6965", "b07b75", "c28e86", "d2a098", "dfb3aa"), **CUTE)
CHERRY_LEAF = tone(hexpal("7f3552", "9c4767", "b85b7e", "cf7596", "e293b0", "f2b4ca"), **CUTE)
CACTUS = tone(hexpal("12300f", "1a4617", "235e20", "2e772a", "3c8e35", "50a443"), **CUTE)
CACTUS_SPINE = hexpal("c8c19a", "e8e2c4")
DRY = tone(hexpal("5a4a1c", "776324", "947c2e", "ae953c", "c4ab4e", "d6bf64"), **CUTE)
TWIG = tone(hexpal("2e1d10", "45301c", "5e4428", "775936"), **CUTE)
PETAL = {
    "pink": tone(hexpal("8c3359", "b84d7a", "de739c", "f4a6c2"), **CUTE),
    "purple": tone(hexpal("3e1a5c", "5f2a88", "8445b3", "ad73d6"), **CUTE),
    "blue": tone(hexpal("13245e", "1f3c92", "3561c4", "6b93e6"), **CUTE),
}
BAMBOO = tone(hexpal("2f4a12", "40631a", "547e22", "6a982c", "82b03a", "9cc650"), **CUTE)


def gen_smooth(rng, pal, lo=0.3, hi=0.7, speckle=0):
    """Calm, slightly mottled surface (terracotta, mud, snow)."""
    h = fbm(rng, (4, 8, 16), (0.5, 0.3, 0.2))
    img = paint(pal, [[lo + (hi - lo) * v for v in r] for r in h], dither=0.7)
    for _ in range(speckle):
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, pal[min(len(pal) - 1, 4)])
        put(img, x + 1, y + 1, pal[1])
    return img


def gen_snow(rng):
    """Soft drifts lit from the top-left, a few sparkles."""
    img = gen_smooth(rng, SNOW, 0.5, 0.95)
    for _ in range(10):
        put(img, rng.randrange(N), rng.randrange(N), SNOW[5])
    return img


def gen_snowy_grass_side(rng):
    """Dirt under a thick snow cap that drips down unevenly."""
    img = gen_dirt(random.Random(rng.random()))
    snow = gen_snow(random.Random(rng.random()))
    fringe = value_noise(rng, 8)
    for x in range(N):
        depth = 5 + int(fringe[0][x] * 4) + (rng.randint(1, 3) if rng.random() < 0.15 else 0)
        for y in range(depth):
            img[y][x] = snow[y][x]
        img[depth - 1][x] = SNOW[2]
        img[depth][x] = DIRT[0]
    return img


def gen_podzol_top(rng):
    """Needle litter: short warm strokes over dark soil, a few cones."""
    img = gen_smooth(rng, PODZOL, 0.15, 0.45)
    for _ in range(130):
        x, y = rng.randrange(N), rng.randrange(N)
        dx = rng.choice((-1, 1))
        t = rng.randint(3, 5)
        for i in range(rng.randint(2, 4)):
            put(img, x + i * dx, y + (i if rng.random() < 0.5 else 0), PODZOL[t if i else min(5, t + 1)])
    for _ in range(3):
        x, y = rng.randrange(N), rng.randrange(N)
        put(img, x, y, PODZOL[4])
        put(img, x + 1, y, PODZOL[2])
        put(img, x, y + 1, PODZOL[1])
    return img


def gen_podzol_side(rng):
    img = gen_dirt(random.Random(rng.random()))
    top = gen_podzol_top(random.Random(rng.random()))
    fringe = value_noise(rng, 8)
    for x in range(N):
        depth = 3 + int(fringe[0][x] * 3)
        for y in range(depth):
            img[y][x] = top[y][x]
        img[depth][x] = DIRT[0]
    return img


def gen_mud(rng):
    img = gen_smooth(rng, MUD, 0.2, 0.6)
    for _ in range(5):  # wet glints and puddle rims, lit top-left
        x, y = rng.randrange(2, N - 3), rng.randrange(2, N - 3)
        put(img, x, y, MUD[5])
        put(img, x + 1, y, MUD[4])
        put(img, x + 1, y + 1, MUD[0])
    return img


def gen_red_sand(rng):
    h = fbm(rng, (8, 16), (0.6, 0.4))
    img = paint(RED_SAND, [[0.3 + 0.45 * v for v in r] for r in h], dither=1.0)
    for _ in range(16):
        put(img, rng.randrange(N), rng.randrange(N), RED_SAND[rng.choice((1, 5))])
    return img


def gen_birch_bark(rng):
    """White bark with dark horizontal lenticels and a few black scars."""
    fine = value_noise(rng, 16)
    g = [[0.72 + 0.2 * (fine[y][x] - 0.5) for x in range(N)] for y in range(N)]
    img = paint(BIRCH_BARK, g, dither=0.5)
    for _ in range(14):
        x, y, w = rng.randrange(N), rng.randrange(N), rng.randint(2, 6)
        for i in range(w):
            put(img, x + i, y, BIRCH_BARK[1] if i in (0, w - 1) else BIRCH_BARK[0])
        put(img, x + 1, y + 1, BIRCH_BARK[3])
    for _ in range(2):  # a larger black scar
        x, y = rng.randrange(N), rng.randrange(N)
        for oy in range(3):
            for ox in range(3 - abs(oy - 1)):
                put(img, x + ox, y + oy, BIRCH_BARK[0])
    return img


def gen_cactus_side(rng):
    """Ribbed green column with pale spine tufts."""
    img = [[None] * N for _ in range(N)]
    noise = value_noise(rng, 8)
    for y in range(N):
        for x in range(N):
            rib = math.cos(2 * math.pi * (x - 2) / 8)
            v = 0.5 + 0.3 * rib + 0.15 * (noise[y][x] - 0.5)
            img[y][x] = shade(CACTUS, max(0.0, min(1.0, v)), x, y, 0.4)
    for x0 in (2, 10, 18, 26):
        for y in range(2 + (x0 % 3), N, 6):
            put(img, x0, y, CACTUS_SPINE[1])
            put(img, x0 + 1, y - 1, CACTUS_SPINE[0])
    return img


def gen_cactus_top(rng):
    img = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            d = max(abs(x - 15.5), abs(y - 15.5))
            ring = 0.5 + 0.25 * math.cos(2 * math.pi * d / 8)
            img[y][x] = shade(CACTUS, ring if d < 14 else 0.15, x, y, 0.4)
    for _ in range(8):
        x, y = rng.randrange(3, N - 3), rng.randrange(3, N - 3)
        put(img, x, y, CACTUS_SPINE[1])
    return img


def gen_dead_bush(rng):
    img = [[TRANSPARENT] * N for _ in range(N)]

    def twig(x, y, ang, length, depth):
        for i in range(length):
            xx = int(round(x + math.cos(ang) * i))
            yy = int(round(y - math.sin(ang) * i))
            put(img, xx, yy, TWIG[min(3, 1 + depth)])
            if depth == 0:
                put(img, xx + 1, yy, TWIG[0])
        ex, ey = x + math.cos(ang) * length, y - math.sin(ang) * length
        if depth < 3:
            for da in (-0.55, 0.45):
                twig(ex, ey, ang + da + rng.uniform(-0.2, 0.2), max(2, length - 2), depth + 1)

    twig(15.0, N - 1, math.pi / 2 + rng.uniform(-0.1, 0.1), 6, 0)
    return img


def gen_blades(rng, pal, count=12, lo=12, hi=28):
    img = [[TRANSPARENT] * N for _ in range(N)]
    for _ in range(count):
        x = rng.randrange(2, N - 2)
        height = rng.randint(lo, hi)
        lean = rng.uniform(-0.45, 0.45)
        for i in range(height):
            y = N - 1 - i
            xx = int(round(x + lean * i * i / height))
            if 0 <= xx < N:
                img[y][xx] = pal[min(5, 1 + i * 5 // height)]
    return img


def gen_fern(rng):
    """Three arching fronds with paired leaflets; tinted like grass."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for k, (ang, length) in enumerate(((1.95, 20), (1.2, 22), (1.6, 26))):
        x, y = 15.5 + (k - 1) * 2, N - 1.0
        for i in range(length):
            bend = ang - 0.025 * i * (1 if ang > 1.57 else -1)
            x += math.cos(bend)
            y -= math.sin(bend) * 0.95
            xi, yi = int(round(x)), int(round(y))
            put(img, xi, yi, GRASS[2])
            if i > 2 and i % 2 == 0:
                w = max(1, (length - i) // 4)
                for j in range(1, w + 1):
                    put(img, xi - j, yi + (j // 2), GRASS[min(5, 3 + (j == 1))])
                    put(img, xi + j, yi + (j // 2), GRASS[min(5, 2 + (j == 1))])
    return img


def gen_petals(rng, pal, count=9):
    """Little flowers scattered over the ground (cutout, seen on a cross)."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for _ in range(count):
        cx, cy = rng.randrange(3, N - 3), rng.randrange(N // 2, N - 3)
        for y in range(cy + 1, N):
            put(img, cx, y, GRASS[2] if (y - cy) % 4 else GRASS[1])
        for ox, oy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            put(img, cx + ox, cy + oy, pal[2 if ox + oy < 0 else 1])
        put(img, cx, cy, pal[3])
    return img


def gen_globe_flower(rng, pal):
    """Allium-like: a round head of tiny florets on a tall stem."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    sx = 15 + rng.randint(-1, 1)
    for y in range(12, N):
        put(img, sx, y, GRASS[2] if y % 5 else GRASS[1])
    for i in range(3):
        put(img, sx - 1 - i, 26 - i, GRASS[3])
    cx, cy = sx, 8
    for y in range(cy - 5, cy + 6):
        for x in range(cx - 5, cx + 6):
            d = (x - cx) ** 2 + (y - cy) ** 2
            if d <= 26:
                lit = (x - cx) + (y - cy)
                t = 3 if lit < -3 else (2 if lit < 2 else 1)
                if (x * 7 + y * 3) % 5 == 0:
                    t = max(0, t - 1)
                put(img, x, y, pal[0] if d > 20 else pal[t])
    return img


def gen_bamboo(rng):
    """Two stalks with nodes and a few leaves (cutout)."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    for sx in (9, 20):
        off = rng.randrange(8)
        for y in range(N):
            node = (y + off) % 11 == 0
            for ox in range(3):
                t = 0 if node else (4 if ox == 0 else 3 if ox == 1 else 2)
                put(img, sx + ox, y, BAMBOO[t])
        for _ in range(2):
            y = rng.randrange(4, N - 6)
            side = rng.choice((-1, 1))
            for i in range(6):
                put(img, sx + (3 if side > 0 else -1) + side * i, y - i // 2, BAMBOO[5 - (i > 3)])
    return img


ALPHA = {}  # stem -> {(x, y): alpha} for translucent layers (water)


# ------------------------------------------------------------- variants ---
# Variants keep the base tile and add one small, deliberate detail well inside
# the edges, so a variant still tiles seamlessly next to its base.

def stamp_pebble(img, pal, cx, cy, rx, ry):
    """A small rounded stone lit from the top-left: highlight up-left, shadow down-right."""
    n = len(pal) - 1
    for y in range(cy - ry - 1, cy + ry + 2):
        for x in range(cx - rx - 1, cx + rx + 2):
            dx, dy = (x - cx) / (rx + 0.5), (y - cy) / (ry + 0.5)
            d = dx * dx + dy * dy
            if d <= 1.0:
                lit = -(dx + dy)
                t = n // 2 + (1 if lit > 0.35 else 0) + (1 if lit > 0.9 else 0) - (1 if lit < -0.5 else 0)
                put(img, x, y, pal[max(1, min(n, t))])
            elif d <= 1.6 and (dx + dy) > 0:
                put(img, x, y, pal[0])  # contact shadow under and right of it


def stamp_crack(img, pal, rng, x, y, length):
    """A hairline crack: dark line with a lit lip on its lower side."""
    for _ in range(length):
        put(img, x, y, pal[0])
        put(img, x, y + 1, pal[min(len(pal) - 1, 3)])
        x += 1
        y += rng.choice((0, 0, 1, -1))


def variant(stem, base, detail):
    def gen(_rng):
        img = GENERATORS[base](rng_for(base))
        detail(img, random.Random(zlib.crc32(stem.encode()) + 7))
        return img
    return gen


def _inner(rng, margin=7):
    return rng.randint(margin, N - 1 - margin), rng.randint(margin, N - 1 - margin)


VARIANTS = {  # name: (base stem, detail, weight); base weight lives in VARIANT_BASE_WEIGHT
    "stone_v1": ("stone", lambda img, r: stamp_pebble(img, STONE, *_inner(r), 3, 2), 1),
    "stone_v2": ("stone", lambda img, r: stamp_crack(img, STONE, r, *_inner(r, 9), 9), 1),
    "dirt_v1": ("dirt", lambda img, r: [stamp_pebble(img, DIRT, *_inner(r), 2, 1),
                                         stamp_pebble(img, DIRT, *_inner(r), 1, 1)], 1),
    "grass_top_v1": ("grass_top", lambda img, r: [stamp_pebble(img, GRASS, *_inner(r), 2, 2) for _ in range(3)], 1),
    "sand_v1": ("sand", lambda img, r: stamp_pebble(img, SAND, *_inner(r), 2, 1), 1),
    "deepstone_v1": ("deepstone", lambda img, r: stamp_crack(img, DEEP, r, *_inner(r, 9), 10), 1),
    "hellrock_v1": ("hellrock", lambda img, r: stamp_crack(img, HELLROCK, r, *_inner(r, 9), 10), 1),
    "ash_v1": ("ash", lambda img, r: stamp_pebble(img, ASH, *_inner(r), 2, 2), 1),
}
VARIANT_BASE_WEIGHT = {"stone": 4, "dirt": 3, "grass_top": 3, "sand": 3, "deepstone": 3, "hellrock": 3, "ash": 3}

# -------------------------------------------------------------- saplings ---

def gen_sapling(rng, bark, leaf, conifer=False, blossom=None):
    """A young tree on a cross: a thin trunk and a few leafy tufts in the
    wood's own colours (full colour, not tinted), lit from the top left."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    sx = 15 + rng.randint(-1, 1)
    top = 9 if conifer else 11
    for y in range(top, N):  # trunk, two texels wide at the foot
        put(img, sx, y, bark[3] if y % 6 else bark[2])
        if y > N - 7:
            put(img, sx + 1, y, bark[1])
    for i in range(3):  # a twig each side
        put(img, sx - 1 - i, 20 - i, bark[2])
        put(img, sx + 1 + i, 17 - i, bark[3])

    def tuft(cx, cy, r):
        for y in range(cy - r - 1, cy + r + 2):
            for x in range(cx - r - 1, cx + r + 2):
                d = (x - cx) ** 2 + ((y - cy) * 1.15) ** 2
                if d > r * r + 0.5:
                    continue
                lit = (x - cx) + (y - cy)
                t = 5 if lit < -r else (4 if lit < 0 else (3 if lit < r else 2))
                if d > (r - 1) ** 2 + 1 and lit > 0:
                    t = 1  # shaded rim, bottom right
                if (x * 5 + y * 3 + rng.randrange(7)) % 9 == 0:
                    t = max(1, t - 1)
                put(img, x, y, leaf[t])

    if conifer:  # tiers narrowing upward
        for cy, half in ((22, 6), (17, 5), (12, 4), (8, 2)):
            for y in range(cy - 2, cy + 2):
                w = half - (cy + 1 - y)
                for x in range(sx - w, sx + w + 1):
                    lit = (x - sx) - (y - cy)
                    put(img, x, y, leaf[4 if lit < -1 else (3 if lit < 2 else 2)])
        put(img, sx, 5, leaf[5])
    else:
        tuft(sx - 5, 19, 3)
        tuft(sx + 5, 15, 3)
        tuft(sx, 9, 4)
    if blossom:  # a few flowers on top
        for _ in range(7):
            x, y = sx + rng.randint(-4, 4), rng.randint(6, 18)
            if img[y][x] is not TRANSPARENT:
                put(img, x, y, blossom[3])
                put(img, x + 1, y, blossom[2])
    return img


APPLE = tone(hexpal("4a0a0e", "7a141a", "a82026", "cf3a3a", "e86a5e", "f6a08c"), **CUTE)


def gen_apple(rng):
    """Item icon: a round red apple with a stalk and one leaf (cutout)."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    cx, cy, r = 15.5, 18.5, 10.2
    for y in range(N):
        for x in range(N):
            dx, dy = x - cx, (y - cy) * 1.08
            dip = 2.2 * max(0.0, 1 - abs(dx) / 4) if dy < 0 else 0  # the dimple at the top
            d = math.hypot(dx, dy - dip * 0.0)
            if d > r or (dy < -r + dip):
                continue
            lit = (dx + dy) / r
            t = 5 if lit < -0.95 else (4 if lit < -0.4 else (3 if lit < 0.25 else (2 if lit < 0.75 else 1)))
            if d > r - 1.2:
                t = min(t, 1) if lit > -0.2 else min(t, 2)
            put(img, x, y, APPLE[t])
    for (x, y) in ((11, 13), (12, 12), (11, 12)):  # highlight
        put(img, x, y, APPLE[5])
    for i in range(6):  # stalk
        put(img, 16 + (i > 3), 12 - i, OAK_BARK[2 + (i % 2)])
    for i in range(6):  # leaf
        for j in range(-1, 2):
            w = 1 if 1 <= i <= 4 else 0
            if abs(j) <= w:
                put(img, 18 + i, 9 - i // 2 + j, OAK_LEAF[4 if j < 0 else 3])
    return img


# ----------------------------------------------------------------- crops ---
# Farm crops (game/content/crop_blocks.cpp): four stages each, on a cross, in
# full colour (not tinted: a field should look the same in every biome).
CROP_LEAF = tone(hexpal("173512", "214a18", "2d611f", "3b7a27", "4e9332", "68ab41"), **CUTE)
WHEAT_GOLD = tone(hexpal("5e4212", "7f5c19", "a37a22", "c49a32", "dbb64a", "ecd06c"), **CUTE)
CARROT = tone(hexpal("6a2108", "92330c", "b94a12", "d9661c", "ec8a34", "f6ad5c"), **CUTE)
POTATO = tone(hexpal("4a3218", "644422", "7f5a2e", "9a733e", "b38d52", "c9a76c"), **CUTE)
GLOW = tone(hexpal("0f4a52", "17707a", "23a0a6", "45c9c4", "82e6d8", "c4f7ea", shift=False), **CUTE)
GLOW_BUSH = tone(hexpal("10291f", "17392b", "204b38", "2b5e46", "377156", "468567"), **CUTE)


def _crop_stem(img, x0, height, pal, lean=0.0, y0=N - 1):
    """A thin stem from the ground up, lit on its left; returns its top."""
    x = float(x0)
    for i in range(height):
        x += lean
        put(img, int(round(x)), y0 - i, pal[3] if i % 5 else pal[2])
    return int(round(x)), y0 - height + 1


def _leaf(img, x, y, ang, length, pal, width=1):
    """A pointed leaf from (x, y) at angle `ang` (radians, 0 = right, up is +)."""
    for i in range(length):
        cx = x + math.cos(ang) * i
        cy = y - math.sin(ang) * i
        w = width if 1 <= i < length - 1 else 0
        for j in range(-w, w + 1):
            px = int(round(cx - math.sin(ang) * j))
            py = int(round(cy - math.cos(ang) * j))
            put(img, px, py, pal[4 if j < 0 else (3 if j == 0 else 2)])


def gen_wheat_crop(rng, stage):
    """Rows of stalks: green shoots, taller green, turning gold, ripe ears."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    height = (7, 14, 21, 26)[stage]
    pal = CROP_LEAF if stage < 2 else (WHEAT_GOLD if stage == 3 else None)
    for k, x0 in enumerate((3, 8, 13, 18, 23, 28)):
        x0 += rng.randint(-1, 1)
        h = height + rng.randint(-2, 1)
        lean = rng.uniform(-0.08, 0.08)
        if stage == 2:  # green below, gold toward the tips
            tx, ty = _crop_stem(img, x0, h, CROP_LEAF, lean)
            for i in range(h // 2, h):
                put(img, int(round(x0 + lean * (i + 1))), N - 1 - i, WHEAT_GOLD[3 if i % 4 else 2])
        else:
            tx, ty = _crop_stem(img, x0, h, pal, lean)
        if stage >= 1:  # a blade off each stalk
            _leaf(img, x0 + 1, N - 3 - k % 3, 0.7 if k % 2 else 2.4, 4 + stage, CROP_LEAF if stage < 3 else WHEAT_GOLD, 0)
        if stage == 3:  # the ear: plump grains in two columns, whiskers on top
            for i in range(7):
                put(img, tx - 1, ty + i, WHEAT_GOLD[4 if i % 2 else 5])
                put(img, tx, ty + i, WHEAT_GOLD[3 if i % 2 else 4])
                put(img, tx + 1, ty + i + 1, WHEAT_GOLD[2])
            put(img, tx, ty - 1, WHEAT_GOLD[5])
            put(img, tx - 1, ty - 2, WHEAT_GOLD[4])
            put(img, tx + 1, ty - 2, WHEAT_GOLD[3])
    return img


def _root_top(img, cx, pal, rows=3):
    """The shoulder of a root crop peeking out of the soil (carrot, potato)."""
    for y in range(N - rows, N):
        w = 2 if y > N - rows else 1
        for x in range(cx - w, cx + w + 1):
            put(img, x, y, pal[4 if x < cx else (3 if x == cx else 2)])


def gen_carrot_crop(rng, stage):
    """Feathery carrot tops; ripe ones show orange shoulders at the ground."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    size = (4, 7, 10, 12)[stage]
    for x0 in (6, 16, 26):
        x0 += rng.randint(-1, 1)
        if stage == 3:
            _root_top(img, x0, CARROT)
        base = N - (4 if stage == 3 else 1)
        for ang in (1.15, 1.57, 2.0, 0.8, 2.35)[: 2 + min(stage + 1, 3)]:
            a = ang + rng.uniform(-0.1, 0.1)
            for i in range(size):
                x = int(round(x0 + math.cos(a) * i))
                y = int(round(base - math.sin(a) * i))
                put(img, x, y, CROP_LEAF[2])
                if i > 1 and i % 2 == 0:  # little fronds
                    put(img, x - 1, y - 1, CROP_LEAF[4])
                    put(img, x + 1, y - 1, CROP_LEAF[3])
    return img


def gen_potato_crop(rng, stage):
    """A leafy potato plant; ripe with pale flowers and potatoes at its foot."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    size = (4, 7, 9, 10)[stage]
    for x0 in (8, 23):
        x0 += rng.randint(-1, 1)
        if stage == 3:
            _root_top(img, x0 - 3, POTATO, 2)
            _root_top(img, x0 + 3, POTATO, 2)
        tx, ty = _crop_stem(img, x0, size + 2, CROP_LEAF)
        for k, ang in enumerate((0.5, 2.6, 0.9, 2.2, 1.57)[: 2 + stage]):
            _leaf(img, x0, N - 2 - k * 2, ang + rng.uniform(-0.15, 0.15), 3 + size // 2, CROP_LEAF, 1)
        if stage == 3:  # a few small white-and-violet flowers
            for ox, oy in ((0, 0), (-3, 2), (3, 1)):
                fx, fy = tx + ox, ty + oy
                for dx, dy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                    put(img, fx + dx, fy + dy, PETAL["purple"][3] if dx + dy < 0 else PETAL["purple"][2])
                put(img, fx, fy, WHEAT_GOLD[5])
    return img


def gen_glowberry_crop(rng, stage):
    """A low, dark-leaved bush; ripe with round berries that glow soft aqua."""
    img = [[TRANSPARENT] * N for _ in range(N)]
    r = (4, 7, 10, 11)[stage]
    cx, cy = 15.5, N - 1 - r * 0.8
    for y in range(N):
        for x in range(N):
            dx, dy = x - cx, (y - cy) * 1.2
            if dx * dx + dy * dy > r * r or y > N - 1:
                continue
            if (x * 7 + y * 5 + rng.randrange(5)) % 4 == 0:
                continue  # gaps between the leaves
            lit = (dx + dy) / max(r, 1)
            put(img, x, y, GLOW_BUSH[4 if lit < -0.5 else (3 if lit < 0.1 else (2 if lit < 0.6 else 1))])
    for x in (14, 16, 17):  # stems into the ground
        for y in range(int(cy) + 2, N):
            if img[y][x] is TRANSPARENT:
                put(img, x, y, GLOW_BUSH[2])
    if stage >= 2:
        n = 3 if stage == 2 else 7
        for _ in range(n):
            bx = int(cx + rng.uniform(-r * 0.7, r * 0.7))
            by = int(cy + rng.uniform(-r * 0.5, r * 0.6))
            if stage == 2:  # unripe: small pale green
                put(img, bx, by, CROP_LEAF[5])
                continue
            for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1)):
                put(img, bx + dx, by + dy, GLOW[4] if dx + dy == 0 else GLOW[3])
            put(img, bx, by, GLOW[5])
    return img


def _icon():
    return [[TRANSPARENT] * N for _ in range(N)]


def gen_wheat_seeds_icon(rng):
    """Item icon: a small heap of plump golden-green seeds."""
    img = _icon()
    spots = [(9, 20), (14, 18), (19, 21), (12, 23), (17, 24), (22, 17), (8, 15), (13, 13), (18, 14), (23, 24), (10, 26)]
    for (x, y) in spots:
        x += rng.randint(-1, 1)
        for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1), (2, 1), (1, 2)):
            put(img, x + dx, y + dy, WHEAT_GOLD[4 if dx + dy < 2 else 2])
        put(img, x, y, WHEAT_GOLD[5])
        put(img, x + 2, y + 2, CROP_LEAF[3])
    return img


def gen_wheat_icon(rng):
    """Item icon: a sheaf of three ripe ears, stalks to the bottom left."""
    img = _icon()
    for k, off in enumerate((-4, 0, 4)):
        for i in range(22):  # diagonal stalk
            x, y = 6 + i + off // 2, 27 - i + off // 2
            if i < 13:
                put(img, x, y, WHEAT_GOLD[2 + (i % 2)])
            else:  # the ear: two rows of grains
                put(img, x, y, WHEAT_GOLD[5 if i % 2 else 4])
                put(img, x + 1, y + 1, WHEAT_GOLD[3])
                put(img, x - 1, y - 1 + (i % 2), WHEAT_GOLD[4])
        put(img, 28 + off // 2, 4 + off // 2, WHEAT_GOLD[5])
    for x in range(10, 14):  # a twist of straw binding the sheaf
        put(img, x, 23 - (x - 10), CROP_LEAF[3])
    return img


def gen_carrot_icon(rng):
    """Item icon: a tapering orange carrot pointing bottom left, green top."""
    img = _icon()
    for i in range(20):
        w = 3.5 * (1 - i / 22) + 0.6
        cx, cy = 22 - i * 0.85, 10 + i * 0.85
        for j in range(-4, 5):
            if abs(j) > w:
                continue
            x, y = int(round(cx + j * 0.7)), int(round(cy + j * 0.7))
            t = 5 if j <= -w + 1 else (4 if j < 0 else (3 if j < w - 1 else 2))
            if i % 5 == 2 and abs(j) < w - 0.5:
                t = max(2, t - 1)  # rings across the root
            put(img, x, y, CARROT[t])
    for ang, ln in ((0.6, 7), (1.0, 8), (1.4, 6)):
        _leaf(img, 23, 9, ang, ln, CROP_LEAF, 1)
    return img


def gen_potato_icon(rng):
    """Item icon: a round, lumpy brown potato with a few eyes."""
    img = _icon()
    cx, cy, rx, ry = 15.5, 17.0, 10.5, 8.0
    for y in range(N):
        for x in range(N):
            dx, dy = (x - cx) / rx, (y - cy) / ry
            bump = 0.08 * math.sin(x * 0.9) * math.cos(y * 0.7)
            d = dx * dx + dy * dy
            if d > 1 + bump:
                continue
            lit = dx + dy
            t = 5 if lit < -1.0 else (4 if lit < -0.3 else (3 if lit < 0.4 else (2 if lit < 1.0 else 1)))
            put(img, x, y, POTATO[t])
    for (x, y) in ((10, 14), (18, 12), (21, 19), (13, 21)):  # eyes
        put(img, x, y, POTATO[1])
        put(img, x + 1, y, POTATO[2])
    return img


def gen_glowberry_icon(rng):
    """Item icon: a little cluster of glowing aqua berries on a dark sprig."""
    img = _icon()
    for i in range(10):  # sprig, top right to centre
        put(img, 24 - i, 6 + i, GLOW_BUSH[2])
    _leaf(img, 23, 7, 0.4, 7, GLOW_BUSH, 1)
    for (cx, cy, r) in ((12, 19, 4.6), (19, 21, 4.0), (14, 26, 3.6), (8, 25, 3.0)):
        for y in range(N):
            for x in range(N):
                dx, dy = x - cx, y - cy
                d = math.hypot(dx, dy)
                if d > r:
                    continue
                lit = (dx + dy) / r
                t = 5 if lit < -0.9 else (4 if lit < -0.2 else (3 if lit < 0.5 else 2))
                put(img, x, y, GLOW[t])
        put(img, int(cx - r / 2), int(cy - r / 2), GLOW[5])
    return img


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
    # Towns (game content: registerTownBlocks).
    "stone_bricks": gen_stone_bricks,
    "mossy_stone_bricks": gen_mossy_stone_bricks,
    "cracked_stone_bricks": gen_cracked_stone_bricks,
    "sandstone": gen_sandstone,
    "plaster": gen_plaster,
    "timber_frame": gen_timber_frame,
    "timber_frame_cross": lambda rng: gen_timber_frame(rng_for("timber_frame"), cross=True),
    "flagstones": gen_flagstones,
    "cobbled_road": gen_cobbled_road,
    "dirt_path_top": gen_dirt_path_top,
    "farmland_top": gen_farmland_top,
    "thatch": gen_thatch,
    "clay_tiles": gen_clay_tiles,
    "wood_shingles": gen_wood_shingles,
    "slate_tiles": gen_slate_tiles,
    "blackwood_log": lambda rng: gen_bark(rng, BLACK_BARK, plated=True),
    "blackwood_log_top": lambda rng: gen_log_end(rng, BLACK_BARK, BLACK_WOOD),
    "blackwood_planks": lambda rng: gen_planks(rng, BLACK_WOOD),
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
    "cloth_red": lambda rng: gen_cloth(rng, CLOTH["red"]),
    "cloth_blue": lambda rng: gen_cloth(rng, CLOTH["blue"]),
    "cloth_white": lambda rng: gen_cloth(rng, CLOTH["white"]),
    # The sea (fluids and reefs: world::registerFluidBlocks, worldgen).
    "water": gen_water,
    "seaweed": gen_seaweed,
    **{f"coral_block_{c}": (lambda rng, p=p: gen_coral_block(rng, p)) for c, p in CORAL.items()},
    **{f"coral_fan_{c}": (lambda rng, p=p: gen_coral_fan(rng, p)) for c, p in CORAL.items()},
    # Shaped blocks (game::registerShapedBlocks: plants, ladder), then unused ones.
    "tall_grass": gen_tall_grass,
    "flower_red": lambda rng: gen_flower(rng, RED_PETALS, (240, 210, 90)),
    "flower_gold": lambda rng: gen_flower(rng, GOLD_PETALS, (120, 70, 20)),
    "ladder": gen_ladder,
    "door_bottom": lambda rng: gen_door(rng, False),
    "door_top": lambda rng: gen_door(rng_for("door_bottom"), True),
    "trapdoor": gen_trapdoor,
    "vines": gen_vines,
    "water_lagoon": gen_water_lagoon,
    # Surface biomes (game::registerBiomeBlocks).
    "snow": gen_snow,
    "snowy_grass_side": gen_snowy_grass_side,
    "podzol_top": gen_podzol_top,
    "podzol_side": gen_podzol_side,
    "mud": gen_mud,
    "red_sand": gen_red_sand,
    "red_sandstone": lambda rng: gen_sandstone(rng_for("sandstone"), RED_SAND),
    "terracotta": lambda rng: gen_smooth(rng, TC["plain"], speckle=4),
    "orange_terracotta": lambda rng: gen_smooth(rng, TC["orange"], speckle=4),
    "white_terracotta": lambda rng: gen_smooth(rng, TC["white"], speckle=4),
    "brown_terracotta": lambda rng: gen_smooth(rng, TC["brown"], speckle=4),
    "birch_log": gen_birch_bark,
    "birch_log_top": lambda rng: gen_log_end(rng, BIRCH_BARK, BIRCH_WOOD),
    "birch_planks": lambda rng: gen_planks(rng, BIRCH_WOOD),
    "birch_leaves": lambda rng: gen_leaves(rng, BIRCH_LEAF),
    "jungle_log": lambda rng: gen_bark(rng, JUNGLE_BARK),
    "jungle_log_top": lambda rng: gen_log_end(rng, JUNGLE_BARK, JUNGLE_WOOD),
    "jungle_planks": lambda rng: gen_planks(rng, JUNGLE_WOOD),
    "jungle_leaves": lambda rng: gen_leaves(rng, JUNGLE_LEAF),
    "acacia_log": lambda rng: gen_bark(rng, ACACIA_BARK, plated=True),
    "acacia_log_top": lambda rng: gen_log_end(rng, ACACIA_BARK, ACACIA_WOOD),
    "acacia_planks": lambda rng: gen_planks(rng, ACACIA_WOOD),
    "acacia_leaves": lambda rng: gen_leaves(rng, ACACIA_LEAF),
    "dark_oak_log": lambda rng: gen_bark(rng, DARK_OAK_BARK),
    "dark_oak_log_top": lambda rng: gen_log_end(rng, DARK_OAK_BARK, DARK_OAK_WOOD),
    "dark_oak_planks": lambda rng: gen_planks(rng, DARK_OAK_WOOD),
    "dark_oak_leaves": lambda rng: gen_leaves(rng, DARK_OAK_LEAF),
    "cherry_log": lambda rng: gen_bark(rng, CHERRY_BARK, plated=True),
    "cherry_log_top": lambda rng: gen_log_end(rng, CHERRY_BARK, CHERRY_WOOD),
    "cherry_planks": lambda rng: gen_planks(rng, CHERRY_WOOD),
    "cherry_leaves": lambda rng: gen_leaves(rng, CHERRY_LEAF),
    "cactus_side": gen_cactus_side,
    "cactus_top": gen_cactus_top,
    "dead_bush": gen_dead_bush,
    "dry_grass": lambda rng: gen_blades(rng, DRY, 13, 10, 24),
    "fern": gen_fern,
    "pink_petals": lambda rng: gen_petals(rng, PETAL["pink"], 16),
    "allium": lambda rng: gen_globe_flower(rng, PETAL["purple"]),
    "cornflower": lambda rng: gen_flower(rng, PETAL["blue"], (250, 240, 200)),
    "bamboo": gen_bamboo,
    # Later ores and copper (game content: registerOreBlocks, registered last).
    "copper_ore": gen_copper_ore,
    "azurite_ore": gen_azurite_ore,
    "jade_ore": gen_jade_ore,
    "copper_lantern": lambda rng: gen_lantern(rng, FLAME, COPPER),
    "oak_sapling": lambda rng: gen_sapling(rng, OAK_BARK, OAK_LEAF),
    "birch_sapling": lambda rng: gen_sapling(rng, BIRCH_BARK, BIRCH_LEAF),
    "pine_sapling": lambda rng: gen_sapling(rng, PINE_BARK, PINE_LEAF, conifer=True),
    "jungle_sapling": lambda rng: gen_sapling(rng, JUNGLE_BARK, JUNGLE_LEAF),
    "acacia_sapling": lambda rng: gen_sapling(rng, ACACIA_BARK, ACACIA_LEAF),
    "dark_oak_sapling": lambda rng: gen_sapling(rng, DARK_OAK_BARK, DARK_OAK_LEAF),
    "cherry_sapling": lambda rng: gen_sapling(rng, CHERRY_BARK, CHERRY_LEAF, blossom=PETAL["pink"]),
    "apple": gen_apple,
    "wheat_crop": lambda rng: gen_wheat_crop(rng, 0),
    "wheat_crop_1": lambda rng: gen_wheat_crop(rng, 1),
    "wheat_crop_2": lambda rng: gen_wheat_crop(rng, 2),
    "wheat_crop_3": lambda rng: gen_wheat_crop(rng, 3),
    "carrot_crop": lambda rng: gen_carrot_crop(rng, 0),
    "carrot_crop_1": lambda rng: gen_carrot_crop(rng, 1),
    "carrot_crop_2": lambda rng: gen_carrot_crop(rng, 2),
    "carrot_crop_3": lambda rng: gen_carrot_crop(rng, 3),
    "potato_crop": lambda rng: gen_potato_crop(rng, 0),
    "potato_crop_1": lambda rng: gen_potato_crop(rng, 1),
    "potato_crop_2": lambda rng: gen_potato_crop(rng, 2),
    "potato_crop_3": lambda rng: gen_potato_crop(rng, 3),
    "glowberry_crop": lambda rng: gen_glowberry_crop(rng, 0),
    "glowberry_crop_1": lambda rng: gen_glowberry_crop(rng, 1),
    "glowberry_crop_2": lambda rng: gen_glowberry_crop(rng, 2),
    "glowberry_crop_3": lambda rng: gen_glowberry_crop(rng, 3),
    "wheat_seeds": gen_wheat_seeds_icon,
    "wheat": gen_wheat_icon,
    "carrot": gen_carrot_icon,
    "potato": gen_potato_icon,
    "glowberry": gen_glowberry_icon,
}



for _stem, (_base, _detail, _w) in VARIANTS.items():
    GENERATORS[_stem] = variant(_stem, _base, _detail)


# ------------------------------------------------------------ refinement ---
# The art rules applied on top of the painted tiles, without repainting them:
#   * one shared palette: every opaque texel snaps to a colour of some ramp;
#   * no lone high-contrast pixels on calm, common blocks (they shimmer);
#   * grass, leaves, vines and water become greyscale, coloured by a biome
#     tint at runtime; the default tint is fitted so the result in game keeps
#     the painted colours.

# Ores, flowers and functional blocks keep their deliberate sparkle.
SPECIAL = {"coal_ore", "iron_ore", "gold_ore", "garnet_ore", "hellfire_ore", "copper_ore", "azurite_ore",
           "jade_ore", "copper_lantern", "flower_red", "flower_gold",
           "glass", "iron_bars", "lantern", "soul_lantern", "torch", "bell", "ladder", "door_bottom",
           "door_top", "trapdoor", "bone", "lava", "crate", "barrel", "barrel_top", "water", "water_lagoon",
           "pink_petals", "allium", "cornflower", "cactus_side", "cactus_top", "apple",
           "glowberry_crop_3", "glowberry", "wheat_crop_3", "wheat", "wheat_seeds", "carrot", "potato", "carrot_crop_3",
           "potato_crop_3"}
# Tinted layers -> tint name; the first stem named for a tint is its reference.
TINTS = {"grass_top": "grass", "grass_side": "grass", "tall_grass": "grass", "grass_top_v1": "grass",
         "oak_leaves": "foliage", "vines": "foliage", "pine_needles": "pine",
         "jungle_leaves": "foliage", "acacia_leaves": "foliage", "dark_oak_leaves": "foliage",
         "birch_leaves": "birch", "fern": "grass"}
# Water is painted in full colour (Ches picked exact looks: "Storybook" for open
# water, "Lagoon" for tropical biomes). A multiply tint can't keep its pale
# crests and foam, so biomes swap the layer instead of tinting it.
TINT_MID = 153  # in game: out = texel * tint / TINT_MID
SPECKLE = 0.11  # relative luminance gap that makes a lone pixel stand out


def luma(c):
    return (0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]) / 255.0


def despeckle(img):
    """Replace pixels that differ from all four neighbours by a big luminance
    gap with their most common neighbour. Decided on the original image, so
    ordered-dither checkers (one ramp step apart) are left alone."""
    src = [row[:] for row in img]
    for y in range(N):
        for x in range(N):
            c = src[y][x]
            if c is None:
                continue
            nb = [src[(y + dy) % N][(x + dx) % N] for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))]
            if any(n is None or n == c for n in nb):
                continue
            if min(abs(luma(c) - luma(n)) for n in nb) > SPECKLE:
                img[y][x] = max(nb, key=lambda n: (nb.count(n), -abs(luma(n) - luma(c))))
    return img


def ramps():
    """Every ramp defined in this module, by name."""
    out = {}
    for name, val in globals().items():
        if name.isupper() and isinstance(val, list) and val and all(
                isinstance(c, tuple) and len(c) == 3 for c in val):
            out[name.lower()] = val
    for name, d in (("cloth", CLOTH), ("coral", CORAL), ("tc", TC), ("petal", PETAL)):
        for k, val in d.items():
            out[f"{name}_{k}"] = val
    return out


def snap(img, palette):
    cache = {}
    for y in range(N):
        for x in range(N):
            c = img[y][x]
            if c is None or c in palette:
                continue
            if c not in cache:
                cache[c] = min(palette, key=lambda p: (2 * (p[0] - c[0]) ** 2 + 4 * (p[1] - c[1]) ** 2
                                                        + 3 * (p[2] - c[2]) ** 2))
            img[y][x] = cache[c]
    return img


def fit_tint(img, mask):
    cols = [img[y][x] for y in range(N) for x in range(N) if img[y][x] is not None and (mask is None or (x, y) in mask)]
    return tuple(int(round(sum(c[i] for c in cols) / len(cols))) for i in range(3))


def to_grey(c, tint):
    g = TINT_MID * sum(a * b for a, b in zip(c, tint)) / sum(b * b for b in tint)
    v = max(0, min(255, int(round(g))))
    return (v, v, v)


def build_all():
    """Generate, refine and tint every layer. Returns (images as RGBA rows, tints, greys used)."""
    palette = set(c for r in ramps().values() for c in r)
    painted = {}
    for stem, gen in GENERATORS.items():
        img = gen(rng_for(stem))
        if stem not in SPECIAL:
            despeckle(img)
        painted[stem] = snap(img, palette)
    tints = {}
    for stem, name in TINTS.items():
        if name not in tints:
            tints[name] = fit_tint(painted[stem], TINT_MASKS.get(stem))
    greys = set()
    out = {}
    for stem, img in painted.items():
        name = TINTS.get(stem)
        mask = TINT_MASKS.get(stem)
        alpha = ALPHA.get(stem, {})
        rows = []
        for y in range(N):
            row = []
            for x in range(N):
                c = img[y][x]
                if c is None:
                    row.append((0, 0, 0, 0))
                elif name and mask is not None:  # tint mask: alpha 255 = tinted, 0 = as painted
                    if (x, y) in mask:
                        g = to_grey(c, tints[name])
                        greys.add(g)
                        row.append(g + (255,))
                    else:
                        row.append(c + (0,))
                elif name:
                    g = to_grey(c, tints[name])
                    greys.add(g)
                    row.append(g + (alpha.get((x, y), 255),))
                else:
                    row.append(c + (alpha.get((x, y), 255),))
            rows.append(row)
        out[stem] = rows
    return out, tints, greys


def write_palette(tints, greys):
    data = {
        "comment": "Shared palette, written by tools/texgen/gen_block_textures.py. Every opaque texel of every "
                   "layer is one of these colours (pack_block_textures.py checks). Ramps run dark to light, with "
                   "cool shadows and warm highlights. 'tint' holds the greys of tinted layers; in game "
                   "out = texel * tint / tintMid, and the default tints reproduce the painted colours.",
        "ramps": {name: ["%02x%02x%02x" % c for c in r] for name, r in sorted(ramps().items())},
        "tints": {name: "%02x%02x%02x" % c for name, c in sorted(tints.items())},
        "tintMid": TINT_MID,
    }
    data["ramps"]["tint"] = ["%02x%02x%02x" % g for g in sorted(greys)]
    with open(os.path.join(OUT_DIR, "palette.json"), "w", encoding="utf-8") as f:
        f.write(json.dumps(data, indent=1) + "\n")


def main(argv):
    stems = argv[1:] or list(GENERATORS)
    unknown = [s for s in stems if s not in GENERATORS]
    if unknown:
        sys.exit(f"unknown stems: {', '.join(unknown)}")
    os.makedirs(OUT_DIR, exist_ok=True)
    images, tints, greys = build_all()  # always all: tints and the palette depend on every layer
    for stem in stems:
        write_png(os.path.join(OUT_DIR, stem + ".png"), images[stem])
    write_palette(tints, greys)
    print(f"wrote {len(stems)} textures and palette.json")


if __name__ == "__main__":
    main(sys.argv)
