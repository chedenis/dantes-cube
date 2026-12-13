"""Townsfolk and chicken voxel models -> GLB (Python standard library only).

Builds each character from boxes of coloured voxels (blocky, big-headed, like
Ches's concept sheet), meshes the exposed voxel faces, bakes one 4x4 texel
block per voxel into a small texture (slight per-voxel shade jitter for a
hand-painted look; 4x4 blocks keep the first mip levels clean) and writes a
glTF 2.0 binary per model into game/assets/models/townsfolk/.

Engine conventions: metres, +Y up, feet at y = 0, facing -Z, centred on the
body (props such as carts and staffs stick out to the side).

    python3 tools/voxgen/townsfolk.py [--out DIR]

Deterministic: the same script always writes the same files.
"""

import argparse
import json
import os
import random
import struct
import sys
import zlib

# ---------------------------------------------------------------------------
# Voxel model
# ---------------------------------------------------------------------------


def rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


class Vox:
    def __init__(self, name, voxel=0.1, jitter=0.05):
        self.name = name
        self.voxel = voxel
        self.jitter = jitter
        self.v = {}  # (x, y, z) -> (rgb, jitter)
        # Recolourable materials: voxels whose base colour is in one of these
        # lists are marked in the texture alpha (render::kModelSkinAlpha /
        # kModelHairAlpha). The first colour of each list is the reference the
        # others' brightness is measured against.
        self.skin = []
        self.hair = []

    def mark(self, kind, *cols):
        lst = self.skin if kind == "skin" else self.hair
        for c in cols:
            c = rgb(c) if isinstance(c, str) else c
            if c not in lst:
                lst.append(c)

    def box(self, x0, x1, y0, y1, z0, z1, col, jitter=None):
        c = rgb(col) if isinstance(col, str) else col
        for x in range(x0, x1):
            for y in range(y0, y1):
                for z in range(z0, z1):
                    self.v[(x, y, z)] = (c, self.jitter if jitter is None else jitter)

    def set(self, x, y, z, col, jitter=None):
        self.box(x, x + 1, y, y + 1, z, z + 1, col, jitter)

    def clear(self, x0, x1, y0, y1, z0, z1):
        for x in range(x0, x1):
            for y in range(y0, y1):
                for z in range(z0, z1):
                    self.v.pop((x, y, z), None)

    def paint(self, x0, x1, y0, y1, z0, z1, col, jitter=None):
        """Recolour voxels that exist."""
        c = rgb(col) if isinstance(col, str) else col
        for x in range(x0, x1):
            for y in range(y0, y1):
                for z in range(z0, z1):
                    if (x, y, z) in self.v:
                        self.v[(x, y, z)] = (c, self.jitter if jitter is None else jitter)


# ---------------------------------------------------------------------------
# Body parts (front is -Z). Head x[-4,4) y[9,17) z[-4,3); body x[-4,4) y[2,9).
# ---------------------------------------------------------------------------

HEAD = (-4, 4, 9, 17, -4, 3)


def humanoid(m, skin, shirt, trousers, shoes, sleeves=None, hands=None, long_robe=False):
    # Legs (two stubby columns, apart so the feet can step separately).
    for x0 in (-3, 1):
        m.box(x0, x0 + 2, 0, 1, -2, 1, shoes)
        m.box(x0, x0 + 2, 1, 2, -2, 1, trousers)
    if long_robe:  # robe down to the shoes, feet peek out in front
        m.box(-4, 4, 1, 3, -3, 2, shirt)
    m.box(-4, 4, 2, 9, -3, 2, shirt)
    sl = sleeves or shirt
    for x0 in (-6, 4):
        m.box(x0, x0 + 2, 5, 9, -2, 1, sl)
        m.box(x0, x0 + 2, 4, 5, -2, 1, hands or skin)
    m.box(*HEAD, skin)
    m.mark("skin", skin)
    if hands:
        m.mark("skin", hands)
    eyes(m)


