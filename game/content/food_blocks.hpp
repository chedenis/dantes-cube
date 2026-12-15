#pragma once
// Food blocks: the campfire, which cooks raw food with no fuel
// (dc/items/campfire.hpp; the sim keeps what is on each fire).
#include "dc/world/block.hpp"

namespace dc::game {

struct FoodBlocks {
    world::BlockId campfire = world::kInvalidBlock;
};

// Registers "campfire": a cross-shaped fire you can walk into (it burns),
// glowing at light 14. After the signs, so older saved ids keep their meaning.
FoodBlocks registerFoodBlocks(world::BlockRegistry& registry);

} // namespace dc::game
