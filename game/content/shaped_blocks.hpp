#pragma once
// Non-cube blocks: stairs, slabs and fences made from existing materials,
// ladders and cross-quad plants. Registered last (after worldgen blocks), so
// the only new texture layers (plants, ladder) go at the end of textures.json.
//
// Each stairs / slab / ladder entry is a family of orientation variants (see
// dc/world/shapes.hpp); the ids here are the family blocks players hold.
// Materials whose base block is not registered are skipped, so towns can add
// stone_bricks or blackwood_planks first and get their stairs for free.
#include <vector>

#include "dc/world/block.hpp"

namespace dc::game {

struct ShapedBlocks {
    struct Material {
        world::BlockId base = world::kInvalidBlock; // e.g. oak_planks
        world::BlockId stairs = world::kInvalidBlock; // <prefix>_stairs
        world::BlockId slab = world::kInvalidBlock;   // <prefix>_slab
    };
    std::vector<Material> materials;
    world::BlockId oakFence = world::kInvalidBlock;
    world::BlockId pineFence = world::kInvalidBlock;
    world::BlockId blackwoodFence = world::kInvalidBlock; // only if blackwood_planks exists
    world::BlockId ladder = world::kInvalidBlock;
    world::BlockId tallGrass = world::kInvalidBlock;
    world::BlockId flowerRed = world::kInvalidBlock;
    world::BlockId flowerGold = world::kInvalidBlock;
};

ShapedBlocks registerShapedBlocks(world::BlockRegistry& registry);

} // namespace dc::game
