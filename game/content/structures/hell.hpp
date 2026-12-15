#pragma once
// The bottom of hell (workstream M, Phase 4; docs/hell.md):
//
// * Hell has nine circles. Under the ninth lies abyss stone, unbreakable, all
//   the way down: hell has a floor.
// * The Hollow King's lair sits on that floor somewhere 600..1000 m (XZ) from
//   the world's origin, in a direction picked from the seed (fortress signs
//   give its coordinates): a round hall 30 m across the radius,
//   ringed with a lava channel, pillars with hell lanterns to hide behind from
//   fireballs, and four sealed gate corridors (north, east, south, west).
//   The sim runs the fight there (SimConfig::bossLair, dc/sim/boss.hpp).
// * Hell fortresses: hell-brick keeps with a cinder knight spawner, loot
//   chests and a sign pointing the way down, and two to four walled bridges
//   striking out across the hell caverns to towers that hold more loot or an
//   ash imp spawner. One chance per 176 x 176 m column in each circle.
//
// Like every FeaturePass, placement is pure: each fortress is planned from
// the seed and its cell alone and stamped chunk by chunk.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/sim/boss.hpp"
#include "dc/sim/structures.hpp"
#include "dc/world/block.hpp"
#include "dc/world/signs.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::game {

struct HellParams {
    i32 circles = 9;              // circles of hell above the abyss floor
    bool fortresses = true;       // off: only the floor and the lair
    i32 fortressCell = 176;       // one chance per cell x cell column in each circle
    f32 fortressChance = 0.35f;
    i32 lairRadius = 30;          // arena radius (XZ), metres
    i32 lairHeight = 14;          // arena air above the floor
    i32 lairKeepClear = 80;       // no fortresses in the last circle within this of the lair (XZ)
    i32 lairMinDistance = 600;    // the lair's centre lies this far (XZ) from the origin...
    i32 lairMaxDistance = 1000;   // ...to this far, in a direction picked from the seed
};

// One planned fortress (tests, tools and the sim's chest and sign hooks).
struct FortressInfo {
    ivec3 origin{0};              // keep floor centre
    ivec3 lo{0}, hi{0};           // inclusive bounds of every block it writes
    u32 bridges = 0;
    std::vector<sim::GeneratedChest> chests;
    std::vector<ivec3> spawners;
    std::vector<world::SignText> signs;
};

class HellPass final : public worldgen::FeaturePass {
public:
    // Looks the blocks up by name (missing ones fall back to hellrock or
    // obsidian; missing spawners, chests and signs are left out).
    explicit HellPass(const world::BlockRegistry& registry, const HellParams& params = {});
    ~HellPass() override;

    void apply(const worldgen::Generator& generator, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // The top row of abyss stone: every voxel at or below it is abyss stone.
    i32 abyssTop(const worldgen::GeneratorParams& params) const;
    // The lair for SimConfig::bossLair (its centre is the floor voxel under the
    // boss). Its place depends on the world seed: pass SimConfig::seed.
    sim::BossLair lair(worldgen::Seed seed, const worldgen::GeneratorParams& params) const;
    // Inclusive bounds of everything the lair writes.
    std::pair<ivec3, ivec3> lairBounds(worldgen::Seed seed, const worldgen::GeneratorParams& params) const;

    // Every fortress whose bounds overlap the box [lo, hi] (inclusive).
    std::vector<FortressInfo> fortressesIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi) const;

    // Loot chests and signs inside `coord` (SimConfig::generatedChests / generatedSigns).
    void chestsInChunk(const worldgen::Generator& generator, world::ChunkCoord coord,
                       std::vector<sim::GeneratedChest>& out) const;
    void signsInChunk(const worldgen::Generator& generator, world::ChunkCoord coord,
                      std::vector<world::SignText>& out) const;

    const HellParams& params() const { return m_params; }

    struct Plan;
    struct Impl;

private:
    void plansIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi, std::vector<Plan>& out) const;

    HellParams m_params;
    std::unique_ptr<Impl> m_impl;
};

using SignSource = std::function<void(const worldgen::Generator&, world::ChunkCoord, std::vector<world::SignText>&)>;

// Either source may be empty; the result calls both.
sim::GeneratedChestSource combineChestSources(sim::GeneratedChestSource a, sim::GeneratedChestSource b);
SignSource combineSignSources(SignSource a, SignSource b);

// SimConfig hooks for the hell pass.
sim::GeneratedChestSource hellChestSource(std::shared_ptr<const HellPass> hell);
SignSource hellSignSource(std::shared_ptr<const HellPass> hell);

// SimConfig::spawners: the structures' spawners plus the cinder knight's.
std::vector<sim::SpawnerRule> hellSpawnerRules(const world::BlockRegistry& registry);

} // namespace dc::game
