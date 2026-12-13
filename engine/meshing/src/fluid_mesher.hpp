#pragma once
// Private to dc::meshing: fluid surface quads for MeshData::translucentVertices.

#include <vector>

#include "dc/meshing/vertex.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"

namespace dc::meshing::detail {

// Appends the water and lava surfaces of the centre chunk: tops at the fluid
// height (corners averaged with the neighbouring cells, so slopes join up),
// sides and bottoms where the fluid meets non-opaque space of another kind.
// Waterlogged plants count as full water cells.
void meshFluids(const world::ChunkNeighborhood& n, const world::BlockRegistry& registry,
                std::vector<PackedVertex>& out);

} // namespace dc::meshing::detail
