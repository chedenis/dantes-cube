#pragma once
// Chunk mesher (frozen interface). A pure function: safe to call from any
// worker thread with no locks, because it only reads its arguments.

#include "dc/meshing/mesh.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"

namespace dc::meshing {

struct MeshOptions {
    bool greedy = true;           // merge coplanar faces with equal texture and AO
    bool ambientOcclusion = true; // per-vertex AO from the 3 neighbours of each corner
};

// Builds the mesh for neighborhood.coord: opaque geometry in `vertices` and
// fluid surfaces in `translucentVertices`. Faces between two opaque
// blocks are culled; faces on the chunk border use the one-voxel border.
MeshData meshChunk(const world::ChunkNeighborhood& neighborhood, const world::BlockRegistry& registry,
                   const MeshOptions& options = {});

} // namespace dc::meshing
