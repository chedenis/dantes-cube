// Surface biomes (dc/worldgen/biome.hpp, docs/biomes.md): the climate field,
// terrain shaping, biome surfaces, trees and plants, biome towns, animal spawn
// rules and the renderer's climate tint.

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <tuple>
#include <memory>
#include <optional>
#include <algorithm>

#include "blocks.hpp"
#include "climate_tint.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/worldgen/biome.hpp"
#include "dc/worldgen/generator.hpp"
#include "nature_features.hpp"
#include "towns.hpp"

using namespace dc;
using worldgen::Biome;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    world::BlockId id(const char* name) const { return r.find(name).value_or(world::BlockId{0xFFFF}); }
};

// Nearest column of a biome on a 32 m grid within `range` metres, or nullopt.
std::optional<ivec2> findBiome(const worldgen::Generator& g, Biome b, i32 range = 4000) {
    for (i32 ring = 0; ring * 32 <= range; ++ring)
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; ++dx)
                if (std::max(std::abs(dx), std::abs(dz)) == ring && g.biomeAt(dx * 32, dz * 32) == b)
                    return ivec2(dx * 32, dz * 32);
    return std::nullopt;
}

world::BlockId topBlock(const worldgen::Generator& g, i32 x, i32 z, i32* y = nullptr) {
    const i32 h = g.surfaceHeight(x, z);
    const ivec3 v(x, h, z);
    if (y)
        *y = h;
    return g.generate(world::chunkOf(v)).get(world::localOf(v));
}

} // namespace

TEST(Climate, IsDeterministicSmoothAndBounded) {
    const worldgen::ClimateField f = worldgen::climateFieldFor(worldgen::Seed{77});
    const worldgen::ClimateField again = worldgen::climateFieldFor(worldgen::Seed{77});
    EXPECT_EQ(f.seeds, again.seeds);
    EXPECT_NE(f.seeds, worldgen::climateFieldFor(worldgen::Seed{78}).seeds);
    for (i32 i = 0; i < 200; ++i) {
        const f32 x = static_cast<f32>(i * 977 - 90000), z = static_cast<f32>(i * 613 - 60000);
        const worldgen::Climate a = worldgen::sampleClimate(f, x, z);
        const worldgen::Climate b = worldgen::sampleClimate(f, x + 1.0f, z);
        EXPECT_EQ(a.temperature, worldgen::sampleClimate(f, x, z).temperature);
        for (f32 v : {a.temperature, a.humidity, a.variety})
            EXPECT_TRUE(v >= -1.0f && v <= 1.0f);
        EXPECT_TRUE(a.mountains >= 0.0f && a.mountains <= 1.0f);
        // One metre apart the climate barely moves: borders are smooth, not noisy.
        EXPECT_LT(std::abs(a.temperature - b.temperature), 0.03f);
        EXPECT_LT(std::abs(a.humidity - b.humidity), 0.03f);
    }
}

TEST(Biomes, SpawnIsAMeadowAndEveryBiomeExists) {
    Game game;
    for (u64 seed : {1ull, 2ull, 0xDA17E5C0BEull}) {
        const worldgen::Generator g(game.r, worldgen::Seed{seed});
        const worldgen::Climate c = g.climateAt(0, 0);
        EXPECT_NEAR(c.temperature, 0.05f, 1e-4f);
        EXPECT_EQ(c.mountains, 0.0f);
        const Biome b = g.biomeAt(0, 0);
        EXPECT_TRUE(b == Biome::Meadow || b == Biome::Beach || b == Biome::Ocean) << worldgen::toString(b);
    }
    const worldgen::Generator g(game.r, worldgen::Seed{1});
    std::map<Biome, u32> seen;
    for (i32 z = -3000; z <= 3000; z += 24)
        for (i32 x = -3000; x <= 3000; x += 24)
            ++seen[g.biomeAt(x, z)];
    for (usize i = 0; i < static_cast<usize>(Biome::Count); ++i)
        EXPECT_GT(seen[static_cast<Biome>(i)], 0u) << worldgen::toString(static_cast<Biome>(i));
}

