#!/usr/bin/env python3
"""Art for workstream M structures: the monster spawner cage.

One cage per creature (spawner_gloomling, spawner_bone_knight, spawner_ash_imp)
plus a shared top/bottom face (spawner_top). A dark iron frame and bars over a
near-black inside, with a faint swirl in the creature's colour behind the bars:
teal for the gloomling, bone for the bone knight, ember for the ash imp. The
swirl is dim on purpose (no X-ray, nothing glows: spawners emit no light).

Drawn with make_storage_art.py's machinery: 32px pixel art snapped to the
shared palette (blocks/) and a 128px painted version (painted/). The outer
ring is one tone all round so the painted layers pass the wrap-edge check.

Deterministic, standard library + Pillow, no network:
    python3 tools/texgen/make_structure_art.py
It also appends the new stems to blocks/textures.json (layers, blocks) and
painted/painted.json, only where missing.
"""

import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_storage_art as art  # noqa: E402
from prepare_icons import update_json  # noqa: E402

N = art.N
SWIRL = {"gloomling": "soul", "bone_knight": "bone", "ash_imp": "ember"}
BLOCK_STEMS = ["spawner_top"] + ["spawner_" + c for c in SWIRL]


def frame(p):
    """Outer frame: a dark rim, then a lit/shaded bevel, like riveted iron."""
    k = art.ring(p)
    if k == 0:
        return ("metal", 1, None)
    if k <= 2:
        top_left = min(p.ix, p.iy) <= min(N - 1 - p.ix, N - 1 - p.iy)
        v = 4 if top_left else 2
        if k == 2:
            v -= 1
        # Rivets at the corners and mid-edges.
        if k == 1 and (p.ix in (2, N // 2, N - 3) and p.iy in (1, N - 2) or
                       p.iy in (2, N // 2, N - 3) and p.ix in (1, N - 2)):
            v = 5
        return ("metal", v, None)
    return None


def bars(p, vertical_only):
    """Four bars 6 texels apart (2 wide, lit on the left), a cross band in the middle."""
    if 6 <= p.ix <= 25 and p.ix % 6 in (0, 1):
        return ("metal", 4 if p.ix % 6 == 0 else 2, None)
    if not vertical_only and p.iy in (15, 16):
        return ("metal", 4 if p.iy == 15 else 2, None)
    return None


def swirl(p, ramp):
    """A dim spiral glow behind the bars, brightest in the middle."""
    cx = cy = N / 2.0
    dx, dy = p.x - cx, p.y - cy
    r = math.hypot(dx, dy) / (N / 2.0)
    a = math.atan2(dy, dx)
    arm = 0.5 + 0.5 * math.cos(3.0 * a + 9.0 * r)
    glow = max(0.0, 1.0 - r * 1.25) * (0.45 + 0.55 * arm)
    if glow < 0.22:
        return ("obsidian", p.dith(0.6 + 1.6 * glow / 0.22), None)
    n = len(art.RAMPS[ramp])
    return (ramp, p.dith(min(n - 2.0, (glow - 0.22) / 0.78 * (n - 1.5))), None)


def cage(creature):
    def f(p):
        return frame(p) or bars(p, False) or swirl(p, SWIRL[creature])
    return f


def top(p):
    # The cage roof: a grid of bars over darkness.
    r = frame(p) or bars(p, True)
    if r:
        return r
    if 6 <= p.iy <= 25 and p.iy % 6 in (0, 1):
        return ("metal", 4 if p.iy % 6 == 0 else 2, None)
    return ("obsidian", 1 if art.hsh(p.ix // 2, p.iy // 2, 7) < 0.5 else 0, None)


TEXTURES = {"spawner_top": top}
TEXTURES.update({"spawner_" + c: cage(c) for c in SWIRL})


def register():
    path = os.path.join(art.BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for stem in BLOCK_STEMS:
        if stem not in spec["layers"]:
            spec["layers"].append(stem)
    for c in SWIRL:
        side = "spawner_" + c
        spec["blocks"].setdefault(side, [side, side, "spawner_top", "spawner_top", side, side])
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2, ensure_ascii=False)
        f.write("\n")
    update_json(os.path.join(art.PAINTED, "painted.json"), ["layers"], BLOCK_STEMS)


def main():
    for stem in BLOCK_STEMS:
        fn = TEXTURES[stem]
        art.render_pixel(fn).save(os.path.join(art.BLOCKS, stem + ".png"), optimize=True)
        art.render_painted(fn).save(os.path.join(art.PAINTED, stem + ".png"), optimize=True)
    if "--no-register" not in sys.argv:
        register()
    print(f"wrote {len(BLOCK_STEMS)} block layers (32px and painted)")


if __name__ == "__main__":
    main()
