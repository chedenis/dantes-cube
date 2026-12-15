// Maps, compasses, clocks and spyglasses (workstream P): the map store, its
// tile and save formats, surveying columns, the wire protocol and the
// client's copy.

#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/map.hpp"
#include "dc/world/world.hpp"

#include <gtest/gtest.h>

using namespace dc;
using world::MapColumn;
using world::MapStore;
using world::MapTile;

TEST(Map, TileCoordsFloorNegativeColumns) {
    EXPECT_EQ(world::mapTileOf(0, 0), (world::MapTileCoord{0, 0}));
    EXPECT_EQ(world::mapTileOf(31, 31), (world::MapTileCoord{0, 0}));
    EXPECT_EQ(world::mapTileOf(32, -1), (world::MapTileCoord{1, -1}));
    EXPECT_EQ(world::mapTileOf(-32, -33), (world::MapTileCoord{-1, -2}));
    EXPECT_EQ(world::mapColumnIndex(-1, -1), 31u + 31u * 32u);
}

TEST(Map, StoreSetGetAndRevision) {
    MapStore m;
    EXPECT_FALSE(m.get(5, -7).explored());
    EXPECT_FALSE(m.set(5, -7, MapColumn{})); // unexplored into nothing: no tile made
    EXPECT_EQ(m.tileCount(), 0u);

    EXPECT_TRUE(m.set(5, -7, MapColumn{3, 12}));
    EXPECT_EQ(m.get(5, -7), (MapColumn{3, 12}));
    const MapTile* t = m.tile(world::mapTileOf(5, -7));
    ASSERT_NE(t, nullptr);
    const u32 rev = t->revision;
    EXPECT_FALSE(m.set(5, -7, MapColumn{3, 12})); // same: no change
    EXPECT_EQ(m.tile(world::mapTileOf(5, -7))->revision, rev);
    EXPECT_TRUE(m.set(5, -7, MapColumn{4, 12}));
    EXPECT_GT(m.tile(world::mapTileOf(5, -7))->revision, rev);
    EXPECT_EQ(m.exploredColumns(), 1u);
}

TEST(Map, TileAndStoreRoundTrip) {
    MapStore m;
    for (i32 x = -40; x < 40; ++x)
        m.set(x, x / 3, MapColumn{static_cast<world::BlockId>(1 + (x & 3)), static_cast<i16>(x)});
    m.forEachTile([](const MapTile& t) {
        const auto bytes = world::encodeMapTile(t);
        EXPECT_LT(bytes.size(), 4096u); // runs collapse the unexplored columns
        const auto back = world::decodeMapTile(bytes);
        ASSERT_TRUE(back);
        EXPECT_EQ(*back, t);
    });

    const auto saved = world::encodeMap(m);
    const auto loaded = world::decodeMap(saved);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->tileCount(), m.tileCount());
    for (i32 x = -40; x < 40; ++x)
        EXPECT_EQ(loaded->get(x, x / 3), m.get(x, x / 3));

    auto broken = saved;
    broken.resize(broken.size() - 3);
    EXPECT_FALSE(world::decodeMap(broken));
    EXPECT_FALSE(world::decodeMapTile({}));
}

TEST(Map, SurveySkipsAirAndPlants) {
    world::BlockRegistry r;
    const world::CoreBlocks core = world::registerCoreBlocks(r);
    world::BlockDesc grassDesc;
    grassDesc.name = "tall_grass";
    grassDesc.shape = world::BlockShape::Cross;
    const world::BlockId tall = r.add(grassDesc);
    world::World w(r);

    EXPECT_FALSE(world::surveyColumn(w, 3, 4, 40, -40)); // nothing loaded
    w.insertChunk(world::ChunkCoord{0, 0, 0}, world::ChunkData{});
    w.insertChunk(world::ChunkCoord{0, -1, 0}, world::ChunkData{core.stone});
    w.setBlock({3, 5, 4}, core.grass);
    w.setBlock({3, 6, 4}, tall);

    const auto top = world::surveyColumn(w, 3, 4, 40, -40);
    ASSERT_TRUE(top);
    EXPECT_EQ(top->block, core.grass);
    EXPECT_EQ(top->height, 5);
    const auto bare = world::surveyColumn(w, 9, 9, 40, -40);
    ASSERT_TRUE(bare);
    EXPECT_EQ(bare->block, core.stone);
    EXPECT_EQ(bare->height, -1);
    // Below the scanned range there is nothing to see.
    EXPECT_FALSE(world::surveyColumn(w, 9, 9, 31, 0));
}

TEST(Map, ProtocolCarriesHomesAndTiles) {
    MapStore m;
    m.set(-3, 70, MapColumn{7, -12});
    net::ServerUpdate u;
    u.tick = 9;
    u.homes.push_back(net::PlayerHome{2, ivec3(4, 65, -8), true});
    u.mapTiles.push_back(*m.tile(world::mapTileOf(-3, 70)));

    const auto bytes = net::encodeMessage(net::Message{u});
    const auto back = net::decodeMessage(bytes);
    ASSERT_TRUE(back);
    const auto& got = std::get<net::ServerUpdate>(*back);
    ASSERT_EQ(got.homes.size(), 1u);
    EXPECT_EQ(got.homes[0], u.homes[0]);
    ASSERT_EQ(got.mapTiles.size(), 1u);
    EXPECT_EQ(got.mapTiles[0], u.mapTiles[0]);

    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    net::ClientWorld cw(r);
    cw.apply(got);
    ASSERT_NE(cw.home(2), nullptr);
    EXPECT_TRUE(cw.home(2)->bed);
    EXPECT_EQ(cw.home(3), nullptr);
    EXPECT_EQ(cw.map().get(-3, 70), (MapColumn{7, -12}));
}
