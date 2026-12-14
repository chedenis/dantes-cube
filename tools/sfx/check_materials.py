#!/usr/bin/env python3
"""Checks that every block maps to a sound material in game/assets/sounds/materials.cfg.

Collects block (family) names from the C++ that registers them (engine core,
worldgen and game/content, towns included) and prints each name that no
pattern matches. Exit status 1 if any are unmatched.

    python3 tools/sfx/check_materials.py           # unmatched names only
    python3 tools/sfx/check_materials.py --all     # every name and its material
    python3 tools/sfx/check_materials.py --names extra.txt   # also check names from a file (one per line)
"""

import argparse
import fnmatch
import glob
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))

SOURCES = [
    "engine/world/src/block.cpp",
    "engine/world/src/fluid.cpp",
    "engine/worldgen/src/blocks.cpp",
    "game/content/*.cpp",
    "game/content/towns/*.cpp",
]

# Calls whose first string argument is a block name (registration helpers and lookups).
CALL = re.compile(r"\b(?:uniform|solid|rock|plant|foliage|log|capped|cutout|ore|add|sign|fence|id|find)"
                  r"\(\s*\"([a-z0-9_]+)\"")
NAME_FIELD = re.compile(r"\.name\s*=\s*\"([a-z0-9_]+)\"")
PICK = re.compile(r"\bpick\(\s*\{([^}]*)\}")
WOOD = re.compile(r"\bwood\(\s*\"([a-z0-9_]+)\"\s*\)")
SHAPED_MAT = re.compile(r"\{\s*\"([a-z0-9_]+)\"\s*,\s*\"[a-z0-9_]+\"\s*\}")  # {"oak", "oak_planks"}
STRING = re.compile(r"\"([a-z0-9_]+)\"")


def collect():
    names = set()
    for pattern in SOURCES:
        for path in sorted(glob.glob(os.path.join(ROOT, pattern))):
            text = open(path, encoding="utf-8").read()
            names.update(CALL.findall(text))
            names.update(NAME_FIELD.findall(text))
            for group in PICK.findall(text):
                names.update(STRING.findall(group))
            for w in WOOD.findall(text):  # biome woods: log, planks, leaves
                names.update({w + "_log", w + "_planks", w + "_leaves"})
            if "_stairs" in text and "_slab" in text:  # shaped stairs/slabs per material prefix
                for prefix in SHAPED_MAT.findall(text):
                    names.update({prefix + "_stairs", prefix + "_slab"})
            if "coral_block_" in text:  # worldgen reef blocks, one per colour
                arr = re.search(r"kCoral\[\d+\]\s*=\s*\{([^}]*)\}", text)
                for c in STRING.findall(arr.group(1)) if arr else []:
                    names.update({"coral_block_" + c, "coral_fan_" + c})
    # Fluids (engine/world/src/fluid.cpp): source, falling and flowing levels.
    for f in ("water", "lava"):
        names.update({f, f + "_falling", f + "_1"})
    # Strings that are not blocks: texture stems and generic words the lookups also see.
    names -= {"air", "", "assets", "data"}
    return names


def load_rules(path):
    rules = []
    for line in open(path, encoding="utf-8"):
        line = line.split("#", 1)[0].strip()
        if not line or "=" not in line:
            continue
        mat, pats = line.split("=", 1)
        rules.append((mat.strip(), pats.split()))
    return rules


def material(rules, name):
    for mat, pats in rules:
        for p in pats:
            if fnmatch.fnmatchcase(name, p):
                return mat
    return None


def main():
    ap = argparse.ArgumentParser(description="List blocks with no sound material")
    ap.add_argument("--cfg", default=os.path.join(ROOT, "game", "assets", "sounds", "materials.cfg"))
    ap.add_argument("--all", action="store_true", help="print every block and its material")
    ap.add_argument("--names", help="extra file of block names, one per line")
    a = ap.parse_args()
    rules = load_rules(a.cfg)
    names = collect()
    if a.names:
        names.update(n.strip() for n in open(a.names, encoding="utf-8") if n.strip())
    missing = []
    for n in sorted(names):
        m = material(rules, n)
        if a.all:
            print(f"{n:<28} {m or '-'}")
        if m is None:
            missing.append(n)
    if not a.all:
        for n in missing:
            print(n)
    print(f"{len(names)} block names, {len(missing)} without a material", file=sys.stderr)
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
