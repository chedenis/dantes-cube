#include "climate_tint.hpp"

#include <cmath>

namespace dc::client {

namespace {

vec3 linear(u32 rgb) {
    auto ch = [](u32 v) { return std::pow(static_cast<f32>(v & 0xFFu) / 255.0f, 2.2f); };
    return vec3(ch(rgb >> 16), ch(rgb >> 8), ch(rgb));
}

// The land biome at each table cell (rows: humidity dry..wet, columns:
// temperature cold..hot), matching worldgen's classification at variety 0.
constexpr worldgen::Biome kTable[5][5] = {
    {worldgen::Biome::SnowyPlains, worldgen::Biome::Taiga, worldgen::Biome::Meadow, worldgen::Biome::Desert,
     worldgen::Biome::Badlands},
    {worldgen::Biome::SnowyPlains, worldgen::Biome::Taiga, worldgen::Biome::Meadow, worldgen::Biome::Desert,
     worldgen::Biome::Desert},
    {worldgen::Biome::SnowyPlains, worldgen::Biome::Taiga, worldgen::Biome::Forest, worldgen::Biome::Savanna,
     worldgen::Biome::Savanna},
    {worldgen::Biome::SnowyPlains, worldgen::Biome::Taiga, worldgen::Biome::DarkForest, worldgen::Biome::Jungle,
     worldgen::Biome::Jungle},
    {worldgen::Biome::SnowyPlains, worldgen::Biome::Taiga, worldgen::Biome::Swamp, worldgen::Biome::Jungle,
     worldgen::Biome::Jungle},
};

} // namespace

render::ClimateTint makeClimateTint(const worldgen::ClimateField& f) {
    render::ClimateTint t;
    t.enabled = true;
    t.seeds = f.seeds;
    t.cellSize = f.cellSize;
    t.warp = f.warp;
    t.spawnRadius = f.spawnRadius;
    const worldgen::BiomeColors meadow = worldgen::biomeColors(worldgen::Biome::Meadow);
    const vec3 g0 = linear(meadow.grass), w0 = linear(meadow.water);
    for (usize row = 0; row < 5; ++row)
        for (usize col = 0; col < 5; ++col) {
            const worldgen::BiomeColors c = worldgen::biomeColors(kTable[row][col]);
            // Gentle multipliers: a channel the meadow barely has (blue in grass)
            // would otherwise be amplified many times over.
            t.plants[row * 5 + col] = glm::clamp(linear(c.grass) / g0, vec3(0.5f), vec3(1.7f));
            // Hot climates (Ches, 2026-12-13): the painted lagoon water layer
            // (fluids option C) instead of the storybook cobalt (option D).
            // Its colour is painted, so tinted water there stays neutral.
            const bool tropical = col >= 3;
            t.lagoon[row * 5 + col] = tropical ? 1.0f : 0.0f;
            t.water[row * 5 + col] =
                tropical ? vec3(1.0f) : glm::clamp(linear(c.water) / w0, vec3(0.5f), vec3(1.7f));
        }
    return t;
}

} // namespace dc::client
