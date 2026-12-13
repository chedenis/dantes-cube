#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"
#include "dc/worldgen/generator.hpp"
#include "crafting_blocks.hpp"
#include "surface_blocks.hpp"

namespace dc::game {

struct GameBlocks {
    world::CoreBlocks core;
    SurfaceBlocks surface;             // trees, wood, gravel, clay, cobblestone
    worldgen::WorldgenBlocks worldgen; // ores, deep rock, hell materials, lava
    CraftingBlocks crafting;           // workbench, furnace
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
