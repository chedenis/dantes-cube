#pragma once
// Structures that generation passes place underground and on the surface
// (dungeons, mineshafts, ruins, crypt catacombs; workstream M): loot chests
// and monster spawners. Both are ordinary blocks; this says what the Sim does
// with them (SimConfig::generatedChests, spawners and spawner).

#include <functional>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"

namespace dc::worldgen {
class Generator;
}

namespace dc::sim {

// A chest (or barrel) block that a generation pass placed, and the loot table
// that fills it: the content's [loot <loot>] section ("drop = item 1-3 40%"),
// each entry rolled on its own and scattered over random empty slots.
struct GeneratedChest {
    ivec3 voxel{0};
    std::string loot;
};

// Appends the generated chests inside `chunk`. Pure, like a FeaturePass.
using GeneratedChestSource =
    std::function<void(const worldgen::Generator&, world::ChunkCoord, std::vector<GeneratedChest>&)>;

// A monster spawner block and the creature (archetype name) it makes.
struct SpawnerRule {
    world::BlockId block = world::kInvalidBlock;
    std::string creature;
};

// How every spawner behaves. While a player is within activationRadius, a
// spawner waits minDelay..maxDelay seconds, then spawns 1..maxPerBurst of its
// creature on free floor up to spawnRange metres away (XZ, and one metre up or
// down), skipping spots lit above maxLight by light-emitting blocks (so torches
// around it shut it off) and stopping while maxNearby of that creature are
// within nearbyRadius. Spawners are off in Peaceful and when mob spawning is
// off (the Monster spawn cap is 0). Breaking the block stops it for good.
struct SpawnerParams {
    f32 activationRadius = 16.0f;
    f32 minDelaySeconds = 10.0f;
    f32 maxDelaySeconds = 40.0f;
    u32 maxPerBurst = 4;
    i32 spawnRange = 4;
    u32 maxNearby = 6;
    f32 nearbyRadius = 9.0f;
    u8 maxLight = 11;
};

} // namespace dc::sim
