// Real terrain: wherever a player ends up in generated water, walking (or
// swimming) toward the nearest land gets them out with normal controls.
// Ches got stuck at a lake edge and in a hollow; the hand-built scenes in
// fluid_test.cpp missed those shapes, so this sweeps generated shorelines.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string_view>

#include "blocks.hpp"
#include "discoveries.hpp"
#include "structures.hpp"
#include "towns.hpp"
#include "nature_features.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

using namespace dc;
using namespace dc::world;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;

struct Terrain {
    BlockRegistry reg;
    std::optional<worldgen::Generator> gen;
    World w{reg};
    Terrain(u64 seed, ivec2 centre, i32 radiusChunks) {
        game::registerGameBlocks(reg);
        gen.emplace(reg, worldgen::Seed{seed});
        gen->addFeaturePass(game::makeNatureFeatures(reg));
        const ChunkCoord c = chunkOf(ivec3(centre.x, 0, centre.y));
        for (i32 y = -2; y <= 2; ++y)
            for (i32 z = -radiusChunks; z <= radiusChunks; ++z)
                for (i32 x = -radiusChunks; x <= radiusChunks; ++x) {
                    const ChunkCoord cc(c.v + ivec3(x, y, z));
                    w.insertChunk(cc, gen->generate(cc));
                }
    }
    bool solid(ivec3 v) const { return reg.isSolid(w.getBlock(v)); }
    Fluid fluid(ivec3 v) const { return reg.fluid(w.getBlock(v)); }
    // Highest ground voxel in the column within [lo, hi] (not air, not a
    // tree: canopies over a beach are not banks), or lo - 1.
    i32 top(i32 x, i32 z, i32 lo, i32 hi) const {
        for (i32 y = hi; y >= lo; --y) {
            const BlockId b = w.getBlock({x, y, z});
            if (b == kAir)
                continue;
            const std::string_view name = reg.info(b).name;
            if (name.find("leaves") != std::string_view::npos || name.find("needles") != std::string_view::npos ||
                name.find("log") != std::string_view::npos)
                continue;
            return y;
        }
        return lo - 1;
    }
};

struct Case {
    ivec3 water;  // the surface water voxel the player starts in
    ivec3 land;   // nearest dry standing spot (air voxel above solid ground)
    i32 rise = 0; // land ground top minus water surface top, in blocks
};

struct Tally {
    int tried = 0, stuck = 0, lakes = 0, noExit = 0, noLand = 0;
};

