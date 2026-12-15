#!/usr/bin/env python3
"""32px art for workstream I (docs/enchanting.md): the enchanting table,
bookshelf, anvil, grindstone and smithing table faces, and the paper, book
and enchanted book icons.

Drawn here as simple pixel art, then every texel is snapped to the nearest
colour of palette.json's ramps (the packer's rule). Icons are cutout. Run it
again at any time: it rewrites the PNGs and (idempotently) lists the layers
and blocks in textures.json. A painting later replaces any of these
(prepare_painted.py / prepare_icons.py).

    python3 tools/texgen/make_enchanting_art.py
"""

import json
import math
import os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
BLOCKS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures", "blocks"))
N = 32

BLOCK_LAYERS = [
    "enchanting_table_top", "enchanting_table_side", "bookshelf", "anvil_top", "anvil_side",
    "grindstone_top", "grindstone_side", "smithing_table_top", "smithing_table_side",
]
ICON_LAYERS = ["paper", "book", "enchanted_book"]
# Face order +X, -X, +Y, -Y, +Z, -Z (enchanting_blocks.cpp registers the same).
FACES = {
    "enchanting_table": ("enchanting_table_side", "enchanting_table_top", "obsidian"),
    "bookshelf": ("bookshelf", "oak_planks", "oak_planks"),
    "anvil": ("anvil_side", "anvil_top", "anvil_side"),
    "grindstone": ("grindstone_side", "grindstone_top", "oak_planks"),
    "smithing_table": ("smithing_table_side", "smithing_table_top", "oak_planks"),
}


def hexc(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


with open(os.path.join(BLOCKS, "palette.json"), encoding="utf-8") as f:
    PALETTE = sorted({hexc(c) for ramp in json.load(f)["ramps"].values() for c in ramp})


def snap(c):
    return min(PALETTE, key=lambda p: (p[0] - c[0]) ** 2 * 3 + (p[1] - c[1]) ** 2 * 4 + (p[2] - c[2]) ** 2 * 2)


def shade(c, f):
    """Lighter (f > 1) or darker, hue-shifted a little warm/cool like the guidelines."""
    r, g, b = c
    if f >= 1:
        return (min(255, int(r * f + 6)), min(255, int(g * f + 3)), min(255, int(b * f)))
    return (int(r * f), int(g * f), min(255, int(b * f + 8)))


class Canvas:
    def __init__(self, fill=None):
        self.px = [[fill for _ in range(N)] for _ in range(N)]

    def set(self, x, y, c):
        if 0 <= x < N and 0 <= y < N:
            self.px[y][x] = c

    def rect(self, x0, y0, x1, y1, c):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, y, c)

    def frame(self, x0, y0, x1, y1, light, dark):
        for x in range(x0, x1 + 1):
            self.set(x, y0, light)
            self.set(x, y1, dark)
        for y in range(y0, y1 + 1):
            self.set(x0, y, light)
            self.set(x1, y, dark)

    def save(self, name):
        img = Image.new("RGBA", (N, N))
        for y in range(N):
            for x in range(N):
                c = self.px[y][x]
                img.putpixel((x, y), (0, 0, 0, 0) if c is None else snap(c) + (255,))
        img.save(os.path.join(BLOCKS, name + ".png"), optimize=True)


WOOD = (176, 124, 72)
WOOD_D = (120, 80, 46)
DARK_WOOD = (92, 62, 40)
IRON = (128, 132, 142)
IRON_L = (186, 190, 198)
IRON_D = (78, 80, 92)
STONE = (150, 150, 146)
CLOTH = (168, 40, 48)
GOLD = (232, 186, 64)
OBSIDIAN = (40, 28, 58)
AZURITE = (72, 124, 230)
PAGE = (240, 228, 196)


def planks(c, base=WOOD):
    c.rect(0, 0, N - 1, N - 1, base)
    for y in (7, 15, 23, 31):
        c.rect(0, y, N - 1, y, shade(base, 0.7))
    for y, x in ((0, 10), (8, 22), (16, 6), (24, 18)):
        c.rect(x, y, x, y + 6, shade(base, 0.75))


