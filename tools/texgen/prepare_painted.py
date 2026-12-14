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
# fourth set (2026-12-14): biome blocks and woods, town blocks, ores (source file = <stem>.png)
FOURTH_SET = [
    "snow", "podzol_top", "mud", "red_sand", "red_sandstone",
    "terracotta", "orange_terracotta", "white_terracotta", "brown_terracotta",
    "birch_log", "birch_log_top", "birch_planks", "birch_leaves",
    "jungle_log", "jungle_log_top", "jungle_planks", "jungle_leaves",
    "acacia_log", "acacia_log_top", "acacia_planks", "acacia_leaves",
    "dark_oak_log", "dark_oak_log_top", "dark_oak_planks", "dark_oak_leaves",
    "cherry_log", "cherry_log_top", "cherry_planks", "cherry_leaves",
    "cactus_side", "cactus_top",
    "mossy_stone_bricks", "cracked_stone_bricks", "sandstone", "flagstones", "cobbled_road",
    "dirt_path_top", "farmland_top", "thatch", "blackwood_log", "blackwood_log_top", "blackwood_planks",
    "stained_planks", "hay_bale", "hay_bale_top", "barrel", "barrel_top", "crate",
    "cloth_red", "cloth_blue", "cloth_white", "timber_frame", "timber_frame_cross", "glass",
    "coal_ore", "iron_ore", "gold_ore", "garnet_ore", "hellfire_ore", "deepstone_top", "bone",
]
SOURCES.update({stem: stem + ".png" for stem in FOURTH_SET})
CUTOUT: set = set()  # leaves and needles are opaque: no see-through holes in trees
# derived layers, built from other painted layers (no source of their own)
DERIVED = {"grass_side": ("grass_top", "dirt"), "snowy_grass_side": ("snow", "dirt"), "podzol_side": ("podzol_top", "dirt")}
GRASS_DEPTH = 0.26  # share of the side face covered by the grass lip, on average
LOG_ENDS = {"pine_log_top": "pine_log", "oak_log_top": "oak_log"}  # end grain -> its bark layer
LOG_ENDS.update({f"{w}_log_top": f"{w}_log" for w in ("birch", "jungle", "acacia", "dark_oak", "cherry", "blackwood")})
# square faces that are not tiles (one object filling the face): rim cut off, then resized
SQUARE = {"cactus_top", "hay_bale_top", "barrel_top"}
ORE_ROCK = {"coal_ore": "stone", "iron_ore": "stone", "gold_ore": "stone", "garnet_ore": "deepstone",
            "hellfire_ore": "hellrock"}  # ore -> the painted rock it sits in (already prepared)
ROUND = {f"{w}_log_top" for w in ("birch", "jungle", "acacia", "dark_oak", "cherry", "blackwood")}
GLASS = {"glass"}  # painted window: the pale pane becomes see-through except its highlights
# (dx, dy) source pixels to shift a tile by before resizing, so its wrap edge
# falls mid-tile instead of on a dark grout line (still tiles: it's a roll)
ROLL = {"slate_tiles": (0, 368), "oak_planks": (0, 855)}
NEEDLE_HOLES = 0.16  # share of the tile that becomes see-through between clusters
LOG_RIM_CUT = 0.055  # share of each side cut off the log end (its ragged painted rim)
LOG_BARK_PX = 4      # bark border width at 128 px
GLASS_STREAK = 228   # pane texels brighter than this stay as highlight streaks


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


