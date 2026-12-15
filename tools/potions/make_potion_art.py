#!/usr/bin/env python3
"""Paints the potion, brewing and shield art (workstream L).

Item icons (potions in every strength and as splash potions, bottles,
brimstone dust, brewing ingredients, the shield) and the brewing stand's
cross texture, in the soft, top-left-lit style of the other item icons.
Each is drawn at 512 px, then reduced with premultiplied alpha to 128 px
(game/assets/textures/painted/) and 32 px (game/assets/textures/blocks/)
with a clean 0/255 alpha edge whose see-through texels carry the nearest
colour (no fringe in mipmaps).

    python3 tools/potions/make_potion_art.py            # writes every PNG
    python3 tools/potions/make_potion_art.py --sheet /tmp/sheet.png

Potion colours come from items::effectColor (engine/items/src/effects.cpp).
"""

import argparse
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import gen_potion_content as table  # noqa: E402

S = 512  # working size

EFFECT_COLOR = {
    "speed": 0x7CAFC6, "slowness": 0x5A6C81, "jump_boost": 0x22FF4C, "instant_health": 0xF82423,
    "instant_damage": 0x430A09, "regeneration": 0xCD5CAB, "poison": 0x4E9331, "strength": 0x932423,
    "weakness": 0x484D48, "night_vision": 0x1F1FA1, "invisibility": 0x7F8392, "water_breathing": 0x2E5299,
    "fire_resistance": 0xE49A3A, "slow_falling": 0xF3CFB9, "resistance": 0x99453A,
}
WATER = 0x3F76E4
MURKY = 0x6B6A3A
LONG_BAND = (70, 110, 220)
STRONG_BAND = (214, 120, 60)


def rgb(c):
    return ((c >> 16) & 255, (c >> 8) & 255, c & 255)


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def shade(c, k):
    """k > 0 lightens toward a warm white, k < 0 darkens toward a cool dark (hue-shifted)."""
    if k >= 0:
        return mix(c, (255, 250, 235), k)
    return mix(c, (20, 18, 40), -k)


def radial(draw_target, box, inner, outer, light=(0.32, 0.28)):
    """Filled ellipse shaded from `inner` (at the light point) to `outer` (rim)."""
    x0, y0, x1, y1 = box
    w, h = x1 - x0, y1 - y0
    lx, ly = x0 + w * light[0], y0 + h * light[1]
    maxd = math.hypot(w, h) * 0.75
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    px = img.load()
    for y in range(int(y0), int(y1) + 1):
        for x in range(int(x0), int(x1) + 1):
            nx = (x + 0.5 - (x0 + w / 2)) / (w / 2)
            ny = (y + 0.5 - (y0 + h / 2)) / (h / 2)
            if nx * nx + ny * ny > 1.0:
                continue
            t = min(1.0, math.hypot(x - lx, y - ly) / maxd)
            c = mix(inner, outer, t * t * 0.9 + t * 0.1)
            px[x, y] = c + (255,)
    draw_target.alpha_composite(img)


