#include "brewing_blocks.hpp"

#include "dc/world/shapes.hpp"

namespace dc::game {

BrewingBlocks registerBrewingBlocks(world::BlockRegistry& r) {
    BrewingBlocks b;
    world::BlockDesc d = world::BlockDesc::uniform("brewing_stand", "brewing_stand");
    d.shape = world::BlockShape::Cross;
    d.solid = false;
    d.opaque = false;
    d.cutout = true;
    d.hardness = 0.75f;    // Minecraft 0.5 x 1.5 (docs/gameplay-plan.md)
    d.lightEmission = 1;   // the burner's faint glow
    b.stand = world::addShapedFamily(r, d);
    return b;
}

} // namespace dc::game