// Every `step` metres over the loaded area around `centre`: start in the
// surface water there and head for the nearest bank, four ways (straight or
// at an angle, with or without jump held).
void sweep(u64 seed, ivec2 centre, i32 radiusChunks, i32 step, Tally& n) {
    {
        Terrain t(seed, centre, radiusChunks);
        const i32 lo = -60, hi = 90, span = radiusChunks * 32;
        const ivec3 base = chunkOf(ivec3(centre.x, 0, centre.y)).origin();
        for (i32 z = base.z - span + 8; z < base.z + span + 24; z += step)
            for (i32 x = base.x - span + 8; x < base.x + span + 24; x += step) {
                const i32 y = t.top(x, z, lo, hi);
                if (t.fluid({x, y, z}) != Fluid::Water)
                    continue;
                // Nearest dry land within 10 m: solid, non-fluid top, two air above.
                std::optional<Case> best;
                f32 bestD = 1e9f;
                for (i32 dz = -10; dz <= 10; ++dz)
                    for (i32 dx = -10; dx <= 10; ++dx) {
                        const i32 lx = x + dx, lz = z + dz;
                        const i32 ly = t.top(lx, lz, lo, hi);
                        if (!t.solid({lx, ly, lz}) || t.fluid({lx, ly, lz}) != Fluid::None)
                            continue;
                        if (ly > y + 6)
                            continue; // a cliff: not where anyone climbs out
                        const f32 d = std::sqrt(static_cast<f32>(dx * dx + dz * dz));
                        if (d < bestD) {
                            bestD = d;
                            best = Case{{x, y, z}, {lx, ly + 1, lz}, ly - y};
                        }
                    }
                if (!best) {
                    ++n.noLand; // open water
                    continue;
                }
                if (best->rise > 1) {
                    std::printf("high bank: seed %llu water %d,%d,%d rise %d\n", static_cast<unsigned long long>(seed), x, y,
                                z, best->rise);
                    ++n.noExit; // nothing low enough nearby; a different shore is the way out
                    continue;
                }
                if (y > 0)
                    ++n.lakes;
                // Head straight at the shore, or at an angle (it still pushes into the bank).
                for (const int variant : {0, 1, 2, 3}) {
                    const bool jump = variant % 2 == 1;
                    const f32 skew = variant < 2 ? 0.0f : 0.6f;
                    ++n.tried;
                    MoveState s;
                    // Floating at the surface, or standing on the bottom of shallow water.
                    i32 floor = y;
                    while (floor > y - 3 && !t.solid({x, floor - 1, z}))
                        --floor;
                    s.position = vec3(static_cast<f32>(x) + 0.5f,
                                      std::max(static_cast<f32>(floor), static_cast<f32>(y + 1) - 1.15f),
                                      static_cast<f32>(z) + 0.5f);
                    MoveInput in;
                    in.move = {0.0f, 1.0f};
                    in.jump = jump;
                    bool out = false;
                    for (int i = 0; i < 30 * 15 && !out; ++i) {
                        const vec2 to = (vec2(ivec2(best->land.x, best->land.z)) + vec2(0.5f)) - vec2(s.position.x, s.position.z);
                        in.yaw = std::atan2(-to.x, -to.y) + (glm::length(to) > 1.5f ? skew : 0.0f);
                        in.move = glm::length(to) < 0.3f ? vec2(0.0f) : vec2(0.0f, 1.0f);
                        s = stepMovement(s, in, t.w, kDt);
                        const ivec3 feet = voxelAt(s.position + vec3(0.0f, 0.05f, 0.0f));
                        out = s.onGround && t.fluid(feet) == Fluid::None && t.fluid(feet - ivec3(0, 1, 0)) == Fluid::None;
                    }
                    if (!out) {
                        ++n.stuck;
                        if (n.stuck <= 40)
                            std::printf("stuck: seed %llu water %d,%d,%d land %d,%d,%d rise %d variant %d -> %.2f,%.2f,%.2f\n",
                                        static_cast<unsigned long long>(seed), x, y, z, best->land.x, best->land.y,
                                        best->land.z, best->rise, variant, s.position.x, s.position.y, s.position.z);
                    }
                }
            }
    }
}

} // namespace

TEST(Shore, PlayersCanAlwaysLeaveGeneratedWater) {
    Tally n;
    for (u64 seed : {0x5EEDull, 1ull, 7ull})
        sweep(seed, {0, 0}, 4, 8, n);
    // Lakes (found with dc_fluid_shot --find lake), every metre: small bowls on hillsides.
    sweep(1, {-288, -180}, 1, 1, n);
    sweep(1, {537, -51}, 1, 1, n);
    sweep(7, {217, -111}, 1, 1, n);
    sweep(7, {129, 273}, 1, 1, n);
    sweep(0x5EED, {-144, -276}, 1, 1, n);
    sweep(0x5EED, {508, 50}, 1, 1, n);
    std::printf("shore sweep: %d tries (%d in lakes), %d stuck, %d open water, %d spots with no bank within a block of the water in 10 m\n",
                n.tried, n.lakes, n.stuck, n.noLand, n.noExit);
    EXPECT_GT(n.tried, 1000);
    EXPECT_GT(n.lakes, 40);
    EXPECT_EQ(n.stuck, 0);
    EXPECT_EQ(n.noExit, 0) << "water with no bank low enough to climb within 10 m";
}

