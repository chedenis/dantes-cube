#include "enchanting_blocks.hpp"

namespace dc::game {

using world::BlockDesc;
using world::Face;

EnchantingBlocks registerEnchantingBlocks(world::BlockRegistry& r) {
    auto block = [&](const char* name, const char* side, const char* top, const char* bottom, f32 hardness) {
        BlockDesc d = BlockDesc::uniform(name, side);
        d.faceTextures[static_cast<usize>(Face::PosY)] = top;
        d.faceTextures[static_cast<usize>(Face::NegY)] = bottom;
        d.hardness = hardness; // Minecraft's x1.5 (docs/gameplay-plan.md)
        return d;
    };
    EnchantingBlocks b;
    BlockDesc table = block("enchanting_table", "enchanting_table_side", "enchanting_table_top", "obsidian", 7.5f);
    table.lightEmission = 7;
    b.enchantingTable = r.add(table);
    b.bookshelf = r.add(block("bookshelf", "bookshelf", "oak_planks", "oak_planks", 2.25f));
    b.anvil = r.add(block("anvil", "anvil_side", "anvil_top", "anvil_side", 7.5f));
    b.grindstone = r.add(block("grindstone", "grindstone_side", "grindstone_top", "oak_planks", 3.0f));
    b.smithingTable = r.add(block("smithing_table", "smithing_table_side", "smithing_table_top", "oak_planks", 3.75f));
    return b;
}

} // namespace dc::game
