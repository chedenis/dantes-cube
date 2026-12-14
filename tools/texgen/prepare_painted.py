#!/usr/bin/env python3
"""Prepare Ches's painted (Midjourney) block textures for the game.

Input: the original 1024x1024 images (kept outside the repo, in the project
files as painted-src/). Output: game/assets/textures/painted/<stem>.png at
--size (default 128) plus painted.json, which make_texture_source.py reads.

  * Tileable textures are resized with wrap-around (tile 3x3, resize, crop
    the middle), so the edges still meet after filtering.
  * Log ends are square-cropped: the ragged rim is cut off and replaced by
    a clean bark border taken from the bark texture.
  * grass_side is derived from the prepared grass_top and dirt layers.
  * Some tiles are rolled first (ROLL) so the wrap edge is not on a grout line.
  * Leaves and needles are fully opaque (Ches, 2026-12-14: no see-through holes in trees),
    so the painted dark gaps between clusters stay as canopy depth. CUTOUT is empty;
    cutout() is kept for a future see-through layer.

Needs Pillow. Run once when the source art changes:
    python3 tools/texgen/prepare_painted.py --src <folder with the originals>
Add --only STEM... to redo some layers when you have only their originals.
"""

import argparse
import json
import math
import os

from PIL import Image, ImageChops, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures", "painted"))

SOURCES = {  # stem -> source file name in --src
    "pine_log": "bark.png",
    "pine_log_top": "log_end.png",
    "pine_planks": "planks.png",
    "gravel": "gravel.png",
    "pine_needles": "needles.png",
    "clay": "clay.png",
    "slate_tiles": "slate_tiles.png",
    "clay_tiles": "clay_tiles.png",
    "wood_shingles": "wood_shingles.png",
    "plaster": "plaster.png",
    # third set: common surface blocks and the descent (source file = <stem>.png)
    "stone": "stone.png",
    "cobblestone": "cobblestone.png",
    "mossy_cobblestone": "mossy_cobblestone.png",
    "dirt": "dirt.png",
    "sand": "sand.png",
    "grass_top": "grass_top.png",
    "oak_log": "oak_log.png",
    "oak_log_top": "oak_log_top.png",
    "oak_planks": "oak_planks.png",
    "oak_leaves": "oak_leaves.png",
    "stone_bricks": "stone_bricks.png",
    "deepstone": "deepstone.png",
    "obsidian": "obsidian.png",
    "ash": "ash.png",
    "hellrock": "hellrock.png",
    "brimstone": "brimstone.png",
}
CUTOUT: set = set()  # leaves and needles are opaque: no see-through holes in trees
# derived layers, built from other painted layers (no source of their own)
DERIVED = {"grass_side": ("grass_top", "dirt")}
GRASS_DEPTH = 0.26  # share of the side face covered by the grass lip, on average
LOG_ENDS = {"pine_log_top": "pine_log", "oak_log_top": "oak_log"}  # end grain -> its bark layer
# (dx, dy) source pixels to shift a tile by before resizing, so its wrap edge
# falls mid-tile instead of on a dark grout line (still tiles: it's a roll)
ROLL = {"slate_tiles": (0, 368), "oak_planks": (0, 855)}
NEEDLE_HOLES = 0.16  # share of the tile that becomes see-through between clusters
LOG_RIM_CUT = 0.055  # share of each side cut off the log end (its ragged painted rim)
LOG_BARK_PX = 4      # bark border width at 128 px


def wrap_resize(im, size):
    w, h = im.size
    big = Image.new(im.mode, (w * 3, h * 3))
    for y in range(3):
        for x in range(3):
            big.paste(im, (x * w, y * h))
    big = big.resize((size * 3, size * 3), Image.LANCZOS)
    return big.crop((size, size, size * 2, size * 2))


