#include "sapling_blocks.hpp"

#include "dc/world/shapes.hpp"

namespace dc::game {

SaplingBlocks registerSaplingBlocks(world::BlockRegistry& r) {
    const auto add = [&](const char* name) {
        if (auto id = r.find(name))
            return *id;
        world::BlockDesc d = world::BlockDesc::uniform(name, name);
        d.shape = world::BlockShape::Cross;
        d.solid = false;
        d.opaque = false;
        d.cutout = true;
        d.hardness = 0.0f;
        return world::addShapedFamily(r, d);
    };
    SaplingBlocks s;
    s.oak = add("oak_sapling");
    s.birch = add("birch_sapling");
    s.pine = add("pine_sapling");
    s.jungle = add("jungle_sapling");
    s.acacia = add("acacia_sapling");
    s.darkOak = add("dark_oak_sapling");
    s.cherry = add("cherry_sapling");
    return s;
}

} // namespace dc::game
