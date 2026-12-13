#include "blocks.hpp"

namespace dc::game {

GameBlocks registerGameBlocks(world::BlockRegistry& registry) {
    GameBlocks b;
    b.core = world::registerCoreBlocks(registry);
    b.surface = registerSurfaceBlocks(registry); // before worldgen: texture layer order
    b.town = registerTownBlocks(registry);
    return b;
}

} // namespace dc::game