def eyes(m, col="#1b1414", y=12):
    for x in (-2, 1):
        m.box(x, x + 1, y, y + 2, -5, -4, col, 0.0)
    m.clear(-2, -1, y, y + 2, -4, -3)  # make sure nothing else sits there
    for x in (-2, 1):
        m.set(x, y, -4, col, 0.0)
        m.set(x, y + 1, -4, col, 0.0)
    for x in (-2, 1):
        m.clear(x, x + 1, y, y + 2, -5, -4)


def hair(m, col, back_to=10, side_to=12, fringe_from=15, jitter=0.08, top=18, mark=True):
    """Hair as a one-voxel shell around the head: top, back, sides, fringe."""
    if mark:
        m.mark("hair", col)
    for x in range(-5, 5):
        for y in range(9, top):
            for z in range(-5, 4):
                inside = -4 <= x < 4 and 9 <= y < 17 and -4 <= z < 3
                if inside:
                    continue
                if z < -4:  # in front of the face: only the fringe
                    if y >= fringe_from and -5 < x < 4 and y < 17:
                        m.set(x, y, z, col, jitter)
                    continue
                if y >= 17:
                    if -5 < x < 4 and -5 < z < 3:
                        m.set(x, y, z, col, jitter)
                    continue
                if z >= 3 and y >= back_to and -5 < x < 4:
                    m.set(x, y, z, col, jitter)
                elif (x < -4 or x >= 4) and y >= side_to and -5 < z < 3:
                    m.set(x, y, z, col, jitter)


def beard(m, col, bottom=8, top=12, width=3, moustache=True, chest=True):
    m.mark("hair", col)
    m.box(-width, width, max(bottom, 9), top, -5, -4, col, 0.1)
    if moustache:
        m.box(-2, 2, top, top + 1, -5, -4, col, 0.1)
    if chest and bottom < 9:
        m.box(-width + 1, width - 1, bottom, 9, -4, -3, col, 0.1)


def belt(m, col, y=4, buckle=None):
    m.box(-4, 4, y, y + 1, -3, 2, col, 0.03)
    if buckle:
        m.box(-1, 1, y, y + 1, -4, -3, buckle, 0.0)


# ---------------------------------------------------------------------------
# The townsfolk (concept sheet order, minus the player's own dwarf)
# ---------------------------------------------------------------------------


def friar():
    m = Vox("friar")
    humanoid(m, "#e7b98f", "#6b4428", "#4a2f1d", "#2b1c12", long_robe=True)
    # Hood: a shell round the head with a deep face opening.
    hair(m, "#5c3a22", back_to=8, side_to=8, fringe_from=16, jitter=0.06, mark=False)  # the hood
    m.box(-5, 5, 8, 9, -4, 3, "#5c3a22", 0.06)  # hood falls onto the shoulders
    m.box(-4, 4, 17, 18, -5, -4, "#5c3a22", 0.06)  # hood brim over the brow
    belt(m, "#3a2414", 5)
    m.box(-6, -4, 7, 8, -3, 2, "#d08a3a", 0.0)  # orange cuff trim
    m.box(4, 6, 7, 8, -3, 2, "#d08a3a", 0.0)
    m.box(-1, 0, 2, 5, -4, -3, "#3a2414", 0.03)  # rope belt tail
    return m, "Brother Alder", "friar"


def flower_seller():
    m = Vox("flower_seller")
    humanoid(m, "#f1c8a6", "#a8322c", "#7c2622", "#3b2a20")
    hair(m, "#ead9b6", back_to=6, side_to=8, fringe_from=14, jitter=0.07)
    m.box(-5, 5, 6, 9, 3, 4, "#ead9b6", 0.07)  # long hair down the back
    m.box(-3, 3, 2, 8, -4, -3, "#8f8a86", 0.05)  # grey apron
    # Planter cart on her left (+X): a crate on a frame with plants.
    m.box(6, 12, 1, 6, -3, 3, "#8a5a33", 0.08)
    m.box(6, 12, 5, 6, -3, 3, "#6e4526", 0.05)
    for z in (-3, 2):
        m.box(6, 7, 0, 1, z, z + 1, "#3b2a20")
        m.box(11, 12, 0, 1, z, z + 1, "#3b2a20")
    for (x, z, h, c) in [(7, -2, 3, "#4f7a3a"), (9, 0, 4, "#5e8f44"), (10, -2, 2, "#3f6a31"), (8, 1, 2, "#6aa04c")]:
        m.box(x, x + 2, 6, 6 + h, z, z + 2, c, 0.12)
    m.set(9, 10, 0, "#f2d24a", 0.0)  # a flower
    m.set(7, 9, -2, "#e86a8a", 0.0)
    return m, "Marigold", "merchant"