def flask(img, liquid, splash=False, band=None, cork=(150, 104, 64), empty=False):
    d = ImageDraw.Draw(img)
    glass = (206, 226, 238)
    glass_dark = (120, 150, 176)
    cx = S // 2
    if not splash:
        body = (cx - 150, 190, cx + 150, 490)
        neck = (cx - 52, 92, cx + 52, 230)
    else:
        body = (cx - 160, 210, cx + 160, 470)  # squat, wide shoulders
        neck = (cx - 44, 110, cx + 44, 240)
    # Glass body and neck (rim first, then glass).
    d.rounded_rectangle((neck[0] - 12, neck[1] - 4, neck[2] + 12, neck[3]), 24, fill=glass_dark + (255,))
    if splash:
        d.polygon([(cx, body[1] - 40), (body[2] + 12, body[1] + 120), (cx, body[3] + 14),
                   (body[0] - 12, body[1] + 120)], fill=glass_dark + (255,))
        d.ellipse((body[0] - 12, body[1] + 20, body[2] + 12, body[3] + 14), fill=glass_dark + (255,))
    else:
        d.ellipse((body[0] - 12, body[1] - 12, body[2] + 12, body[3] + 12), fill=glass_dark + (255,))
    d.rounded_rectangle(neck, 18, fill=glass + (255,))
    if splash:
        d.polygon([(cx, body[1] - 26), (body[2], body[1] + 120), (cx, body[3]), (body[0], body[1] + 120)],
                  fill=glass + (255,))
        d.ellipse((body[0], body[1] + 32, body[2], body[3]), fill=glass + (255,))
    else:
        d.ellipse(body, fill=glass + (255,))
    # Liquid: the lower part of the body, shaded, with a lighter surface line.
    if not empty:
        mask = Image.new("L", (S, S), 0)
        md = ImageDraw.Draw(mask)
        inset = 22
        if splash:
            md.ellipse((body[0] + inset, body[1] + 32 + inset, body[2] - inset, body[3] - inset), fill=255)
            md.polygon([(cx, body[1] - 26 + inset * 2), (body[2] - inset, body[1] + 120),
                        (cx, body[3] - inset), (body[0] + inset, body[1] + 120)], fill=255)
        else:
            md.ellipse((body[0] + inset, body[1] + inset, body[2] - inset, body[3] - inset), fill=255)
        level = body[1] + (body[3] - body[1]) * 0.34
        md.rectangle((0, 0, S, int(level)), fill=0)
        liq = Image.new("RGBA", (S, S), (0, 0, 0, 0))
        radial(liq, (body[0], level - 40, body[2], body[3]), shade(liquid, 0.25), shade(liquid, -0.45))
        ld = ImageDraw.Draw(liq)
        ld.rectangle((0, int(level), S, int(level) + 12), fill=shade(liquid, 0.45) + (255,))
        img.paste(liq, (0, 0), Image.composite(liq.split()[3], Image.new("L", (S, S), 0), mask))
    # Highlights (top-left light) on the glass.
    d.ellipse((body[0] + 52, body[1] + 46, body[0] + 112, body[1] + 140), fill=(255, 255, 255, 255))
    d.rounded_rectangle((neck[0] + 14, neck[1] + 20, neck[0] + 34, neck[3] - 20), 10, fill=(250, 252, 255, 255))
    # Cork.
    d.rounded_rectangle((cx - 46, neck[1] - 70, cx + 46, neck[1] + 20), 16, fill=shade(cork, -0.35) + (255,))
    d.rounded_rectangle((cx - 38, neck[1] - 62, cx + 38, neck[1] + 10), 12, fill=cork + (255,))
    d.rectangle((cx - 30, neck[1] - 54, cx - 12, neck[1]), fill=shade(cork, 0.35) + (255,))
    if band:
        d.rectangle((neck[0] - 12, neck[3] - 62, neck[2] + 12, neck[3] - 26), fill=band + (255,))
        d.rectangle((neck[0] - 12, neck[3] - 62, neck[2] + 12, neck[3] - 52), fill=shade(band, 0.4) + (255,))


def dust(img, color):
    d = ImageDraw.Draw(img)
    base = rgb(color)
    d.ellipse((60, 300, 452, 470), fill=shade(base, -0.45) + (255,))
    radial(img, (70, 200, 442, 460), shade(base, 0.35), shade(base, -0.3), (0.35, 0.2))
    for i, (x, y, r) in enumerate([(150, 260, 26), (300, 230, 20), (360, 330, 22), (220, 360, 18), (120, 380, 14)]):
        d.ellipse((x - r, y - r, x + r, y + r), fill=shade(base, 0.55 if i % 2 == 0 else -0.2) + (255,))


def berries(img, color):
    d = ImageDraw.Draw(img)
    base = rgb(color)
    d.line((256, 60, 230, 160), fill=(96, 120, 60, 255), width=22)
    d.ellipse((150, 40, 260, 110), fill=(110, 150, 70, 255))
    for (x, y, r) in [(170, 260, 95), (330, 250, 90), (250, 380, 100)]:
        d.ellipse((x - r - 8, y - r - 8, x + r + 8, y + r + 8), fill=shade(base, -0.5) + (255,))
    for (x, y, r) in [(170, 260, 95), (330, 250, 90), (250, 380, 100)]:
        radial(img, (x - r, y - r, x + r, y + r), shade(base, 0.6), shade(base, -0.25))
        d.ellipse((x - r * 0.55, y - r * 0.6, x - r * 0.2, y - r * 0.25), fill=(255, 255, 240, 255))


