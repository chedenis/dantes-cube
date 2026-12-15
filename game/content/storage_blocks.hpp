#pragma once
// Storage and furniture (workstream E): chests, beds, carpets and paintings.
// Registered after every other block so earlier block ids (and saves) keep
// their numbers. Chests, beds and paintings add texture layers (see
// docs/textures.md, make_storage_art.py); carpets reuse the cloth textures.
// Barrels already exist as a town block; the content file tags them as
// storage too.
#include <vector>

#include "dc/world/block.hpp"

namespace dc::game {

struct StorageBlocks {
    world::BlockId chest = world::kInvalidBlock;
    std::vector<world::BlockId> beds;      // bed_red, bed_blue, bed_white (one-block, half height)
    std::vector<world::BlockId> carpets;   // carpet_red, carpet_blue, carpet_white
    std::vector<world::BlockId> paintings; // painting_<scene> families (four wall facings each)
};

StorageBlocks registerStorageBlocks(world::BlockRegistry& registry);

} // namespace dc::game
