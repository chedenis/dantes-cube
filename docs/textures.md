# Block textures

Original pixel art, 32x32 texels per 1 m voxel face, generated procedurally and
committed as PNGs.

Art direction (Ches, 2026-12-13): cute and bright on the overworld, getting
progressively darker the deeper you dig. `tone()` in the generator applies one
of four depth bands to each palette: `CUTE` (surface), `WORKED` (town
materials), `STONY` (stone layer) and `GRIM` (deep and hell). The gloomy
blackwood and slate town style is meant for deeper or later settlements.

![Overworld](images/block_textures_overworld.png)
![Town styles](images/block_textures_town.png)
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
planks, leaves, gravel, clay, cobblestone), `game::registerTownBlocks()`
(`game/content/town_blocks.cpp`: masonry, plaster, timber frame, roofs, worked
wood, glass, iron bars, lanterns, torch, props, cloth), then
`worldgen::registerWorldgenBlocks()`, then the shaped blocks (plants, ladder). Then `TextureId` i is layer i and the mesher's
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
below 0.5). `glass`, `iron_bars`, `lantern`, `soul_lantern`, `torch` and `bell` are
cutout too. `tall_grass`, `flower_red`, `flower_gold` and `ladder` are
registered by the shaped-blocks work; `door_bottom`, `door_top` and `trapdoor`
have no block yet and sit at the end of the layer list.
