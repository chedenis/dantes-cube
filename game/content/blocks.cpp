#include "blocks.hpp"

namespace dc::game {

GameBlocks registerGameBlocks(world::BlockRegistry& registry) {
    GameBlocks b;
    b.core = world::registerCoreBlocks(registry);
    b.surface = registerSurfaceBlocks(registry); // before worldgen: texture layer order
    b.town = registerTownBlocks(registry);       // after surface, before worldgen: texture layer order
    b.worldgen = worldgen::registerWorldgenBlocks(registry);
    b.crafting = registerCraftingBlocks(registry);
    b.shaped = registerShapedBlocks(registry); // reuses earlier textures, adds plants + ladder layers
    b.biome = registerBiomeBlocks(registry);     // texture layer order (docs/textures.md)
    b.saplings = registerSaplingBlocks(registry); // texture layer order
    b.crops = registerCropBlocks(registry);       // last: texture layer order
    return b;
}

} // namespace dc::game