def bookshelf():
    c = Canvas()
    planks(c)
    spines = [CLOTH, (60, 96, 170), (70, 130, 70), (190, 140, 60), (120, 60, 130), (170, 80, 50)]
    for shelf, (y0, y1) in enumerate(((3, 13), (18, 28))):
        x = 2
        i = shelf * 2
        while x < 29:
            w = 2 + (i * 7 + shelf) % 2
            col = spines[i % len(spines)]
            top = y0 + (i * 3) % 3
            c.rect(x, top, x + w - 1, y1, col)
            c.rect(x, top, x, y1, shade(col, 1.25))
            c.rect(x + w - 1, top, x + w - 1, y1, shade(col, 0.65))
            c.rect(x, top + 3, x + w - 1, top + 3, GOLD if i % 3 == 0 else shade(col, 0.8))
            x += w + (1 if i % 4 == 3 else 0)
            i += 1
    c.save("bookshelf")


def enchanting_top():
    c = Canvas()
    c.rect(0, 0, N - 1, N - 1, CLOTH)
    c.frame(0, 0, N - 1, N - 1, shade(CLOTH, 1.3), shade(CLOTH, 0.6))
    c.frame(2, 2, N - 3, N - 3, GOLD, shade(GOLD, 0.7))
    for (x, y) in ((4, 4), (27, 4), (4, 27), (27, 27)):
        c.rect(x - 1, y - 1, x + 1, y + 1, AZURITE)
        c.set(x - 1, y - 1, shade(AZURITE, 1.4))
    # Open book: two pages, a spine and lines of glowing script.
    c.rect(8, 10, 23, 22, PAGE)
    c.rect(15, 10, 16, 22, shade(PAGE, 0.75))
    c.frame(7, 9, 24, 23, (120, 70, 40), (80, 45, 28))
    for row in range(12, 21, 2):
        for x in range(9, 15):
            if (x * 5 + row) % 3:
                c.set(x, row, (110, 90, 170))
        for x in range(17, 23):
            if (x * 3 + row) % 4:
                c.set(x, row, (110, 90, 170))
    c.save("enchanting_table_top")


