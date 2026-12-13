#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"
#include "surface_blocks.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::game {

struct GameBlocks {
    world::CoreBlocks core;
    SurfaceBlocks surface; // trees, wood, gravel, clay, cobblestone
    worldgen::WorldgenBlocks worldgen; // ores, deep rock, hell materials, lava
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
