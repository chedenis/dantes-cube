#pragma once
// Monster spawners (workstream M, docs/structures.md): one block per creature,
// spawner_<creature>, found in dungeons, mineshafts, ruin cellars and the
// catacombs behind town crypt gates. A dark iron cage; the sim makes it spawn
// (SimConfig::spawners). Players can break one (it drops nothing) but never
// hold or place one. Registered after every other block so earlier block ids
// (and saves) keep their numbers.
#include <vector>

#include "dc/world/block.hpp"

namespace dc::game {

struct StructureBlocks {
    std::vector<world::BlockId> spawners; // spawner_gloomling, spawner_bone_knight, spawner_ash_imp
};

StructureBlocks registerStructureBlocks(world::BlockRegistry& registry);

// Doors that open and close (dc/world/doors.hpp, docs/doors.md): the oak
// door, crafted from planks, also hung in town houses and shipwrecks.
// Registered after every other block so older ids keep their numbers.
struct DoorBlocks {
    world::BlockId oak = world::kInvalidBlock; // first of its sixteen ids (closed bottom, North)
};

DoorBlocks registerDoorBlocks(world::BlockRegistry& registry);

} // namespace dc::game
