#!/usr/bin/env python3
"""Art for the discoverable areas (docs/discoveries.md): 49 block layers.

Surface areas are bright and sugary (candy grass, striped mushrooms, sugar
crystals, painted terracotta, autumn leaves, sunset sand, lightning glass,
travertine terraces); the caves get darker the deeper they lie (geode
crystals, glowshrooms, blue ice, weathered copper, black inkstone with cyan
vines) and hell is black glass, molten cracks and bright sulfur.

Same machinery and rules as make_storage_art.py / make_hell_art.py: each face
is a function of texel position that names a palette ramp and a step on it,
rendered as 32px pixel art on the shared palette (blocks/) and as a 128px
painted version (painted/). Top-left light, calm tiling (2x2 clusters, no lone
high-contrast pixels), contrast only where it means something (crystals,
glowing things). Patterns repeat every 32 texels so every face tiles. Cross
plants and carpets are clean cutouts (alpha 0 or 255).

New colour ramps (mint, lavender, sunset, ice, ink, patina) are merged into
palette.json (only where missing). Deterministic, Pillow only:
    python3 tools/texgen/make_discovery_art.py [--sheet OUT.png]
It also appends the new stems to blocks/textures.json (layers, cutout) and
painted/painted.json, only where missing.
"""

import json
import math
import os
import sys

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
BLOCKS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures", "blocks"))

# Ramps this script adds to palette.json (dark -> light; cool shadows, warm lights).
NEW_RAMPS = {
    "mint": ["2f8a6c", "45a582", "62bf99", "86d4b2", "abe5cb", "d3f4e4"],
    "lavender": ["5a4a7e", "6f5f96", "8878af", "a293c7", "bdb0db", "dcd2ee"],
    "sunset": ["b5513f", "cc6a55", "dd8468", "e99e7d", "f2b895", "f9d3b2"],
    "ice": ["4f7fae", "6c9cc8", "8fb9de", "b2d3ee", "d2e8f7", "eef8fd"],
    "ink": ["05060a", "0b0d13", "12161e", "1b202a", "252c38", "323a48"],
    "patina": ["1f4d45", "2f6b5e", "3f8673", "4f9c86", "6bb59c", "86cdb2"],
}


def merge_palette():
    path = os.path.join(BLOCKS, "palette.json")
    with open(path, encoding="utf-8") as f:
        pal = json.load(f)
    changed = False
    for k, v in NEW_RAMPS.items():
        if k not in pal["ramps"]:
            pal["ramps"][k] = v
            changed = True
    if changed:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(pal, f, indent=2)
            f.write("\n")


merge_palette()

import make_storage_art as art  # noqa: E402  (reads palette.json at import)
from prepare_icons import bleed, update_json  # noqa: E402

N = art.N
hsh = art.hsh
RAMPS = art.RAMPS
hexc = art.hexc


# --- helpers -------------------------------------------------------------------

def W(v):
    """Wrap an integer texel coordinate into the tile."""
    return v % N


