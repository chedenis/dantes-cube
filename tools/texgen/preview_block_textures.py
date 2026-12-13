#!/usr/bin/env python3
"""Preview images for the block textures (needs Pillow; dev only).

    python3 tools/texgen/preview_block_textures.py OUT_DIR

Writes OUT_DIR/block_textures_sheet.png (every layer tiled 2x2, labelled) and
OUT_DIR/block_textures_descent.png (isometric blocks from the surface to hell)
and OUT_DIR/block_textures_overworld.png (a small diorama of the surface set).
"""

import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

SRC = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "game", "assets", "textures", "blocks"))
BG = (24, 20, 22)


def load(stem):
    return Image.open(os.path.join(SRC, stem + ".png")).convert("RGBA")


def font(size):
    for path in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(path, size)
        except OSError:
            pass
    return ImageFont.load_default()


def sheet(layers, out):
    cell, pad, label, cols = 192, 16, 28, 6
    rows = (len(layers) + cols - 1) // cols
    img = Image.new("RGB", (cols * (cell + pad) + pad, rows * (cell + pad + label) + pad), BG)
    d = ImageDraw.Draw(img)
    f = font(15)
    for i, stem in enumerate(layers):
        tex = load(stem)
        tile = Image.new("RGBA", (64, 64))
        for x in (0, 32):
            for y in (0, 32):
                tile.paste(tex, (x, y))
        x0 = pad + (i % cols) * (cell + pad)
        y0 = pad + (i // cols) * (cell + pad + label)
        img.paste(tile.resize((cell, cell), Image.NEAREST), (x0, y0))
        d.text((x0, y0 + cell + 4), f"{i}  {stem}", fill=(230, 220, 205), font=f)
    img.save(out)


def iso_block(faces, s):
    """Isometric cube, 2s x 2s pixels; faces = (top, left, right) textures."""
    top, left, right = (f.resize((s, s), Image.NEAREST) for f in faces)
    w, h = 2 * s, 2 * s
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    hs = s / 2

    def warp(tex, coeffs, light):
        t = tex.transform((w, h), Image.AFFINE, coeffs, Image.NEAREST)
        if light != 1.0:
            r, g, b, a = t.split()
            r, g, b = (c.point(lambda v: int(v * light)) for c in (r, g, b))
            t = Image.merge("RGBA", (r, g, b, a))
        img.alpha_composite(t)

    # Inverse affine maps from output (X, Y) to texture (u, v).
    # top: (u,v) -> (s + u - v, (u + v)/2)
    warp(top, (0.5, 1.0, -s / 2, -0.5, 1.0, s / 2), 1.0)
    # left: (u,v) -> (u, hs + u/2 + v)
    warp(left, (1.0, 0.0, 0.0, -0.5, 1.0, -hs), 0.78)
    # right: (u,v) -> (s + u, s - u/2 + v)
    warp(right, (1.0, 0.0, -s, 0.5, 1.0, -1.5 * s), 0.6)
    return img


def descent(blocks, out):
    column = [
        ("Forest", "oak", ["oak_log", "oak_planks", "oak_leaves"]),
        ("Forest", "pine", ["pine_log", "pine_planks", "pine_needles"]),
        ("Surface", "hills, soil", ["grass", "dirt", "sand", "gravel"]),
        ("Surface", "banks, ruins", ["clay", "cobblestone", "mossy_cobblestone"]),
        ("Stone", "to -128 m", ["stone", "coal_ore", "iron_ore"]),
        ("Deep", "-128 to -512 m", ["deepstone", "gold_ore", "garnet_ore"]),
        ("Crust", "circle floors", ["obsidian", "lava"]),
        ("Hell", "circles below -512 m", ["ash", "hellrock", "brimstone"]),
        ("Hell", "deeper circles", ["bone", "hellfire_ore", "lava"]),
    ]
    s = 96
    cw, rh, lw = 2 * s + 30, 2 * s + 36, 230
    img = Image.new("RGB", (lw + 4 * cw + 10, len(column) * rh + 20), BG)
    d = ImageDraw.Draw(img)
    f, fs = font(24), font(15)
    for r, (band, depth, names) in enumerate(column):
        y0 = 16 + r * rh
        d.text((20, y0 + s - 22), band, fill=(235, 200, 160), font=f)
        d.text((20, y0 + s + 10), depth, fill=(170, 150, 130), font=fs)
        for c, name in enumerate(names):
            faces = blocks[name]["faces"]
            stems = [layer_names[i] for i in faces]
            cube = iso_block((load(stems[2]), load(stems[1]), load(stems[0])), s)
            x0 = lw + c * cw
            img.paste(cube, (x0, y0), cube)
            tw = d.textlength(name, font=fs)
            d.text((x0 + s - tw / 2, y0 + 2 * s + 6), name, fill=(200, 190, 175), font=fs)
    img.save(out)


def scene(blocks, out):
    """A small overworld diorama: a clearing with an oak, a pine and a ruin."""
    s = 48
    cubes = {}
    for x in range(9):
        for z in range(9):
            cubes[(x, 0, z)] = "grass"
            cubes[(x, -1, z)] = "dirt"
    for x, z in ((0, 1), (1, 1), (1, 2), (2, 2), (2, 3), (3, 3), (3, 4)):
        cubes[(x, 0, z)] = "gravel"
    for x, z in ((8, 7), (8, 8), (7, 8)):
        cubes[(x, 0, z)] = "sand"
    cubes[(8, 0, 6)] = "clay"
    cubes[(7, 0, 7)] = "clay"

    def tree(tx, tz, log, leaves, layers):
        top = max(y for y, _ in layers)
        trunk_top = top - 2
        for y in range(1, trunk_top + 1):
            cubes[(tx, y, tz)] = log
        for y, r in layers:
            for x in range(tx - r, tx + r + 1):
                for z in range(tz - r, tz + r + 1):
                    corner = abs(x - tx) == r and abs(z - tz) == r and r > 0
                    if (x, z) != (tx, tz) or y > trunk_top:
                        if not (corner and y in (layers[0][0], top - 1)):
                            cubes[(x, y, z)] = leaves

    tree(2, 6, "oak_log", "oak_leaves", [(3, 1), (4, 2), (5, 2), (6, 1), (7, 0)])
    tree(6, 2, "pine_log", "pine_needles", [(3, 2), (4, 1), (5, 1), (6, 1), (7, 0), (8, 0)])
    for x, z, y, name in ((5, 6, 1, "cobblestone"), (5, 7, 1, "mossy_cobblestone"), (5, 7, 2, "cobblestone"),
                          (6, 7, 1, "cobblestone"), (5, 5, 1, "mossy_cobblestone"), (6, 8, 1, "oak_planks"),
                          (5, 8, 1, "oak_planks")):
        cubes[(x, y, z)] = name
    sprites = [((4, 1, 3), "flower_red"), ((3, 1, 5), "tall_grass"), ((4, 1, 6), "tall_grass"),
               ((1, 1, 4), "flower_gold"), ((7, 1, 5), "flower_gold"), ((0, 1, 8), "tall_grass"),
               ((4, 1, 8), "flower_red"), ((8, 1, 4), "tall_grass")]

    w, h = 20 * s, 18 * s
    img = Image.new("RGBA", (w, h), (118, 150, 186, 255))
    ox, oy = w // 2 - s, 7 * s + s // 2
    cache = {}
    items = [(x + z, y, ("cube", name), (x, y, z)) for (x, y, z), name in cubes.items()]
    items += [(x + z + 0.5, y, ("sprite", name), (x, y, z)) for (x, y, z), name in sprites]
    for _, _, (kind, name), (x, y, z) in sorted(items, key=lambda t: (t[0], t[1])):
        X = ox + (x - z) * s
        Y = oy + (x + z) * s // 2 - y * s
        if kind == "cube":
            if name not in cache:
                stems = [layer_names[i] for i in blocks[name]["faces"]]
                cache[name] = iso_block((load(stems[2]), load(stems[1]), load(stems[0])), s)
            img.alpha_composite(cache[name], (X, Y))
        else:
            spr = load(name).resize((s, s), Image.NEAREST)
            img.alpha_composite(spr, (X + s // 2, Y + s // 2))
    img.convert("RGB").save(out)


if __name__ == "__main__":
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(SRC, "textures.json"), encoding="utf-8") as fh:
        spec = json.load(fh)
    layer_names = spec["layers"]
    blocks = {n: {"faces": [layer_names.index(t) for t in faces]} for n, faces in spec["blocks"].items()}
    sheet(layer_names, os.path.join(out_dir, "block_textures_sheet.png"))
    descent(blocks, os.path.join(out_dir, "block_textures_descent.png"))
    scene(blocks, os.path.join(out_dir, "block_textures_overworld.png"))
    print("wrote previews to", out_dir)
