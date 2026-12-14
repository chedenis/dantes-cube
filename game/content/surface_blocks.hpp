#pragma once
// Overworld blocks: trees, wood and common surface materials. Registered right
// after world::registerCoreBlocks() so their texture layers follow the core ones
// (see game/assets/textures/blocks/textures.json).
#include "dc/world/block.hpp"

namespace dc::game {

struct SurfaceBlocks {
    world::BlockId oakLog = world::kInvalidBlock;
    world::BlockId oakPlanks = world::kInvalidBlock;
    world::BlockId oakLeaves = world::kInvalidBlock; // opaque, no see-through holes (see surface_blocks.cpp)
    world::BlockId pineLog = world::kInvalidBlock;
    world::BlockId pinePlanks = world::kInvalidBlock;
    world::BlockId pineNeedles = world::kInvalidBlock; // opaque, no see-through holes (see surface_blocks.cpp)
    world::BlockId gravel = world::kInvalidBlock;
    world::BlockId clay = world::kInvalidBlock;
    world::BlockId cobblestone = world::kInvalidBlock;
    world::BlockId mossyCobblestone = world::kInvalidBlock;
};

SurfaceBlocks registerSurfaceBlocks(world::BlockRegistry& registry);

} // namespace dc::game
