#pragma once
// Terrain generation (frozen interface). generate() is pure and deterministic:
// the same seed and coordinate give bit-identical chunks on every platform, so
// the server and a client can both generate and agree, and it can run on any
// worker thread at once.
//
// Depth strata (voxel Y, surface near 0): surface -> stone -> deep caves ->
// hell bands, continuing downward without limit.

#include <array>
#include <memory>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"
#include "dc/worldgen/biome.hpp"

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
    i32 hellCircleThickness = 96; // metres per circle of hell below hellStart
    f32 oreDensity = 1.0f;        // multiplier on every ore vein rate
    // Water and lava bodies. Below seaLevel open terrain is ocean (needs a
    // "water" block). Lakes fill natural basins; lava pools are carved into the
    // surface (never within 64 m of the origin) and flood cave floors.
    f32 lakeDensity = 1.0f;
    f32 lavaPoolDensity = 1.0f;   // surface and cave lava pools (hell lava lakes are separate)
    f32 seaweedDensity = 1.0f;
    f32 coralDensity = 1.0f;
    // Surface biomes (dc/worldgen/biome.hpp). Off = the single grassland of
    // before (no climate, no mountains): tests that pin old terrain use it.
    bool biomes = true;
    f32 biomeScale = 1.0f;        // multiplier on every climate cell size (2 = biomes twice as wide)
    i32 mountainHeight = 56;      // metres mountain ranges add on top of the hills
    i32 spawnMeadowRadius = 320;  // climate fades to a temperate meadow within this radius of (0, 0)
};

// Blocks that generation places beyond world::CoreBlocks (ores, deep rock and
// hell materials). A name missing from the registry falls back to the host
// rock, so a registry with only the core blocks still generates.
struct WorldgenBlocks {
    world::BlockId deepstone = world::kInvalidBlock;
    world::BlockId coalOre = world::kInvalidBlock;
    world::BlockId ironOre = world::kInvalidBlock;
    world::BlockId goldOre = world::kInvalidBlock;
    world::BlockId garnetOre = world::kInvalidBlock;   // deep gem
    world::BlockId obsidian = world::kInvalidBlock;    // crust between deep and hell
    world::BlockId ash = world::kInvalidBlock;
    world::BlockId brimstone = world::kInvalidBlock;
    world::BlockId bone = world::kInvalidBlock;
    world::BlockId lava = world::kInvalidBlock;        // non-solid, emits light
    world::BlockId hellfireOre = world::kInvalidBlock; // hell ore
    // Oceans, lakes and reefs. Water levels come from world::registerFluidBlocks.
    world::BlockId water = world::kInvalidBlock;       // source
    world::BlockId seaweed = world::kInvalidBlock;     // waterlogged Cross plant
    world::BlockId gravel = world::kInvalidBlock;      // sea floor (game content registers it)
    world::BlockId clay = world::kInvalidBlock;        // lake floor (game content registers it)
    std::array<world::BlockId, 4> coralBlock{world::kInvalidBlock, world::kInvalidBlock, world::kInvalidBlock,
                                             world::kInvalidBlock}; // red, yellow, blue, pink
    std::array<world::BlockId, 4> coralFan{world::kInvalidBlock, world::kInvalidBlock, world::kInvalidBlock,
                                           world::kInvalidBlock};   // waterlogged Cross plants
    // Biome surfaces (game content registers them; worldgen only looks them up
    // and falls back to grass, sand, dirt or stone when one is missing).
    world::BlockId snow = world::kInvalidBlock;          // snowy peaks
    world::BlockId snowyGrass = world::kInvalidBlock;    // snowy plains, taiga highs
    world::BlockId podzol = world::kInvalidBlock;        // taiga, dark forest floor
    world::BlockId mud = world::kInvalidBlock;           // swamp
    world::BlockId sandstone = world::kInvalidBlock;     // under desert sand
    world::BlockId redSand = world::kInvalidBlock;       // badlands
    std::array<world::BlockId, 4> terracotta{world::kInvalidBlock, world::kInvalidBlock, world::kInvalidBlock,
                                             world::kInvalidBlock}; // plain, orange, white, brown (mesa bands)
    // Later ores (game content registers them after every other block, so
    // existing block ids and saves stay as they are; worldgen only looks them
    // up, and a missing one is simply not placed).
    world::BlockId copperOre = world::kInvalidBlock;  // shallow stone, most common around -32 m
    world::BlockId azuriteOre = world::kInvalidBlock; // deep, lapis-like, around -160 m
    world::BlockId jadeOre = world::kInvalidBlock;    // mountain stone above +40 m, single blocks
};

