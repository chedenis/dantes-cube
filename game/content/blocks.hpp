#pragma once
// Game block content: the core set plus game-specific blocks.
#include "dc/world/block.hpp"
#include "dc/worldgen/generator.hpp"
#include "biome_blocks.hpp"
#include "crafting_blocks.hpp"
#include "crop_blocks.hpp"
#include "food_blocks.hpp"
#include "enchanting_blocks.hpp"
#include "husbandry_blocks.hpp"
#include "ore_blocks.hpp"
#include "sapling_blocks.hpp"
#include "shaped_blocks.hpp"
#include "sign_blocks.hpp"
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
    FoodBlocks food;                   // campfire (newest: ids stay put)
    HusbandryBlocks husbandry;         // wool colours (after everything: ids stay put)
    EnchantingBlocks enchanting;       // enchanting table, bookshelf, anvil, grindstone, smithing table
};

GameBlocks registerGameBlocks(world::BlockRegistry& registry);

} // namespace dc::game