def courier():
    m = Vox("courier")
    humanoid(m, "#eac3a0", "#c2b48e", "#6f6650", "#3a2c22")
    hair(m, "#1f1a1a", back_to=11, side_to=11, fringe_from=15, jitter=0.05)
    # Satchel strap across the chest and a bag on the right hip.
    for i in range(7):
        m.set(-4 + i, 8 - i, -4, "#6b4127", 0.04)
    m.box(-6, -3, 2, 5, -2, 2, "#7a4a2b", 0.06)
    m.box(-3, 4, 2, 3, -3, 2, "#9e916f", 0.05)  # tunic hem
    return m, "Wren", "courier"


def guard():
    m = Vox("guard")
    humanoid(m, "#efc4a0", "#7f8f7a", "#5a4a38", "#3a2a1e", sleeves="#9aa3a6")
    hair(m, "#e6a93a", back_to=12, side_to=13, fringe_from=15, jitter=0.12, top=19)
    m.box(-3, 3, 18, 19, -3, 2, "#f0bf55", 0.12)  # spiky crown
    m.mark("hair", "#f0bf55")
    # Shoulder plates and a chest plate.
    m.box(-7, -3, 8, 10, -3, 2, "#b9c0c4", 0.06)
    m.box(3, 7, 8, 10, -3, 2, "#b9c0c4", 0.06)
    m.box(-3, 3, 5, 9, -4, -3, "#a9b1b5", 0.06)
    belt(m, "#4b3322", 4, "#c9b26a")
    return m, "Rowan", "guard"


def lamplighter():
    m = Vox("lamplighter")
    humanoid(m, "#dcb08a", "#7a5232", "#3a3030", "#1f1818", long_robe=True)
    hair(m, "#151212", back_to=10, side_to=10, fringe_from=15, jitter=0.04)
    beard(m, "#1d1715", bottom=6, top=12, width=4)
    m.box(-2, 2, 2, 8, -4, -3, "#5b5048", 0.05)  # shirt under the open coat
    # Staff in the right hand (-X) with a lantern on top.
    m.box(-8, -7, 0, 15, -2, -1, "#6a4428", 0.05)
    m.box(-9, -6, 15, 17, -3, 0, "#3a3a3a", 0.0)
    m.box(-8, -7, 15, 17, -3, -2, "#ffb43a", 0.0)
    m.box(-8, -7, 17, 18, -2, -1, "#3a3a3a", 0.0)
    m.box(-7, -6, 6, 7, -2, -1, "#dcb08a")  # hand on the staff
    return m, "Old Tobin", "lamplighter"


def gardener():
    m = Vox("gardener")
    humanoid(m, "#f0c6a4", "#4e7a3c", "#3c3a2c", "#2a211a")
    beard(m, "#efe6d6", bottom=5, top=12, width=4)
    # Big orange hat with a brim.
    m.box(-5, 5, 16, 17, -5, 4, "#e8742a", 0.06)
    m.box(-4, 4, 17, 19, -4, 3, "#f08233", 0.06)
    m.box(-3, 3, 19, 20, -3, 2, "#f08233", 0.06)
    m.box(-1, 1, 20, 21, -1, 1, "#e8742a", 0.06)
    hair(m, "#efe6d6", back_to=11, side_to=12, fringe_from=99, top=16)
    belt(m, "#6b4026", 4)
    m.box(1, 4, 2, 5, -4, -3, "#7a4a2b", 0.06)  # pouch
    return m, "Pip Bramble", "gardener"


