#include "blocks.hpp"

namespace dc::game {

GameBlocks registerGameBlocks(world::BlockRegistry& registry) {
    GameBlocks b;
    b.core = world::registerCoreBlocks(registry);
    b.worldgen = worldgen::registerWorldgenBlocks(registry);
    return b;
}

} // namespace dc::game