// Ches saw a lake whose edge stood a block above the grass beside it: a dip
// in the bank (or a cave mouth) left open air at the water's level, so the
// water's side showed above the ground and, once it moved, it flooded the low
// land. Every generated surface water voxel must be held in on all four sides.
TEST(Shore, GeneratedLakesHaveNoOpenSides) {
    struct Site {
        u64 seed;
        ivec2 at;
    };
    // Lake sites from dc_fluid_shot --find lake / --find wateredge (the last
    // four had open sides before the fix).
    const Site sites[] = {{1, {-288, -180}}, {1, {537, -51}},   {7, {217, -111}},  {7, {129, 273}},
                          {0x5EED, {-144, -276}}, {0x5EED, {508, 50}}, {1, {601, -710}}, {2, {-135, -189}},
                          {3, {-148, 845}},  {5, {360, 682}}};
    int surface = 0, open = 0;
    for (const Site& s : sites) {
        Terrain t(s.seed, s.at, 1);
        const ivec3 base = chunkOf(ivec3(s.at.x, 0, s.at.y)).origin();
        for (i32 z = base.z - 24; z < base.z + 56; ++z)
            for (i32 x = base.x - 24; x < base.x + 56; ++x)
                for (i32 y = 1; y < 60; ++y) {
                    if (t.fluid({x, y, z}) != Fluid::Water || t.w.getBlock({x, y + 1, z}) != kAir)
                        continue;
                    ++surface;
                    for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                        if (t.w.getBlock(ivec3(x, y, z) + d) == kAir) {
                            if (++open <= 20)
                                std::printf("open lake side: seed %llu water %d,%d,%d toward %d,%d\n",
                                            static_cast<unsigned long long>(s.seed), x, y, z, d.x, d.z);
                        }
                }
    }
    EXPECT_GT(surface, 200);
    EXPECT_EQ(open, 0);
}

// The same with every surface feature pass the game runs: Ches's home town
// lowered ground beside the sea below sea level and cleared it to air, so the
// sea stood a block above the town's grass (and rabbits hopped about in the pit).
TEST(Shore, GeneratedWaterWithTownsHasNoOpenSides) {
    int surface = 0, open = 0;
    for (u64 seed : {1ull, 2ull, 3ull}) {
        BlockRegistry reg;
        game::registerGameBlocks(reg);
        worldgen::Generator gen(reg, worldgen::Seed{seed});
        auto towns = std::make_shared<game::TownPass>(reg);
        auto structures = std::make_shared<game::StructurePass>(reg, towns);
        auto discoveries = std::make_shared<game::DiscoveryPass>(reg, towns, structures);
        gen.addFeaturePass(game::makeNatureFeatures(reg, game::worldReservedGround(towns, structures, discoveries)));
        gen.addFeaturePass(towns);
        gen.addFeaturePass(discoveries);
        gen.addFeaturePass(structures);
        const BlockId water = reg.find("water").value();
        // The home town and its shore (all three seeds' towns reached the sea).
        for (i32 cz = -4; cz < 4; ++cz)
            for (i32 cx = -4; cx < 4; ++cx)
                for (i32 cy = -1; cy <= 0; ++cy) {
                    const ChunkCoord cc(cx, cy, cz);
                    const ChunkData c = gen.generate(cc);
                    for (i32 y = 0; y < kChunkSize - 1; ++y)
                        for (i32 z = 1; z < kChunkSize - 1; ++z)
                            for (i32 x = 1; x < kChunkSize - 1; ++x) {
                                if (c.get(localIndex(x, y, z)) != water)
                                    continue;
                                if (c.get(localIndex(x, y + 1, z)) == kAir)
                                    ++surface;
                                for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                                    if (c.get(localIndex(ivec3(x, y, z) + d)) == kAir && ++open <= 20) {
                                        const ivec3 p = cc.origin() + ivec3(x, y, z);
                                        std::printf("open water side: seed %llu %d,%d,%d toward %d,%d\n",
                                                    static_cast<unsigned long long>(seed), p.x, p.y, p.z, d.x, d.z);
                                    }
                            }
                }
    }
    EXPECT_GT(surface, 1000);
    EXPECT_EQ(open, 0);
}