TEST(Biomes, ClimateAtMatchesGeneratedTerrain) {
    // surfaceHeight() (climate interpolated through climateAt) and generate()
    // (the chunk's own climate lattice) must agree column for column.
    Game game;
    const worldgen::Generator g(game.r, worldgen::Seed{5});
    std::map<std::tuple<i32, i32, i32>, world::ChunkData> cache;
    auto at = [&](ivec3 v) {
        const world::ChunkCoord c = world::chunkOf(v);
        auto it = cache.find({c.v.x, c.v.y, c.v.z});
        if (it == cache.end())
            it = cache.emplace(std::tuple{c.v.x, c.v.y, c.v.z}, g.generate(c)).first;
        return it->second.get(world::localOf(v));
    };
    u32 match = 0, total = 0;
    for (const ivec2 c : {ivec2(0, 0), ivec2(700, -300), ivec2(-1500, 900), ivec2(2300, 2300)})
        for (i32 dz = 0; dz < 40; dz += 3)
            for (i32 dx = 0; dx < 40; dx += 3) {
                const i32 x = c.x + dx, z = c.y + dz;
                const i32 sh = g.surfaceHeight(x, z);
                i32 top = sh + 8;
                while (top > sh - 8 && at(ivec3(x, top, z)) == world::kAir)
                    --top;
                ++total;
                // Exact, or a lake/pond carved into the column (water above the floor).
                const world::BlockId above = at(ivec3(x, top, z));
                match += top == sh || game.r.info(above).fluid != world::Fluid::None ? 1u : 0u;
            }
    EXPECT_GE(match * 100, total * 95) << match << " of " << total;
}

TEST(Biomes, SurfacesUseTheirBlocks) {
    Game game;
    const worldgen::Generator g(game.r, worldgen::Seed{1});
    const std::pair<Biome, std::vector<const char*>> cases[] = {
        {Biome::Desert, {"sand"}},          {Biome::Badlands, {"red_sand"}},
        {Biome::SnowyPeaks, {"snow"}},      {Biome::SnowyPlains, {"snowy_grass", "sand", "gravel"}},
        {Biome::Taiga, {"grass", "podzol"}}, {Biome::Swamp, {"grass", "mud", "clay"}},
    };
    for (const auto& [biome, names] : cases) {
        const auto at = findBiome(g, biome);
        ASSERT_TRUE(at.has_value()) << worldgen::toString(biome);
        u32 ok = 0, total = 0;
        for (i32 d = 0; d < 6; ++d) {
            const i32 x = at->x + d * 3, z = at->y + d;
            if (g.biomeAt(x, z) != biome)
                continue;
            const world::BlockId top = topBlock(g, x, z);
            ++total;
            for (const char* n : names)
                ok += top == game.id(n) ? 1u : 0u;
        }
        EXPECT_GT(total, 0u);
        EXPECT_GE(ok * 10, total * 6) << worldgen::toString(biome) << " top is " << game.r.info(topBlock(g, at->x, at->y)).name;
    }
}

TEST(Biomes, MountainsRiseAboveTheOldHills) {
    Game game;
    const worldgen::Generator g(game.r, worldgen::Seed{1});
    const i32 oldTop = g.params().seaLevel + g.params().surfaceAmplitude;
    EXPECT_GT(g.maxSurfaceHeight(), oldTop);
    i32 highest = INT32_MIN;
    for (i32 z = -3000; z <= 3000; z += 32)
        for (i32 x = -3000; x <= 3000; x += 32)
            highest = std::max(highest, g.surfaceHeight(x, z));
    EXPECT_GT(highest, oldTop + 10);
    EXPECT_LE(highest, g.maxSurfaceHeight());
    // Chunks above maxSurfaceHeight are sky.
    EXPECT_TRUE(g.generate(world::chunkOf(ivec3(0, g.maxSurfaceHeight() + 33, 0))).isEmpty());
}

