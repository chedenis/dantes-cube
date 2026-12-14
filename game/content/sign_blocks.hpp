#pragma once
// Signs: one family per wood (standing and wall-mounted facings, see
// dc/world/shapes.hpp), drawn with that wood's planks. Registered after every
// other block so earlier block ids (and saves) keep their numbers; they reuse
// the planks textures, so they add no texture layers.
#include <vector>

#include "dc/world/block.hpp"

namespace dc::game {

struct SignBlocks {
    world::BlockId oak = world::kInvalidBlock;       // oak_sign (family block = the item)
    world::BlockId pine = world::kInvalidBlock;
    world::BlockId birch = world::kInvalidBlock;
    world::BlockId blackwood = world::kInvalidBlock;
    std::vector<world::BlockId> all;                  // every family registered
};

SignBlocks registerSignBlocks(world::BlockRegistry& registry);

} // namespace dc::game
