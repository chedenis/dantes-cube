#pragma once
// Saplings: cross-shaped plants that leaves drop now and then (see the
// [drop] sections of game/assets/data/content.dcc). Planted on soil they grow
// into the tree they came from after a few minutes (game::makeTreeGrowth).
#include "dc/world/block.hpp"

namespace dc::game {

struct SaplingBlocks {
    world::BlockId oak = world::kInvalidBlock, birch = world::kInvalidBlock, pine = world::kInvalidBlock,
                   jungle = world::kInvalidBlock, acacia = world::kInvalidBlock, darkOak = world::kInvalidBlock,
                   cherry = world::kInvalidBlock;
};

// Registers <wood>_sapling for oak, birch, pine, jungle, acacia, dark_oak and
// cherry (last of the game blocks: texture layer order).
SaplingBlocks registerSaplingBlocks(world::BlockRegistry& registry);

} // namespace dc::game