TEST(Biomes, TreesAndPlantsFollowTheBiome) {
    Game game;
    worldgen::Generator g(game.r, worldgen::Seed{1});
    g.addFeaturePass(game::makeNatureFeatures(game.r));
    auto countIn = [&](Biome biome, std::initializer_list<const char*> names) {
        const auto at = findBiome(g, biome);
        EXPECT_TRUE(at.has_value()) << worldgen::toString(biome);
        if (!at)
            return std::map<std::string, u32>{};
        std::map<std::string, u32> n;
        const world::ChunkCoord c0 = world::chunkOf(ivec3(at->x, g.surfaceHeight(at->x, at->y), at->y));
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                for (i32 dy = 0; dy <= 1; ++dy) {
                    const world::ChunkData c = g.generate(world::ChunkCoord(c0.v + ivec3(dx, dy, dz)));
                    for (u32 i = 0; i < world::kChunkVolume; ++i)
                        for (const char* name : names)
                            n[name] += c.get(i) == game.id(name) ? 1u : 0u;
                }
        return n;
    };
    auto jungle = countIn(Biome::Jungle, {"jungle_log", "acacia_log", "cherry_log"});
    EXPECT_GT(jungle["jungle_log"], jungle["acacia_log"]); // savanna trees may stand at the border
    auto cherry = countIn(Biome::CherryGrove, {"cherry_log", "cherry_leaves", "jungle_log"});
    EXPECT_GT(cherry["cherry_leaves"], 0u);
    auto birch = countIn(Biome::BirchForest, {"birch_log", "dark_oak_log"});
    EXPECT_GT(birch["birch_log"], 0u);
    auto dark = countIn(Biome::DarkForest, {"dark_oak_log"});
    EXPECT_GT(dark["dark_oak_log"], 0u);
    auto savanna = countIn(Biome::Savanna, {"acacia_log", "cactus"});
    EXPECT_GT(savanna["acacia_log"], 0u);
    auto desert = countIn(Biome::Desert, {"cactus", "oak_log", "jungle_log"});
    EXPECT_GT(desert["cactus"], 0u);
    EXPECT_EQ(desert["jungle_log"], 0u);
}

TEST(Biomes, TreesInEveryBiomeAgreeAcrossChunkOrder) {
    Game game;
    worldgen::Generator g(game.r, worldgen::Seed{1});
    g.addFeaturePass(game::makeNatureFeatures(game.r));
    for (Biome biome : {Biome::Jungle, Biome::Savanna, Biome::CherryGrove, Biome::DarkForest}) {
        const auto at = findBiome(g, biome);
        ASSERT_TRUE(at.has_value());
        const world::ChunkCoord a = world::chunkOf(ivec3(at->x, g.surfaceHeight(at->x, at->y), at->y));
        const world::ChunkCoord b(a.v + ivec3(1, 0, 0));
        const world::ChunkData b1 = g.generate(b), a1 = g.generate(a);
        const world::ChunkData a2 = g.generate(a), b2 = g.generate(b);
        for (u32 i = 0; i < world::kChunkVolume; ++i) {
            ASSERT_EQ(a1.get(i), a2.get(i));
            ASSERT_EQ(b1.get(i), b2.get(i));
        }
    }
}

TEST(Biomes, DryAndColdTownsGetTheirStyles) {
    Game game;
    auto towns = std::make_shared<game::TownPass>(game.r);
    worldgen::Generator g(game.r, worldgen::Seed{1});
    g.addFeaturePass(towns);
    u32 desert = 0, alpine = 0;
    for (const game::TownInfo& t : towns->townsNear(g, {0, 0}, 4000)) {
        const Biome b = g.biomeAt(t.centre.x, t.centre.z, t.centre.y);
        if (t.style == game::TownStyle::Desert) {
            ++desert;
            EXPECT_TRUE(b == Biome::Desert || b == Biome::Badlands || b == Biome::Savanna) << worldgen::toString(b);
            if (desert == 1) { // the plaza's surroundings are sand, not grass
                EXPECT_NE(topBlock(g, t.centre.x + t.radius - 2, t.centre.z), game.id("grass"));
            }
        }
        if (t.style == game::TownStyle::Alpine) {
            ++alpine;
            EXPECT_TRUE(b == Biome::SnowyPlains || b == Biome::Taiga || b == Biome::SnowyPeaks) << worldgen::toString(b);
        }
    }
    EXPECT_GT(desert, 0u);
    EXPECT_GT(alpine, 0u);
}

