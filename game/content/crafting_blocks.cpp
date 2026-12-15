#include "crafting_blocks.hpp"

namespace dc::game {

using world::BlockDesc;
using world::Face;

CraftingBlocks registerCraftingBlocks(world::BlockRegistry& r) {
    auto face = [](BlockDesc& d, Face f, const char* tex) { d.faceTextures[static_cast<usize>(f)] = tex; };
    CraftingBlocks b;

    // Worktop with a 3x3 grid, saw and hammer on the sides (make_workbench_art.py).
    BlockDesc bench = BlockDesc::uniform("workbench", "workbench_side");
    face(bench, Face::PosY, "workbench_top");
    face(bench, Face::NegY, "oak_planks");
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
