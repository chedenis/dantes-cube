#pragma once
// Blocks of the surface biomes (docs/biomes.md): biome surfaces (snow,
// podzol, mud, red sand, terracotta), five more woods (birch, jungle, acacia,
// dark oak, cherry) and biome plants. Names follow the usual block-game names
// so a local resource pack maps onto them by name.
#include "dc/world/block.hpp"

namespace dc::game {

struct BiomeWood {
    world::BlockId log = world::kInvalidBlock, planks = world::kInvalidBlock, leaves = world::kInvalidBlock;
};

struct BiomeBlocks {
    world::BlockId snow = world::kInvalidBlock, snowyGrass = world::kInvalidBlock, podzol = world::kInvalidBlock;
    world::BlockId mud = world::kInvalidBlock, redSand = world::kInvalidBlock, redSandstone = world::kInvalidBlock;
    world::BlockId terracotta = world::kInvalidBlock, orangeTerracotta = world::kInvalidBlock,
                   whiteTerracotta = world::kInvalidBlock, brownTerracotta = world::kInvalidBlock;
    BiomeWood birch, jungle, acacia, darkOak, cherry;
    world::BlockId cactus = world::kInvalidBlock;
    // Cross plants (no collision, cutout).
    world::BlockId deadBush = world::kInvalidBlock, dryGrass = world::kInvalidBlock, fern = world::kInvalidBlock,
                   pinkPetals = world::kInvalidBlock, allium = world::kInvalidBlock, cornflower = world::kInvalidBlock,
                   bamboo = world::kInvalidBlock;
};

// Registers them (after the crafting blocks: texture layer order). Names that
// are already registered are left as they are.
BiomeBlocks registerBiomeBlocks(world::BlockRegistry& registry);

} // namespace dc::game