def weaver():
    m = Vox("weaver")
    humanoid(m, "#f0c4a2", "#7b5234", "#5c3d27", "#2e2118")
    hair(m, "#d39a78", back_to=6, side_to=9, fringe_from=15, jitter=0.1, top=18)
    m.box(-5, 5, 6, 9, 3, 4, "#d39a78", 0.1)  # long hair down the back
    m.box(-1, 1, 18, 19, 0, 2, "#c98d6b", 0.1)  # bun
    m.mark("hair", "#c98d6b")
    for (x, y) in [(-3, 3), (2, 6), (-2, 7), (1, 3)]:  # patches
        m.set(x, y, -4, "#9a6b44", 0.05)
    belt(m, "#4a3021", 4, "#9a9a9a")
    return m, "Elsie", "weaver"


def miner():
    m = Vox("miner")
    humanoid(m, "#e9bb96", "#8a2a26", "#4a2a22", "#2a1b16")
    beard(m, "#8f9093", bottom=7, top=12, width=4)
    # Iron helmet.
    m.box(-5, 5, 15, 18, -5, 4, "#8c8f93", 0.05)
    m.clear(-4, 4, 15, 16, -5, -4)  # brow visible under the rim
    m.box(-5, 5, 15, 16, -5, -4, "#6f7276", 0.03)
    m.clear(-4, 4, 12, 15, -5, -4)
    hair(m, "#8f9093", back_to=11, side_to=12, fringe_from=99, top=15)
    # Backpack.
    m.box(-3, 3, 3, 9, 2, 5, "#b38a55", 0.08)
    m.box(-3, 3, 8, 9, 2, 5, "#8e6a3e", 0.05)
    belt(m, "#c39a52", 4, "#d9d9d9")
    return m, "Brom Ironside", "miner"


def smith():
    m = Vox("smith")
    humanoid(m, "#e4b48e", "#6a6866", "#4a4846", "#2a2826")
    beard(m, "#141111", bottom=6, top=12, width=4)
    m.set(-1, 17, 0, "#141111", 0.0)  # topknot
    m.set(-1, 18, 0, "#141111", 0.0)
    m.set(0, 17, 0, "#141111", 0.0)
    m.box(-3, 3, 2, 7, -4, -3, "#4d3b2c", 0.06)  # leather apron
    belt(m, "#3a2c22", 5)
    m.box(-6, -4, 5, 9, -2, 1, "#4e4c4a")  # dark sleeves
    m.box(4, 6, 5, 9, -2, 1, "#4e4c4a")
    return m, "Garrick", "smith"


def trapper():
    m = Vox("trapper")
    humanoid(m, "#e9bd98", "#c9a77c", "#8f7454", "#3a2a1e", long_robe=True)
    m.paint(-4, 4, 1, 9, -3, 2, "#c9a77c", 0.14)  # shaggy fur robe
    m.paint(-6, 6, 5, 9, -2, 1, "#c4a176", 0.14)
    m.box(-1, 1, 11, 12, -5, -4, "#f4f0ea", 0.04)  # white moustache
    m.box(-2, 2, 10, 11, -5, -4, "#f4f0ea", 0.04)
    m.mark("hair", "#f4f0ea")
    # Fur hat, wide and lumpy.
    m.box(-5, 5, 14, 18, -5, 4, "#2e2a28", 0.12)
    m.clear(-4, 4, 14, 15, -5, -4)
    m.box(-4, 4, 18, 19, -4, 3, "#3a3532", 0.12)
    for (x, z) in [(-3, -3), (1, -2), (-1, 1), (2, 1)]:
        m.set(x, 19, z, "#2e2a28", 0.12)
    m.box(-5, 5, 8, 10, -4, 3, "#d8c4a0", 0.12)  # fur collar
    m.clear(-3, 3, 9, 10, -4, -3)
    return m, "Old Hesk", "trapper"


