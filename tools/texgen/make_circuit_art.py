#!/usr/bin/env python3
"""Pixel art for circuits (docs/circuits.md): wires, switches, the logic
block in its three modes, lamps, pistons and hoppers.

Every texel is a colour from palette.json's ramps, so the packer's palette
check passes. Shaped circuit blocks (wire, lever, logic block, hopper) take
their texture coordinates from the position on the face (top: u = +X,
v = +Z with north at the top of the image; sides: v runs down from the top of
the voxel), so the art is drawn in voxel space: the bottom rows of a side
texture are the floor plate, the top texture of a logic block is its outline
seen from above. Logic block tops are drawn pointing north (output at the top
of the image) and turned for the other facings.

Deterministic, Pillow only:
    python3 tools/texgen/make_circuit_art.py
It appends the new stems to blocks/textures.json (layers, blocks) where missing.
"""

import json
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
BLOCKS = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures", "blocks"))
N = 32

with open(os.path.join(BLOCKS, "palette.json"), encoding="utf-8") as f:
    PAL = json.load(f)["ramps"]


def c(ramp, i):
    h = PAL[ramp][i]
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), 255)


def new(fill):
    return Image.new("RGBA", (N, N), fill)


def fill_rect(img, x0, y0, x1, y1, col):
    for y in range(max(0, y0), min(N, y1)):
        for x in range(max(0, x0), min(N, x1)):
            img.putpixel((x, y), col)


def grain(img, ramp, lo, hi, step=4):
    """Calm two-tone texture: a lighter texel every few on a diagonal lattice."""
    for y in range(N):
        for x in range(N):
            img.putpixel((x, y), c(ramp, hi) if (x + 2 * y) % (step * 2) == 0 else c(ramp, lo))


def bevel(img, ramp, light, dark, x0=0, y0=0, x1=N, y1=N):
    """Top-left light: lighter top and left edge, darker bottom and right edge."""
    for x in range(x0, x1):
        img.putpixel((x, y0), c(ramp, light))
        img.putpixel((x, y1 - 1), c(ramp, dark))
    for y in range(y0, y1):
        img.putpixel((x0, y), c(ramp, light))
        img.putpixel((x1 - 1, y), c(ramp, dark))


# ---- 3x5 letters for the logic block labels --------------------------------

FONT = {
    "A": ["010", "101", "111", "101", "101"],
    "N": ["101", "111", "111", "111", "101"],
    "D": ["110", "101", "101", "101", "110"],
    "O": ["010", "101", "101", "101", "010"],
    "R": ["110", "101", "110", "101", "101"],
    "T": ["111", "010", "010", "010", "010"],
}


def text(img, s, cx, cy, col):
    w = len(s) * 4 - 1
    x0 = cx - w // 2
    y0 = cy - 2
    for i, ch in enumerate(s):
        for r, row in enumerate(FONT[ch]):
            for k, bit in enumerate(row):
                if bit == "1":
                    img.putpixel((x0 + i * 4 + k, y0 + r), col)


# ---- Wire -------------------------------------------------------------------

def wire(on):
    img = new(c("sulfur", 3 if on else 1))
    for y in range(N):
        for x in range(N):
            if (x + y) % 4 == 0:
                img.putpixel((x, y), c("sulfur", 5 if on else 0))
            elif (x * 3 + y) % 8 == 1:
                img.putpixel((x, y), c("sulfur", 4 if on else 2))
    return img


# ---- Switches ---------------------------------------------------------------

def lever(on, top):
    img = new(c("cobble", 3))
    grain(img, "cobble", 3, 4)
    knob = c("ember", 3) if on else c("garnet", 2)
    if top:  # seen from above: the handle cross on the stone plate
        fill_rect(img, 12, 0, 20, N, c("oak_wood", 2))
        fill_rect(img, 0, 12, N, 20, c("oak_wood", 2))
        fill_rect(img, 12, 12, 20, 20, knob)
        bevel(img, "cobble", 5, 1, 8, 8, 24, 24)
        return img
    fill_rect(img, 0, 4, N, 28, c("oak_wood", 1))   # the handle
    fill_rect(img, 0, 4, N, 6, c("oak_wood", 3))
    fill_rect(img, 0, 4, N, 12, knob)                # the knob on top
    fill_rect(img, 0, 4, N, 5, c("ember", 3) if on else c("garnet", 4))
    fill_rect(img, 0, 28, N, 32, c("cobble", 2))     # the plate
    fill_rect(img, 0, 28, N, 29, c("cobble", 4))
    return img


