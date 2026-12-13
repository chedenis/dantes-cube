# Voxel light

Owner: WS1. Code: `engine/world/src/light.cpp`, API `dc/world/light.hpp`.

## Model

Two channels, 0..15 each, packed `sky << 4 | block` per voxel.

- **Sky light**: 15 in every non-opaque voxel of a column open to the sky, down
  to the first opaque voxel. From there it spreads sideways and down at -1 per step.
  A cave with a hole gets a fading cone of daylight; a sealed cave gets none.
- **Block light**: blocks with `BlockDesc::lightEmission > 0` (torches, lava,
  glowstone-likes) emit their level and spread at -1 per step. Opaque emitters
  (lava) shine into their neighbours.
- Opaque voxels hold 0 in both channels. Non-opaque blocks (glass, leaves,
  water) pass light at the normal -1 per step.

The renderer turns sky light into daylight scaled by the depth band at the camera,
so the same sky level 15 is bright at the surface and dim at depth. Block light is
a warm colour that does not depend on depth.

## Pipeline

1. `gatherLightRegion(world, chunk)`: copies a 64^3 block region, which is the
   chunk plus a 16-voxel margin. It also scans up to 16 chunks above for
   roofs (`skyOpen` per column). An unloaded chunk above counts as open sky.
2. `computeNeighborhoodLight(region, registry, out)`: runs a bucketed flood fill
   for both channels and writes the 34^3 `ChunkNeighborhood::light`.
3. The mesher bakes it per vertex (`PackedVertex` sky shadow in bits 23..26, block
   light in bits 27..30). Each vertex averages the air-side voxels, the same way
   as AO.

Light reaches at most 15 voxels, so a 16-voxel margin is exact. The brute-force
reference test checks this over a 96^3 world.

## Invalidation

A block edit changes light up to 15 voxels away. Re-light and re-mesh every chunk
whose box lies within 15 voxels of the edit. When the edit opens or closes a sky
column, also re-light the chunks below in that column, down to the next roof.

## Cost (Release, Clang, this container)

| bench | time |
|---|---|
| BM_ComputeLightSurface | ~1.1 ms |
| BM_ComputeLightLavaCaves | ~1.8 ms |
| BM_GatherLightRegion | ~0.4 ms |

This runs on meshing workers, so it is not on the frame. A planned follow-up
keeps lit regions per chunk and updates them incrementally.
