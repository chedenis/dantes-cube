// Surface biomes: climate field, classification and biome colours.
// TODO(biomes): the climate field and classification land in the biomes PR;
// this stub keeps the header PR building (every column is a meadow).

#include "dc/worldgen/biome.hpp"

#include "dc/worldgen/generator.hpp"

namespace dc::worldgen {

std::string_view toString(Biome biome) {
    switch (biome) {
    case Biome::Ocean: return "ocean";
    case Biome::Beach: return "beach";
    case Biome::Meadow: return "meadow";
    case Biome::FlowerField: return "flower_field";
    case Biome::Forest: return "forest";
    case Biome::BirchForest: return "birch_forest";
    case Biome::DarkForest: return "dark_forest";
    case Biome::CherryGrove: return "cherry_grove";
    case Biome::Taiga: return "taiga";
    case Biome::SnowyPlains: return "snowy_plains";
    case Biome::SnowyPeaks: return "snowy_peaks";
    case Biome::Desert: return "desert";
    case Biome::Badlands: return "badlands";
    case Biome::Savanna: return "savanna";
    case Biome::Jungle: return "jungle";
    case Biome::Swamp: return "swamp";
    case Biome::Count: break;
    }
    return "?";
}

Climate sampleClimate(const ClimateField&, f32, f32) { return {}; }

BiomeColors biomeColors(Biome) { return {}; }

i32 Generator::maxSurfaceHeight() const { return m_params.seaLevel + m_params.surfaceAmplitude; }

Climate Generator::climateAt(i32, i32) const { return {}; }

Biome Generator::biomeAt(i32 x, i32 z) const { return biomeAt(x, z, surfaceHeight(x, z)); }

Biome Generator::biomeAt(i32, i32, i32 surfaceY) const {
    if (surfaceY < m_params.seaLevel - 2)
        return Biome::Ocean;
    if (surfaceY <= m_params.seaLevel + 1)
        return Biome::Beach;
    return Biome::Meadow;
}

} // namespace dc::worldgen

namespace dc::worldgen {

ClimateField climateFieldFor(Seed, const GeneratorParams&) { return {}; }

} // namespace dc::worldgen

namespace dc::worldgen {

bool Generator::nearWaterFeature(i32, i32, i32) const { return false; } // TODO(biomes): water.cpp

} // namespace dc::worldgen
