#pragma once
// Trading workstations (docs/trading.md) that no other workstream adds: the
// cartography table, where a cartographer works. Registered after the plant
// blocks (newest blocks go last, so saved worlds keep their ids).
#include "dc/world/block.hpp"

namespace dc::game {

struct TradingBlocks {
    world::BlockId cartographyTable = world::kInvalidBlock; // planks + paper; makes a cartographer
};

TradingBlocks registerTradingBlocks(world::BlockRegistry& registry);

} // namespace dc::game
