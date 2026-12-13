#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"

namespace dc::game {

struct GameBlocks {
    world::CoreBlocks core;
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
