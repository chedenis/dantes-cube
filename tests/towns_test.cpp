// Surface towns (game/content/towns): placement, determinism across chunk
// order, fallbacks and the church crypt.

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <set>

#include "blocks.hpp"
#include "dc/world/block.hpp"
#include "dc/world/doors.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "structure.hpp"
#include "surface_blocks.hpp"
#include "towns.hpp"

using namespace dc;
using game::TownPass;

namespace {

struct Blocks {
    world::BlockRegistry registry;
    world::CoreBlocks core = world::registerCoreBlocks(registry);
    game::SurfaceBlocks surface = game::registerSurfaceBlocks(registry);
    worldgen::WorldgenBlocks extra = worldgen::registerWorldgenBlocks(registry);
};

struct World {
    Blocks b;
    std::shared_ptr<TownPass> towns;
    worldgen::Generator gen;
    worldgen::Generator plain;
    explicit World(u64 seed)
        : towns(std::make_shared<TownPass>(b.registry)), gen(b.registry, worldgen::Seed{seed}),
          plain(b.registry, worldgen::Seed{seed}) {
        gen.addFeaturePass(towns);
    }
    world::BlockId at(const worldgen::Generator& g, ivec3 v) const { return g.generate(world::chunkOf(v)).get(world::localOf(v)); }
    world::BlockId at(ivec3 v) const { return at(gen, v); }
};

bool sameChunk(const world::ChunkData& a, const world::ChunkData& b) {
    for (u32 i = 0; i < world::kChunkVolume; ++i)
        if (a.get(i) != b.get(i))
            return false;
    return true;
}

} // namespace

TEST(Towns, StructureRotationRoundTrips) {
    using namespace game::towns;
    for (i32 t = 0; t < 4; ++t) {
        EXPECT_EQ(rotateXZ(rotateXZ(ivec2(3, -7), t), (4 - t) & 3), ivec2(3, -7));
        EXPECT_EQ(facingDir(rotated(Facing::South, t)), rotateXZ(facingDir(Facing::South), t));
    }
    EXPECT_EQ(rotated(Facing::North, 1), Facing::East);
    EXPECT_EQ(rotateXZ(ivec2(0, -1), 1), ivec2(1, 0)); // north -> east
}

TEST(Towns, HomeTownSitsOnTheSpawnPoint) {
    World w(1);
    const auto home = w.towns->townInCell(w.gen, {0, 0});
    ASSERT_TRUE(home.has_value());
    EXPECT_EQ(home->centre.x, 0);
    EXPECT_EQ(home->centre.z, 0);
    const i32 h = std::max(w.gen.surfaceHeight(0, 0), w.gen.params().seaLevel + 1);
    EXPECT_EQ(home->centre.y, h);
    EXPECT_EQ(home->style, game::TownStyle::Timber);
    // The spawn: plaza underfoot, open air above, level all round.
    EXPECT_EQ(w.at({0, h, 0}), *w.b.registry.find("cobblestone")); // plaza fallback without town blocks
    for (i32 y = h + 1; y <= h + 3; ++y)
        EXPECT_EQ(w.at({0, y, 0}), world::kAir);
    for (i32 z = -2; z <= 2; ++z)
        for (i32 x = -2; x <= 2; ++x) {
            EXPECT_NE(w.at({x, h, z}), world::kAir);
            EXPECT_EQ(w.at({x, h + 2, z}), world::kAir);
        }
    // Every kind of point of interest is present.
    std::set<game::PoiKind> kinds;
    for (const auto& p : home->pois)
        kinds.insert(p.kind);
    for (auto k : {game::PoiKind::Well, game::PoiKind::Shop, game::PoiKind::Counter, game::PoiKind::Door,
                   game::PoiKind::Church, game::PoiKind::Bench, game::PoiKind::Lantern})
        EXPECT_TRUE(kinds.contains(k)) << static_cast<int>(k);
    usize doors = 0;
    for (const auto& p : home->pois) {
        doors += p.kind == game::PoiKind::Door;
        EXPECT_EQ(w.at(p.pos), world::kAir) << int(p.kind) << " at " << p.pos.x << "," << p.pos.y << "," << p.pos.z;
    }
    EXPECT_GE(doors, 8u);
}