# ---- Second sheet (2026-12-13): five more townsfolk -------------------------

def goggles(m, col="#b8913f"):
    """Spectacles in front of the face: a brow bar, rims beside each eye and a
    bridge; the eyes stay visible."""
    for x in range(-3, 3):
        m.set(x, 14, -5, col, 0.0)
    for x in (-3, 2):
        m.box(x, x + 1, 12, 14, -5, -4, col, 0.0)
    m.box(-1, 1, 13, 14, -5, -4, col, 0.0)


def tinker():
    m = Vox("tinker")
    humanoid(m, "#dfa982", "#b59b6c", "#9c8458", "#d9c7a0", sleeves="#a88f60")
    hair(m, "#6e4b32", back_to=12, side_to=13, fringe_from=99, jitter=0.06, top=18)
    beard(m, "#4f3322", bottom=4, top=11, width=4, moustache=False)
    m.box(-3, 3, 11, 12, -5, -4, "#4f3322", 0.1)  # moustache under the goggles
    goggles(m)
    m.box(-4, 4, 4, 5, -3, 2, "#6b4a2c", 0.03)  # tool belt
    m.box(2, 4, 2, 4, -4, -3, "#8a6a40", 0.05)  # pouch
    return m, "Tibbs", "tinker"


def herbalist():
    m = Vox("herbalist")
    humanoid(m, "#f3d3bd", "#5f9a7c", "#3d5c4a", "#4a3324")
    hair(m, "#efe3c8", back_to=10, side_to=11, fringe_from=15, jitter=0.1, top=18)
    for (x, z) in [(-3, -3), (0, -2), (2, 0), (-2, 1), (3, -3)]:  # shaggy tufts
        m.set(x, 18, z, "#efe3c8", 0.1)
    m.box(-3, 3, 8, 9, -4, -3, "#f2efe6", 0.03)  # white collar
    m.box(-1, 1, 6, 8, -4, -3, "#f2efe6", 0.03)
    belt(m, "#6b4026", 4, "#c9b26a")
    return m, "Fennel", "herbalist"


def hunter():
    m = Vox("hunter")
    humanoid(m, "#6e4429", "#a87b52", "#3b2619", "#5a2222")
    hair(m, "#151212", back_to=11, side_to=12, fringe_from=16, jitter=0.04, top=18)
    m.box(-1, 1, 18, 20, -1, 1, "#151212", 0.04)  # topknot
    m.box(-4, 4, 2, 3, -3, 2, "#7a5434", 0.05)  # tunic hem
    for i in range(7):  # satchel strap
        m.set(3 - i, 8 - i, -4, "#3a2616", 0.04)
    m.box(-6, -3, 2, 5, -2, 2, "#6b4a2c", 0.06)  # satchel
    return m, "Ayo", "hunter"


def apothecary():
    m = Vox("apothecary")
    humanoid(m, "#f2cdb2", "#ece6da", "#2c2f3d", "#2a2522", long_robe=True)
    hair(m, "#e06f2c", back_to=7, side_to=8, fringe_from=15, jitter=0.07, top=18)
    m.box(-2, 2, 2, 9, -4, -3, "#2f3446", 0.04)  # dark shirt under the open coat
    m.box(-4, -2, 3, 4, -4, -3, "#d9d2c4", 0.03)  # pockets
    m.box(2, 4, 3, 4, -4, -3, "#d9d2c4", 0.03)
    return m, "Juniper", "apothecary"


def mayor():
    m = Vox("mayor")
    humanoid(m, "#eab996", "#6e7378", "#3a3b40", "#25211e", long_robe=True)
    m.mark("hair", "#f1efe9")
    m.box(-5, -4, 11, 14, -3, 1, "#f1efe9", 0.05)  # white side tufts (bald on top)
    m.box(4, 5, 11, 14, -3, 1, "#f1efe9", 0.05)
    m.box(-4, -1, 10, 11, -5, -4, "#f1efe9", 0.05)  # moustache, swept out
    m.box(1, 4, 10, 11, -5, -4, "#f1efe9", 0.05)
    m.set(-5, 11, -4, "#f1efe9", 0.05)
    m.set(4, 11, -4, "#f1efe9", 0.05)
    m.box(-2, 2, 3, 9, -4, -3, "#8c2a2a", 0.05)  # red waistcoat
    for y in (4, 6, 8):
        m.set(0, y, -5, "#d9b24a", 0.0)  # brass buttons
    return m, "Mayor Aldous", "mayor"


