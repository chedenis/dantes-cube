#!/usr/bin/env python3
"""32px art for the trading workstations (docs/trading.md): the cartography
table's top and side. Same drawing helpers and palette snapping as
make_enchanting_art.py; rerun at any time (idempotent textures.json update).

    python3 tools/texgen/make_trading_art.py
"""

import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_enchanting_art as art  # noqa: E402

Canvas, planks, shade, N = art.Canvas, art.planks, art.shade, art.N
BLOCK_LAYERS = ["cartography_table_top", "cartography_table_side"]
FACES = {"cartography_table": ("cartography_table_side", "cartography_table_top", "oak_planks")}
SEA = (84, 140, 200)
LAND = (110, 170, 90)
INK = (60, 44, 36)


def top():
    c = Canvas()
    planks(c, art.DARK_WOOD)
    # A map spread on the table: sea, two islands, a dotted route.
    c.rect(3, 3, 28, 28, art.PAGE)
    c.frame(3, 3, 28, 28, shade(art.PAGE, 1.05), shade(art.PAGE, 0.7))
    c.rect(5, 5, 26, 26, SEA)
    c.rect(7, 8, 14, 15, LAND)
    c.rect(9, 6, 12, 8, LAND)
    c.rect(17, 17, 24, 23, LAND)
    c.rect(19, 15, 22, 17, LAND)
    for i in range(0, 10, 2):
        c.set(14 + i, 13 + i // 2, INK)
    c.set(21, 20, art.CLOTH)  # X marks the spot
    c.set(20, 19, art.CLOTH)
    c.set(22, 21, art.CLOTH)
    c.set(22, 19, art.CLOTH)
    c.set(20, 21, art.CLOTH)
    c.save("cartography_table_top")


def side():
    c = Canvas()
    planks(c, art.WOOD)
    c.rect(0, 0, N - 1, 3, art.DARK_WOOD)
    c.rect(0, 3, N - 1, 3, shade(art.DARK_WOOD, 0.7))
    # A rolled chart and a pinned sheet.
    c.rect(4, 8, 13, 24, art.PAGE)
    c.frame(4, 8, 13, 24, shade(art.PAGE, 1.05), shade(art.PAGE, 0.7))
    for y in range(11, 23, 3):
        c.rect(6, y, 11, y, shade(art.PAGE, 0.82))
    c.set(8, 9, art.CLOTH)
    c.rect(18, 12, 27, 15, shade(art.PAGE, 0.95))
    c.rect(18, 12, 27, 12, shade(art.PAGE, 1.05))
    c.rect(18, 15, 27, 15, shade(art.PAGE, 0.7))
    c.rect(17, 12, 17, 15, art.GOLD)
    c.rect(28, 12, 28, 15, art.GOLD)
    c.save("cartography_table_side")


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
    print(f"wrote {len(BLOCK_LAYERS)} block layers")


if __name__ == "__main__":
    main()
