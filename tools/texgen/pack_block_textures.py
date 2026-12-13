#!/usr/bin/env python3
"""Build step: pack the block textures into an array-ready file.

Reads <src>/textures.json and one <stem>.png per layer, checks them, and
writes into <out>:

  block_textures.dcta   all layers and their mip chain in one file (format below)
  block_textures.json   manifest: layer -> stem, block name -> per-face layers
  <stem>.png            copies, for Renderer::loadBlockTextures(names, dir);
                        tinted layers come out with their default tint applied

DCTA v2 (little endian):
  char[4] magic "DCTA"; u32 version = 2; u32 width; u32 height;
  u32 layerCount; u32 mipCount; u32 format (1 = RGBA8 sRGB);
  layerCount names, each u16 byteLength + UTF-8 bytes; pad to 4 bytes;
  layerCount x LayerInfo { u8 flags; u8 tint; u8 variantCount; u8 pad;
                           u32 firstVariant }   flags: 1 tinted, 2 tint mask
                           in alpha, 4 cutout, 8 may rotate, 16 translucent
                           (alpha blended: water); tint indexes
                           the tint table; variants index the variant table;
  u32 tintCount; tintCount x { u8 r, g, b, mid }  (out = texel * rgb / mid);
  u32 variantCount; variantCount x { u16 layer; u16 weight };
  then for each mip level (largest first), for each layer: w*h*4 bytes RGBA,
  rows top to bottom. Mips are 2x2 box filters in linear light, alpha-weighted
  for cutouts; tint-mask layers average colour and mask separately.

Checks: every layer is size x size; every texel uses palette.json's ramps (except
layers listed under 'painted', which are full-colour painted art, and every layer
when palette.json has no ramps: a local DC_BLOCK_TEXTURE_SRC folder); only
'cutout' layers have see-through texels and only 'translucent' ones partial
alpha (no X-ray); every face, tint,
variant and flag names a real layer.

Standard library only, so it runs anywhere CMake finds Python 3.
"""

import argparse
import json
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngio import read_png, write_png  # noqa: E402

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


