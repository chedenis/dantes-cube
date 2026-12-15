#!/usr/bin/env python3
"""Art for workstream M Phase 4: hell fortresses and the boss lair.

* hell_brick: dark oxblood bricks in black mortar, the fortresses' walls.
* cracked_hell_brick: the same with a lit crack (no glow) running through.
* abyss_stone: the unbreakable floor under the ninth circle of hell. Near-black
  violet with faint seams, so it reads as "nothing below this".
* hell_lantern: an iron cage around a flame (emits light), in fortresses and
  around the lair.
* spawner_cinder_knight: the spawner cage, bars without the cross band, with a
  yellow flame swirl (the ash imp cage is ember red; they used to be identical).

Same machinery as make_structure_art.py (make_storage_art.py): 32px pixel art
on the shared palette in blocks/ and a 128px painted version in painted/.
Top-left light, calm tiling, no noise. Deterministic, Pillow only:
    python3 tools/texgen/make_hell_art.py
It also appends the new stems to blocks/textures.json and painted/painted.json
(only where missing).
"""

import json
import math
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_storage_art as art  # noqa: E402
import make_structure_art as cage  # noqa: E402
from prepare_icons import update_json  # noqa: E402

N = art.N
BLOCK_STEMS = ["hell_brick", "cracked_hell_brick", "abyss_stone", "hell_lantern", "spawner_cinder_knight"]
# Item icons: the Hollow King's fireball (what boss fireballs show as) and his crown (the trophy).
ITEM_STEMS = ["fireball", "hollow_crown"]
FLAME = ["8a1a05", "d44c0c", "f59a22", "ffdc5a", "fff7c4"]
GOLD = ["4a2c0a", "8a5a14", "c8901e", "e8bc48", "fbe58a", "fffbe0"]
RUBY = ["3a0610", "7a0c1e", "c01a30", "f05a5a"]


def brick_cell(p):
    """(row, column index, u, v) of the brick under p: 4 rows of 8, 16 wide, odd rows offset 8."""
    # The pattern is offset 4 px so the tile edges cut through bricks, not
    # mortar: the wrap is then as calm as the inside (texgen.painted_source).
    x, y = (p.ix + 4) % 32, (p.iy + 4) % 32
    row = y // 8
    shift = 8 if row % 2 else 0
    col = (x + shift) // 16 % 2  # wraps: the brick cut by the tile edge is one brick
    u = (x + shift) % 16
    v = y % 8
    return row, col, u, v


def hell_brick_fn(cracked):
    def f(p):
        row, col, u, v = brick_cell(p)
        # Mortar: the bottom row and the left column of each brick.
        if v == 7 or u == 0:
            return ("obsidian", 1 if v == 7 and u != 0 else 0, None)
        # Each brick a slightly different tone; lit top/left edge, shaded bottom/right.
        tone = 2.6 + (art.hsh(col, row, 11) - 0.5) * 0.9
        if v == 0 or u == 1:
            tone += 1.1
        elif v == 6 or u == 15:
            tone -= 0.8
        if cracked:
            # A crack zig-zagging down through the middle.
            cx = 11 + int(3 * math.sin(p.iy * 0.55)) + (2 if p.iy > 18 else 0)
            if p.ix == cx and 3 < p.iy < 29:
                return ("obsidian", 0, None)
            if p.ix == cx + 1 and 3 < p.iy < 29:
                tone -= 0.9
        # Flat tone per brick (no dither checker: calm tiling).
        return ("hellrock", float(round(tone)) if p.pixel else tone, None)
    return f


