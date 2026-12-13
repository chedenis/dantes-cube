// WS0 stub: returns an empty mesh. WS3 implements greedy meshing with AO here.

#include "dc/meshing/mesher.hpp"

#include "dc/core/profile.hpp"

namespace dc::meshing {

MeshData meshChunk(const world::ChunkNeighborhood& neighborhood, const world::BlockRegistry& registry,
                   const MeshOptions& options) {
    DC_PROFILE_ZONE();
    (void)registry;
    (void)options;
    MeshData mesh;
    mesh.coord = neighborhood.coord;
    mesh.sourceRevision = neighborhood.centerRevision;
    return mesh; // TODO(WS3)
}

} // namespace dc::meshing
