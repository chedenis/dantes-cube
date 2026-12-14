#include "crafting_blocks.hpp"

namespace dc::game {

using world::BlockDesc;
using world::Face;

CraftingBlocks registerCraftingBlocks(world::BlockRegistry& r) {
    auto face = [](BlockDesc& d, Face f, const char* tex) { d.faceTextures[static_cast<usize>(f)] = tex; };
    CraftingBlocks b;

    BlockDesc bench = BlockDesc::uniform("workbench", "oak_planks");
    face(bench, Face::PosY, "oak_log_top");
    bench.hardness = 3.75f;
    b.workbench = r.add(bench);

    BlockDesc furnace = BlockDesc::uniform("furnace", "cobblestone");
    face(furnace, Face::PosY, "deepstone_top");
    furnace.hardness = 5.25f;
    furnace.lightEmission = 6;
    b.furnace = r.add(furnace);
    return b;
}

} // namespace dc::game