def downsample(px, weighted=True):
    h, w = len(px) // 2, len(px[0]) // 2
    out = []
    for y in range(h):
        row = []
        for x in range(w):
            quad = (px[2 * y][2 * x], px[2 * y][2 * x + 1], px[2 * y + 1][2 * x], px[2 * y + 1][2 * x + 1])
            asum = sum(p[3] for p in quad)
            if not weighted:
                row.append(tuple(linear_to_srgb(sum(LUT[p[i]] for p in quad) / 4) for i in range(3))
                           + (int(round(asum / 4)),))
                continue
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

    flags_by = {}
    for key, bit in (("tint", 1), ("tintMask", 2), ("cutout", 4), ("rotate", 8), ("translucent", 16)):
        for stem in spec.get(key, []):
            if stem not in index:
                fail(f"'{key}' names unknown layer '{stem}'")
            flags_by[stem] = flags_by.get(stem, 0) | bit
    tint_names = sorted(set(spec.get("tint", {}).values()))
    palette_path = os.path.join(args.src, "palette.json")
    # The repo's palette.json lists colour ramps and every texel must use them. A
    # local folder outside the repo (DC_BLOCK_TEXTURE_SRC, e.g. painted textures)
    # may leave out "ramps" (keeping only "tints"), or palette.json entirely if it
    # uses no tints, to skip that check.
    pal = None
    if os.path.exists(palette_path):
        with open(palette_path, encoding="utf-8") as f:
            pal = json.load(f)
    allowed = None if pal is None or "ramps" not in pal else {
        tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) for r in pal["ramps"].values() for c in r}
    tints = []
    for t in tint_names:
        if pal is None:
            fail(f"tint '{t}' needs palette.json for its default colour")
        if t not in pal["tints"]:
            fail(f"tint '{t}' has no default colour in palette.json")
        c = pal["tints"][t]
        tints.append(tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) + (int(pal.get("tintMid", 153)),))
    variant_table = []
    variant_of = {}
    for base, entries in spec.get("variants", {}).items():
        if base not in index:
            fail(f"'variants' names unknown layer '{base}'")
        variant_of[base] = (len(variant_table), len(entries))
        for e in entries:
            if e["stem"] not in index:
                fail(f"variant '{e['stem']}' of '{base}' is not in 'layers'")
            variant_table.append((index[e["stem"]], int(e["weight"])))

    painted = set(spec.get("painted", []))  # full-colour painted layers (make_texture_source.py)
    for stem, px in zip(layers, images):
        flags = flags_by.get(stem, 0)
        for row in px:
            for p in row:
                if p[3] == 0 and flags & 2 == 0:
                    if flags & 4 == 0:
                        fail(f"{stem}.png has see-through texels but is not listed in 'cutout'")
                    continue
                if p[3] not in (0, 255) and flags & 16 == 0:
                    fail(f"{stem}.png has partial alpha {p[3]}; use 0 or 255")
                if allowed is not None and stem not in painted and tuple(p[:3]) not in allowed:
                    fail(f"{stem}.png uses #{p[0]:02x}{p[1]:02x}{p[2]:02x}, which is not in palette.json")

    stray = sorted(f[:-4] for f in os.listdir(args.src) if f.endswith(".png") and f[:-4] not in index)
    for stem in stray:
        print(f"pack_block_textures: warning: {stem}.png is not listed in 'layers' and is skipped")

    mips = [images]
    while len(mips[-1][0]) > 1:
        mips.append([downsample(px, flags_by.get(stem, 0) & 2 == 0) for stem, px in zip(layers, mips[-1])])

    os.makedirs(args.out, exist_ok=True)
    blob = bytearray(b"DCTA")
    blob += struct.pack("<6I", 2, size, size, len(layers), len(mips), FORMAT_RGBA8_SRGB)
    for stem in layers:
        name = stem.encode("utf-8")
        blob += struct.pack("<H", len(name)) + name
    blob += b"\0" * (-len(blob) % 4)
    tint_index = {t: i for i, t in enumerate(tint_names)}
    for stem in layers:
        first, count = variant_of.get(stem, (0, 0))
        tint = tint_index.get(spec.get("tint", {}).get(stem), 0)
        blob += struct.pack("<BBBBI", flags_by.get(stem, 0), tint, count, 0, first)
    blob += struct.pack("<I", len(tints))
    for t in tints:
        blob += bytes(t)
    blob += struct.pack("<I", len(variant_table))
    for layer, weight in variant_table:
        blob += struct.pack("<HH", layer, weight)
    for level in mips:
        for px in level:
            for row in px:
                for p in row:
                    blob += bytes(p)
    _write(os.path.join(args.out, "block_textures.dcta"), bytes(blob))

    manifest = {
        "format": "DCTA",
        "version": 2,
        "file": "block_textures.dcta",
        "width": size,
        "height": size,
        "mipLevels": len(mips),
        "layers": [dict({"layer": i, "stem": s, "png": s + ".png"},
                        **({"tint": spec["tint"][s]} if s in spec.get("tint", {}) else {}),
                        **({"tintMask": True} if flags_by.get(s, 0) & 2 else {}),
                        **({"cutout": True} if flags_by.get(s, 0) & 4 else {}),
                        **({"rotate": True} if flags_by.get(s, 0) & 8 else {}),
                        **({"translucent": True} if flags_by.get(s, 0) & 16 else {}),
                        **({"variants": [{"layer": index[e["stem"]], "weight": e["weight"]}
                                         for e in spec["variants"][s]]} if s in spec.get("variants", {}) else {}))
                   for i, s in enumerate(layers)],
        "tints": {t: {"rgb": "%02x%02x%02x" % c[:3], "mid": c[3]} for t, c in zip(tint_names, tints)},
        "blocks": {name: {"faces": faces} for name, faces in blocks.items()},
        "faceOrder": ["+X", "-X", "+Y", "-Y", "+Z", "-Z"],
    }
    _write(os.path.join(args.out, "block_textures.json"),
                      (json.dumps(manifest, indent=2) + "\n").encode("utf-8"))

    # The PNG copies serve loaders that read one PNG per layer and know nothing
    # of tints (Renderer::loadBlockTextures): tinted layers are written with
    # their default tint applied, so they show the intended colours there too.
    for stem, px in zip(layers, images):
        dst = os.path.join(args.out, stem + ".png")
        tint = spec.get("tint", {}).get(stem)
        if not tint:
            shutil.copyfile(os.path.join(args.src, stem + ".png"), dst)
            continue
        rgb = tints[tint_index[tint]]
        masked = flags_by.get(stem, 0) & 2
        out = []
        for row in px:
            orow = []
            for p in row:
                if masked and p[3] == 0:
                    orow.append((p[0], p[1], p[2], 255))
                elif p[3] == 0:
                    orow.append(p)
                else:
                    orow.append(tuple(min(255, p[i] * rgb[i] // rgb[3]) for i in range(3))
                                + (255 if masked else p[3],))
            out.append(orow)
        write_png(dst, out)

    print(f"pack_block_textures: {len(layers)} layers, {size}x{size}, {len(mips)} mips, {len(blob)} bytes")


def _write(path, data):
    # Always writes so build systems see a fresh timestamp.
    with open(path, "wb") as f:
        f.write(data)


if __name__ == "__main__":
    main()
