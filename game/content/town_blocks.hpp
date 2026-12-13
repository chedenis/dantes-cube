#pragma once
// Town-building blocks: masonry, walls, roofs, worked wood, glass, lights and
// props. Registered right after game::registerSurfaceBlocks() so their texture
// layers follow the surface ones (see game/assets/textures/blocks/textures.json).
// World gen and other code may also look them up by name.
#include "dc/world/block.hpp"

namespace dc::game {

struct TownBlocks {
    world::BlockId stoneBricks = world::kInvalidBlock;
    world::BlockId mossyStoneBricks = world::kInvalidBlock;
    world::BlockId crackedStoneBricks = world::kInvalidBlock;
    world::BlockId sandstone = world::kInvalidBlock; // cut, coursed
    world::BlockId plaster = world::kInvalidBlock;
    world::BlockId timberFrame = world::kInvalidBlock;      // plaster, dark beams, one brace
    world::BlockId timberFrameCross = world::kInvalidBlock; // X brace
    world::BlockId flagstones = world::kInvalidBlock;
    world::BlockId cobbledRoad = world::kInvalidBlock;
    world::BlockId dirtPath = world::kInvalidBlock;
    world::BlockId farmland = world::kInvalidBlock;
    world::BlockId thatch = world::kInvalidBlock;
    world::BlockId clayTiles = world::kInvalidBlock;
    world::BlockId woodShingles = world::kInvalidBlock;
    world::BlockId slateTiles = world::kInvalidBlock;
    world::BlockId blackwoodLog = world::kInvalidBlock;
    world::BlockId blackwoodPlanks = world::kInvalidBlock;
    world::BlockId stainedPlanks = world::kInvalidBlock;
    world::BlockId glass = world::kInvalidBlock;    // cutout
    world::BlockId ironBars = world::kInvalidBlock; // cutout
    world::BlockId lantern = world::kInvalidBlock;     // light 14
    world::BlockId soulLantern = world::kInvalidBlock; // light 9, green
    world::BlockId torch = world::kInvalidBlock;       // light 14, not solid
    world::BlockId hayBale = world::kInvalidBlock;
    world::BlockId barrel = world::kInvalidBlock;
    world::BlockId crate = world::kInvalidBlock;
    world::BlockId bell = world::kInvalidBlock;
    world::BlockId clothRed = world::kInvalidBlock;
    world::BlockId clothBlue = world::kInvalidBlock;
    world::BlockId clothWhite = world::kInvalidBlock;
};

TownBlocks registerTownBlocks(world::BlockRegistry& registry);

} // namespace dc::game