def enchanting_side():
    c = Canvas()
    c.rect(0, 0, N - 1, N - 1, OBSIDIAN)
    for (x, y) in ((5, 22), (19, 26), (26, 18), (11, 29)):
        c.rect(x, y, x + 2, y, (70, 50, 100))
    c.rect(0, 0, N - 1, 11, CLOTH)
    c.rect(0, 0, N - 1, 0, shade(CLOTH, 1.3))
    for x in range(N):  # scalloped cloth hem with gold trim
        depth = 12 + (2 if (x // 4) % 2 == 0 else 0)
        c.rect(x, 11, x, depth, CLOTH)
        c.set(x, depth, GOLD)
        c.set(x, depth + 1, shade(OBSIDIAN, 0.8))
    c.rect(14, 4, 17, 7, AZURITE)
    c.set(14, 4, shade(AZURITE, 1.4))
    c.save("enchanting_table_side")


def anvil_side():
    c = Canvas()
    c.rect(0, 0, N - 1, N - 1, IRON_D)
    c.rect(0, 2, N - 1, 10, IRON)          # face
    c.rect(0, 2, N - 1, 2, IRON_L)
    c.rect(9, 11, 22, 21, IRON)            # waist
    c.rect(9, 11, 9, 21, IRON_L)
    c.rect(4, 22, 27, 29, IRON)            # foot
    c.rect(4, 22, 27, 22, IRON_L)
    c.rect(0, 10, N - 1, 10, shade(IRON_D, 0.7))
    c.rect(22, 11, 22, 21, shade(IRON_D, 0.8))
    c.save("anvil_side")


def anvil_top():
    c = Canvas()
    c.rect(0, 0, N - 1, N - 1, IRON)
    c.frame(0, 0, N - 1, N - 1, IRON_L, IRON_D)
    c.rect(3, 3, 28, 28, shade(IRON, 1.08))
    for (x, y) in ((8, 10), (20, 6), (14, 22), (24, 19)):
        c.rect(x, y, x + 2, y, IRON_D)
    c.rect(26, 13, 28, 18, IRON_D)  # hardy hole
    c.save("anvil_top")


def grindstone_side():
    c = Canvas()
    planks(c, DARK_WOOD)
    cx, cy, r = 15.5, 15.5, 11.5
    for y in range(N):
        for x in range(N):
            d = math.hypot(x - cx, y - cy)
            if d <= r:
                tone = 1.15 if (x - cx) + (y - cy) < -4 else 0.85 if (x - cx) + (y - cy) > 6 else 1.0
                c.set(x, y, shade(STONE, tone))
            if r - 1.2 <= d <= r:
                c.set(x, y, shade(STONE, 0.7))
    c.rect(14, 14, 17, 17, IRON_D)  # axle
    c.set(14, 14, IRON_L)
    c.save("grindstone_side")


def grindstone_top():
    c = Canvas()
    planks(c, DARK_WOOD)
    c.rect(8, 0, 23, N - 1, STONE)
    c.rect(8, 0, 8, N - 1, shade(STONE, 1.2))
    c.rect(23, 0, 23, N - 1, shade(STONE, 0.7))
    for y in range(2, N, 5):
        c.rect(10, y, 21, y, shade(STONE, 0.9))
    c.save("grindstone_top")


def smithing_side():
    c = Canvas()
    planks(c, DARK_WOOD)
    c.rect(0, 0, N - 1, 4, IRON)
    c.rect(0, 0, N - 1, 0, IRON_L)
    c.rect(0, 4, N - 1, 4, IRON_D)
    # Hammer and tongs hanging on the side.
    c.rect(7, 10, 8, 25, WOOD)
    c.rect(4, 9, 11, 12, IRON)
    c.rect(4, 9, 11, 9, IRON_L)
    c.rect(20, 9, 21, 25, IRON)
    c.rect(24, 9, 25, 25, IRON_D)
    c.rect(20, 9, 25, 10, IRON_L)
    c.save("smithing_table_side")


def smithing_top():
    c = Canvas()
    planks(c, DARK_WOOD)
    c.rect(4, 4, 27, 27, IRON)
    c.frame(4, 4, 27, 27, IRON_L, IRON_D)
    for x in (12, 19):
        c.rect(x, 5, x, 26, IRON_D)
    for y in (12, 19):
        c.rect(5, y, 26, y, IRON_D)
    for (x, y) in ((6, 6), (25, 6), (6, 25), (25, 25)):
        c.set(x, y, IRON_L)
    c.save("smithing_table_top")


def paper():
    c = Canvas()
    c.rect(7, 4, 24, 27, PAGE)
    c.frame(7, 4, 24, 27, shade(PAGE, 1.05), shade(PAGE, 0.7))
    for y in range(8, 25, 3):
        c.rect(10, y, 21, y, shade(PAGE, 0.85))
    c.save("paper")


def book(name, cover, trim):
    c = Canvas()
    c.rect(6, 5, 25, 27, cover)
    c.frame(6, 5, 25, 27, shade(cover, 1.3), shade(cover, 0.55))
    c.rect(22, 7, 24, 26, PAGE)           # page edges
    c.rect(22, 7, 22, 26, shade(PAGE, 0.8))
    c.rect(6, 5, 8, 27, shade(cover, 0.75))  # spine
    c.rect(11, 11, 18, 12, trim)
    c.rect(11, 18, 18, 19, trim)
    if name == "enchanted_book":
        c.rect(13, 14, 16, 16, AZURITE)
        c.set(13, 14, shade(AZURITE, 1.5))
        for (x, y) in ((4, 3), (27, 8), (26, 28)):
            c.set(x, y, GOLD)
    c.save(name)


def update_json():
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    layers = spec["layers"]
    # Block layers go after the newest block layers (before the variant layers),
    # icons at the end with the other items.
    for stem in BLOCK_LAYERS:
        if stem not in layers:
            first_variant = min((layers.index(e["stem"]) for v in spec.get("variants", {}).values()
                                 for e in v if e["stem"] in layers and e["stem"] not in spec.get("variants", {})),
                                default=len(layers))
            layers.insert(first_variant, stem)
    for stem in ICON_LAYERS:
        if stem not in layers:
            layers.append(stem)
    cut = set(spec.get("cutout", []))
    spec["cutout"] = spec.get("cutout", []) + [s for s in ICON_LAYERS if s not in cut]
    for block, (side, top, bottom) in FACES.items():
        spec["blocks"][block] = [side, side, top, bottom, side, side]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2)
        f.write("\n")


def main():
    bookshelf()
    enchanting_top()
    enchanting_side()
    anvil_side()
    anvil_top()
    grindstone_side()
    grindstone_top()
    smithing_side()
    smithing_top()
    paper()
    book("book", (140, 80, 44), GOLD)
    book("enchanted_book", (100, 50, 140), GOLD)
    update_json()
    print(f"wrote {len(BLOCK_LAYERS)} block layers and {len(ICON_LAYERS)} icons")


if __name__ == "__main__":
    main()
