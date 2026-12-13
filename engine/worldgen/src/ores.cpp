// Ore veins: per chunk, a deterministic number of random-walk veins per ore
// type, depending only on (seed, chunk coord). Veins stay inside their chunk,
// so a chunk never depends on its neighbours, and they replace host rock only
// (never air, lava, soil or another ore).

#include <algorithm>
#include <cmath>

#include "internal.hpp"

namespace dc::worldgen::detail {

using namespace world;

namespace {

struct OreSpec {
    BlockId Palette::*block;
    i32 yMin, yMax;     // vein centre must fall in [yMin, yMax] (offsets from strata params, see below)
    f32 veinsPerChunk;  // expected veins per 32^3 chunk (before oreDensity)
    i32 sizeMin, sizeMax;
};

bool isHost(BlockId id, const Palette& p) {
    return id == p.stone || id == p.deepstone || id == p.hellrock || id == p.ash || id == p.brimstone || id == p.bone;
}

} // namespace

void placeOres(std::span<BlockId> blocks, ChunkCoord coord, u64 worldSeed, const GeneratorParams& P, const Palette& pal) {
    const ivec3 o = coord.origin();
    if (o.y > P.seaLevel + P.surfaceAmplitude)
        return;

    constexpr i32 kLow = -(1 << 30);
    const OreSpec specs[] = {
        {&Palette::coalOre, P.deepStart - 32, P.seaLevel + P.surfaceAmplitude, 7.0f, 6, 14},
        {&Palette::ironOre, P.deepStart * 5 / 2, P.seaLevel - 16, 5.0f, 4, 10},
        {&Palette::goldOre, P.hellStart, P.deepStart + 32, 2.0f, 3, 8},
        {&Palette::garnetOre, P.hellStart, (P.deepStart + P.hellStart) / 2, 1.0f, 2, 5},
        {&Palette::brimstone, kLow, P.hellStart, 4.0f, 8, 18},
        {&Palette::hellfireOre, kLow, P.hellStart - 8, 2.5f, 3, 8},
    };

    Rng rng{hashCombine(hashCombine(worldSeed, 0x0E5u), hashIvec3(coord.v.x, coord.v.y, coord.v.z))};
    for (const OreSpec& s : specs) {
        const BlockId ore = pal.*s.block;
        // Each ore draws the same number of random values whatever the chunk
        // holds, so adding an ore type never reshuffles the others.
        const f32 rate = s.veinsPerChunk * P.oreDensity;
        const f32 whole = std::floor(rate);
        const i32 count = static_cast<i32>(whole) + (rng.unit() < rate - whole ? 1 : 0);
        for (i32 v = 0; v < count; ++v) {
            ivec3 p{rng.range(1, kChunkSize - 2), rng.range(1, kChunkSize - 2), rng.range(1, kChunkSize - 2)};
            const i32 size = rng.range(s.sizeMin, s.sizeMax);
            const u64 walk = rng.next();
            const i32 y = o.y + p.y;
            if (y < s.yMin || y > s.yMax || ore == pal.stone || ore == pal.deepstone || ore == pal.hellrock)
                continue; // out of range, or the ore block is missing (fell back to host rock)
            Rng w{walk};
            for (i32 i = 0; i < size; ++i) {
                const u32 idx = localIndex(p);
                if (isHost(blocks[idx], pal) && blocks[idx] != ore)
                    blocks[idx] = ore;
                const u64 r = w.next();
                const i32 axis = static_cast<i32>(r % 3);
                const i32 dir = (r >> 8) & 1 ? 1 : -1;
                p[axis] = std::clamp(p[axis] + dir, 0, kChunkSize - 1);
            }
        }
    }
}

} // namespace dc::worldgen::detail
