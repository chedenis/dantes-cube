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
    b.food = registerFoodBlocks(registry);       // campfire
    b.husbandry = registerHusbandryBlocks(registry); // wool colours (docs/husbandry.md)
    b.storage = registerStorageBlocks(registry); // after the wool
    b.structures = registerStructureBlocks(registry);
    b.enchanting = registerEnchantingBlocks(registry); // enchanting table, anvil...; newest blocks go at the end
    b.brewing = registerBrewingBlocks(registry);
    b.hell = registerHellBlocks(registry); // after the brewing stand
    b.plants = registerPlantBlocks(registry);    // sugar cane, melons, pumpkins
    b.trading = registerTradingBlocks(registry); // cartography table
    b.discovery = registerDiscoveryBlocks(registry); // discoverable areas
    b.doors = registerDoorBlocks(registry); // oak door
    b.circuits = world::addCircuitBlocks(registry); // docs/circuits.md; newest blocks go at the end
    return b;
}

} // namespace dc::game
