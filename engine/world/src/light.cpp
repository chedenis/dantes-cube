// Voxel light. TODO(WS1): real sky + block light propagation lands with the
// lighting PR; until then every voxel reads full sky light, as before light existed.

#include "dc/world/light.hpp"

#include "dc/world/world.hpp"

namespace dc::world {

LightRegion gatherLightRegion(const World&, ChunkCoord c, u32) {
    LightRegion r;
    r.coord = c;
    return r; // TODO(WS1)
}

void computeNeighborhoodLight(const LightRegion&, const BlockRegistry&, std::vector<u8>& out) {
    out.assign(ChunkNeighborhood::kVolume, packLight(kMaxLight, 0)); // TODO(WS1)
}

} // namespace dc::world
