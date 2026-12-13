#pragma once
// Crafting stations. Registered after every other game block; they reuse
// existing texture stems so they add no texture layers.
#include "dc/world/block.hpp"

namespace dc::game {

struct CraftingBlocks {
    world::BlockId workbench = world::kInvalidBlock; // wood recipes, stairs, slabs, ladders
    world::BlockId furnace = world::kInvalidBlock;   // smelting: ingots, glass, stone
};

CraftingBlocks registerCraftingBlocks(world::BlockRegistry& registry);

} // namespace dc::game