def calm(p, ramp, base, seed, amt=1.2, cell=2):
    """A calm surface: flat cell x cell clusters a little lighter or darker."""
    t = base + (hsh(W(p.ix) // cell, W(p.iy) // cell, seed) - 0.5) * amt
    return (ramp, round(t) if p.pixel else t, None)


def blotch(x, y, seed, scale=8):
    """Smooth periodic value noise in 0..1 with period 32 (scale divides 32)."""
    gx, gy = x / scale, y / scale
    x0, y0 = int(math.floor(gx)), int(math.floor(gy))
    fx, fy = gx - x0, gy - y0
    n = N // scale
    def h(i, j):
        return hsh(i % n, j % n, seed)
    sx, sy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a = h(x0, y0) + (h(x0 + 1, y0) - h(x0, y0)) * sx
    b = h(x0, y0 + 1) + (h(x0 + 1, y0 + 1) - h(x0, y0 + 1)) * sx
    return a + (b - a) * sy


def soft(p, ramp, base, seed, amt=1.6, scale=8):
    """Soft blotches (no hard texel noise): painted smooth, pixel art in flat bands."""
    v = base + (blotch(p.x, p.y, seed, scale) - 0.5) * amt * 2
    return (ramp, p.dith(v), None)


def facets(p, seed, size=8):
    """Jittered cells (period 32): returns (cell id, distance to own centre, edge distance)."""
    best = (9e9, None)
    second = 9e9
    gx, gy = int(p.x // size), int(p.y // size)
    n = N // size
    for j in (-1, 0, 1):
        for i in (-1, 0, 1):
            cx, cy = gx + i, gy + j
            ox = hsh(cx % n, cy % n, seed) * size * 0.8 + size * 0.1
            oy = hsh(cx % n, cy % n, seed + 7) * size * 0.8 + size * 0.1
            d = math.hypot(p.x - (cx * size + ox), p.y - (cy * size + oy))
            if d < best[0]:
                second = best[0]
                best = (d, (cx % n, cy % n))
            elif d < second:
                second = d
    return best[1], best[0], second - best[0]


def crystal(ramp, seed, size=8):
    """Faceted crystal: each facet flat, lit on its top-left half, bright seams."""
    def f(p):
        cid, d, edge = facets(p, seed, size)
        base = 2.4 + (hsh(cid[0], cid[1], seed + 3) - 0.5) * 1.6
        if edge < (1.0 if p.pixel else 0.8):
            return (ramp, 4.6, None)
        # light from the top-left across each facet
        cx, cy = p.x % size, p.y % size
        base += 0.5 if cx + cy < size else -0.3
        return (ramp, round(base) if p.pixel else base, None)
    return f


def lip(top_fn, under_fn, depth, seed):
    """A grass side: the top material hangs over the soil in a ragged lip."""
    def f(p):
        d = depth + int(hsh(W(p.ix) // 2, 0, seed) * 3)
        if p.iy < d:
            r = top_fn(p)
            if p.iy == d - 1:  # the lip's shaded underside
                return (r[0], max(0, (round(r[1]) if p.pixel else r[1]) - 1), r[2])
            return r
        return under_fn(p)
    return f


def dirt(p):
    return calm(p, "dirt", 2.4, 41, 1.6)


# --- Candy Meadow --------------------------------------------------------------

def sprinkles(p, base_fn, seed):
    """Candy sprinkles: short 2-texel dashes in mint, lemon and white."""
    x, y = W(p.ix), W(p.iy)
    for k in range(5):
        sx, sy = int(hsh(k, 1, seed) * 30) + 1, int(hsh(k, 2, seed) * 30) + 1
        horiz = hsh(k, 3, seed) < 0.5
        if (horiz and y == sy and sx <= x <= sx + 1) or (not horiz and x == sx and sy <= y <= sy + 1):
            colour = ("plant_sugar", 4) if k % 3 == 0 else ("gold_petals", 3) if k % 3 == 1 else ("petal_blue", 3)
            return (colour[0], colour[1], None)
    return base_fn(p)


def candy_top(p):
    return sprinkles(p, lambda q: soft(q, "cherry_leaf", 3.2, 51, 0.9, 8), 61)


def mint_top(p):
    return sprinkles(p, lambda q: soft(q, "mint", 3.2, 52, 0.9, 8), 62)


def striped_mushroom(p):
    """A little mushroom: a pink cap with white stripes on a pale stem."""
    x, y = p.x, p.y
    cx = 16.0
    # cap: half ellipse
    dx, dy = (x - cx) / 11.0, (y - 15.0) / 9.0
    if dy <= 0.15 and dx * dx + dy * dy <= 1.0 and y >= 6:
        stripe = (int((x - cx + 40) // 3) % 2) == 0
        shade = 3.6 - (dx + 0.6) * 1.2 - (dy + 1) * 0.6
        if y > 14.5:
            shade -= 1.2  # the cap's rim
        if stripe:
            return ("cloth_white", p.dith(max(1.0, shade + 0.6)), None)
        return ("coral_pink", p.dith(max(1.5, shade + 0.8)), None)
    # stem
    if 13.5 <= x <= 18.5 and 16 <= y <= 30:
        return ("cloth_white", 3 if x < 16 else 2, None)
    return None


def candy_mushroom_block(p):
    """Candy-cane stripes: pink and white diagonals, lit along their upper edge."""
    s = W(p.ix + p.iy) % 8 if p.pixel else (p.x + p.y) % 8
    if s < 4:
        v = 3.4 if s < 1 else 2.8
        return ("coral_pink", round(v) if p.pixel else v, None)
    v = 3.6 if s < 5 else 3.0
    return ("cloth_white", round(v) if p.pixel else v, None)


def mushroom_stem(p):
    """Pale fibrous stalk: soft vertical streaks."""
    t = 2.8 + (hsh(W(p.ix) // 2, 0, 71) - 0.5) * 1.2 + (hsh(W(p.ix) // 2, W(p.iy) // 8, 72) - 0.5) * 0.6
    return ("plant_powder", round(t) if p.pixel else t, None)


def sugar_crystal(p):
    cid, d, edge = facets(p, 81, 8)
    pink = hsh(cid[0], cid[1], 82) < 0.45
    ramp = "petal_pink" if pink else "plant_sugar"
    if edge < (1.0 if p.pixel else 0.8):
        return ("plant_sugar", 4, None)
    v = 2.0 + hsh(cid[0], cid[1], 83) * 1.4 + (0.5 if (p.x % 8) + (p.y % 8) < 8 else -0.2)
    if pink:
        v = min(v, 3.0)
    return (ramp, round(v) if p.pixel else v, None)


# --- Painted Mesa ----------------------------------------------------------------

def terracotta_like(ramp, seed):
    def f(p):
        # Calm with faint horizontal strata.
        v = 2.6 + (blotch(p.x, p.y * 2.0, seed, 8) - 0.5) * 1.2
        if W(p.iy) % 16 == 15:
            v -= 0.6
        return (ramp, p.dith(v), None)
    return f


# --- Autumn Hollow ---------------------------------------------------------------

def leaves(ramp, seed):
    """Clusters of leaves (opaque, like every leaf block): lit blobs, shaded gaps."""
    def f(p):
        cid, d, edge = facets(p, seed, 6 if N % 6 == 0 else 8)
        lit = 3.4 - d * 0.32 + (hsh(cid[0], cid[1], seed + 1) - 0.5) * 0.8
        if edge < 0.9:
            lit = 1.0
        return (ramp, max(0.5, round(lit) if p.pixel else lit), None)
    return f


LITTER = [("coral_red", 3), ("wheat_gold", 3), ("copper", 3), ("coral_red", 4), ("wheat_gold", 4)]


def leaf_litter(p):
    """Fallen leaves: small diamonds in red, gold and copper over bare ground (cutout)."""
    best = None
    for k in range(22):
        lx, ly = hsh(k, 11, 91) * 32, hsh(k, 12, 91) * 32
        dx = (p.x - lx + 16) % 32 - 16
        dy = (p.y - ly + 16) % 32 - 16
        a = hsh(k, 13, 91) * math.pi
        u = dx * math.cos(a) + dy * math.sin(a)
        v = -dx * math.sin(a) + dy * math.cos(a)
        if abs(u) / 3.2 + abs(v) / 1.9 <= 1.0:
            ramp, step = LITTER[k % len(LITTER)]
            # a midrib and a lit upper half
            s = step + (0.6 if v < 0 else -0.4)
            if abs(v) < 0.45 and abs(u) < 2.6:
                s = step - 1.2
            best = (ramp, round(s) if p.pixel else s, None)
    return best


# --- Glass Dunes -----------------------------------------------------------------

def sunset_sand(p):
    # Fine ripples across the sand (period 8 diagonally), calm grain.
    v = 3.0 + 0.6 * math.sin((p.x + p.y * 0.5) * math.pi / 4.0) + (hsh(W(p.ix) // 2, W(p.iy) // 2, 101) - 0.5) * 0.8
    return ("sunset", p.dith(v), None)


def glass(ramp, seed):
    """Opaque lightning glass: deep colour with glossy diagonal sheens and a few bubbles."""
    def f(p):
        v = 2.0 + (blotch(p.x, p.y, seed, 16) - 0.5) * 1.2
        d = (p.x - p.y) % 32
        if 4 <= d <= 6 or 20 <= d <= 21:  # sheens
            v += 1.8 if 4 <= d <= 6 else 1.2
        for k in range(3):
            bx, by = 4 + hsh(k, 1, seed) * 24, 4 + hsh(k, 2, seed) * 24
            r = math.hypot(p.x - bx, p.y - by)
            if r < 1.6:
                v = 4.5 if (p.x < bx and p.y < by) else 3.4
        return (ramp, p.dith(v), None)
    return f


# --- Rainbow Falls ---------------------------------------------------------------

def travertine(ramp, seed):
    """Layered mineral crust: wavy bands every 8 rows with small pores."""
    def f(p):
        wave = math.sin(p.x * math.pi / 8.0 + seed) * 1.0
        band = (p.y + wave) % 8
        v = 3.0 + (0.6 if band < 2 else -0.3 if band > 6 else 0.0)
        v += (hsh(W(p.ix) // 4, W(p.iy) // 8, seed) - 0.5) * 0.6
        x, y = W(p.ix), W(p.iy)
        if hsh(x // 2, y, seed + 5) < 0.05 and x % 2 == 0:  # pores, 2 texels wide
            v = 1.0
        return (ramp, p.dith(v), None)
    return f


# --- Geodes ----------------------------------------------------------------------

def calcite(p):
    v = 3.2 + (blotch(p.x, p.y, 121, 16) - 0.5) * 0.8
    # faint grey veins
    d = abs(((p.x * 0.5 + p.y + 6 * math.sin(p.x * math.pi / 16)) % 16) - 8)
    if d < 0.7:
        v -= 1.2
    return ("plant_powder", p.dith(v), None)


def cluster(ramp):
    """Crystal shards pointing up out of the rock (cutout)."""
    shards = [(9.5, 30, 3.2, 14), (16.5, 30, 4.2, 26), (23.0, 30, 3.0, 17), (13.0, 30, 2.4, 10), (20.5, 30, 2.2, 9)]
    def f(p):
        hit = None
        for i, (cx, base, w, h) in enumerate(shards):
            top = base - h
            if top <= p.y <= base:
                t = (p.y - top) / h  # 0 at the tip
                half = w * min(1.0, t * 2.2)
                if abs(p.x - cx) <= half:
                    v = 2.6 + (0.9 if p.x < cx else -0.4) - (0.3 if t > 0.8 else 0.0)
                    if abs(p.x - cx) < 0.6:
                        v = 4.4  # the lit ridge
                    hit = (ramp, round(v) if p.pixel else v, None)
        return hit
    return f


# --- Glowshroom Grotto -----------------------------------------------------------

def mycelium_top(p):
    x, y = W(p.ix), W(p.iy)
    if hsh(x // 2, y // 2, 131) < 0.08:
        return ("glow", 3 if (x + y) % 2 else 4, None)
    return soft(p, "cloth_purple", 1.4, 132, 0.8, 8)


def mycelium_side(p):
    return lip(mycelium_top, dirt, 4, 133)(p)


def glowshroom(ramp):
    """A glowing mushroom: wide cap with lit spots on a pale stem (cutout)."""
    def f(p):
        x, y = p.x, p.y
        dx, dy = (x - 16.0) / 12.5, (y - 14.0) / 8.0
        if dy <= 0.2 and dx * dx + dy * dy <= 1.0 and y >= 6:
            v = 3.0 - dx * 0.8 - (0.9 if y > 13.5 else 0.0)
            for sx, sy in ((11, 10), (19, 9), (15, 12), (22, 12)):
                if math.hypot(x - sx, y - sy) < 1.4:
                    v = 5
            return (ramp, max(1.5, round(v) if p.pixel else v), None)
        if 14.0 <= x <= 18.0 and 15 <= y <= 30:
            return ("glow_bush" if False else "plant_powder", 3 if x < 16 else 2, None)
        return None
    return f


def glow_cap(ramp, seed):
    """A giant glowshroom cap: bright with lighter spots and soft gill shading."""
    def f(p):
        v = 3.0 + (blotch(p.x, p.y, seed, 16) - 0.5) * 1.0
        for k in range(4):
            sx, sy = 4 + hsh(k, 1, seed) * 24, 4 + hsh(k, 2, seed) * 24
            dx = (p.x - sx + 16) % 32 - 16
            dy = (p.y - sy + 16) % 32 - 16
            r = math.hypot(dx, dy)
            if r < 2.6:
                v = 5.0 if r < 1.8 else 4.2
        return (ramp, p.dith(v), None)
    return f


# --- Crystal Ice Cave ------------------------------------------------------------

def packed_ice(p):
    v = 3.0 + (blotch(p.x, p.y, 141, 16) - 0.5) * 1.2
    # long thin cracks
    d = abs(((p.x - p.y * 0.5) % 16) - 8)
    if d < 0.55 and (p.y % 32) < 22:
        v = 4.6
    return ("ice", p.dith(v), None)


def bubble_ice(p):
    r = packed_ice(p)
    for k in range(7):
        bx, by = hsh(k, 1, 151) * 32, hsh(k, 2, 151) * 32
        rr = 1.3 + hsh(k, 3, 151) * 1.6
        dx = (p.x - bx + 16) % 32 - 16
        dy = (p.y - by + 16) % 32 - 16
        d = math.hypot(dx, dy)
        if d <= rr:
            if d > rr - 0.9:
                return ("ice", 5, None)  # the bubble's rim
            return ("ice", 4 if dx < 0 and dy < 0 else 2, None)
    return r


def icicle(p):
    """Icicles hanging from the top edge (cutout)."""
    spikes = [(8.0, 3.2, 26), (16.5, 4.0, 31), (24.5, 3.0, 20), (12.0, 2.0, 14), (20.5, 2.0, 12)]
    hit = None
    for cx, w, h in spikes:
        if p.y <= h:
            half = w * (1.0 - p.y / h)
            if abs(p.x - cx) <= max(0.6, half):
                v = 3.4 + (0.8 if p.x < cx else -0.6)
                if abs(p.x - cx) < 0.6:
                    v = 5
                hit = ("ice", round(v) if p.pixel else v, None)
    return hit


# --- Verdigris Vault -------------------------------------------------------------

def verdigris_bricks(p):
    x, y = W(p.ix + 4), W(p.iy + 4)
    row = y // 8
    shift = 8 if row % 2 else 0
    u, v = (x + shift) % 16, y % 8
    col = (x + shift) // 16 % 2
    if v == 7 or u == 0:
        return ("patina", 0, None)
    t = 2.8 + (hsh(col, row, 161) - 0.5) * 1.0
    if v == 0 or u == 1:
        t += 1.0
    elif v == 6 or u == 15:
        t -= 0.8
    if hsh(x // 2, y // 2, 162) < 0.06:  # copper showing through
        return ("copper", 2, None)
    return ("patina", float(round(t)) if p.pixel else t, None)


def cut_verdigris(p):
    """Chiseled copper panels (16x16): a raised border and an engraved diamond."""
    x, y = W(p.ix) % 16, W(p.iy) % 16
    if x == 0 or y == 0:
        return ("patina", 0, None)
    if x == 1 or y == 1:
        return ("patina", 4, None)
    if x == 15 or y == 15:
        return ("patina", 1, None)
    d = abs(x - 8) + abs(y - 8)
    if d == 4:
        return ("patina", 1, None)
    if d == 5:
        return ("patina", 4, None)
    if d < 2:
        return ("copper", 3, None)
    return ("patina", 3 if d < 4 else 2, None)


def verdigris_block(p):
    v = blotch(p.x, p.y, 171, 8)
    if v > 0.72:  # bare copper in worn patches
        return ("copper", p.dith(2.2 + (v - 0.72) * 4), None)
    return ("patina", p.dith(2.0 + v * 2.6), None)


# --- Ink Garden ------------------------------------------------------------------

def inkstone(p):
    v = 2.4 + (blotch(p.x, p.y, 181, 8) - 0.5) * 2.0
    if W(p.ix) % 16 == 0 and W(p.iy) // 8 % 2 == 0:
        v -= 1.0
    return ("ink", p.dith(v), None)


def ink_vine(p):
    """Hanging dark strands with glowing cyan bulbs (cutout)."""
    hit = None
    for k, cx in enumerate((7.5, 15.5, 24.5)):
        sway = 1.6 * math.sin(p.y * 0.35 + k * 2.0)
        if abs(p.x - (cx + sway)) <= 1.0 and p.y <= 30 - k * 3:
            hit = ("seaweed", 1 if p.x > cx + sway else 2, None)
        for by in range(5 + k * 3, 30 - k * 3, 8):
            bx = cx + 1.6 * math.sin(by * 0.35 + k * 2.0)
            r = math.hypot(p.x - bx - 1.5, p.y - by)
            if r < 1.9:
                hit = ("glow", 5 if r < 0.9 else 3, None)
    return hit


def ink_pool(p):
    """Still black ink with cyan glints in rings."""
    v = 1.6 + (blotch(p.x, p.y, 191, 16) - 0.5) * 1.0
    for k in range(2):
        cx, cy = 8 + 16 * k, 10 + 12 * k
        dx = (p.x - cx + 16) % 32 - 16
        dy = (p.y - cy + 16) % 32 - 16
        r = math.hypot(dx, dy * 1.4)
        if abs(r - 5.0) < 0.5 and dx < 0:
            return ("glow", 1, None)
        if abs(r - 8.5) < 0.45 and dy < 0:
            return ("ink", 5, None)
    return ("ink", p.dith(v), None)


# --- Bone Orchard ----------------------------------------------------------------

def glow_moss(p):
    """Violet glow moss in soft clumps with light tips (cutout carpet)."""
    v = blotch(p.x, p.y, 201, 8)
    if v < 0.35:
        return None
    t = 1.6 + (v - 0.35) * 5.0
    if hsh(W(p.ix) // 2, W(p.iy) // 2, 202) < 0.08:
        t = 3.6
    return ("lavender", round(min(5, t)) if p.pixel else min(5.0, t), None)


# --- Hell ------------------------------------------------------------------------

def obsidian_glass(p):
    v = 1.4 + (blotch(p.x, p.y, 211, 16) - 0.5) * 1.0
    d = (p.x - p.y) % 32
    if 3 <= d <= 5:
        v = 4.2 if d == 4 else 3.4
    elif 17 <= d <= 18:
        v = 3.0
    return ("obsidian", p.dith(v), None)


def crack_distance(p, seed):
    _, _, edge = facets(p, seed, 16)
    return edge


def molten_glass(p):
    e = crack_distance(p, 221)
    if e < 1.1:
        return ("lava", 5.6 if e < 0.45 else 4.4, None)
    if e < 2.0:
        return ("hellfire", 1.4, None)  # warm glow around the cracks
    return obsidian_glass(p)


def sulfur_crust(p):
    cid, d, edge = facets(p, 231, 8)
    if edge < 0.8:
        return ("sulfur", 1, None)
    v = 3.2 + (hsh(cid[0], cid[1], 232) - 0.5) * 1.0 + (0.5 if (p.x % 8) + (p.y % 8) < 7 else -0.2)
    return ("sulfur", round(v) if p.pixel else v, None)


def sulfur_vent(p):
    return sulfur_vent_on(p, sulfur_crust)


def sulfur_vent_on(p, crust):
    """A green-glowing vent in the middle of the crust."""
    r = math.hypot(p.x - 16, p.y - 16)
    if r < 4.2:
        return ("soul", 4 if r < 2.0 else 3, None)
    if r < 6.0:
        return ("soul", 1, None)
    if r < 7.5:
        return ("sulfur", 2 if p.x + p.y < 32 else 1, None)
    return crust(p)


TEXTURES = {
    "candy_grass_top": candy_top,
    "candy_grass_side": lip(candy_top, dirt, 5, 63),
    "mint_grass_top": mint_top,
    "mint_grass_side": lip(mint_top, dirt, 5, 64),
    "striped_mushroom": striped_mushroom,
    "candy_mushroom_block": candy_mushroom_block,
    "mushroom_stem": mushroom_stem,
    "sugar_crystal": sugar_crystal,
    "lavender_terracotta": terracotta_like("lavender", 111),
    "turquoise_terracotta": terracotta_like("lagoon", 112),
    "autumn_red_leaves": leaves("coral_red", 92),
    "autumn_gold_leaves": leaves("wheat_gold", 93),
    "autumn_copper_leaves": leaves("copper", 94),
    "leaf_litter": leaf_litter,
    "sunset_sand": sunset_sand,
    "rose_glass": glass("coral_pink", 102),
    "amber_glass": glass("bronze", 103),
    "violet_glass": glass("cloth_purple", 104),
    "travertine": travertine("plaster", 1),
    "travertine_aqua": travertine("lagoon", 2),
    "travertine_yellow": travertine("dry", 3),
    "travertine_rust": travertine("iron", 4),
    "calcite": calcite,
    "amethyst_block": crystal("cloth_purple", 122),
    "citrine_block": crystal("gold", 123),
    "rose_quartz_block": crystal("cloth_pink", 124),
    "amethyst_cluster": cluster("cloth_purple"),
    "citrine_cluster": cluster("gold"),
    "rose_quartz_cluster": cluster("cloth_pink"),
    "glow_mycelium_top": mycelium_top,
    "glow_mycelium_side": mycelium_side,
    "glowshroom_blue": glowshroom("coral_blue"),
    "glowshroom_magenta": glowshroom("coral_pink"),
    "glowshroom_cap_blue": glow_cap("coral_blue", 135),
    "glowshroom_cap_magenta": glow_cap("coral_pink", 136),
    "packed_ice": packed_ice,
    "bubble_ice": bubble_ice,
    "icicle": icicle,
    "verdigris_bricks": verdigris_bricks,
    "cut_verdigris": cut_verdigris,
    "verdigris_block": verdigris_block,
    "inkstone": inkstone,
    "ink_vine": ink_vine,
    "ink_pool": ink_pool,
    "glow_moss": glow_moss,
    "obsidian_glass": obsidian_glass,
    "molten_glass": molten_glass,
    "sulfur_crust": sulfur_crust,
    "sulfur_vent": sulfur_vent,
}
CUTOUT = ["striped_mushroom", "leaf_litter", "amethyst_cluster", "citrine_cluster", "rose_quartz_cluster",
          "glowshroom_blue", "glowshroom_magenta", "icicle", "ink_vine", "glow_moss"]
# Faces whose top edge differs from the bottom (a lip of grass over soil).
SIDES = ["candy_grass_side", "mint_grass_side", "glow_mycelium_side"]


# --- seams ------------------------------------------------------------------------
# Every pattern repeats every 32 texels, but a line or facet seam that happens to
# fall on the tile edge reads as a seam (texgen.painted_source checks it). Each
# opaque tile is shifted by whole texels so its edges cut through calm texels:
# sample the tile once, then pick the column and row with the smallest step.

def shifted(fn, ox, oy):
    if ox == 0 and oy == 0:
        return fn
    return lambda p: fn(art.Px(p.x + ox, p.y + oy, p.pixel))


def best_shift(fn, rows=True):
    S = 2  # samples per texel
    n = N * S
    grid = [[art.ramp_colour(*fn(art.Px((i + 0.5) / S, (j + 0.5) / S, False))[:2]) for i in range(n)] for j in range(n)]
    d = lambda a, b: sum(abs(a[k] - b[k]) for k in range(3))  # noqa: E731
    col = [sum(d(grid[j][i - 1], grid[j][i]) for j in range(n)) for i in range(n)]  # step into column i (wrapping)
    row = [sum(d(grid[j - 1][i], grid[j][i]) for i in range(n)) for j in range(n)]
    ox = min(range(0, n, S), key=lambda i: col[i]) // S
    oy = min(range(0, n, S), key=lambda j: row[j]) // S if rows else 0
    return ox, oy


# --- rendering (opaque or cutout) ----------------------------------------------------

def render_pixel(fn):
    img = Image.new("RGBA", (N, N))
    px = img.load()
    for y in range(N):
        for x in range(N):
            r = fn(art.Px(x + 0.5, y + 0.5, True))
            if r is None:
                px[x, y] = (0, 0, 0, 0)
                continue
            ramp, v, _ = r
            n = len(RAMPS[ramp])
            i = max(0, min(n - 1, int(round(v))))
            px[x, y] = hexc(RAMPS[ramp][i]) + (255,)
    return img


def render_painted(fn, cutout):
    if not cutout:
        return render_painted_tile(fn)
    big = N * art.SS
    img = Image.new("RGBA", (big, big))
    out = img.load()
    for y in range(big):
        for x in range(big):
            r = fn(art.Px((x + 0.5) / art.SS, (y + 0.5) / art.SS, False))
            if r is None:
                out[x, y] = (0, 0, 0, 0)
                continue
            c = art.ramp_colour(r[0], r[1])
            out[x, y] = tuple(max(0, min(255, round(ch))) for ch in c) + (255,)
    img = img.resize((art.SIZE, art.SIZE), Image.LANCZOS)
    img.putalpha(img.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return bleed(img)


def render_painted_tile(fn):
    """Like make_storage_art.render_painted (no painted-layer materials here), but
    blurred and downsampled as a wrapped tile, so the edges meet seamlessly."""
    big = N * art.SS
    img = Image.new("RGB", (big, big))
    out = img.load()
    for y in range(big):
        for x in range(big):
            ramp, v, _ = fn(art.Px((x + 0.5) / art.SS, (y + 0.5) / art.SS, False))
            c = art.ramp_colour(ramp, v)
            out[x, y] = tuple(max(0, min(255, round(ch))) for ch in c)
    tiled = Image.new("RGB", (big * 3, big * 3))
    for j in range(3):
        for i in range(3):
            tiled.paste(img, (i * big, j * big))
    tiled = tiled.filter(ImageFilter.GaussianBlur(art.SS * 0.12))
    tiled = tiled.resize((art.SIZE * 3, art.SIZE * 3), Image.LANCZOS)
    return tiled.crop((art.SIZE, art.SIZE, art.SIZE * 2, art.SIZE * 2)).convert("RGBA")


def register():
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for stem in TEXTURES:
        if stem not in spec["layers"]:
            spec["layers"].append(stem)
    for stem in CUTOUT:
        if stem not in spec["cutout"]:
            spec["cutout"].append(stem)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2, ensure_ascii=False)
        f.write("\n")
    update_json(os.path.join(art.PAINTED, "painted.json"), ["layers"], list(TEXTURES))
    update_json(os.path.join(art.PAINTED, "painted.json"), ["cutout"], CUTOUT)


def sheet(path):
    cols = 7
    s = 96
    rows = (len(TEXTURES) + cols - 1) // cols
    out = Image.new("RGBA", (cols * (s * 2 + 12) + 8, rows * (s + 24) + 8), (40, 40, 46, 255))
    from PIL import ImageDraw
    dr = ImageDraw.Draw(out)
    for i, stem in enumerate(TEXTURES):
        x, y = 8 + (i % cols) * (s * 2 + 12), 8 + (i // cols) * (s + 24)
        a = Image.open(os.path.join(BLOCKS, stem + ".png")).convert("RGBA").resize((s, s), Image.NEAREST)
        b = Image.open(os.path.join(art.PAINTED, stem + ".png")).convert("RGBA").resize((s, s), Image.LANCZOS)
        out.alpha_composite(a, (x, y))
        out.alpha_composite(b, (x + s + 2, y))
        dr.text((x, y + s + 4), stem, fill=(230, 230, 230, 255))
    out.save(path)


def main():
    crust = shifted(sulfur_crust, *best_shift(sulfur_crust))
    TEXTURES["sulfur_vent"] = lambda p: sulfur_vent_on(p, crust)
    for stem, fn in TEXTURES.items():
        cut = stem in CUTOUT
        if not cut and stem != "sulfur_vent":
            fn = shifted(fn, *best_shift(fn, rows=stem not in SIDES))
        render_pixel(fn).save(os.path.join(BLOCKS, stem + ".png"), optimize=True)
        p = render_painted(fn, cut)
        if not cut:
            p = p.convert("RGB").convert("RGBA")
        p.save(os.path.join(art.PAINTED, stem + ".png"), optimize=True)
    if "--no-register" not in sys.argv:
        register()
    if "--sheet" in sys.argv:
        sheet(sys.argv[sys.argv.index("--sheet") + 1])
    print(f"wrote {len(TEXTURES)} block layers (32px and painted)")


if __name__ == "__main__":
    main()
