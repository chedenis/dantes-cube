#!/usr/bin/env python3
"""Placeholder icons for tools until painted ones replace them.

Reads the 16x16 pixel patterns the game draws held tools with
(engine/client/src/held_item.cpp, `constexpr SpritePattern kPickaxe = {...}`),
turns each one 45 degrees so it lies like the other item icons (handle bottom
left, head top right), colours it by material and writes
game/assets/textures/blocks/<item>.png (32x32, alpha 0/255). Each item is
added to textures.json's "layers", "cutout" and "painted" (painted exempts it
from the pixel-art palette check), like tools/texgen/prepare_icons.py does.

A painted icon (prepare_icons.py) overwrites the placeholder; run this again
only for tools that have none yet (existing files are kept unless --force).

    python3 tools/texgen/make_tool_icons.py [--force]
"""

import argparse
import json
import math
import os
import re

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
BLOCKS = os.path.join(ROOT, "game", "assets", "textures", "blocks")
SOURCE = os.path.join(ROOT, "engine", "client", "src", "held_item.cpp")

TIERS = {  # name prefix -> material colour (same as held_item.cpp materialColor)
    "wooden": (176, 128, 74),
    "stone": (138, 138, 138),
    "iron": (217, 217, 222),
    "golden": (245, 197, 66),
    "garnet": (181, 42, 69),
    "hellfire": (255, 122, 31),
}
TOOLS = {"pickaxe": "kPickaxe", "shovel": "kShovel", "axe": "kAxe", "hoe": "kHoe"}
EXTRA = {"shears": ("kShears", (217, 217, 222))}
HANDLE = (122, 84, 48)
SHEAR_HANDLE = (196, 58, 52)
SIZE = 32


def patterns():
    text = open(SOURCE, encoding="utf-8").read()
    out = {}
    for name, body in re.findall(r"constexpr SpritePattern (k\w+) = \{(.*?)\};", text, re.S):
        rows = re.findall(r'"([^"]*)"', body)
        assert len(rows) == 16 and all(len(r) == 16 for r in rows), name
        out[name] = rows
    return out


def colour(ch, mat):
    def scale(c, k):
        return tuple(min(255, int(v * k + 0.5)) for v in c)

    return {"h": HANDLE, "m": mat, "d": scale(mat, 0.62), "l": scale(mat, 1.3), "r": SHEAR_HANDLE,
            "s": (236, 232, 214)}.get(ch)


def icon(rows, mat):
    img = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    # Output pixel -> pattern pixel: turn back 45 degrees about the centre and
    # scale so the turned pattern just fits.
    k = 0.6
    c, s = math.cos(math.pi / 4), math.sin(math.pi / 4)
    for y in range(SIZE):
        for x in range(SIZE):
            dx, dy = x + 0.5 - SIZE / 2, y + 0.5 - SIZE / 2
            # Pattern up (-y) should point to the top right: rotate by -45 deg.
            px = (c * dx + s * dy) * k + 8.0
            py = (-s * dx + c * dy) * k + 8.0
            i, j = int(math.floor(px)), int(math.floor(py))
            if 0 <= i < 16 and 0 <= j < 16 and rows[j][i] != ".":
                img.putpixel((x, y), colour(rows[j][i], mat) + (255,))
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--force", action="store_true", help="overwrite existing icons")
    args = ap.parse_args()
    pats = patterns()
    items = {}
    for tier, mat in TIERS.items():
        for tool, pat in TOOLS.items():
            items[f"{tier}_{tool}"] = (pat, mat)
    for name, (pat, mat) in EXTRA.items():
        items[name] = (pat, mat)

    path = os.path.join(BLOCKS, "textures.json")
    cfg = json.load(open(path, encoding="utf-8"))
    for name, (pat, mat) in items.items():
        out = os.path.join(BLOCKS, name + ".png")
        if args.force or not os.path.exists(out):
            icon(pats[pat], mat).save(out)
        for key in ("layers", "cutout", "painted"):
            if name not in cfg[key]:
                cfg[key].append(name)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(cfg, f, indent=2)
        f.write("\n")
    print(f"{len(items)} tool icons in {BLOCKS}")


if __name__ == "__main__":
    main()