def chicken():
    m = Vox("chicken", voxel=0.032, jitter=0.04)
    white, shade = "#f4f1ea", "#dcd6cc"
    m.box(-3, 3, 3, 8, -3, 5, white)  # body
    m.box(-3, 3, 3, 4, -3, 5, shade)
    m.box(-2, 2, 8, 10, 4, 7, white)  # tail
    m.box(-2, 2, 7, 13, -5, -1, white)  # neck + head
    m.box(-1, 1, 13, 15, -4, -2, "#d8322c", 0.0)  # comb
    m.box(-1, 1, 9, 11, -7, -5, "#f2a12a", 0.0)  # beak
    m.box(-1, 1, 7, 9, -6, -5, "#d8322c", 0.0)  # wattle
    for x in (-2, 1):
        m.set(x, 11, -5, "#141111", 0.0)  # eyes on the head's front corners
    m.box(-4, -3, 4, 7, -2, 3, shade)  # wings
    m.box(3, 4, 4, 7, -2, 3, shade)
    for x0 in (-2, 1):  # legs
        m.box(x0, x0 + 1, 0, 3, 0, 1, "#f2a12a", 0.0)
        m.box(x0, x0 + 1, 0, 1, -1, 0, "#f2a12a", 0.0)
    return m, "Chicken", "chicken"


CHARACTERS = [friar, flower_seller, courier, guard, lamplighter, gardener, weaver, miner, smith, trapper,
              tinker, herbalist, hunter, apothecary, mayor]  # append only: index = villager variant
ANIMALS = [chicken]

# ---------------------------------------------------------------------------
# Meshing and GLB writing
# ---------------------------------------------------------------------------

DIRS = [  # normal, then two tangents t1, t2 with t1 x t2 = normal (CCW from outside)
    ((1, 0, 0), (0, 1, 0), (0, 0, 1)),
    ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
    ((0, 1, 0), (0, 0, 1), (1, 0, 0)),
    ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
    ((0, 0, 1), (1, 0, 0), (0, 1, 0)),
    ((0, 0, -1), (0, 1, 0), (1, 0, 0)),
]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


for n, t1, t2 in DIRS:
    assert cross(t1, t2) == n, (n, t1, t2)

BLOCK = 4  # texels per voxel side


SKIN_ALPHA, HAIR_ALPHA = 64, 128  # render::kModelSkinAlpha, kModelHairAlpha


def linear_luma(c):
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) + 0.0722 * lin(c[2])


def material_alpha(m, base, texel):
    """Texture alpha: 255, or a skin/hair mark with the texel's brightness
    relative to the material's reference colour (shade 0.5..1.5 in 6 bits)."""
    for lst, a0 in ((m.skin, SKIN_ALPHA), (m.hair, HAIR_ALPHA)):
        if base in lst:
            shade = linear_luma(texel) / max(linear_luma(lst[0]), 1e-4)
            return a0 + max(0, min(63, round((shade - 0.5) * 63)))
    return 255


