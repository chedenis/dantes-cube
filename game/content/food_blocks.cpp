#include "food_blocks.hpp"

#include "dc/world/shapes.hpp"

namespace dc::game {

FoodBlocks registerFoodBlocks(world::BlockRegistry& r) {
    FoodBlocks f;
    if (auto id = r.find("campfire")) {
        f.campfire = *id;
        return f;
    }
    world::BlockDesc d = world::BlockDesc::uniform("campfire", "campfire_side");
    d.shape = world::BlockShape::Cross;
    d.solid = false;
    d.opaque = false;
    d.cutout = true;
    d.hardness = 3.0f; // Minecraft 2.0 x 1.5 (docs/gameplay-plan.md)
    d.lightEmission = 14;
    f.campfire = world::addShapedFamily(r, d);
    return f;
}

} // namespace dc::game
