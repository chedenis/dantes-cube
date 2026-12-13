#pragma once
// Hard-coded test world for the renderer: a 25 x 16 x 25 block of 10,000
// chunks, all non-empty. The top layer is rolling grass terrain; every chunk
// below holds a sealed cave room (with a pillar), so a camera above ground
// sees almost none of them: the occlusion culling workload.
//
// Meshes are built analytically (no voxel data, no WS3 mesher), with
// greedy-style quads, CCW winding seen from outside and PackedVertex layout.

#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "dc/meshing/mesh.hpp"
#include "dc/render/view.hpp"
#include "dc/world/block.hpp"

namespace dc::render {

struct TestSceneTextures {
    world::TextureId grassTop = 0, grassSide = 0, dirt = 0, stone = 0, hellrock = 0, sand = 0;
};

struct TestSceneDesc {
    i32 chunksX = 25;
    i32 chunksY = 16; // surface layer at chunk y = 0, caves below
    i32 chunksZ = 25;
    TestSceneTextures textures;
};

struct TestScene {
    std::vector<meshing::MeshData> chunks;
    u64 quads = 0;
    ivec3 minChunk{0};
    ivec3 maxChunk{0}; // inclusive
};

TestScene buildTestScene(const TestSceneDesc& desc);

// Terrain height (world y of the top surface, exclusive) at a column.
i32 testSceneHeight(i32 x, i32 z);

// World-space centre of the cave room in a chunk (camera placement in tests).
vec3 testSceneCaveCenter(world::ChunkCoord c);

// Camera looking from eye to target (same conventions as the client camera:
// 70 degree vertical FOV, Y flipped for Vulkan, depth 0..1).
View makeLookAtView(vec3 eye, vec3 target, const Viewport& vp, uvec2 targetSize, f32 viewDistance = 512.0f);

// Writes procedural 16x16 pixel-art PNGs for the core block textures (and a
// generic pattern for any other name) so demos and tests exercise the loader.
bool writeTestTextures(const std::filesystem::path& dir, std::span<const std::string> names);

} // namespace dc::render
