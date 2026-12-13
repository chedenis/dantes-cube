#pragma once
// Surface biomes (frozen interface).
//
// A smooth climate field (temperature, humidity, variety, mountains) covers
// the surface. Generator::biomeAt() turns it, with the terrain height, into a
// biome that sets the surface blocks, the terrain shape (mountains, swamp
// flats, badland mesas), and what game content grows and spawns there (trees,
// plants, animals, town styles).
//
// The climate field is plain value noise over an integer hash, so the
// renderer can evaluate the same field per texel (shaders/climate.glsl) and
// colour grass, leaves and water smoothly across biome borders. Gameplay
// decisions always come from the C++ field; the shader copy is only for colour.

#include <array>
#include <string_view>

#include "dc/core/types.hpp"

namespace dc::worldgen {

enum class Biome : u8 {
    Ocean,       // sea floor below the beach line
    Beach,       // sand at the waterline
    Meadow,      // temperate grassland, a few oaks, flowers (the spawn biome)
    FlowerField, // temperate, dense flowers, almost no trees
    Forest,      // temperate and wet: oak with some birch
    BirchForest, // cool and wet: birch
    DarkForest,  // temperate and very wet: dense dark oak, podzol
    CherryGrove, // temperate hills: cherry trees and pink petals
    Taiga,       // cold: pine, podzol and ferns
    SnowyPlains, // very cold: snowy grass, lone pines
    SnowyPeaks,  // above the snow line: snow over stone
    Desert,      // hot and dry: sand over sandstone, cactus, dead bushes
    Badlands,    // hot, very dry: red sand and terracotta mesas
    Savanna,     // hot, half dry: acacia and dry grass
    Jungle,      // hot and wet: tall jungle trees, bamboo, ferns
    Swamp,       // temperate, soaked: flat, shallow pools, mud
    Count
};

std::string_view toString(Biome biome);

// Climate at a column. Temperature and humidity run about -1..1 (0 is the
// temperate middle), variety -1..1 picks between sibling biomes, mountains
// 0..1 lifts the terrain into ranges.
struct Climate {
    f32 temperature = 0.0f;
    f32 humidity = 0.0f;
    f32 variety = 0.0f;
    f32 mountains = 0.0f;
};

// The climate field's constants for one world: per-field 32-bit seeds and
// noise cell sizes in metres. Everything the renderer needs to evaluate the
// same field (dc::render::ClimateTint copies it).
struct ClimateField {
    std::array<u32, 5> seeds{};   // temperature, humidity, variety, mountains, warp
    std::array<f32, 5> cellSize{}; // metres per lowest-octave noise cell, same order
    f32 warp = 0.0f;              // domain warp amplitude in metres
    f32 spawnRadius = 0.0f;       // climate fades to a temperate meadow inside this radius of (0, 0)
};

// Pure climate function shared by worldgen and (as GLSL) the renderer.
Climate sampleClimate(const ClimateField& field, f32 x, f32 z);

// Colours of biome-tinted layers in a biome (RGB8, 0xRRGGBB), and the
// colour they are multiplied relative to (the meadow colour = texture default).
struct BiomeColors {
    u32 grass = 0;
    u32 foliage = 0;
    u32 water = 0;
};
BiomeColors biomeColors(Biome biome);

} // namespace dc::worldgen