def button(on):
    img = new(c("cobble", 4))
    grain(img, "cobble", 4, 5)
    if on:
        fill_rect(img, 10, 10, 22, 22, c("sulfur", 4))
        fill_rect(img, 12, 12, 20, 20, c("sulfur", 5))
        fill_rect(img, 0, 24, N, 28, c("sulfur", 3))
    else:
        fill_rect(img, 12, 12, 20, 20, c("garnet", 3))
        fill_rect(img, 0, 24, N, 26, c("cobble", 5))
    bevel(img, "cobble", 5, 1, 8, 8, 24, 24)
    return img


def pressure_plate(on):
    img = new(c("stone", 4))
    grain(img, "stone", 4, 5, 6)
    bevel(img, "stone", 5, 2, 4, 4, 28, 28)
    if on:
        for k in range(8, 24):
            img.putpixel((k, 8), c("sulfur", 4))
            img.putpixel((k, 23), c("sulfur", 4))
            img.putpixel((8, k), c("sulfur", 4))
            img.putpixel((23, k), c("sulfur", 4))
    return img


def power_block():
    img = new(c("brim_rock", 1))
    grain(img, "brim_rock", 1, 2)
    # bright crystal veins on a diagonal lattice
    for y in range(N):
        for x in range(N):
            d = (x + y) % 16
            e = (x - y) % 16
            if d == 0 or e == 0:
                img.putpixel((x, y), c("sulfur", 4))
            elif d == 1 or e == 1:
                img.putpixel((x, y), c("sulfur", 2))
    for y0 in (6, 22):
        for x0 in (6, 22):
            fill_rect(img, x0 - 2, y0 - 2, x0 + 2, y0 + 2, c("sulfur", 5))
    bevel(img, "brim_rock", 3, 0)
    return img


def lamp(on):
    img = new(c("copper", 3 if on else 1))
    inner = ("flame", 3, 4) if on else ("sulfur", 0, 1)
    fill_rect(img, 3, 3, 29, 29, c(inner[0], inner[1]))
    for y in range(3, 29):
        for x in range(3, 29):
            if (x - 3) % 9 == 4 or (y - 3) % 9 == 4:
                img.putpixel((x, y), c(inner[0], inner[2]))
    bevel(img, "copper", 4 if on else 2, 0)
    return img


# ---- Logic block ------------------------------------------------------------
# Boxes in eighths, pointing North (output at z = 0); keep in step with
# engine/world/src/shapes.cpp (LogicAnd / LogicOr / LogicNot).

BODY = {
    "and": [(1, 4, 7, 7), (1, 3, 7, 4), (2, 2, 6, 3), (3, 1, 5, 2), (3, 0, 5, 1)],
    "or": [(1, 6, 3, 8), (5, 6, 7, 8), (1, 3, 7, 6), (2, 2, 6, 3), (3, 1, 5, 2), (3, 0, 5, 1)],
    "not": [(1, 6, 7, 7), (2, 5, 6, 6), (3, 4, 5, 5), (3, 0, 5, 2)],
}
# (ramp, off shade, off light, on shade, on light); colour-blind safe trio:
# blue, gold and magenta-red, each with its own outline and label.
COLOUR = {"and": ("azurite", 2, 3, 3, 4), "or": ("gold", 1, 2, 3, 4), "not": ("garnet", 2, 3, 4, 5)}
LABEL = {"and": "AND", "or": "OR", "not": "NOT"}


def in_body(op, x, z):
    ex, ez = x // 4, z // 4
    return any(x0 <= ex < x1 and z0 <= ez < z1 for x0, z0, x1, z1 in BODY[op])


def arrow(img, cx, cy, d, col):
    """A small arrow (5 px) at (cx, cy) pointing d = (dx, dy)."""
    dx, dy = d
    for k in range(-2, 3):
        img.putpixel((cx + k * dy if dy else cx, cy + k * dx if dx else cy), col)
    tipx, tipy = cx + 2 * dx, cy + 2 * dy
    img.putpixel((tipx, tipy), col)
    for s in (-1, 1):
        img.putpixel((cx + dx + s * dy, cy + dy + s * dx), col)


