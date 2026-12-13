#pragma once
// Terrain generation (frozen interface). generate() is pure and deterministic:
// the same seed and coordinate give bit-identical chunks on every platform, so
// the server and a client can both generate and agree, and it can run on any
// worker thread at once.
//
// Depth strata (voxel Y, surface near 0): surface -> stone -> deep caves ->
// hell bands, continuing downward without limit.

#include <string_view>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"

namespace dc::worldgen {

struct Seed {
    u64 value = 0;
    constexpr bool operator==(const Seed&) const = default;
};

enum class Stratum : u8 { Sky, Surface, Stone, Deep, Hell };

struct GeneratorParams {
    i32 seaLevel = 0;
    i32 surfaceAmplitude = 24;   // metres of hills above/below sea level
    i32 stoneDepth = 4;          // dirt layer thickness under grass
    i32 deepStart = -128;        // voxel Y where deep caves begin
    i32 hellStart = -512;        // voxel Y where hell strata begin
    f32 caveDensity = 0.08f;
};

class Generator {
public:
    Generator(const world::BlockRegistry& registry, Seed seed, const GeneratorParams& params = {});

    // Thread-safe (const, no shared mutable state).
    world::ChunkData generate(world::ChunkCoord coord) const;

    // Which stratum a voxel height falls in (for UI, quests and debug viewers).
    Stratum stratumAt(i32 voxelY) const;

    // Approximate surface height at a column (used to pick spawn points).
    i32 surfaceHeight(i32 voxelX, i32 voxelZ) const;

    Seed seed() const { return m_seed; }
    const GeneratorParams& params() const { return m_params; }

private:
    Seed m_seed;
    GeneratorParams m_params;
    world::CoreBlocks m_blocks;
};

std::string_view toString(Stratum s);

} // namespace dc::worldgen