TEST(Biomes, AnimalsSpawnInTheirBiomes) {
    const creatures::Catalog& catalog = creatures::defaultCatalog();
    auto rulesOf = [&](const char* name) {
        for (usize i = 1; i < catalog.size(); ++i)
            if (catalog.get(static_cast<creatures::ArchetypeId>(i)).name == name)
                return catalog.get(static_cast<creatures::ArchetypeId>(i)).spawns;
        return std::vector<creatures::SpawnRule>{};
    };
    auto allows = [](const std::vector<creatures::SpawnRule>& rules, Biome b) {
        for (const auto& r : rules)
            if (r.biomes.empty() || std::find(r.biomes.begin(), r.biomes.end(), b) != r.biomes.end())
                return true;
        return false;
    };
    EXPECT_TRUE(allows(rulesOf("crab"), Biome::Beach));
    EXPECT_FALSE(allows(rulesOf("crab"), Biome::Desert));
    EXPECT_TRUE(allows(rulesOf("frog"), Biome::Swamp));
    EXPECT_FALSE(allows(rulesOf("frog"), Biome::SnowyPlains));
    EXPECT_TRUE(allows(rulesOf("fawn"), Biome::Forest));
    EXPECT_FALSE(allows(rulesOf("fawn"), Biome::Desert));
    EXPECT_TRUE(allows(rulesOf("rabbit"), Biome::SnowyPlains));
}

TEST(Biomes, ClimateTintIsNeutralInTheMeadow) {
    const render::ClimateTint t = client::makeClimateTint(worldgen::climateFieldFor(worldgen::Seed{3}));
    EXPECT_TRUE(t.enabled);
    // Row 1 (humidity -0.5), column 2 (temperature 0): the meadow, the pack's default look.
    for (int k = 0; k < 3; ++k) {
        EXPECT_NEAR(t.plants[1 * 5 + 2][k], 1.0f, 1e-5f);
        EXPECT_NEAR(t.water[1 * 5 + 2][k], 1.0f, 1e-5f);
    }
    // Savanna grass is yellower (more red) and swamp grass darker than the meadow's.
    EXPECT_GT(t.plants[2 * 5 + 3].r, 1.1f);
    EXPECT_LT(t.plants[4 * 5 + 2].g, 0.9f);
    // Tropical seas use the lagoon water layer; temperate and cold ones keep the default.
    EXPECT_EQ(t.lagoon[3 * 5 + 4], 1.0f);
    EXPECT_EQ(t.lagoon[2 * 5 + 3], 1.0f);
    EXPECT_EQ(t.lagoon[1 * 5 + 2], 0.0f);
    EXPECT_EQ(t.lagoon[4 * 5 + 0], 0.0f);
}

TEST(Biomes, NoTreesOverLakes) {
    // A forest lake (seed 0x5EED) once grew an oak trunk straight out of the water.
    Game game;
    worldgen::Generator g(game.r, worldgen::Seed{0x5EED});
    g.addFeaturePass(game::makeNatureFeatures(game.r));
    EXPECT_TRUE(g.nearWaterFeature(-149, -268, 0));
    EXPECT_FALSE(g.nearWaterFeature(0, 0, 4)); // spawn stays dry
    std::map<std::tuple<i32, i32, i32>, world::ChunkData> cache;
    auto at = [&](ivec3 v) {
        const world::ChunkCoord c = world::chunkOf(v);
        auto it = cache.find({c.v.x, c.v.y, c.v.z});
        if (it == cache.end())
            it = cache.emplace(std::tuple{c.v.x, c.v.y, c.v.z}, g.generate(c)).first;
        return it->second.get(world::localOf(v));
    };
    for (i32 z = -290; z <= -250; ++z)
        for (i32 x = -170; x <= -130; ++x)
            for (i32 y = 0; y <= 12; ++y)
                if (std::string_view(game.r.info(at(ivec3(x, y, z))).name).ends_with("_log")) {
                    ASSERT_EQ(game.r.info(at(ivec3(x, y - 1, z))).fluid, world::Fluid::None) << x << "," << y << "," << z;
                }
}