def log_end(src, bark, size):
    w, h = src.size
    c = int(round(w * LOG_RIM_CUT))
    wood = src.crop((c, c, w - c, h - c)).resize((size, size), Image.LANCZOS)
    rim = max(1, LOG_BARK_PX * size // 128)
    bark = wrap_resize(bark, size)
    out = wood.copy()
    mask = Image.new("L", (size, size), 255)
    mask.paste(0, (rim, rim, size - rim, size - rim))
    out.paste(bark, (0, 0), mask)
    # a thin dark line where bark meets wood, lit from the top-left
    px = out.load()
    for i in range(rim, size - rim):
        for (x, y, k) in ((i, rim, 0.8), (rim, i, 0.8), (i, size - rim - 1, 0.65), (size - rim - 1, i, 0.65)):
            r, g, b = px[x, y][:3]
            px[x, y] = (int(r * k), int(g * k), int(b * k))
    return out


def grass_side(grass, dirt, size):
    """Dirt with a grass lip along the top: a wavy fringe that wraps left to
    right, a darker dirt line under it and a lighter rim on top (top-left light)."""
    out = dirt.copy()
    g, px = grass.load(), out.load()
    k = size / 128
    depth = [GRASS_DEPTH * size + k * (4 * math.sin(2 * math.pi * 3 * x / size)
                                         + 2.5 * math.sin(2 * math.pi * 7 * x / size + 1.3)
                                         + 1.5 * math.sin(2 * math.pi * 13 * x / size + 0.4)) for x in range(size)]
    for x in range(size):
        d = int(round(depth[x]))
        for y in range(size):
            r, gg, b = px[x, y][:3]
            if y < d:
                r, gg, b = g[x, y][:3]
                if y < max(1, int(2 * k)):  # sunlit rim
                    r, gg, b = (min(255, int(c * 1.12)) for c in (r, gg, b))
                elif y >= d - max(1, int(2 * k)):  # the fringe darkens where it overhangs
                    r, gg, b = (int(c * 0.82) for c in (r, gg, b))
            elif y < d + max(1, int(3 * k)):  # shade cast on the dirt
                f = 0.6 + 0.4 * (y - d) / max(1, int(3 * k))
                r, gg, b = (int(c * f) for c in (r, gg, b))
            px[x, y] = (r, gg, b)
    return out


def cutout(src, size):
    rgb = wrap_resize(src.convert("RGB"), size)
    lum = rgb.convert("L")
    hist = lum.histogram()
    target, acc, cut = NEEDLE_HOLES * size * size, 0, 0
    for v, n in enumerate(hist):
        acc += n
        if acc >= target:
            cut = v
            break
    alpha = lum.point(lambda v: 255 if v > cut else 0)
    # close tiny holes, then drop lone specks (wrap-aware via offset copies)
    pad = Image.new("L", (size * 3, size * 3))
    for y in range(3):
        for x in range(3):
            pad.paste(alpha, (x * size, y * size))
    pad = pad.filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MinFilter(3))  # close
    pad = pad.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.MaxFilter(3))  # open
    alpha = pad.crop((size, size, size * 2, size * 2))
    out = rgb.convert("RGBA")
    out.putalpha(alpha)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--src", required=True)
    ap.add_argument("--size", type=int, default=128)
    ap.add_argument("--only", nargs="+", metavar="STEM", help="redo just these layers (the rest are kept as they are)")
    args = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    load = lambda name: Image.open(os.path.join(args.src, name)).convert("RGB")  # noqa: E731
    for stem, name in SOURCES.items():
        if args.only and stem not in args.only:
            continue
        src = load(name)
        if stem in ROLL:
            src = ImageChops.offset(src, *ROLL[stem])
        if stem in LOG_ENDS:
            img = log_end(src, load(SOURCES[LOG_ENDS[stem]]), args.size)
        elif stem in CUTOUT:
            img = cutout(src, args.size)
        else:
            img = wrap_resize(src, args.size)
        img.save(os.path.join(OUT, stem + ".png"), optimize=True)
        print(f"wrote {stem}.png")
    for stem, (top, side) in DERIVED.items():
        if args.only and stem not in args.only:
            continue
        g = Image.open(os.path.join(OUT, top + ".png")).convert("RGB")
        d = Image.open(os.path.join(OUT, side + ".png")).convert("RGB")
        grass_side(g, d, args.size).save(os.path.join(OUT, stem + ".png"), optimize=True)
        print(f"wrote {stem}.png")
    # Keep layers another script added (prepare_icons.py: item icons).
    kept_layers, kept_cutout = set(), set()
    if os.path.exists(os.path.join(OUT, "painted.json")):
        with open(os.path.join(OUT, "painted.json"), encoding="utf-8") as f:
            old = json.load(f)
        kept_layers = set(old.get("layers", [])) - set(SOURCES) - set(DERIVED)
        kept_cutout = set(old.get("cutout", [])) & kept_layers
    meta = {
        "comment": "Painted block textures by Ches (made with Midjourney), prepared by tools/texgen/prepare_painted.py. "
                   "tools/texgen/make_texture_source.py lays them over the pixel-art set to build a texture folder "
                   "for -DDC_BLOCK_TEXTURE_SRC. Painted layers are full colour: never tinted.",
        "size": args.size,
        "layers": sorted(set(SOURCES) | set(DERIVED) | kept_layers),
        "cutout": sorted(set(CUTOUT) | kept_cutout),
    }
    with open(os.path.join(OUT, "painted.json"), "w", encoding="utf-8") as f:
        f.write(json.dumps(meta, indent=2) + "\n")


if __name__ == "__main__":
    main()