def tear(img, color):
    d = ImageDraw.Draw(img)
    base = rgb(color)
    d.polygon([(256, 40), (390, 300), (122, 300)], fill=shade(base, -0.5) + (255,))
    d.ellipse((112, 200, 400, 480), fill=shade(base, -0.5) + (255,))
    d.polygon([(256, 60), (378, 300), (134, 300)], fill=base + (255,))
    radial(img, (124, 212, 388, 468), shade(base, 0.55), shade(base, -0.3))
    d.ellipse((180, 260, 230, 340), fill=(255, 250, 230, 255))


def eye(img):
    d = ImageDraw.Draw(img)
    d.ellipse((70, 70, 442, 442), fill=(46, 30, 66, 255))
    radial(img, (84, 84, 428, 428), (186, 160, 196), (70, 48, 92))
    d.ellipse((176, 176, 336, 336), fill=(140, 214, 120, 255))
    d.ellipse((214, 214, 298, 298), fill=(20, 14, 30, 255))
    d.ellipse((150, 140, 210, 196), fill=(255, 255, 255, 255))
    for a in (0.3, 1.2, 2.4, 4.0, 5.1):
        x0, y0 = 256 + math.cos(a) * 120, 256 + math.sin(a) * 120
        x1, y1 = 256 + math.cos(a + 0.15) * 175, 256 + math.sin(a + 0.15) * 175
        d.line((x0, y0, x1, y1), fill=(160, 60, 80, 255), width=6)


def shield(img):
    d = ImageDraw.Draw(img)
    rim = (120, 126, 140)
    wood = (176, 122, 70)
    outline = [(70, 60), (442, 60), (442, 250), (256, 470), (70, 250)]
    d.polygon(outline, fill=shade(rim, -0.45) + (255,))
    inner = [(92, 82), (420, 82), (420, 244), (256, 440), (92, 244)]
    d.polygon(inner, fill=rim + (255,))
    face = [(116, 106), (396, 106), (396, 238), (256, 404), (116, 238)]
    d.polygon(face, fill=wood + (255,))
    for i, x in enumerate(range(116, 396, 56)):
        d.line((x, 106, x, 420), fill=shade(wood, -0.25 if i % 2 else -0.15) + (255,), width=6)
    d.polygon([(116, 106), (396, 106), (396, 126), (116, 126)], fill=shade(wood, 0.3) + (255,))
    radial(img, (196, 170, 316, 290), (236, 238, 244), (110, 114, 128))
    d.line((92, 82, 420, 82), fill=shade(rim, 0.5) + (255,), width=10)
    d.line((92, 82, 92, 244), fill=shade(rim, 0.4) + (255,), width=10)


def brewing_stand(img):
    d = ImageDraw.Draw(img)
    stone = (92, 84, 96)
    d.rounded_rectangle((96, 430, 416, 500), 20, fill=shade(stone, -0.35) + (255,))
    d.rounded_rectangle((110, 420, 402, 470), 16, fill=stone + (255,))
    d.rectangle((110, 420, 402, 432), fill=shade(stone, 0.35) + (255,))
    d.rectangle((240, 80, 272, 430), fill=(70, 62, 60, 255))
    d.rectangle((244, 80, 254, 430), fill=(150, 140, 130, 255))
    d.ellipse((222, 50, 290, 118), fill=(232, 190, 60, 255))  # brimstone burner glow
    d.ellipse((238, 64, 262, 88), fill=(255, 240, 170, 255))
    for (x, col) in [(120, 0xCD5CAB), (256, 0x7CAFC6), (392, 0x1F1FA1)]:
        d.line((256, 170, x, 210), fill=(70, 62, 60, 255), width=10)
        y = 230
        d.rounded_rectangle((x - 18, y - 30, x + 18, y + 10), 6, fill=(160, 186, 204, 255))
        d.ellipse((x - 48, y, x + 48, y + 96), fill=(120, 150, 176, 255))
        d.ellipse((x - 38, y + 10, x + 38, y + 86), fill=(206, 226, 238, 255))
        d.ellipse((x - 34, y + 36, x + 34, y + 84), fill=rgb(col) + (255,))
        d.ellipse((x - 24, y + 18, x - 8, y + 36), fill=(255, 255, 255, 255))