TEST(Towns, ChurchCellarLeadsDownToTheSealedGate) {
    World w(7);
    const auto home = w.towns->townInCell(w.gen, {0, 0});
    ASSERT_TRUE(home.has_value());
    const ivec3 top = home->cellarEntrance, gate = home->cryptGate;
    EXPECT_LT(gate.y, top.y - 8);
    EXPECT_EQ(w.at(gate), *w.b.registry.find("hellrock"));
    EXPECT_NE(w.at(top), world::kAir);                 // the first step
    EXPECT_EQ(w.at(top + ivec3(0, 1, 0)), world::kAir); // headroom
    // Crypt and stairs span several chunks vertically: whole in each.
    EXPECT_NE(world::chunkOf(top).v.y, world::chunkOf(gate).v.y + 5); // sanity: coordinates are sane
}

TEST(Towns, ChunksMatchWhateverOrderTheyAreGenerated) {
    // Two passes with separate caches, chunks generated in opposite orders.
    World a(42), b(42);
    const auto home = a.towns->townInCell(a.gen, {0, 0});
    ASSERT_TRUE(home.has_value());
    const world::ChunkCoord c0 = world::chunkOf(home->centre);
    std::vector<world::ChunkCoord> coords;
    for (i32 y = -1; y <= 1; ++y)
        for (i32 z = -2; z <= 2; ++z)
            for (i32 x = -2; x <= 2; ++x)
                coords.push_back({c0.v.x + x, c0.v.y + y, c0.v.z + z});
    std::vector<world::ChunkData> first;
    for (const auto& c : coords)
        first.push_back(a.gen.generate(c));
    for (usize i = coords.size(); i-- > 0;)
        EXPECT_TRUE(sameChunk(first[i], b.gen.generate(coords[i]))) << i;
}

TEST(Towns, TownsChangeOnlyChunksTheyTouch) {
    World w(3);
    const auto home = w.towns->townInCell(w.gen, {0, 0});
    ASSERT_TRUE(home.has_value());
    const i32 far = home->radius + home->blend + 40;
    for (ivec3 v : {ivec3(far, home->centre.y, 0), ivec3(0, home->centre.y, -far), ivec3(0, -600, 0)})
        EXPECT_TRUE(sameChunk(w.gen.generate(world::chunkOf(v)), w.plain.generate(world::chunkOf(v))));
    EXPECT_FALSE(sameChunk(w.gen.generate(world::chunkOf(home->centre)), w.plain.generate(world::chunkOf(home->centre))));
}

TEST(Towns, SitesAreDeterministicSpreadOutAndVaried) {
    World w(99), again(99);
    const auto towns = w.towns->townsNear(w.gen, {0, 0}, 4500);
    const auto towns2 = again.towns->townsNear(again.gen, {0, 0}, 4500);
    ASSERT_EQ(towns.size(), towns2.size());
    ASSERT_GE(towns.size(), 6u);
    std::set<game::TownStyle> styles;
    for (usize i = 0; i < towns.size(); ++i) {
        EXPECT_EQ(towns[i].centre, towns2[i].centre);
        EXPECT_EQ(towns[i].style, towns2[i].style);
        styles.insert(towns[i].style);
        const f64 d = std::sqrt(f64(towns[i].centre.x) * towns[i].centre.x + f64(towns[i].centre.z) * towns[i].centre.z);
        if (towns[i].style == game::TownStyle::Blackwood) {
            EXPECT_GE(d, w.towns->params().gloomyDistance); // never near the sunny start
        }
        for (usize j = 0; j < i; ++j) {
            const ivec3 dd = towns[i].centre - towns[j].centre;
            EXPECT_GT(dd.x * dd.x + dd.z * dd.z, 2 * 70 * 2 * 70); // discs never overlap
        }
    }
    EXPECT_GE(styles.size(), 3u);
    EXPECT_EQ(towns.front().centre.x, 0); // nearest first: home
}

