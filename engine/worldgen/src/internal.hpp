#pragma once
// Private to dc::worldgen: shared by generator.cpp, noise.cpp and ores.cpp.

#include <array>
#include <span>

#include "dc/core/hash.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::worldgen::detail {

using world::BlockId;

// Every block id generation writes, with fallbacks already resolved (never kInvalidBlock).
struct Palette {
    BlockId air = world::kAir;
    BlockId grass = 0, dirt = 0, sand = 0, stone = 0, deepstone = 0;
    BlockId coalOre = 0, ironOre = 0, goldOre = 0, garnetOre = 0;
    BlockId obsidian = 0, hellrock = 0, ash = 0, brimstone = 0, bone = 0, lava = 0, hellfireOre = 0;
};

Palette makePalette(const world::CoreBlocks& core, const WorldgenBlocks& extra);

// Small deterministic RNG (SplitMix64 stream) for per-chunk decisions.
struct Rng {
    u64 state;
    u64 next() {
        state += 0x9E3779B97F4A7C15ull;
        return mix64(state);
    }
    // Uniform integer in [lo, hi].
    i32 range(i32 lo, i32 hi) { return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1)); }
    // Uniform in [0, 1) from the top 24 bits (exact in float on every platform).
    f32 unit() { return static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f); }
};

// FastNoise2 takes 32-bit seeds; derive one per field from the world seed.
inline int fieldSeed(u64 worldSeed, u64 salt) {
    return static_cast<int>(static_cast<u32>(hashCombine(worldSeed, salt)));
}

// Ore veins stamped into a dense chunk (localIndex order). Only host rock is replaced.
void placeOres(std::span<BlockId> blocks, world::ChunkCoord coord, u64 worldSeed, const GeneratorParams& params,
               const Palette& pal);

} // namespace dc::worldgen::detail
