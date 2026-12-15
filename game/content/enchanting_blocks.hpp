#pragma once
// Workstream I stations (docs/enchanting.md): the enchanting table and the
// bookshelves that strengthen it, the anvil, the grindstone and the smithing
// table. Registered after the crops (newest blocks go last, so saved worlds
// keep their ids). The content file's [enchanting] section names them.
#include "dc/world/block.hpp"

namespace dc::game {

struct EnchantingBlocks {
    world::BlockId enchantingTable = world::kInvalidBlock; // book + garnet + obsidian; glows a little
    world::BlockId bookshelf = world::kInvalidBlock;       // planks + books; up to 15 power the table
    world::BlockId anvil = world::kInvalidBlock;           // repairs and combines gear
    world::BlockId grindstone = world::kInvalidBlock;      // strips enchantments for XP
    world::BlockId smithingTable = world::kInvalidBlock;   // garnet gear + hellfire -> hellfire gear
};

EnchantingBlocks registerEnchantingBlocks(world::BlockRegistry& registry);

} // namespace dc::game