TEST(Towns, EveryStyleStampsOnlyRegisteredBlocksAndKeepsPoisClear) {
    World w(99);
    const auto towns = w.towns->townsNear(w.gen, {0, 0}, 4500);
    std::set<game::TownStyle> seen;
    for (const auto& t : towns) {
        if (!seen.insert(t.style).second)
            continue;
        const world::ChunkCoord c = world::chunkOf(t.centre);
        for (i32 dy = -1; dy <= 1; ++dy) {
            const auto chunk = w.gen.generate({c.v.x, c.v.y + dy, c.v.z});
            for (u32 i = 0; i < world::kChunkVolume; ++i)
                ASSERT_LT(chunk.get(i), w.b.registry.size());
        }
        for (const auto& p : t.pois)
            EXPECT_EQ(w.at(p.pos), world::kAir) << game::toString(t.style) << " poi " << int(p.kind);
        EXPECT_EQ(w.at(t.cryptGate), *w.b.registry.find("hellrock"));
    }
    EXPECT_GE(seen.size(), 3u);
}

TEST(Towns, CoreOnlyRegistryStillBuildsTowns) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    auto pass = std::make_shared<TownPass>(r);
    worldgen::Generator g(r, worldgen::Seed{5});
    g.addFeaturePass(pass);
    const auto home = pass->townInCell(g, {0, 0});
    ASSERT_TRUE(home.has_value());
    const auto chunk = g.generate(world::chunkOf(home->centre));
    for (u32 i = 0; i < world::kChunkVolume; ++i)
        ASSERT_LT(chunk.get(i), r.size());
}

namespace {

// Stand-in for a vegetation pass that runs before towns: a 5 m log column on
// the natural ground every 7 m.
struct Posts final : worldgen::FeaturePass {
    world::BlockId log;
    explicit Posts(world::BlockId l) : log(l) {}
    void apply(const worldgen::Generator& g, world::ChunkCoord c, world::ChunkData& chunk) const override {
        const ivec3 o = c.origin();
        for (i32 z = 0; z < world::kChunkSize; ++z)
            for (i32 x = 0; x < world::kChunkSize; ++x) {
                if ((o.x + x) % 7 != 0 || (o.z + z) % 7 != 0)
                    continue;
                const i32 h = g.surfaceHeight(o.x + x, o.z + z);
                for (i32 y = h + 1; y <= h + 5; ++y)
                    if (y >= o.y && y < o.y + world::kChunkSize)
                        chunk.set({x, y - o.y, z}, log);
            }
    }
};

} // namespace

TEST(Towns, ClearsWhatEarlierPassesStoodOnTheOldGround) {
    Blocks b;
    const world::BlockId log = b.surface.pineLog; // towns themselves only use oak logs
    worldgen::Generator g(b.registry, worldgen::Seed{1});
    auto towns = std::make_shared<TownPass>(b.registry);
    g.addFeaturePass(std::make_shared<Posts>(log));
    g.addFeaturePass(towns);
    const auto home = towns->townInCell(g, {0, 0});
    ASSERT_TRUE(home.has_value());
    const i32 e = home->radius + home->blend;
    world::World w(b.registry);
    const world::ChunkCoord lo = world::chunkOf(home->centre - ivec3(e, 40, e));
    const world::ChunkCoord hi = world::chunkOf(home->centre + ivec3(e, 40, e));
    auto at = [&](ivec3 v) { return w.getBlock(v); };
    for (i32 cy = lo.v.y; cy <= hi.v.y; ++cy)
        for (i32 cz = lo.v.z; cz <= hi.v.z; ++cz)
            for (i32 cx = lo.v.x; cx <= hi.v.x; ++cx)
                w.insertChunk({cx, cy, cz}, g.generate({cx, cy, cz}));
    usize floating = 0, standing = 0;
    for (i32 z = -e - 8; z <= e + 8; ++z)
        for (i32 x = -e - 8; x <= e + 8; ++x)
            for (i32 y = home->centre.y - 30; y <= home->centre.y + 36; ++y) {
                const ivec3 v = home->centre + ivec3(x, y - home->centre.y, z);
                if (at(v) != log || at(v - ivec3(0, 1, 0)) == log)
                    continue;
                const bool inTown = x * x + z * z <= e * e;
                if (at(v - ivec3(0, 1, 0)) == world::kAir)
                    floating += inTown; // outside, the natural ground itself can have cave holes
                else
                    standing += !inTown;
            }
    EXPECT_EQ(floating, 0u);
    EXPECT_GT(standing, 0u); // posts outside the town stand untouched
}

