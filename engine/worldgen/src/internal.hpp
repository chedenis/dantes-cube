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
    BlockId water = world::kAir, seaweed = world::kAir, gravel = 0, clay = 0;
    std::array<BlockId, 4> coralBlock{}, coralFan{};
    BlockId snow = 0, snowyGrass = 0, podzol = 0, mud = 0, sandstone = 0, redSand = 0;
    std::array<BlockId, 4> terracotta{};
    BlockId copperOre = 0, azuriteOre = 0, jadeOre = 0; // host rock when missing (not placed)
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

// Dry descent shafts (playtest 2026-12-15): on a kDryShaftSpacing grid that
// includes the origin, columns within kDryShaftRadius of a grid point get no
// lava: hell's lava seas leave a rock pillar there from the sea down to the
// obsidian floor, and no cave lava pool floods them. Digging straight down
// from spawn, or from any grid point, reaches every circle without lava.
inline constexpr i32 kDryShaftSpacing = 64;
inline constexpr i32 kDryShaftRadius = 4;
inline bool inDryShaft(i32 x, i32 z) {
    auto off = [](i32 v) {
        const i32 m = ((v % kDryShaftSpacing) + kDryShaftSpacing) % kDryShaftSpacing;
        return m > kDryShaftSpacing / 2 ? m - kDryShaftSpacing : m;
    };
    const i32 dx = off(x), dz = off(z);
    return dx * dx + dz * dz <= kDryShaftRadius * kDryShaftRadius;
}

// Ore veins stamped into a dense chunk (localIndex order). Only host rock is replaced.
// Per-column terrain the water pass needs, in localIndex column order (x + z*32).
struct Columns {
    const i32* height; // surface height (top solid voxel before carving)
    const f32* jitter; // boundary jitter noise, about -1..1
};

// Lakes and surface lava pools (carved bowls), cave lava pools, and seaweed and
// coral on the ocean floor, stamped into a dense chunk after ores. Pure:
// decisions come from the seed and coordinates only, so neighbouring chunks agree.
void placeWaterFeatures(std::span<BlockId> blocks, world::ChunkCoord coord, const Generator& gen, const Palette& pal,
                        const Columns& cols);

void placeOres(std::span<BlockId> blocks, world::ChunkCoord coord, u64 worldSeed, const GeneratorParams& params,
               const Palette& pal);

} // namespace dc::worldgen::detail
