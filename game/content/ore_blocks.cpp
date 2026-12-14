#include "ore_blocks.hpp"

namespace dc::game {

using world::BlockDesc;

OreBlocks registerOreBlocks(world::BlockRegistry& r) {
    // Hardness is Minecraft's x1.5 (docs/gameplay-plan.md): ores 3 -> 4.5, lantern 3.5 -> 5.25.
    auto ore = [&](const char* name) {
        BlockDesc d = BlockDesc::uniform(name, name);
        d.hardness = 4.5f;
        return r.add(d);
    };
    OreBlocks b;
    b.copperOre = ore("copper_ore");
    b.azuriteOre = ore("azurite_ore");
    b.jadeOre = ore("jade_ore");

    BlockDesc lantern = BlockDesc::uniform("copper_lantern", "copper_lantern");
    lantern.hardness = 5.25f;
    lantern.opaque = false;
    lantern.lightEmission = 14;
    b.copperLantern = r.add(lantern);
    return b;
}

} // namespace dc::game
