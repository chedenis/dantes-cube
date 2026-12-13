#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"
#include "surface_blocks.hpp"

namespace dc::game {

struct GameBlocks {
    world::CoreBlocks core;
    SurfaceBlocks surface; // trees, wood, gravel, clay, cobblestone
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
