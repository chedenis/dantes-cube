# Renderer (WS1)

Vulkan 1.3 via volk, vk-bootstrap and VMA. Public interface:
`engine/render/include/dc/render/` (frozen). Everything else is in
`engine/render/src/`.

## Frame

One graphics queue, one command buffer per frame, `framesInFlight` frames.

1. **Uploads.** `upload()` copies the mesh into a per-frame staging buffer and
   records a copy into the **mesh arena** (one storage buffer, default 512 MiB);
   dirty chunk-table entries are copied too. Consecutive regions are merged.
   If staging (32 MiB per frame) fills up, the renderer flushes synchronously:
   a stall that only bulk loads, like the first world load, should hit.
2. **Clear** colour and depth for the whole target.
3. **Per view** (1 to 4, each in its own viewport):
   - *Early cull* (compute, one thread per chunk slot): chunks visible last
     frame that pass the frustum + view-distance test emit one
     `VkDrawIndexedIndirectCommand` per face group that can face the camera.
   - *Draw* with one `vkCmdDrawIndexedIndirectCount`.
   - *HiZ*: build a depth pyramid for this view from its depth.
   - *Late cull*: every chunk in the frustum is tested against the pyramid; the
     result is next frame's visibility; newly visible chunks are drawn now.
4. Debug lines, highlight box and crosshair per view; copy counters for stats;
   present (window) or keep for `readback()` (offscreen).

Occlusion culling is conservative: the tests check that a frame with it on is
pixel-identical to a frame with it off.

## Data

- **Chunk mesh arena**: `RangeAllocator` (power-of-two bins, address-ordered
  coalescing, preallocated nodes: no heap allocation per upload) hands out
  ranges in quads (32 bytes = 4 × `PackedVertex`).
- **Chunk table**: `ChunkTable` maps `ChunkCoord` → slot (open addressing,
  backward-shift delete). The GPU copy holds origin, first quad and the six
  face-group quad counts (48 bytes per slot).
- **Vertices** are pulled in the vertex shader from the arena; `firstInstance`
  carries the slot. One static index buffer (0,1,2, 2,3,0 per quad) serves all draws.
- **Camera-relative**: chunk origins are integers; the camera is split into an
  integer voxel and a fraction; the GPU view matrix is rotation only. Precision
  does not degrade at any depth.
- **Textures**: one `R8G8B8A8_SRGB` 2D array with mips, layer = `TextureId`,
  loaded from `<dir>/<name>.png`. Missing or mis-sized files become a magenta
  checkerboard. Nearest magnification, linear mips.

## Conventions the renderer relies on

- `View::projMatrix` is already Vulkan clip space with Y flipped (as
  `FirstPersonCamera::projectionMatrix` does), depth 0..1. Reverse-Z is
  detected per view and handled (depth compare, clear, HiZ reduction).
- Front faces are counter-clockwise seen from outside (`dc/meshing/mesh.hpp`).
- Up to 4 views per frame (`kMaxViews`); extra views are ignored.

## Atmosphere and light

The camera's height picks the look from a table of **depth bands**
(`src/atmosphere.cpp`, `defaultDepthBands()`): surface, shallows, stone, deep,
hell gate, hell, deep hell. It goes from a bright, warm, saturated surface to
red-black murk in hell. Each band sets:

- sky zenith and horizon colours and how much sky shows;
- sun colour and disk, plus a *daylight* scale for voxel sky light;
- ambient floor light and torch/lava light colour;
- fog colour, start and density;
- grade: tint, saturation, contrast, exposure and vignette.

The camera blends the two bands around it with a smoothstep, per view, so
split-screen players at different depths each get their own look.
`RendererInternal::setDepthBands()` swaps the table; tests use
`neutralAtmosphere()` for predictable shading.

Per view, the first chunk pass draws a full-screen **sky** triangle, with no
depth test and no depth write. Chunk fragments then shade as:

```
light = ambient + sunColour * daylight * curve(sky) * faceShade
              + blockColour * curve(block) * torchFaceShade * (1 - 0.5 * daylightLuma)
colour = grade(fog(albedo * AO * light))
```

`curve(l)` is about 0.82 per level below 15. The sky and block levels come from
`PackedVertex` (`dc/world/light.hpp`, `docs/lighting.md`). Fog takes the sky's
colour in the view direction, so surface haze matches the sky and underground
haze is the band's murk. Fog always completes at the view distance, so culled
chunks never pop.

![Depth bands from the surface to hell](images/depth-bands.jpg)

`dc_render_demo --scene depths [--site surface|shallows|stone|deep|hell|all]`
builds one small site per band (`src/lit_scene.*`) from real voxels. Each site
is lit by the light propagation and meshed by a simple per-face reference
mesher that bakes AO and light. It writes one PNG per site.

## Block textures

`loadBlockTextures(names, dir)` uses `dir/block_textures.dcta` when it holds
every name. The pack's layers are reordered to the registry's texture ids, and
its other layers (variants) go after them. It falls back to `<name>.png`
files. The pack's per-layer metadata (`src/texture_pack.*`, format in
`docs/textures.md`) goes to two storage buffers, and `chunk.frag` applies it
per texel:

- **Variant:** the voxel cell plus the face is hashed, and a weighted variant
  layer is picked.
- **Rotate:** the in-voxel UV turns by `(hash >> 8) & 3` quarter turns.
- **Tint:** `rgb *= tint / mid` (linear). Tint-mask layers (`grass_side`) mix
  by alpha and stay opaque.
- **Cutout:** discard when alpha < 0.5.

Sampling uses `textureGrad` with the continuous UV's derivatives, so mips don't
break at voxel edges. Magnification is nearest. The PNG path has no metadata,
and it fills see-through texels with a dark shade of the texture's colour,
keeping alpha.

## Internals for tools and tests

`src/render_internal.hpp` (`RendererInternal`) adds what the frozen header does
not have yet: offscreen rendering + `readback()`, debug lines/boxes,
occlusion on/off, chunk-bounds overlay, per-view cull stats and a validation
message counter. Debug lines are a candidate for the public header (separate
PR).

`dc_render_demo` draws the hard-coded 10,000-chunk test world
(`src/test_scene.*`: 25 × 16 × 25 chunks, terrain on top, a sealed cave in
every chunk below) and writes a PNG:

```
dc_render_demo [--out shot.png] [--size 1280x720] [--views 1..4] [--frames N]
               [--camera overview|ground|cave|deep] [--no-occlusion] [--bounds] [--validation]
```

The GPU tests and the demo run anywhere with a Vulkan 1.3 driver, including
Mesa's software rasteriser (lavapipe), which Linux CI uses. Validation (with
synchronization validation) is on in the tests when the layers are installed.

## Not done yet

- Window path (swapchain, resize, present) is written but untested until the
  SDL3 window from WS4 lands; the offscreen path is what the tests cover.
- Transparent/cutout blocks; a day/night cycle (the sun is fixed mid-afternoon).
- GPU-driven LOD for distant chunks; per-view HiZ is rebuilt every frame.
