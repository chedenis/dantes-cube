#include "trading_blocks.hpp"

namespace dc::game {

TradingBlocks registerTradingBlocks(world::BlockRegistry& r) {
    TradingBlocks b;
    world::BlockDesc d = world::BlockDesc::uniform("cartography_table", "cartography_table_side");
    d.faceTextures[static_cast<usize>(world::Face::PosY)] = "cartography_table_top";
    d.faceTextures[static_cast<usize>(world::Face::NegY)] = "oak_planks";
    d.hardness = 3.75f; // Minecraft's x1.5 (docs/gameplay-plan.md)
    b.cartographyTable = r.add(d);
    return b;
}

} // namespace dc::game