def round_to_square(src):
    """Midjourney paints the new log ends (and barrel lids) as a disc on a pale
    background: keep the square inscribed in the disc so the face is all wood."""
    w, h = src.size
    px = src.load()
    bg = px[2, 2]
    far = lambda c: sum(abs(c[i] - bg[i]) for i in range(3)) > 60  # noqa: E731
    xs = [x for x in range(0, w, 4) if far(px[x, h // 2])]
    ys = [y for y in range(0, h, 4) if far(px[w // 2, y])]
    if not xs or not ys:
        return src
    cx, cy = (xs[0] + xs[-1]) // 2, (ys[0] + ys[-1]) // 2
    half = int(min(xs[-1] - xs[0], ys[-1] - ys[0]) * 0.68 / 2)
    return src.crop((cx - half, cy - half, cx + half, cy + half))


def match_ore_rock(ore, rock):
    """Midjourney paints each ore's rock in its own grey; shift the rock part
    (texels near the image's median colour) to the painted host rock's mean
    and spread so an ore block sits in a stone wall without a visible seam.
    The ore pieces keep their colour."""
    o, r = ore.convert("RGB"), rock.convert("RGB")
    opx, rpx = list(o.get_flattened_data()) if hasattr(o, "get_flattened_data") else list(o.getdata()), list(r.get_flattened_data()) if hasattr(r, "get_flattened_data") else list(r.getdata())
    med = [sorted(p[i] for p in opx)[len(opx) // 2] for i in range(3)]
    dist = [sum(abs(p[i] - med[i]) for i in range(3)) for p in opx]
    cut = sorted(dist)[int(len(dist) * 0.7)]  # the 70% nearest the median are rock
    rock_px = [p for p, d in zip(opx, dist) if d <= cut]
    stats = lambda px, i: (sum(p[i] for p in px) / len(px),  # noqa: E731
                           max(1.0, (sum(p[i] ** 2 for p in px) / len(px) - (sum(p[i] for p in px) / len(px)) ** 2) ** 0.5))
    st = [(stats(rock_px, i), stats(rpx, i)) for i in range(3)]
    out = []
    for p, d in zip(opx, dist):
        w = 1.0 if d <= cut else max(0.0, 1.0 - (d - cut) / max(1, cut))  # fade the shift out over the ore edge
        q = []
        for i in range(3):
            (om, osd), (rm, rsd) = st[i]
            v = (p[i] - om) * (rsd / osd) + rm
            q.append(int(round(max(0, min(255, p[i] * (1 - w) + v * w)))))
        out.append(tuple(q))
    res = Image.new("RGB", o.size)
    res.putdata(out)
    return res


def roll_to_calm_seam(img):
    """Rolls a tiling layer so its wrap edges fall where neighbouring rows and
    columns are most alike (mid-board, not on a grout or plank line). Still
    tiles: a roll only moves where the edge is."""
    w, h = img.size
    px = img.convert("RGB").load()
    step = lambda a, b: sum(abs(a[i] - b[i]) for i in range(3))  # noqa: E731
    dy = min(range(h), key=lambda y: sum(step(px[x, (y - 1) % h], px[x, y]) for x in range(w)))
    dx = min(range(w), key=lambda x: sum(step(px[(x - 1) % w, y], px[x, y]) for y in range(h)))
    return ImageChops.offset(img, -dx, -dy)


def square_face(src, size):
    w, h = src.size
    c = int(round(w * LOG_RIM_CUT))
    return src.crop((c, c, w - c, h - c)).resize((size, size), Image.LANCZOS)


def glass(src, size):
    """A painted window: frame and highlight streaks stay, the pale pane
    between them becomes see-through (alpha 0/255, a cutout)."""
    img = square_face(src, size).convert("RGB")
    px = img.load()
    out = Image.new("RGBA", (size, size))
    o = out.load()
    border = max(2, size * 7 // 128)  # the frame is always kept
    for y in range(size):
        for x in range(size):
            r, g, b = px[x, y]
            frame = min(x, y, size - 1 - x, size - 1 - y) < border
            bright = (r + g + b) / 3
            streak = bright > GLASS_STREAK
            o[x, y] = (r, g, b, 255 if frame or streak else 0)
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
        if stem in ROUND:
            src = round_to_square(src)
        if stem in LOG_ENDS:
            img = log_end(src, load(SOURCES[LOG_ENDS[stem]]), args.size)
        elif stem in SQUARE:
            img = square_face(src, args.size)
        elif stem in GLASS:
            img = glass(src, args.size)
        elif stem in CUTOUT:
            img = cutout(src, args.size)
        else:
            img = wrap_resize(src, args.size)
            if stem in FOURTH_SET:
                img = roll_to_calm_seam(img)
        if stem in ORE_ROCK:
            img = match_ore_rock(img, Image.open(os.path.join(OUT, ORE_ROCK[stem] + ".png")))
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
        "cutout": sorted(set(CUTOUT) | GLASS | kept_cutout),
    }
    with open(os.path.join(OUT, "painted.json"), "w", encoding="utf-8") as f:
        f.write(json.dumps(meta, indent=2) + "\n")


if __name__ == "__main__":
    main()