def mesh(m, seed):
    rnd = random.Random(seed)
    exposed = [p for p in sorted(m.v) if any((p[0] + n[0], p[1] + n[1], p[2] + n[2]) not in m.v for n, _, _ in DIRS)]
    per_row = 64
    rows = (len(exposed) + per_row - 1) // per_row
    size = 256
    while size // BLOCK * (size // BLOCK) < len(exposed):
        size *= 2
    per_row = size // BLOCK
    tex = [[(255, 0, 255, 255)] * size for _ in range(size)]
    slot = {}
    for i, p in enumerate(exposed):
        (r, g, b), jit = m.v[p]
        k = 1.0 + rnd.uniform(-jit, jit)
        c = (min(255, int(r * k)), min(255, int(g * k)), min(255, int(b * k)))
        c = c + (material_alpha(m, (r, g, b), c),)
        tx, ty = (i % per_row) * BLOCK, (i // per_row) * BLOCK
        for yy in range(BLOCK):
            for xx in range(BLOCK):
                tex[ty + yy][tx + xx] = c
        slot[p] = ((tx + BLOCK / 2) / size, (ty + BLOCK / 2) / size)
    pos, nrm, uv, idx = [], [], [], []
    s = m.voxel
    for p in exposed:
        for n, t1, t2 in DIRS:
            if (p[0] + n[0], p[1] + n[1], p[2] + n[2]) in m.v:
                continue
            centre = (p[0] + 0.5 + n[0] * 0.5, p[1] + 0.5 + n[1] * 0.5, p[2] + 0.5 + n[2] * 0.5)
            base = len(pos)
            for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                pos.append(tuple((centre[k] + 0.5 * (a * t1[k] + b * t2[k])) * s for k in range(3)))
                nrm.append(n)
                uv.append(slot[p])
            idx += [base, base + 1, base + 2, base + 2, base + 3, base]
    return pos, nrm, uv, idx, tex, size


def png_bytes(pixels):
    h, w = len(pixels), len(pixels[0])
    raw = bytearray()
    for row in pixels:
        raw.append(0)
        for px in row:
            raw += bytes(px)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def write_glb(path, name, pos, nrm, uv, idx, png, extras):
    def pad(b, fill=b"\x00"):
        return b + fill * ((4 - len(b) % 4) % 4)

    bpos = b"".join(struct.pack("<3f", *p) for p in pos)
    bnrm = b"".join(struct.pack("<3f", *n) for n in nrm)
    buv = b"".join(struct.pack("<2f", *t) for t in uv)
    bidx = b"".join(struct.pack("<I", i) for i in idx)
    views, blob = [], b""
    for data, target in ((bpos, 34962), (bnrm, 34962), (buv, 34962), (bidx, 34963), (png, None)):
        v = {"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)}
        if target:
            v["target"] = target
        views.append(v)
        blob += pad(data)
    lo = [min(p[k] for p in pos) for k in range(3)]
    hi = [max(p[k] for p in pos) for k in range(3)]
    gltf = {
        "asset": {"version": "2.0", "generator": "dantes-cube voxgen", "extras": extras},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                                  "indices": 3, "material": 0}]}],
        "materials": [{"name": name, "doubleSided": False,
                       "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0,
                                                "roughnessFactor": 0.9}}],
        "textures": [{"sampler": 0, "source": 0}],
        "samplers": [{"magFilter": 9728, "minFilter": 9987}],
        "images": [{"bufferView": 4, "mimeType": "image/png"}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(pos), "type": "VEC3", "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": len(nrm), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(uv), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5125, "count": len(idx), "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    js = pad(json.dumps(gltf, separators=(",", ":"), sort_keys=True).encode(), b" ")
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(blob))
    out += struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(blob), b"BIN\x00") + blob
    with open(path, "wb") as f:
        f.write(out)


def build(fn, out_dir, index):
    m, display, role = fn()
    pos, nrm, uv, idx, tex, size = mesh(m, seed=1000 + index)
    path = os.path.join(out_dir, m.name + ".glb")
    write_glb(path, m.name, pos, nrm, uv, idx, png_bytes(tex), {"displayName": display, "role": role})
    height = max(p[1] for p in pos)
    print(f"{m.name:14s} {display:14s} {role:12s} {len(m.v):5d} voxels {len(idx) // 3:6d} tris "
          f"{size}px {height:.2f} m -> {path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "game", "assets",
                                                  "models", "townsfolk"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for i, fn in enumerate(CHARACTERS + ANIMALS):
        build(fn, a.out, i)
    return 0


if __name__ == "__main__":
    sys.exit(main())
