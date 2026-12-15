#!/usr/bin/env python3
"""Prepare Ches's painted (Midjourney) item icons for the game.

Input: 1024x1024 paintings of one object on a plain white background (kept
outside the repo, in the project files as painted-src/icons/<item>.png).
Output, per item:
  * game/assets/textures/painted/<item>.png at --size (default 128), and the
    item added to painted.json's "layers" and "cutout";
  * game/assets/textures/blocks/<item>.png at the repo set's size (32), so the
    default texture set has the same icon (listed under "painted" in
    textures.json, which exempts it from the pixel-art palette check).

Steps: the white background is flood-filled from the border (so white inside
the object stays), the mask is closed and eroded by a hair to drop the pale
fringe, the object is cropped to its bounds and centred on a square with a
small margin, then resized with premultiplied alpha. Alpha ends up 0 or 255
(the packer's cutout rule) and see-through texels take the colour of the
nearest object texel, so filtering and mipmaps never bleed white.

Needs Pillow. Run once when the source art changes:
    python3 tools/texgen/prepare_icons.py --src <folder with the originals>
"""

import argparse
import json
import os
from collections import deque

from PIL import Image, ImageChops, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures"))
PAINTED = os.path.join(ASSETS, "painted")
BLOCKS = os.path.join(ASSETS, "blocks")

ICONS = ["stick", "coal", "iron_ingot", "gold_ingot", "garnet", "hellfire_shard", "plant_fiber"]
# tools and weapons (2026-12-15): handles and blades are thin, so all are thickened at 32px
GEAR = [
    "arrow", "bone_club", "feather", "garnet_axe", "garnet_hoe", "garnet_pickaxe",
    "garnet_shovel", "golden_axe", "golden_hoe", "golden_pickaxe", "golden_shovel", "hellfire_axe",
    "hellfire_hoe", "hellfire_pickaxe", "hellfire_shovel", "hellfire_sword", "hellfire_war_axe", "hunting_bow",
    "iron_axe", "iron_hoe", "iron_mace", "iron_pickaxe", "iron_shovel", "iron_sword",
    "iron_war_axe", "shears", "stone_axe", "stone_hoe", "stone_pickaxe", "stone_shovel",
    "stone_sword", "stone_war_axe", "wooden_axe", "wooden_club", "wooden_hoe", "wooden_pickaxe",
    "wooden_shovel", "wooden_sword",
]
ICONS += GEAR
THIN = {"stick"} | set(GEAR)  # thickened for the small repo-set icon so it stays readable at 32px
HOLES = {"hunting_bow"}  # background also shows through enclosed gaps (between bow and string)
MARGIN = 0.06  # of the side, on each edge
BG_TOLERANCE = 34  # max channel distance from the sampled background colour


def background_mask(img, holes=False):
    """255 where the pixel is background reachable from the border (with
    `holes`, every background-coloured pixel, for enclosed gaps)."""
    w, h = img.size
    px = img.load()
    corners = [px[0, 0], px[w - 1, 0], px[0, h - 1], px[w - 1, h - 1]]
    bg = tuple(sorted(c[i] for c in corners)[2] for i in range(3))  # robust-ish median
    mask = Image.new("L", (w, h), 0)
    m = mask.load()
    q = deque()
    for x in range(w):
        q.append((x, 0))
        q.append((x, h - 1))
    for y in range(h):
        q.append((0, y))
        q.append((w - 1, y))

    def is_bg(c):
        return max(abs(c[0] - bg[0]), abs(c[1] - bg[1]), abs(c[2] - bg[2])) <= BG_TOLERANCE

    if holes:
        q.extend((x, y) for y in range(h) for x in range(w) if is_bg(px[x, y]))
    while q:
        x, y = q.popleft()
        if m[x, y] or not is_bg(px[x, y]):
            continue
        m[x, y] = 255
        if x > 0:
            q.append((x - 1, y))
        if x < w - 1:
            q.append((x + 1, y))
        if y > 0:
            q.append((x, y - 1))
        if y < h - 1:
            q.append((x, y + 1))
    return mask