def reduce(img, size):
    """Premultiplied resize, then a hard 0/255 edge with colour carried into the holes."""
    r, g, b, a = img.split()
    pre = Image.merge("RGBA", (
        Image.eval(Image.merge("RGB", (r, g, b)).split()[0], lambda v: v),
        g, b, a))
    # premultiply
    rgbimg = Image.merge("RGB", (r, g, b))
    alpha = a
    prem = Image.composite(rgbimg, Image.new("RGB", img.size, (0, 0, 0)), alpha)
    small_rgb = prem.resize((size, size), Image.LANCZOS)
    small_a = alpha.resize((size, size), Image.LANCZOS)
    out = Image.new("RGBA", (size, size))
    po, ps, pa = out.load(), small_rgb.load(), small_a.load()
    for y in range(size):
        for x in range(size):
            av = pa[x, y]
            if av > 0:
                c = tuple(min(255, int(ps[x, y][i] * 255 / av)) for i in range(3))
            else:
                c = (0, 0, 0)
            po[x, y] = c + (255 if av >= 128 else 0,)
    # Holes take the colour of the nearest solid texel (a few dilation passes).
    for _ in range(4):
        src = out.copy()
        sp = src.load()
        for y in range(size):
            for x in range(size):
                if sp[x, y][3] == 255 or po[x, y][:3] != (0, 0, 0):
                    continue
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < size and 0 <= ny < size and sp[nx, ny][3] == 255:
                        po[x, y] = sp[nx, ny][:3] + (0,)
                        break
    del pre
    return out


def art():
    """name -> 512 px RGBA image."""
    out = {}

    def new():
        return Image.new("RGBA", (S, S), (0, 0, 0, 0))

    im = new(); flask(im, rgb(WATER), empty=True); out["glass_bottle"] = im
    im = new(); flask(im, rgb(WATER)); out["water_bottle"] = im
    im = new(); flask(im, rgb(MURKY)); out["murky_potion"] = im
    im = new(); dust(im, 0xE8C53A); out["brimstone_dust"] = im
    im = new(); berries(im, 0xF2C030); out["golden_glowberry"] = im
    im = new(); tear(im, 0xF07A30); out["imp_tear"] = im
    im = new(); eye(im); out["gloom_eye"] = im
    im = new(); shield(im); out["shield"] = im
    for p in table.POTIONS:
        name, effect = p[0], p[1]
        color = rgb(EFFECT_COLOR[effect])
        for splash in (False, True):
            for prefix, _, _, _ in table.variants(p):
                band = LONG_BAND if prefix == "long_" else STRONG_BAND if prefix == "strong_" else None
                im = new()
                flask(im, color, splash=splash, band=band)
                out[table.item_name(prefix, name, splash)] = im
    return out


def item_order():
    """Item names in the order the content file defines them (icon layer order)."""
    names = ["glass_bottle", "water_bottle", "murky_potion", "brimstone_dust", "golden_glowberry", "imp_tear",
             "gloom_eye", "shield"]
    for p in table.POTIONS:
        for splash in (False, True):
            for prefix, _, _, _ in table.variants(p):
                names.append(table.item_name(prefix, p[0], splash))
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheet", help="write a contact sheet of every icon here and exit")
    args = ap.parse_args()
    pics = art()
    stand = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    brewing_stand(stand)
    if args.sheet:
        names = item_order() + ["brewing_stand"]
        cols = 12
        rows = (len(names) + cols - 1) // cols
        sheet = Image.new("RGBA", (cols * 72, rows * 72), (236, 230, 214, 255))
        for i, n in enumerate(names):
            src = stand if n == "brewing_stand" else pics[n]
            icon = reduce(src, 32).resize((64, 64), Image.NEAREST)
            sheet.alpha_composite(icon, ((i % cols) * 72 + 4, (i // cols) * 72 + 4))
        sheet.save(args.sheet)
        return
    blocks = os.path.join(ROOT, "game", "assets", "textures", "blocks")
    painted = os.path.join(ROOT, "game", "assets", "textures", "painted")
    for n, im in list(pics.items()) + [("brewing_stand", stand)]:
        reduce(im, 32).save(os.path.join(blocks, n + ".png"))
        reduce(im, 128).save(os.path.join(painted, n + ".png"))
    print(f"make_potion_art: {len(pics) + 1} pictures")


if __name__ == "__main__":
    main()
