#pragma once
// Depth showcase for the atmosphere and voxel light: small sites at the
// surface, in the shallows (daylight down a shaft), stone caves, the deep
// (lava) and hell, built as real voxels, lit with dc/world/light.hpp and
// meshed with a simple per-face reference mesher that bakes AO and light.
// Used by dc_render_demo --scene depths, the renderer tests and screenshots.
//
// The reference mesher is not the game mesher (WS3 owns that); it shows the
// expected per-vertex light: each corner averages the non-opaque voxels on
// the face's air side (the same four voxels as AO).

#include <memory>
#include <string_view>
#include <vector>

#include "dc/meshing/mesh.hpp"
#include "dc/render/view.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"

namespace dc::render {

// One face per visible voxel side, AO and light per corner, unit UVs.
meshing::MeshData meshChunkReference(const world::ChunkNeighborhood& nb, const world::BlockRegistry& reg);

struct LitSceneBlocks {
    world::BlockId stone, dirt, grass, sand, hellrock, planks, deepstone, obsidian, lava, lamp, log, leaves;
};

// Registers the blocks the showcase needs (core blocks plus a few) in reg.
LitSceneBlocks registerLitSceneBlocks(world::BlockRegistry& reg);

struct LitSite {
    std::string_view name; // surface, shallows, stone, deep, hell
    vec3 eye;              // camera position
    vec3 target;           // camera look-at
};

struct LitScene {
    std::vector<meshing::MeshData> chunks;
    std::vector<LitSite> sites;
    u64 quads = 0;
};

LitScene buildLitScene(const world::BlockRegistry& reg, const LitSceneBlocks& b);

} // namespace dc::render