def cut_out(src_path, holes=False):
    img = Image.open(src_path).convert("RGB")
    bg = background_mask(img, holes)
    obj = ImageChops.invert(bg)
    # Close small holes and specks, then erode a little to lose the pale fringe.
    obj = obj.filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.MinFilter(5))
    obj = obj.filter(ImageFilter.MinFilter(5))
    rgba = img.convert("RGBA")
    rgba.putalpha(obj)
    box = obj.getbbox()
    if not box:
        raise SystemExit(f"prepare_icons: {src_path} has no object")
    rgba = rgba.crop(box)
    side = int(max(rgba.size) / (1.0 - 2.0 * MARGIN))
    canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    canvas.paste(rgba, ((side - rgba.width) // 2, (side - rgba.height) // 2))
    return canvas


def thicken(img, size):
    """Grows the object by about one texel of the target size (thin sticks at 32px)."""
    k = max(3, int(round(img.width / size * 1.2)) | 1)
    small = img.resize((img.width // 4, img.height // 4), Image.NEAREST)  # no blending with the black see-through texels
    small = bleed_soft(small)
    grown_a = img.getchannel("A").filter(ImageFilter.MaxFilter(k))
    out = small.convert("RGB").resize(img.size, Image.BILINEAR).convert("RGBA")
    out.paste(img, (0, 0), img)
    out.putalpha(grown_a)
    return out


def bleed_soft(img):
    """bleed() for images whose alpha is not yet 0/255."""
    a = img.getchannel("A").point(lambda v: 255 if v >= 128 else 0)
    img = img.copy()
    img.putalpha(a)
    return bleed(img)


def resize_premultiplied(img, size):
    r, g, b, a = img.split()
    pm = Image.merge("RGB", [ImageChops.multiply(c, a) for c in (r, g, b)])
    pm = pm.resize((size, size), Image.LANCZOS)
    a = a.resize((size, size), Image.LANCZOS)
    out = Image.new("RGBA", (size, size))
    po, pa, pp = out.load(), a.load(), pm.load()
    for y in range(size):
        for x in range(size):
            al = pa[x, y]
            if al < 110:  # a touch below half keeps thin sticks and fibres whole
                po[x, y] = (0, 0, 0, 0)
                continue
            c = pp[x, y]
            po[x, y] = tuple(min(255, round(v * 255 / al)) for v in c) + (255,)
    return bleed(out)


def bleed(img):
    """Gives see-through texels the colour of the nearest opaque texel."""
    w, h = img.size
    px = img.load()
    q = deque((x, y) for y in range(h) for x in range(w) if px[x, y][3] == 255)
    seen = {p for p in q}
    while q:
        x, y = q.popleft()
        c = px[x, y][:3]
        for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= nx < w and 0 <= ny < h and (nx, ny) not in seen:
                seen.add((nx, ny))
                px[nx, ny] = c + (0,)
                q.append((nx, ny))
    return img


def update_json(path, key_lists, stems):
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for key in key_lists:
        lst = spec.get(key, [])
        spec[key] = sorted(set(lst) | set(stems))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2)
        f.write("\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--src", required=True, help="folder with <item>.png originals")
    ap.add_argument("--size", type=int, default=128, help="painted layer size")
    ap.add_argument("--only", nargs="*", help="items to redo (default: all)")
    args = ap.parse_args()

    with open(os.path.join(BLOCKS, "textures.json"), encoding="utf-8") as f:
        repo_size = int(json.load(f)["size"])
    stems = args.only or ICONS
    for stem in stems:
        cut = cut_out(os.path.join(args.src, stem + ".png"), stem in HOLES)
        resize_premultiplied(cut, args.size).save(os.path.join(PAINTED, stem + ".png"), optimize=True)
        small = thicken(cut, repo_size) if stem in THIN else cut
        resize_premultiplied(small, repo_size).save(os.path.join(BLOCKS, stem + ".png"), optimize=True)
        print(f"prepare_icons: {stem}")
    update_json(os.path.join(PAINTED, "painted.json"), ["layers", "cutout"], stems)


if __name__ == "__main__":
    main()
