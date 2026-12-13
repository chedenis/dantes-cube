# Block textures

Original pixel art, 32x32 texels per 1 m voxel face, generated procedurally and
committed as PNGs.

![Overworld](images/block_textures_overworld.png)
![Every layer](images/block_textures_sheet.png)
![The descent](images/block_textures_descent.png)

## Files

| Path | What |
| --- | --- |
| `game/assets/textures/blocks/<stem>.png` | Source art, one tileable 32x32 RGBA PNG per texture stem. Hand edits welcome. |
| `game/assets/textures/blocks/textures.json` | Layer order and each block's six face textures. |
| `tools/texgen/gen_block_textures.py` | Procedural generator (stdlib only, deterministic per stem). |
| `tools/texgen/pack_block_textures.py` | Build step: validates and packs. |
| `tools/texgen/preview_block_textures.py` | Preview sheets above (needs Pillow). |

## Build step

The `block_textures` CMake target (a dependency of `dantes_cube` and `dc_tests`)
runs the packer with Python 3 and writes to `bin/assets/textures/blocks/`:

* `<stem>.png` copies, which is what `Renderer::loadBlockTextures(registry.textureNames(), dir)` reads today.
* `block_textures.dcta`: every layer plus the full mip chain in one file, ready
  for a single staging-buffer upload into a `VK_IMAGE_VIEW_TYPE_2D_ARRAY`.
* `block_textures.json`: manifest (layer -> stem, block name -> six face layers).

### DCTA v1 (little endian)

```
char[4] "DCTA"; u32 version = 1; u32 width; u32 height;
u32 layerCount; u32 mipCount; u32 format   // 1 = RGBA8 sRGB (VK_FORMAT_R8G8B8A8_SRGB)
layerCount x { u16 byteLength; UTF-8 stem }
zero padding to a multiple of 4
for each mip (largest first), for each layer: width_m * height_m * 4 bytes, rows top to bottom
```

Mips are alpha-weighted 2x2 box filters in linear light, down to 1x1. Sample
with nearest magnification to keep the pixel-art look.

## Layer order

`layers` in `textures.json` must match `BlockRegistry::textureNames()`, which
interns stems in registration order: `world::registerCoreBlocks()`, then
`game::registerSurfaceBlocks()` (`game/content/surface_blocks.cpp`: logs,
planks, leaves, gravel, clay, cobblestone), then
`worldgen::registerWorldgenBlocks()`. Then `TextureId` i is layer i and the mesher's
per-vertex layer needs no remapping. `tests/assets_test.cpp` checks this. Textures
that no block uses yet (plant sprites) go at the end.

Per-face variants: logs use bark on the sides and end grain (`*_log_top`) on
the top and bottom. `grass` uses `grass_side`/`grass_top`/`dirt`. `deepstone`
uses `deepstone_top` (no horizontal strata) on its top and bottom faces, so
stacked deepstone doesn't show stripes (worldgen registers it that way in #7).

## Adding or changing a texture

1. Add a generator function to `gen_block_textures.py` (or paint the PNG by hand).
2. Add the stem to `layers` in registry order and the block to `blocks`.
3. `python3 tools/texgen/gen_block_textures.py <stem>` and
   `python3 tools/texgen/preview_block_textures.py docs/images`.
4. Build; the packer fails on missing files, wrong sizes or unknown face stems.

## Cutout textures

`oak_leaves`, `pine_needles`, `tall_grass` and the flowers have fully
transparent texels (alpha 0). Leaf blocks are registered `opaque = false` so
their neighbours keep their faces; the renderer should alpha-test them (discard
below 0.5). `tall_grass`, `flower_red` and `flower_gold` are cross-sprite
textures with no block yet, since the mesher only emits cube faces today.

## Painted textures (Ches's art)

`game/assets/textures/painted/` holds full-colour painted layers at 128x128,
made by Ches with Midjourney: `pine_log` (bark), `pine_log_top` (end grain,
square-cropped with a bark border), `pine_planks`, `gravel` and
`pine_needles` (cutout: the dark gaps between needle clusters are see-through). A second set adds `clay` and the town materials `slate_tiles`, `clay_tiles`,
`wood_shingles` and `plaster`. The town ones need the town block layers (PR 13);
until those are in the base set, `make_texture_source.py` skips them with a note.
A third set covers the common surface blocks and the descent: `grass_top`, `dirt`, `sand`, `stone`, `cobblestone`, `mossy_cobblestone`, `oak_log`, `oak_log_top`, `oak_planks`, `oak_leaves` (cutout), `stone_bricks`, `deepstone`, `obsidian`, `ash`, `hellrock` and `brimstone`. Grass and leaves are painted in their final greens, since painted layers are never tinted. `grass_side` is derived from the prepared `grass_top` and `dirt` (a wavy grass lip over dirt that tiles left to right). `oak_planks` is rolled like `slate_tiles` so the wrap edge falls mid-board.
`tools/texgen/prepare_painted.py` made them from the 1024px originals (kept in
the project files, `textures/painted-src/`): wrap-around resizing so the tiles
still meet at their edges, the log-end crop and the needle cutout.

They are not in the default build. To play with them, build a texture folder
and point the build at it (`DC_BLOCK_TEXTURE_SRC`, PR 28):

```
python3 tools/texgen/make_texture_source.py --out ../dantes-cube-local-textures/painted
cmake -B build -DDC_BLOCK_TEXTURE_SRC=../dantes-cube-local-textures/painted
```

The folder is the repo set scaled up to 128px (nearest neighbour), with the
painted layers in place of their pixel-art ones; painted layers are never
tinted and are listed under `painted` in its `textures.json`, which exempts
them from the packer's pixel-art palette check. Pass `--painted DIR` again to stack another painted folder on top
(later folders win). `ctest -R texgen.painted_source` checks the result.
