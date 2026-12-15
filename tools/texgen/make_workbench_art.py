#!/usr/bin/env python3
"""32px art for the workbench so it reads as a crafting station at a glance
(Ches, 2026-12-15: "very difficult to tell what it is"; it used to be plain
oak planks with a log top):

  * top: a light oak worktop with a 3x3 crafting grid of inset squares in a
    darker frame, a pencil line and a scattering of nails, nothing like the
    smithing table's iron plate or the plain planks around it;
  * sides: a dark rim under the worktop, oak planks below, and a saw and a
    hammer hanging on the front, between two darker legs;
  * bottom: oak planks.

Same pixel-art rules as make_enchanting_art.py (palette snap, top-left light,
calm fills). Re-running rewrites the PNGs and lists the layers and the block
in textures.json idempotently.

    python3 tools/texgen/make_workbench_art.py
"""

import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_enchanting_art as art  # noqa: E402  (Canvas, palette snap, shading)

N = art.N
BLOCK_LAYERS = ["workbench_top", "workbench_side"]
FACES = {"workbench": ("workbench_side", "workbench_top", "oak_planks")}

OAK = (186, 136, 82)
OAK_L = art.shade(OAK, 1.18)
OAK_D = (124, 84, 50)
RIM = (98, 64, 40)
IRON = art.IRON
IRON_L = art.IRON_L
IRON_D = art.IRON_D
HANDLE = (150, 60, 44)


def top():
    c = art.Canvas()
    c.rect(0, 0, N - 1, N - 1, OAK)
    # Worktop edge: light on the top-left, dark bottom-right.
    c.frame(0, 0, N - 1, N - 1, OAK_L, OAK_D)
    c.frame(1, 1, N - 2, N - 2, OAK, shade_soft(OAK_D))
    # The 3x3 grid: dark frame, inset squares lit from the top-left.
    x0, y0, cell, gap = 5, 5, 6, 2
    span = 3 * cell + 2 * gap
    c.rect(x0 - 1, y0 - 1, x0 + span, y0 + span, RIM)
    for gy in range(3):
        for gx in range(3):
            ax, ay = x0 + gx * (cell + gap), y0 + gy * (cell + gap)
            c.rect(ax, ay, ax + cell - 1, ay + cell - 1, OAK_D)
            c.rect(ax + 1, ay + 1, ax + cell - 1, ay + cell - 1, art.shade(OAK_D, 1.12))
            c.rect(ax, ay, ax + cell - 1, ay, art.shade(OAK_D, 0.8))
            c.rect(ax, ay, ax, ay + cell - 1, art.shade(OAK_D, 0.8))
    # A pencil on the right margin, nails at the corners.
    c.rect(28, 6, 29, 20, (226, 182, 60))
    c.rect(28, 6, 29, 7, (230, 150, 150))
    c.rect(28, 20, 29, 21, (60, 52, 58))
    for (x, y) in ((3, 3), (28, 3), (3, 28), (28, 28)):
        c.set(x, y, IRON_L)
    c.save("workbench_top")


def shade_soft(cl):
    return art.shade(cl, 0.9)


def side():
    c = art.Canvas()
    art.planks(c, OAK)
    # The worktop overhang: a dark rim with a light top edge.
    c.rect(0, 0, N - 1, 4, RIM)
    c.rect(0, 0, N - 1, 0, OAK_L)
    c.rect(0, 4, N - 1, 4, art.shade(RIM, 0.75))
    # Legs at the corners.
    c.rect(0, 5, 3, N - 1, OAK_D)
    c.rect(28, 5, 31, N - 1, OAK_D)
    c.rect(0, 5, 0, N - 1, art.shade(OAK_D, 1.15))
    # A saw (blade with teeth, red handle) and a hammer hanging on pegs.
    c.rect(6, 8, 15, 8, IRON_D)
    c.rect(6, 9, 15, 13, IRON)
    c.rect(6, 9, 15, 9, IRON_L)
    for x in range(6, 16, 2):
        c.set(x, 14, IRON_D)
    c.rect(16, 8, 18, 14, HANDLE)
    c.rect(16, 8, 16, 14, art.shade(HANDLE, 1.25))
    c.rect(22, 9, 23, 25, art.WOOD_D)
    c.rect(22, 9, 22, 25, art.WOOD)
    c.rect(19, 8, 26, 11, IRON)
    c.rect(19, 8, 26, 8, IRON_L)
    c.rect(19, 11, 26, 11, IRON_D)
    # Pegs.
    c.set(11, 7, RIM)
    c.set(22, 7, RIM)
    c.save("workbench_side")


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
    top()
    side()
    update_json()
    print("wrote workbench_top, workbench_side")


if __name__ == "__main__":
    main()
