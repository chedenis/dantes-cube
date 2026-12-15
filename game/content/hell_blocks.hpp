#pragma once
// Hell fortresses and the boss lair (workstream M, Phase 4; docs/hell.md):
// hell bricks (the fortresses' walls; smelt hellrock to make them), hell
// lanterns, the cinder knight spawner and abyss stone, the unbreakable floor
// under the last circle of hell. Registered after every other block so earlier
// block ids (and saves) keep their numbers.
#include "dc/world/block.hpp"

namespace dc::game {

struct HellBlocks {
    world::BlockId hellBrick = world::kInvalidBlock;
    world::BlockId crackedHellBrick = world::kInvalidBlock;
    world::BlockId hellLantern = world::kInvalidBlock;
    world::BlockId abyssStone = world::kInvalidBlock;
    world::BlockId spawnerCinderKnight = world::kInvalidBlock;
};

HellBlocks registerHellBlocks(world::BlockRegistry& registry);

} // namespace dc::game
