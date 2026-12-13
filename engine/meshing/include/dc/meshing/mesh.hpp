#pragma once
// Output of meshing one chunk (frozen).
//
// Geometry is quads: 4 vertices per quad, no index buffer of its own. The
// renderer draws with one shared static index buffer (0,1,2, 2,3,0 per quad),
// which halves upload size. Quads are sorted by face direction so the renderer
// can skip whole face groups that point away from the camera.
//
// Vertex winding: counter-clockwise seen from outside the face.

#include <array>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/meshing/vertex.hpp"
#include "dc/world/coords.hpp"

namespace dc::meshing {

struct MeshData {
    world::ChunkCoord coord;
    // Opaque geometry, grouped by face: all PosX quads, then NegX, ... (Face order).
    std::vector<PackedVertex> vertices;
    // Number of quads in each face group (sum * 4 == vertices.size()).
    std::array<u32, world::kFaceCount> faceQuadCounts{};
    // Chunk revision this mesh was built from (ChunkData::revision of the centre chunk).
    u32 sourceRevision = 0;

    u32 quadCount() const {
        u32 n = 0;
        for (u32 c : faceQuadCounts)
            n += c;
        return n;
    }
    bool empty() const { return vertices.empty(); }
    // First quad of a face group.
    u32 faceFirstQuad(world::Face f) const {
        u32 n = 0;
        for (u32 i = 0; i < static_cast<u32>(f); ++i)
            n += faceQuadCounts[i];
        return n;
    }
};

} // namespace dc::meshing