def logic_top(op, on):
    ramp, so, lo, sn, ln = COLOUR[op]
    shade, light = (sn, ln) if on else (so, lo)
    img = new(c("slate", 2))
    grain(img, "slate", 2, 3, 6)
    bevel(img, "slate", 4, 0)
    for z in range(N):
        for x in range(N):
            if in_body(op, x, z):
                img.putpixel((x, z), c(ramp, shade))
    # outline the body on its top-left edges (light) for a raised look
    for z in range(N):
        for x in range(N):
            if in_body(op, x, z) and (not in_body(op, x - 1, z) or not in_body(op, x, z - 1)):
                img.putpixel((x, z), c(ramp, light))
    # the output pin glows when on
    fill_rect(img, 13, 0, 19, 4, c("sulfur", 5) if on else c(ramp, light))
    # inputs: arrows on the floor plate pointing into the block
    mark = c("sulfur", 4) if on else c("sulfur", 2)
    arrow(img, 16, 30, (0, -1), mark)            # back
    if op != "not":
        arrow(img, 2, 18, (1, 0), mark)           # left (west, for a block facing north)
        arrow(img, 29, 18, (-1, 0), mark)         # right
    label = c("sulfur", 5) if on else c("ink", 1)
    text(img, LABEL[op], 16, 18 if op != "not" else 24, label)
    return img


def logic_side(op, on):
    ramp, so, lo, sn, ln = COLOUR[op]
    shade, light = (sn, ln) if on else (so, lo)
    img = new(c(ramp, shade))
    fill_rect(img, 0, 0, N, 16, c(ramp, light))
    fill_rect(img, 0, 16, N, 17, c(ramp, light))
    fill_rect(img, 0, 20, N, 21, c(ramp, light))
    fill_rect(img, 0, 28, N, N, c("slate", 2))
    fill_rect(img, 0, 28, N, 29, c("slate", 4))
    if on:
        for x in range(0, N, 4):
            img.putpixel((x + 1, 24), c("sulfur", 5))
    return img


def logic_bottom():
    img = new(c("slate", 1))
    grain(img, "slate", 1, 2, 6)
    return img


# ---- Pistons ----------------------------------------------------------------

def planks(img, x0=0, y0=0, x1=N, y1=N):
    for y in range(y0, y1):
        for x in range(x0, x1):
            row = (y - y0) // 8
            seam = (y - y0) % 8 == 7 or (x + row * 11) % 16 == 15
            img.putpixel((x, y), c("oak_wood", 0 if seam else (2 if (x + y) % 6 else 3)))


def piston_side():
    img = new(c("cobble", 2))
    grain(img, "cobble", 2, 3)
    fill_rect(img, 0, 12, N, 20, c("metal", 3))
    fill_rect(img, 0, 12, N, 13, c("metal", 5))
    fill_rect(img, 0, 19, N, 20, c("metal", 1))
    for x in range(3, N, 8):
        img.putpixel((x, 15), c("metal", 5))
        img.putpixel((x, 16), c("metal", 1))
    bevel(img, "cobble", 4, 0)
    return img


def piston_front(sticky):
    img = new(c("oak_wood", 2))
    planks(img)
    bevel(img, "metal", 5, 1)
    bevel(img, "metal", 4, 2, 1, 1, N - 1, N - 1)
    fill_rect(img, 12, 12, 20, 20, c("metal", 3))
    bevel(img, "metal", 5, 1, 12, 12, 20, 20)
    if sticky:  # bone glue smeared over the face
        for y in range(4, 28):
            for x in range(4, 28):
                if ((x - 16) ** 2 + (y - 16) ** 2) < 120 and (x * 7 + y * 3) % 5:
                    img.putpixel((x, y), c("bone", 4 if (x + y) % 3 else 5))
    return img


def piston_back():
    img = new(c("cobble", 2))
    grain(img, "cobble", 2, 3)
    fill_rect(img, 10, 10, 22, 22, c("metal", 3))
    bevel(img, "metal", 5, 1, 10, 10, 22, 22)
    bevel(img, "cobble", 4, 0)
    return img


def piston_inner():
    img = new(c("ink", 2))
    grain(img, "ink", 2, 3, 6)
    fill_rect(img, 12, 12, 20, 20, c("metal", 2))
    bevel(img, "metal", 4, 0, 12, 12, 20, 20)
    bevel(img, "cobble", 3, 0)
    return img


def piston_head_side():
    img = new(c("oak_wood", 2))
    planks(img)
    fill_rect(img, 12, 0, 20, N, c("metal", 3))  # the rod, seen from the side
    fill_rect(img, 12, 0, 13, N, c("metal", 5))
    return img


def piston_head_back():
    img = new(c("oak_wood", 2))
    planks(img)
    fill_rect(img, 12, 12, 20, 20, c("metal", 3))
    bevel(img, "metal", 5, 1, 12, 12, 20, 20)
    return img


