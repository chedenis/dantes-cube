#!/usr/bin/env python3
"""32px side art for the furnace so it reads as a furnace, in the world and as
an inventory icon (it used to be plain cobblestone with a dark top, which
looked like a stone block in every menu):

  * sides: the cobblestone around a stone-brick arch with a dark mouth and
    glowing coals, and a soot stain above it. Every side has the mouth (the
    furnace has no facing), so the icon shows it whichever faces it draws;
  * top and bottom stay as they were (deepstone top, cobblestone bottom).

Same pixel-art rules as make_enchanting_art.py (palette snap, top-left light,
calm fills). Re-running rewrites the PNG and lists the layer in textures.json
idempotently.

    python3 tools/texgen/make_furnace_art.py
"""

import json
import os
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_enchanting_art as art  # noqa: E402  (Canvas, palette snap, shading)

N = art.N
BLOCK_LAYERS = ["furnace_side"]
FACES = {"furnace": ("furnace_side", "deepstone_top", "cobblestone")}

BRICK = (132, 128, 128)
BRICK_L = art.shade(BRICK, 1.22)
BRICK_D = (82, 78, 86)
MOUTH = (34, 26, 34)
SOOT = (70, 64, 70)
EMBER = (226, 96, 40)
GLOW = (250, 178, 60)
HOT = (255, 232, 150)


def side():
    c = art.Canvas()
    src = Image.open(os.path.join(art.BLOCKS, "cobblestone.png")).convert("RGBA")
    for y in range(N):
        for x in range(N):
            c.set(x, y, src.getpixel((x, y))[:3])
    # Soot above the mouth.
    for y in range(9, 13):
        for x in range(11 + (12 - y), 21 - (12 - y)):
            c.set(x, y, SOOT)
    # Stone-brick arch around the mouth: lit top-left, dark bottom-right.
    x0, y0, x1, y1 = 6, 12, 25, 28
    c.rect(x0, y0, x1, y1, BRICK)
    c.rect(x0, y0, x1, y0, BRICK_L)
    c.rect(x0, y0, x0, y1, BRICK_L)
    c.rect(x1, y0, x1, y1, BRICK_D)
    c.rect(x0, y1, x1, y1, BRICK_D)
    for (bx, by) in ((12, y0), (19, y0), (x0, 18), (x0, 23), (x1, 18), (x1, 23)):
        c.set(bx, by, BRICK_D)
    # The mouth: dark, rounded at the top.
    mx0, my0, mx1, my1 = 9, 15, 22, 26
    c.rect(mx0, my0 + 1, mx1, my1, MOUTH)
    c.rect(mx0 + 1, my0, mx1 - 1, my0, MOUTH)
    # Glowing coals along the floor of the mouth, brightest in the middle.
    c.rect(mx0, my1 - 3, mx1, my1, EMBER)
    c.rect(mx0 + 2, my1 - 4, mx1 - 2, my1 - 1, GLOW)
    c.rect(mx0 + 5, my1 - 3, mx1 - 5, my1 - 2, HOT)
    for x in (mx0 + 1, mx0 + 4, mx1 - 3, mx1):
        c.set(x, my1 - 4, GLOW)
    # Warm light on the inside walls.
    c.rect(mx0, my1 - 7, mx0, my1 - 4, EMBER)
    c.rect(mx1, my1 - 7, mx1, my1 - 4, EMBER)
    c.save("furnace_side")


def update_json():
    path = os.path.join(art.BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    layers = spec["layers"]
    for stem in BLOCK_LAYERS:
        if stem not in layers:
            first_variant = min((layers.index(e["stem"]) for v in spec.get("variants", {}).values()
                                 for e in v if e["stem"] in layers and e["stem"] not in spec.get("variants", {})),
                                default=len(layers))
            layers.insert(first_variant, stem)
    for block, (s, t, b) in FACES.items():
        spec["blocks"][block] = [s, s, t, b, s, s]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2)
        f.write("\n")


def main():
    side()
    update_json()
    print("wrote furnace_side")


if __name__ == "__main__":
    main()
