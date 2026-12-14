#pragma once
// Later ores and the blocks made from them (docs/gameplay-plan.md, workstream
// B). Registered after every other block, so the ids of older blocks (and the
// worlds saved with them) never move. The generator finds the ores by name.
#include "dc/world/block.hpp"

namespace dc::game {

struct OreBlocks {
    world::BlockId copperOre = world::kInvalidBlock;     // shallow stone, peak around -32 m
    world::BlockId azuriteOre = world::kInvalidBlock;    // deep stone, peak around -160 m
    world::BlockId jadeOre = world::kInvalidBlock;       // mountain stone above +40 m
    world::BlockId copperLantern = world::kInvalidBlock; // copper ingot + torch, light 14
};

OreBlocks registerOreBlocks(world::BlockRegistry& registry);

} // namespace dc::game
