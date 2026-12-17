#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"
#include "dc/world/circuits.hpp"
#include "dc/worldgen/generator.hpp"
#include "biome_blocks.hpp"
#include "brewing_blocks.hpp"
#include "crafting_blocks.hpp"
#include "crop_blocks.hpp"
#include "food_blocks.hpp"
#include "enchanting_blocks.hpp"
#include "trading_blocks.hpp"
#include "discovery_blocks.hpp"
#include "husbandry_blocks.hpp"
#include "ore_blocks.hpp"
#include "plant_blocks.hpp"
#include "sapling_blocks.hpp"
#include "shaped_blocks.hpp"
#include "sign_blocks.hpp"
#include "storage_blocks.hpp"
#include "hell_blocks.hpp"
#include "structure_blocks.hpp"
#include "surface_blocks.hpp"
#include "town_blocks.hpp"

namespace dc::game {

struct GameBlocks {
    world::CoreBlocks core;
    SurfaceBlocks surface;             // trees, wood, gravel, clay, cobblestone
    TownBlocks town;                   // masonry, roofs, worked wood, glass, lights, props
    worldgen::WorldgenBlocks worldgen; // ores, deep rock, hell materials, lava
    CraftingBlocks crafting;           // workbench, furnace
    ShapedBlocks shaped;               // stairs, slabs, fences, ladder, plants
    BiomeBlocks biome;                 // biome surfaces, woods and plants
    OreBlocks ores;                    // copper, azurite, jade, copper lantern
    SaplingBlocks saplings;            // saplings that grow into trees
    SignBlocks signs;                  // oak/pine/birch/blackwood signs (after everything: ids stay put)
    CropBlocks crops;                  // farm crops, a block per growth stage
    FoodBlocks food;                   // campfire
    HusbandryBlocks husbandry;         // wool colours
    StorageBlocks storage;             // chest, beds, carpets, paintings
    StructureBlocks structures;        // monster spawners
    EnchantingBlocks enchanting;       // enchanting table, bookshelf, anvil, grindstone, smithing table (newest: last)
    BrewingBlocks brewing;             // brewing stand (potions)
    HellBlocks hell;                   // hell fortresses and the boss lair (newest: last)
    PlantBlocks plants;                // sugar cane, melons, pumpkins and their stems (newest: ids stay put)
    TradingBlocks trading;             // cartography table
    DiscoveryBlocks discovery;         // discoverable areas (docs/discoveries.md)
    DoorBlocks doors;                  // doors that open and close
    world::CircuitBlocks circuits;     // wires, switches, logic block, lamps, pistons, hoppers (newest: last)
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