def abyss(p):
    # Big flat slabs with thin seams and a faint violet sheen on the top-left of each.
    # Seams sit 8 px in from the tile edge so the wrap edge falls inside a slab
    # (tiles seamlessly; the slab index wraps mod 2).
    sx, sy = (p.ix + 8) % 16, (p.iy + 8) % 16
    if sx == 0 or sy == 0:
        return ("obsidian", 0, None)
    tone = 1.2 + (art.hsh((p.ix + 8) // 16 % 2, (p.iy + 8) // 16 % 2, 23) - 0.5) * 0.5
    if sx == 1 or sy == 1:
        tone += 0.9
    return ("obsidian", float(round(tone)) if p.pixel else tone, None)


def lantern(p):
    k = art.ring(p)
    if k == 0:
        return ("metal", 1, None)
    if k <= 2:
        return ("metal", 4 if min(p.ix, p.iy) <= min(N - 1 - p.ix, N - 1 - p.iy) else 2, None)
    # Vertical bars over a flame.
    if 8 <= p.ix <= 23 and p.ix % 5 == 3:
        return ("metal", 3, None)
    cx, cy = N / 2.0, N * 0.6
    dx, dy = (p.x - cx) / 7.0, (p.y - cy) / 10.0
    r = math.hypot(dx, dy * (1.4 if dy < 0 else 1.0))
    if r < 1.0:
        return ("flame", p.dith(4.0 - r * 3.6), None)
    return ("hellrock", 0, None)


TEXTURES = {
    "hell_brick": hell_brick_fn(False),
    "cracked_hell_brick": hell_brick_fn(True),
    "abyss_stone": abyss,
    "hell_lantern": lantern,
    "spawner_cinder_knight": lambda p: cage.frame(p) or cage.bars(p, True) or cage.swirl(p, "flame"),
}


def fireball_icon():
    s = art.SIZE * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    for y in range(s):
        for x in range(s):
            # A ball with a flame tail streaming up-right (flying down-left).
            u, v = x / s - 0.42, y / s - 0.58
            r = math.hypot(u, v) / 0.26
            along = (u - v) / math.sqrt(2.0)       # toward the top-right
            across = (u + v) / math.sqrt(2.0)
            tail = along > 0 and abs(across) < 0.2 * (1.0 - along / 0.55) and along < 0.55
            if r <= 1.0 or tail:
                t = 1.0 - r * 0.75 if r <= 1.0 else 0.45 - along * 0.6
                t += 0.15 * (-u - v)  # top-left light
                px[x, y] = art_ramp_at(FLAME, t) + (255,)
    return finish(img)


def crown_icon():
    s = art.SIZE * 4
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    px = img.load()
    for y in range(s):
        for x in range(s):
            fx, fy = x / s, y / s
            if not 0.14 <= fx <= 0.86:
                continue
            band = 0.56 <= fy <= 0.78
            # Five spikes rising from the band, the middle one tallest.
            k = (fx - 0.14) / 0.72 * 5.0
            i, f = int(min(4, k)), k - int(min(4, k))
            peak = 0.2 if i == 2 else 0.3
            spike = fy < 0.56 and fy >= peak + (0.56 - peak) * abs(f - 0.5) * 2.0
            if band or spike:
                t = 0.75 - (fx - 0.14) * 0.5 - (0.15 if fy > 0.72 else 0.0)
                px[x, y] = art_ramp_at(GOLD, t) + (255,)
            # Rubies in the band and atop the spikes.
            for cx, cy, cr in ((0.5, 0.67, 0.05), (0.31, 0.67, 0.035), (0.69, 0.67, 0.035), (0.5, 0.2, 0.03)):
                if math.hypot(fx - cx, fy - cy) < cr:
                    px[x, y] = art_ramp_at(RUBY, 0.8 - math.hypot(fx - cx + 0.01, fy - cy + 0.01) / cr) + (255,)
    return finish(img)


def art_ramp_at(ramp, t):
    return art.ramp_at(ramp, t)


def finish(img):
    img = img.resize((art.SIZE, art.SIZE), Image.LANCZOS)
    img.putalpha(img.getchannel("A").point(lambda v: 255 if v >= 128 else 0))
    return art.bleed(img)


ICONS = {"fireball": fireball_icon, "hollow_crown": crown_icon}


def register():
    path = os.path.join(art.BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for stem in BLOCK_STEMS + ITEM_STEMS:
        if stem not in spec["layers"]:
            spec["layers"].append(stem)
    for stem in BLOCK_STEMS:
        if stem.startswith("spawner_"):
            spec["blocks"].setdefault(stem, [stem, stem, "spawner_top", "spawner_top", stem, stem])
        else:
            spec["blocks"].setdefault(stem, [stem] * 6)
    for key in ("cutout", "painted"):
        for stem in ITEM_STEMS:
            if stem not in spec[key]:
                spec[key].append(stem)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2, ensure_ascii=False)
        f.write("\n")
    update_json(os.path.join(art.PAINTED, "painted.json"), ["layers"], BLOCK_STEMS + ITEM_STEMS)
    update_json(os.path.join(art.PAINTED, "painted.json"), ["cutout"], ITEM_STEMS)


def main():
    for stem in BLOCK_STEMS:
        fn = TEXTURES[stem]
        art.render_pixel(fn).save(os.path.join(art.BLOCKS, stem + ".png"), optimize=True)
        art.render_painted(fn).save(os.path.join(art.PAINTED, stem + ".png"), optimize=True)
    for stem in ITEM_STEMS:
        img = ICONS[stem]()
        img.save(os.path.join(art.PAINTED, stem + ".png"), optimize=True)
        art.resize_premultiplied(img, N).save(os.path.join(art.BLOCKS, stem + ".png"), optimize=True)
    if "--no-register" not in sys.argv:
        register()
    print(f"wrote {len(BLOCK_STEMS)} block layers and {len(ITEM_STEMS)} icons (32px and painted)")


if __name__ == "__main__":
    main()
