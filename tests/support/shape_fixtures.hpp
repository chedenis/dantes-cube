#pragma once
// Shaped-block fixtures for benchmarks and the meshing budget: a registry with
// stairs/slab/ladder/fence/plant families, and a terrain chunk decorated with
// them like a village (about one surface column in five gets a shaped block).

#include "dc/world/shapes.hpp"
#include "support/meshing_fixtures.hpp"

#include <array>

namespace dc::fixtures {

struct ShapeIds {
    std::array<world::BlockId, 5> ids{};
};

inline ShapeIds addShapeFamilies(world::BlockRegistry& reg) {
    auto add = [&](const char* name, const char* tex, world::BlockShape shape, bool solid = true) {
        world::BlockDesc d = world::BlockDesc::uniform(name, tex);
        d.shape = shape;
        d.solid = solid;
        return world::addShapedFamily(reg, d);
    };
    ShapeIds s;
    s.ids = {add("bench_stairs", "stone", world::BlockShape::Stairs),
             add("bench_slab", "stone", world::BlockShape::Slab),
             add("bench_fence", "stone", world::BlockShape::Fence),
             add("bench_ladder", "stone", world::BlockShape::Ladder),
             add("bench_grass", "grass_top", world::BlockShape::Cross, false)};
    return s;
}

inline world::ChunkNeighborhood villageNeighborhood(const world::BlockRegistry& reg, const world::CoreBlocks& b,
                                                    const ShapeIds& s, world::ChunkCoord coord) {
    world::ChunkNeighborhood n = terrainNeighborhood(b, coord);
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x) {
            if ((x * 7 + z * 13) % 5 != 0)
                continue;
            for (i32 y = world::kChunkSize - 2; y >= 0; --y) {
                if (n.at(x, y, z) == world::kAir)
                    continue;
                const u32 k = static_cast<u32>(x + z) % 5;
                world::BlockId id = s.ids[k];
                if (k == 0 || k == 3) // vary the orientation of stairs and ladders
                    id = world::shapedVariant(reg, id, static_cast<world::Facing>(static_cast<u32>(x) % 4));
                n.set(x, y + 1, z, id);
                break;
            }
        }
    return n;
}

} // namespace dc::fixtures
