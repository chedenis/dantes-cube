#!/usr/bin/env python3
"""Build step: pack the block textures into an array-ready file.

Reads <src>/textures.json and one <stem>.png per layer, checks them, and
writes into <out>:

  block_textures.dcta   all layers and their mip chain in one file (format below)
  block_textures.json   manifest: layer -> stem, block name -> per-face layers
  <stem>.png            copies, for Renderer::loadBlockTextures(names, dir)

DCTA v1 (little endian):
  char[4] magic "DCTA"; u32 version = 1; u32 width; u32 height;
  u32 layerCount; u32 mipCount; u32 format (1 = RGBA8 sRGB);
  then layerCount names, each u16 byteLength + UTF-8 bytes;
  zero padding to a multiple of 4 bytes;
  then for each mip level (largest first), for each layer: w*h*4 bytes RGBA,
  rows top to bottom. Mips are alpha-weighted 2x2 box filters in linear light.

Standard library only, so it runs anywhere CMake finds Python 3.
"""

import argparse
import json
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngio import read_png  # noqa: E402

FACES = 6
FORMAT_RGBA8_SRGB = 1


def srgb_to_linear(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def linear_to_srgb(v):
    v = max(0.0, min(1.0, v))
    s = v * 12.92 if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055
    return int(round(s * 255))


LUT = [srgb_to_linear(float(i)) for i in range(256)]


def downsample(px):
    h, w = len(px) // 2, len(px[0]) // 2
    out = []
    for y in range(h):
        row = []
        for x in range(w):
            quad = (px[2 * y][2 * x], px[2 * y][2 * x + 1], px[2 * y + 1][2 * x], px[2 * y + 1][2 * x + 1])
            asum = sum(p[3] for p in quad)
            if asum == 0:
                row.append((0, 0, 0, 0))
                continue
            rgb = [linear_to_srgb(sum(LUT[p[i]] * p[3] for p in quad) / asum) for i in range(3)]
            row.append((rgb[0], rgb[1], rgb[2], int(round(asum / 4))))
        out.append(row)
    return out


def fail(msg):
    sys.exit(f"pack_block_textures: error: {msg}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--src", required=True, help="folder with textures.json and the PNGs")
    ap.add_argument("--out", required=True, help="output folder")
    args = ap.parse_args()

    with open(os.path.join(args.src, "textures.json"), encoding="utf-8") as f:
        spec = json.load(f)
    size = int(spec["size"])
    layers = list(spec["layers"])
    if size <= 0 or size & (size - 1):
        fail(f"size {size} is not a power of two")
    if len(set(layers)) != len(layers):
        fail("duplicate stem in 'layers'")
    index = {stem: i for i, stem in enumerate(layers)}

    blocks = {}
    for name, faces in spec["blocks"].items():
        if len(faces) != FACES:
            fail(f"block '{name}' needs {FACES} face textures, has {len(faces)}")
        missing = [t for t in faces if t not in index]
        if missing:
            fail(f"block '{name}' uses textures not in 'layers': {', '.join(missing)}")
        blocks[name] = [index[t] for t in faces]

    images = []
    for stem in layers:
        path = os.path.join(args.src, stem + ".png")
        if not os.path.isfile(path):
            fail(f"missing {path}")
        px = read_png(path)
        if len(px) != size or len(px[0]) != size:
            fail(f"{stem}.png is {len(px[0])}x{len(px)}, expected {size}x{size}")
        images.append(px)

    stray = sorted(f[:-4] for f in os.listdir(args.src) if f.endswith(".png") and f[:-4] not in index)
    for stem in stray:
        print(f"pack_block_textures: warning: {stem}.png is not listed in 'layers' and is skipped")

    mips = [images]
    while len(mips[-1][0]) > 1:
        mips.append([downsample(px) for px in mips[-1]])

    os.makedirs(args.out, exist_ok=True)
    blob = bytearray(b"DCTA")
    blob += struct.pack("<6I", 1, size, size, len(layers), len(mips), FORMAT_RGBA8_SRGB)
    for stem in layers:
        name = stem.encode("utf-8")
        blob += struct.pack("<H", len(name)) + name
    blob += b"\0" * (-len(blob) % 4)
    for level in mips:
        for px in level:
            for row in px:
                for p in row:
                    blob += bytes(p)
    _write(os.path.join(args.out, "block_textures.dcta"), bytes(blob))

    manifest = {
        "format": "DCTA",
        "version": 1,
        "file": "block_textures.dcta",
        "width": size,
        "height": size,
        "mipLevels": len(mips),
        "layers": [{"layer": i, "stem": s, "png": s + ".png"} for i, s in enumerate(layers)],
        "blocks": {name: {"faces": faces} for name, faces in blocks.items()},
        "faceOrder": ["+X", "-X", "+Y", "-Y", "+Z", "-Z"],
    }
    _write(os.path.join(args.out, "block_textures.json"),
                      (json.dumps(manifest, indent=2) + "\n").encode("utf-8"))

    for stem in layers:
        dst = os.path.join(args.out, stem + ".png")
        src = os.path.join(args.src, stem + ".png")
        shutil.copyfile(src, dst)

    print(f"pack_block_textures: {len(layers)} layers, {size}x{size}, {len(mips)} mips, {len(blob)} bytes")


def _write(path, data):
    # Always writes so build systems see a fresh timestamp.
    with open(path, "wb") as f:
        f.write(data)


if __name__ == "__main__":
    main()
