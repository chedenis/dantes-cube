#pragma once
// Brewing (workstream L, docs/potions.md): the brewing stand, a small
// cross-shaped stand with three bottles that glows faintly. Using it opens
// its slots (dc/items/brewing.hpp). Registered after every older block so
// their ids, and saves, keep their meaning.
#include "dc/world/block.hpp"

namespace dc::game {

struct BrewingBlocks {
    world::BlockId stand = world::kInvalidBlock; // brewing_stand
};

BrewingBlocks registerBrewingBlocks(world::BlockRegistry& registry);

} // namespace dc::game
