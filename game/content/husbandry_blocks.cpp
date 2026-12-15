#include "husbandry_blocks.hpp"

namespace dc::game {

HusbandryBlocks registerHusbandryBlocks(world::BlockRegistry& r) {
    auto cloth = [&](const char* name) {
        world::BlockDesc d = world::BlockDesc::uniform(name, name);
        d.hardness = 1.2f; // as cloth_white (wool is 0.8 in Minecraft, x1.5)
        return r.add(d);
    };
    HusbandryBlocks b;
    b.clothYellow = cloth("cloth_yellow");
    b.clothPink = cloth("cloth_pink");
    b.clothPurple = cloth("cloth_purple");
    b.clothGreen = cloth("cloth_green");
    b.clothBlack = cloth("cloth_black");
    return b;
}

} // namespace dc::game
