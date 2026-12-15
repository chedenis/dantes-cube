#pragma once
// Underground and surface structures (workstream M, Phase 2; docs/structures.md):
//
// * Dungeons: small cobblestone rooms in the stone and deep strata with a
//   monster spawner in the middle and one or two loot chests against the walls.
// * Mineshafts: a dirt-floored hub with timber-framed corridors branching out
//   up to ~90 m through the stone, plank bridges over caves, chests in alcoves
//   and now and then a spawner in a corridor.
// * Ruins: broken stone walls on the surface (sandstone in deserts) with a
//   chest, half of them over a cellar reached by a ladder.
// * Catacombs: the towns' sealed crypt gates now lead somewhere: break through
//   and a corridor runs to a burial hall with a bone knight spawner and chests.
// * Shipwrecks: wooden ships sunk on the ocean floor, some broken in two or
//   with a fallen mast, holed hulls you can swim into, a supply chest in the
//   hold and the captain's chest in the stern cabin.
//
// Like every FeaturePass, placement is pure: each structure is planned from
// the seed and its grid cell alone and stamped chunk by chunk, so it comes out
// whole whichever chunk is generated first. The same plans list the loot
// chests for SimConfig::generatedChests.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/sim/structures.hpp"
#include "dc/world/block.hpp"
#include "dc/worldgen/generator.hpp"
#include "nature_features.hpp"

namespace dc::game {

class TownPass;

enum class StructureKind : u8 { Dungeon, Mineshaft, Ruin, Catacomb, Shipwreck };
inline constexpr usize kStructureKindCount = 5;

struct StructureParams {
    // Dungeons: one chance per cell of dungeonCell x dungeonLayer x dungeonCell metres.
    i32 dungeonCell = 48;
    i32 dungeonLayer = 32;
    f32 dungeonChance = 0.3f;
    i32 dungeonCover = 16;    // metres of ground at least above a dungeon's ceiling
    // Mineshafts: at most one per mineshaftCell x mineshaftCell column, in the stone stratum.
    i32 mineshaftCell = 384;
    f32 mineshaftChance = 0.5f;
    i32 mineshaftCover = 32;  // metres of ground at least above the hub
    i32 mineshaftReach = 88;  // corridors stay within this many metres (XZ) of the hub
    u32 mineshaftSegments = 28;
    // Surface ruins: at most one per ruinCell x ruinCell column.
    i32 ruinCell = 224;
    f32 ruinChance = 0.4f;
    i32 ruinTownMargin = 24;  // metres kept clear around a town's blended disc
    // Catacombs behind the towns' crypt gates (needs the TownPass).
    bool catacombs = true;
    // Shipwrecks: at most one per shipwreckCell x shipwreckCell column, on
    // ocean floor at least shipwreckMinDepth metres under the sea.
    i32 shipwreckCell = 160;
    f32 shipwreckChance = 0.7f;
    i32 shipwreckMinDepth = 7;
};

// One planned structure (for tests, tools and the sim's chest hook).
struct StructureInfo {
    StructureKind kind = StructureKind::Dungeon;
    ivec3 origin{0};          // dungeon/ruin centre floor, mineshaft hub floor, catacomb gate, ship's keel midpoint
    ivec3 lo{0}, hi{0};       // inclusive bounds of every block it writes
    std::vector<sim::GeneratedChest> chests;
    std::vector<ivec3> spawners;
};

class StructurePass final : public worldgen::FeaturePass {
public:
    // Looks every block up by name (missing ones fall back to cobblestone or
    // stone, missing spawners or chests are simply left out). `towns` (may be
    // null) keeps ruins off town ground and gives the crypt gates for catacombs.
    StructurePass(const world::BlockRegistry& registry, std::shared_ptr<const TownPass> towns = {},
                  const StructureParams& params = {});
    ~StructurePass() override;

    void apply(const worldgen::Generator& generator, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // Every structure whose bounds overlap the box [lo, hi] (inclusive).
    std::vector<StructureInfo> structuresIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi) const;

    // Loot chests inside `coord` (SimConfig::generatedChests).
    void chestsInChunk(const worldgen::Generator& generator, world::ChunkCoord coord,
                       std::vector<sim::GeneratedChest>& out) const;

    // Ruins as discs (x, z, radius) for NatureFeatures' ReservedGround, so trees keep off them.
    std::vector<ivec3> ruinDiscs(const worldgen::Generator& generator, ivec2 lo, ivec2 hi) const;

    const StructureParams& params() const { return m_params; }

    struct Plan;
    struct Impl;

private:
    void plansIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi, std::vector<Plan>& out) const;

    StructureParams m_params;
    std::unique_ptr<Impl> m_impl;
};

const char* toString(StructureKind kind);

// SimConfig::generatedChests for the structures' loot chests.
sim::GeneratedChestSource structureChestSource(std::shared_ptr<const StructurePass> structures);

// SimConfig::spawners: each registered spawner_<creature> block and its creature.
std::vector<sim::SpawnerRule> spawnerRules(const world::BlockRegistry& registry);

// Ground kept free of trees: the towns' discs and the ruins'. Either may be null.
ReservedGround worldReservedGround(std::shared_ptr<const TownPass> towns,
                                   std::shared_ptr<const StructurePass> structures);

} // namespace dc::game
