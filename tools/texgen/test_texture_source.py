#!/usr/bin/env python3
"""ctest texgen.painted_source: build a texture folder with the painted layers,
pack it, and check the result (size, painted layers present and untinted,
needles are a clean cutout, painted tiles meet at their edges)."""

import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from pngio import read_png  # noqa: E402

PAINTED = os.path.normpath(os.path.join(HERE, "..", "..", "game", "assets", "textures", "painted"))


# prepare_painted.py SQUARE: faces showing one object (log ends are matched by suffix)
NOT_TILES = {"cactus_top", "hay_bale_top", "barrel_top"}


def check(cond, msg):
    if not cond:
        sys.exit("FAIL: " + msg)


def edge_ratio(px):
    """Mean colour step across the wrap edges over the mean step inside: ~1 when seamless."""
    n = len(px)
    d = lambda a, b: sum(abs(a[i] - b[i]) for i in range(3))  # noqa: E731
    inner = sum(d(px[y][x], px[y][x + 1]) + d(px[x][y], px[x + 1][y]) for y in range(n) for x in range(n - 1))
    seam = sum(d(px[y][n - 1], px[y][0]) + d(px[n - 1][y], px[0][y]) for y in range(n))
    return (seam / (2 * n)) / (inner / (2 * n * (n - 1)) or 1)


def main():
    with open(os.path.join(PAINTED, "painted.json"), encoding="utf-8") as f:
        meta = json.load(f)
    with tempfile.TemporaryDirectory() as tmp:
        src, out = os.path.join(tmp, "src"), os.path.join(tmp, "out")
        py = [sys.executable, "-B"]
        subprocess.run(py + [os.path.join(HERE, "make_texture_source.py"), "--out", src], check=True)
        subprocess.run(py + [os.path.join(HERE, "pack_block_textures.py"), "--src", src, "--out", out], check=True)
        with open(os.path.join(src, "textures.json"), encoding="utf-8") as f:
            spec = json.load(f)
        check(spec["size"] == meta["size"], "textures.json size is the painted size")
        tint = spec.get("tint", {})
        for stem in meta["layers"]:
            if stem not in spec["layers"]:  # skipped: the base set has no such layer yet
                continue
            px = read_png(os.path.join(src, stem + ".png"))
            check(len(px) == meta["size"] and len(px[0]) == meta["size"], f"{stem} is {meta['size']}px")
            check(stem not in tint, f"painted {stem} is not tinted")
            alphas = {p[3] for row in px for p in row}
            if stem in meta.get("cutout", []):
                check(alphas == {0, 255}, f"{stem} is a clean cutout (alpha 0/255), got {sorted(alphas)[:5]}")
                check(stem in spec["cutout"], f"{stem} is listed as cutout")
            else:
                check(alphas == {255}, f"{stem} is opaque")
            if stem in ("grass_side", "snowy_grass_side", "podzol_side", "candy_grass_side", "mint_grass_side",
                        "glow_mycelium_side"):  # a lip on top: tiles left to right only
                n = len(px)
                d = lambda a, b: sum(abs(a[i] - b[i]) for i in range(3))  # noqa: E731
                seam = sum(d(px[y][n - 1], px[y][0]) for y in range(n)) / n
                inner = sum(d(px[y][x], px[y][x + 1]) for y in range(n) for x in range(n - 1)) / (n * (n - 1))
                check(seam / (inner or 1) < 1.5, f"{stem} tiles left to right ({seam / (inner or 1):.2f})")
            elif stem in meta.get("cutout", []):  # item icons (prepare_icons.py) are sprites, not tiles
                pass
            elif not stem.endswith("_log_top") and stem not in NOT_TILES:  # one object per face, not meant to tile
                r = edge_ratio(px)
                check(r < 1.5, f"{stem} tiles seamlessly (edge/inner step ratio {r:.2f})")
        check(os.path.getsize(os.path.join(out, "block_textures.dcta")) > 0, "pack written")
    print("texgen.painted_source: ok")


if __name__ == "__main__":
    main()
