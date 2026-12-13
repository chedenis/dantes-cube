#pragma once
// Deterministic chunk neighbourhoods for meshing tests, benchmarks and the
// CI time budget. Header-only so tests/ and benchmarks/ share one copy.
//
// "Realistic" chunks use a small value-noise terrain (rolling hills, dirt and
// grass on top, sand near sea level, cave tunnels underground) rather than the
// WS0 flat generator, so the mesher sees the kind of ragged surfaces and holes
// real terrain gives it. WS5's generator can replace these once it lands.

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"

#include <cmath>

namespace dc::fixtures {

inline u32 hash3(i32 x, i32 y, i32 z, u32 seed) {
    u32 h = seed * 0x9E3779B1u;
    h ^= static_cast<u32>(x) * 0x85EBCA77u;
    h = (h << 13) | (h >> 19);
    h ^= static_cast<u32>(y) * 0xC2B2AE3Du;
    h = (h << 17) | (h >> 15);
    h ^= static_cast<u32>(z) * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

inline f32 hashUnit(i32 x, i32 y, i32 z, u32 seed) {
    return static_cast<f32>(hash3(x, y, z, seed) >> 8) * (1.0f / 16777216.0f);
}

// Trilinear value noise in [0, 1) with the given cell size.
inline f32 valueNoise(f32 x, f32 y, f32 z, f32 cell, u32 seed) {
    const f32 fx = x / cell, fy = y / cell, fz = z / cell;
    const i32 x0 = static_cast<i32>(std::floor(fx)), y0 = static_cast<i32>(std::floor(fy)),
              z0 = static_cast<i32>(std::floor(fz));
    auto smooth = [](f32 t) { return t * t * (3.0f - 2.0f * t); };
    const f32 tx = smooth(fx - static_cast<f32>(x0)), ty = smooth(fy - static_cast<f32>(y0)),
              tz = smooth(fz - static_cast<f32>(z0));
    auto lerp = [](f32 a, f32 b, f32 t) { return a + (b - a) * t; };
    auto h = [&](i32 dx, i32 dy, i32 dz) { return hashUnit(x0 + dx, y0 + dy, z0 + dz, seed); };
    const f32 c00 = lerp(h(0, 0, 0), h(1, 0, 0), tx), c10 = lerp(h(0, 1, 0), h(1, 1, 0), tx);
    const f32 c01 = lerp(h(0, 0, 1), h(1, 0, 1), tx), c11 = lerp(h(0, 1, 1), h(1, 1, 1), tx);
    return lerp(lerp(c00, c10, ty), lerp(c01, c11, ty), tz);
}

// Every voxel of the 34^3 neighbourhood independently picks one of `ids`
// (index 0 with probability 1 - density, the rest uniformly). Worst case for
// greedy merging.
inline world::ChunkNeighborhood randomNeighborhood(u32 seed, f32 density, const world::BlockId* ids,
                                                   u32 idCount) {
    world::ChunkNeighborhood n;
    for (i32 y = -1; y <= world::kChunkSize; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x) {
                const f32 r = hashUnit(x, y, z, seed);
                world::BlockId id = world::kAir;
                if (r < density && idCount > 1)
                    id = ids[1 + hash3(x, y, z, seed ^ 0xABCDu) % (idCount - 1)];
                n.set(x, y, z, id);
            }
    return n;
}

struct TerrainParams {
    u32 seed = 1337;
    i32 seaLevel = 16; // chunk (0,0,0) holds the surface
    f32 hillHeight = 14.0f;
    bool caves = true;
};

// World-space terrain sample used to fill neighbourhoods.
inline world::BlockId terrainBlock(const world::CoreBlocks& b, i32 wx, i32 wy, i32 wz,
                                   const TerrainParams& p) {
    const f32 fx = static_cast<f32>(wx), fz = static_cast<f32>(wz);
    const f32 hills =
        valueNoise(fx, 0.0f, fz, 24.0f, p.seed) * 0.7f + valueNoise(fx, 0.0f, fz, 7.0f, p.seed + 1) * 0.3f;
    const i32 surface = p.seaLevel + static_cast<i32>(std::floor((hills - 0.5f) * 2.0f * p.hillHeight));
    if (wy > surface)
        return world::kAir;
    if (p.caves && wy < surface - 3) {
        const f32 cave = valueNoise(fx, static_cast<f32>(wy), fz, 9.0f, p.seed + 7);
        if (cave > 0.68f)
            return world::kAir;
    }
    if (wy == surface)
        return surface <= p.seaLevel - 2 ? b.sand : b.grass;
    if (wy >= surface - 3)
        return surface <= p.seaLevel - 2 ? b.sand : b.dirt;
    if (hashUnit(wx, wy, wz, p.seed + 3) < 0.02f)
        return b.hellrock; // ore-like speckles with their own texture
    return b.stone;
}

inline world::ChunkNeighborhood terrainNeighborhood(const world::CoreBlocks& b, world::ChunkCoord coord,
                                                    const TerrainParams& p = {}) {
    world::ChunkNeighborhood n;
    n.coord = coord;
    const ivec3 o = coord.origin();
    for (i32 y = -1; y <= world::kChunkSize; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                n.set(x, y, z, terrainBlock(b, o.x + x, o.y + y, o.z + z, p));
    return n;
}

} // namespace dc::fixtures
