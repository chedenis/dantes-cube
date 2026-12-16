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

// Shipwreck doors (docs/structures.md): a door that the sea swung open and
// swelled stuck, standing in a cabin or bulkhead doorway against one side of
// the frame. A thin panel like a ladder (families ship_door and
// ship_door_top, one per facing; the panel hangs on the wall opposite its
// facing), never solid, so swimmers pass. Found only in wrecks; breaking it
// gives a plank. Registered after every other block so older ids keep their
// numbers.
struct ShipwreckBlocks {
    world::BlockId door = world::kInvalidBlock;    // family: ship_door, _east, _south, _west
    world::BlockId doorTop = world::kInvalidBlock; // family: ship_door_top, ...
};

ShipwreckBlocks registerShipwreckBlocks(world::BlockRegistry& registry);

} // namespace dc::game
