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
    b.ores = registerOreBlocks(registry);        // later blocks never move older ids
    b.worldgen.copperOre = b.ores.copperOre;
    b.worldgen.azuriteOre = b.ores.azuriteOre;
    b.worldgen.jadeOre = b.ores.jadeOre;
    b.saplings = registerSaplingBlocks(registry); // newest blocks go at the end
    b.signs = registerSignBlocks(registry);      // no new layers; after older blocks so saved ids keep their meaning
    b.crops = registerCropBlocks(registry);       // after the signs: saved ids keep their meaning
    b.food = registerFoodBlocks(registry);       // campfire; newest blocks go at the end
    b.husbandry = registerHusbandryBlocks(registry); // wool colours (docs/husbandry.md); newest go at the end
    b.enchanting = registerEnchantingBlocks(registry); // enchanting table, anvil...; newest go at the end
    return b;
}

} // namespace dc::game