// Adds the WorldgenBlocks set (call after registerCoreBlocks) and returns their
// ids. Also registers every fluid level (world::registerFluidBlocks). Gravel and
// clay are only looked up: game content registers them.
WorldgenBlocks registerWorldgenBlocks(world::BlockRegistry& registry);

class Generator;

// Hook for later milestones: quest sites, shrines and dungeon rooms are stamped
// into a chunk after terrain, caves and ores. A pass must be pure like
// generate(): decide placements from the seed and coordinates alone (for
// example Generator::hashAt over a coarse grid of site cells) and write only the
// part of each structure that falls inside `chunk`, so a structure spanning
// several chunks comes out whole whichever chunk is generated first.
class FeaturePass {
public:
    virtual ~FeaturePass() = default;
    virtual void apply(const Generator& generator, world::ChunkCoord coord, world::ChunkData& chunk) const = 0;
};

class Generator {
public:
    Generator(const world::BlockRegistry& registry, Seed seed, const GeneratorParams& params = {});

    // Thread-safe (const, no shared mutable state).
    world::ChunkData generate(world::ChunkCoord coord) const;

    // Which stratum a voxel height falls in (for UI, quests and debug viewers).
    Stratum stratumAt(i32 voxelY) const;

    // Circle of hell at a voxel height: 0 above hellStart, then 1, 2, ... every
    // hellCircleThickness metres, without limit.
    i32 hellCircle(i32 voxelY) const;

    // Approximate surface height at a column (used to pick spawn points).
    i32 surfaceHeight(i32 voxelX, i32 voxelZ) const;

    // Highest surface height any column can have (hills, mountains, mesas).
    i32 maxSurfaceHeight() const;

    // Climate at a column (smooth; see dc/worldgen/biome.hpp). Thread-safe.
    Climate climateAt(i32 voxelX, i32 voxelZ) const;

    // Biome of a column. The second form skips the height lookup when the
    // caller already knows the column's surface height.
    Biome biomeAt(i32 voxelX, i32 voxelZ) const;
    Biome biomeAt(i32 voxelX, i32 voxelZ, i32 surfaceY) const;

    // This world's climate field, for the renderer's biome colours.
    const ClimateField& climateField() const { return m_climate; }

    // True when a lake or surface lava pool (its bowl or its cut-down bank)
    // comes within `margin` metres of column (x, z): that ground is reshaped
    // after surfaceHeight(), so feature passes keep trees and buildings off it.
    bool nearWaterFeature(i32 x, i32 z, i32 margin) const;

    // Deterministic per-seed hash of a position and a salt, for feature passes.
    u64 hashAt(ivec3 p, u64 salt) const;

    // Runs after terrain in every later generate() call, in the order added.
    // Not thread-safe: add passes before generating.
    void addFeaturePass(std::shared_ptr<const FeaturePass> pass);

    Seed seed() const { return m_seed; }
    const GeneratorParams& params() const { return m_params; }
    const world::CoreBlocks& coreBlocks() const { return m_blocks; }
    const WorldgenBlocks& worldgenBlocks() const { return m_extra; }

private:
    struct Noise; // FastNoise2 node trees, built once and shared by copies

    Seed m_seed;
    GeneratorParams m_params;
    world::CoreBlocks m_blocks;
    WorldgenBlocks m_extra;
    std::shared_ptr<const Noise> m_noise;
    ClimateField m_climate;
    std::vector<std::shared_ptr<const FeaturePass>> m_features;
};

std::string_view toString(Stratum s);

// The climate field a Generator with this seed and these params uses, without
// building one (the client colours biomes from the seed in ServerWelcome).
ClimateField climateFieldFor(Seed seed, const GeneratorParams& params = {});

} // namespace dc::worldgen