# ---- Hopper -----------------------------------------------------------------

def hopper_top():
    img = new(c("metal", 3))
    fill_rect(img, 4, 4, 28, 28, c("ink", 1))
    fill_rect(img, 12, 12, 20, 20, c("ink", 0))
    bevel(img, "metal", 5, 1)
    bevel(img, "metal", 1, 4, 4, 4, 28, 28)
    return img


def hopper_side():
    img = new(c("metal", 3))
    grain(img, "metal", 3, 4, 6)
    fill_rect(img, 0, 0, N, 2, c("metal", 5))
    fill_rect(img, 0, 11, N, 12, c("metal", 1))
    for x in range(3, N, 8):
        img.putpixel((x, 5), c("metal", 5))
    return img


def hopper_bottom():
    img = new(c("metal", 2))
    grain(img, "metal", 2, 3, 6)
    fill_rect(img, 12, 12, 20, 20, c("ink", 0))
    return img


# ---- Registry ---------------------------------------------------------------

def textures():
    out = {
        "wire": wire(False), "wire_on": wire(True),
        "lever": lever(False, False), "lever_on": lever(True, False),
        "lever_top": lever(False, True), "lever_on_top": lever(True, True),
        "button": button(False), "button_on": button(True),
        "pressure_plate": pressure_plate(False), "pressure_plate_on": pressure_plate(True),
        "power_block": power_block(),
        "logic_bottom": logic_bottom(),
        "lamp": lamp(False), "lamp_on": lamp(True),
        "piston_side": piston_side(), "piston_front": piston_front(False),
        "sticky_piston_front": piston_front(True), "piston_back": piston_back(),
        "piston_inner": piston_inner(), "piston_head_side": piston_head_side(),
        "piston_head_back": piston_head_back(),
        "hopper_top": hopper_top(), "hopper_side": hopper_side(), "hopper_bottom": hopper_bottom(),
    }
    # facing -> clockwise quarter turns from north (output at the top of the image)
    turns = {"n": 0, "e": 1, "s": 2, "w": 3}
    for op in ("and", "or", "not"):
        for on in (False, True):
            look = f"logic_{op}" + ("_on" if on else "")
            out[look + "_side"] = logic_side(op, on)
            top = logic_top(op, on)
            for letter, q in turns.items():
                out[f"{look}_top_{letter}"] = top.rotate(-90 * q)
    return out


# Layer order: roughly the order dc::world::addCircuitBlocks interns them (the
# renderer matches layers by name).
ORDER = ["wire", "wire_on", "lever", "lever_top", "lever_on", "lever_on_top", "button", "button_on",
         "pressure_plate", "pressure_plate_on", "power_block", "logic_bottom"]
for _op in ("and", "or", "not"):
    for _on in ("", "_on"):
        ORDER.append(f"logic_{_op}{_on}_side")
        ORDER += [f"logic_{_op}{_on}_top_{_l}" for _l in ("n", "e", "s", "w")]
ORDER += ["lamp", "lamp_on", "piston_side", "piston_front", "piston_back", "sticky_piston_front", "piston_inner",
          "piston_head_side", "piston_head_back", "hopper_side", "hopper_top", "hopper_bottom"]


def register(stems):
    path = os.path.join(BLOCKS, "textures.json")
    with open(path, encoding="utf-8") as f:
        spec = json.load(f)
    for stem in stems:
        if stem not in spec["layers"]:
            spec["layers"].append(stem)
    for name, faces in {
        "wire": ["wire"] * 6,
        "power_block": ["power_block"] * 6,
        "lamp": ["lamp"] * 6,
        "piston": ["piston_side", "piston_side", "piston_side", "piston_side", "piston_side", "piston_front"],
        "hopper": ["hopper_side", "hopper_side", "hopper_top", "hopper_bottom", "hopper_side", "hopper_side"],
    }.items():
        spec["blocks"].setdefault(name, faces)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(spec, f, indent=2, ensure_ascii=False)
        f.write("\n")


def main():
    tex = textures()
    assert set(tex) == set(ORDER), sorted(set(tex) ^ set(ORDER))
    for stem in ORDER:
        tex[stem].save(os.path.join(BLOCKS, stem + ".png"), optimize=True)
    if "--no-register" not in sys.argv:
        register(ORDER)
    print(f"wrote {len(ORDER)} circuit layers")


if __name__ == "__main__":
    main()