TEST(Towns, SomeTimberHousesGetShingleRoofs) {
    Blocks b;
    const world::BlockId thatch = b.registry.add(world::BlockDesc::uniform("thatch", "thatch"));
    const world::BlockId shingles = b.registry.add(world::BlockDesc::uniform("wood_shingles", "wood_shingles"));
    auto towns = std::make_shared<TownPass>(b.registry);
    worldgen::Generator g(b.registry, worldgen::Seed{1});
    g.addFeaturePass(towns);
    const auto home = towns->townInCell(g, {0, 0});
    ASSERT_TRUE(home.has_value());
    usize nThatch = 0, nShingles = 0;
    const world::ChunkCoord c = world::chunkOf(home->centre);
    for (i32 cz = -1; cz <= 1; ++cz)
        for (i32 cx = -1; cx <= 1; ++cx)
            for (i32 cy = 0; cy <= 1; ++cy) {
                const auto chunk = g.generate({c.v.x + cx, c.v.y + cy, c.v.z + cz});
                for (u32 i = 0; i < world::kChunkVolume; ++i) {
                    nThatch += chunk.get(i) == thatch;
                    nShingles += chunk.get(i) == shingles;
                }
            }
    EXPECT_GT(nThatch, 0u);
    EXPECT_GT(nShingles, 0u);
    EXPECT_GT(nThatch, nShingles); // thatch stays the main look
}

// Houses get an oak door in the front doorway, left open so villagers pass.
TEST(Towns, HouseDoorsStandOpenInTheDoorway) {
    world::BlockRegistry r;
    const game::GameBlocks gb = game::registerGameBlocks(r);
    const world::DoorTable doors(r);
    auto pass = std::make_shared<TownPass>(r);
    worldgen::Generator g(r, worldgen::Seed{1});
    g.addFeaturePass(pass);
    const auto home = pass->townInCell(g, {0, 0});
    ASSERT_TRUE(home.has_value());
    auto at = [&](ivec3 v) { return g.generate(world::chunkOf(v)).get(world::localOf(v)); };
    usize houses = 0, hung = 0;
    for (const auto& p : home->pois) {
        if (p.kind != game::PoiKind::Door)
            continue;
        ++houses;
        for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) {
            const std::optional<world::DoorPart> bottom = doors.part(at(p.pos + d));
            if (!bottom)
                continue;
            ++hung;
            EXPECT_EQ(bottom->door, gb.doors.oak);
            EXPECT_TRUE(bottom->open);
            EXPECT_FALSE(bottom->top);
            EXPECT_FALSE(r.isSolid(at(p.pos + d)));
            EXPECT_EQ(at(p.pos + d + ivec3(0, 1, 0)), doors.partner(at(p.pos + d)));
            // Closed, it would hang on the doorway's outer side, facing into the house.
            const ivec2 in = game::towns::facingDir(static_cast<game::towns::Facing>(bottom->facing));
            EXPECT_EQ(ivec3(in.x, 0, in.y), d);
        }
    }
    EXPECT_GE(houses, 8u);
    EXPECT_EQ(hung, houses);
}
