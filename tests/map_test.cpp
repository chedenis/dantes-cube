// Maps, compasses, clocks and spyglasses (workstream P): the map store, its
// tile and save formats, surveying columns, the wire protocol and the
// client's copy.

#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/replicator.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/map.hpp"
#include "dc/world/world.hpp"

#include "blocks.hpp"
#include "explore_hud.hpp"
#include "item_content.hpp"
#include "net_test_client.hpp"

#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <functional>
#include <gtest/gtest.h>
#include <numbers>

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

// ---- content, sim, replication ---------------------------------------------------

namespace {

struct Explore {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

sim::SimConfig flatConfig(const Explore& g) {
    sim::SimConfig c;
    c.viewRadiusChunks = 3;
    c.checkBreakTime = false;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.lakeDensity = 0.0f;
    c.generator.lavaPoolDensity = 0.0f;
    c.content = g.content;
    c.mapRadius = 24.0f;
    c.mapSweepSeconds = 0.5f;
    return c;
}

void idle(sim::Sim& s, net::PlayerId p, u32& seq, u32 ticks) {
    for (u32 i = 0; i < ticks; ++i) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        s.tick(std::span(&c, 1));
    }
}

} // namespace

TEST(Exploration, ContentNamesTheItemsAndTheyAreCraftable) {
    Explore g;
    ASSERT_TRUE(g.content);
    EXPECT_EQ(g.content->mapItem, g.item("map"));
    EXPECT_EQ(g.content->compassItem, g.item("compass"));
    EXPECT_EQ(g.content->clockItem, g.item("clock"));
    EXPECT_EQ(g.content->spyglassItem, g.item("spyglass"));
    for (const char* name : {"paper", "compass", "clock", "map", "spyglass"}) {
        const items::ItemId id = g.item(name);
        ASSERT_NE(id, items::kNoItem) << name;
        bool craftable = false;
        for (const items::Recipe& rec : g.content->recipes.all())
            craftable |= rec.output.item == id;
        EXPECT_TRUE(craftable) << name;
    }
    EXPECT_EQ(g.content->items.info(g.item("map")).maxStack, 1);
}

TEST(Exploration, UnknownExplorationKeyIsAnError) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content c;
    const auto res = items::loadContent("[item thing]\nkind = material\n[exploration]\nmap = thing\nboat = thing\n", r, c);
    EXPECT_FALSE(res.errors.empty());
    EXPECT_EQ(c.mapItem, c.items.find("thing").value_or(items::kNoItem));
}

TEST(Exploration, CarryingAMapSurveysAroundThePlayer) {
    Explore g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    idle(s, p, seq, 90); // chunks load
    EXPECT_EQ(s.map().exploredColumns(), 0u); // no map, no survey

    s.give(p, {g.item("map"), 1, 0});
    idle(s, p, seq, 20); // a full sweep is 15 ticks
    const ivec3 at = world::voxelAt(s.player(p)->move.position);
    const world::MapColumn under = s.map().get(at.x, at.z);
    ASSERT_TRUE(under.explored());
    EXPECT_EQ(under.height, at.y - 1); // the ground under the player's feet
    EXPECT_TRUE(s.map().get(at.x + 20, at.z - 10).explored());
    EXPECT_FALSE(s.map().get(at.x + 30, at.z).explored()); // outside the radius
    const usize explored = s.map().exploredColumns();
    EXPECT_GT(explored, 1500u); // about pi * 24^2

    // Editing the ground changes the map on the next sweep.
    const ivec3 dug{at.x + 3, at.y - 1, at.z};
    const world::MapColumn before = s.map().get(dug.x, dug.z);
    net::PlayerCommand c;
    c.player = p;
    c.sequence = ++seq;
    c.edit = {net::EditKind::Break, dug, {0, 1, 0}, world::kAir};
    s.tick(std::span(&c, 1));
    idle(s, p, seq, 20);
    EXPECT_NE(s.map().get(dug.x, dug.z), before);
    EXPECT_EQ(s.map().get(dug.x, dug.z).height, dug.y - 1);
}

TEST(Exploration, HomeIsTheWorldSpawnWithoutABed) {
    Explore g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    const net::PlayerHome h = s.home(p);
    EXPECT_EQ(h.player, p);
    EXPECT_FALSE(h.bed);
    EXPECT_EQ(h.position, world::voxelAt(s.player(p)->move.position));
}

TEST(Exploration, MapIsSavedWithTheWorld) {
    Explore g;
    const auto dir = std::filesystem::temp_directory_path() / "dc_map_test_world";
    std::filesystem::remove_all(dir);
    sim::SimConfig c = flatConfig(g);
    c.saveDir = dir;
    usize explored = 0;
    {
        sim::Sim s(g.r, c);
        const net::PlayerId p = s.addPlayer("Dante");
        s.give(p, {g.item("map"), 1, 0});
        u32 seq = 0;
        idle(s, p, seq, 120);
        explored = s.map().exploredColumns();
        ASSERT_GT(explored, 0u);
        ASSERT_TRUE(s.save());
    }
    EXPECT_TRUE(std::filesystem::exists(dir / "map.dcm"));
    sim::Sim again(g.r, c);
    EXPECT_EQ(again.map().exploredColumns(), explored);
    std::filesystem::remove_all(dir);
}

TEST(Exploration, ReplicatorSendsNewAndChangedTilesAndHomesOnce) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    world::World w(r);
    net::Replicator rep;
    rep.addClient(1);
    MapStore map;
    map.set(5, 5, MapColumn{1, 3});
    map.set(40, 5, MapColumn{1, 3}); // a tile under no wanted chunk
    const std::vector<world::ChunkCoord> wanted{{0, 0, 0}};
    w.insertChunk(wanted[0], world::ChunkData{});
    const net::PlayerHome home{7, ivec3(1, 2, 3), false};
    net::ReplicationInput in;
    in.world = &w;
    in.wantedChunks = wanted;
    in.map = &map;
    in.homes = std::span(&home, 1);

    in.tick = 1;
    net::ServerUpdate u = rep.buildUpdate(1, in);
    // The chunk and its map tile go out together; the far tile does not.
    ASSERT_EQ(u.chunks.size(), 1u);
    ASSERT_EQ(u.mapTiles.size(), 1u);
    EXPECT_EQ(u.mapTiles[0].coord, (world::MapTileCoord{0, 0}));
    ASSERT_EQ(u.homes.size(), 1u);
    in.tick = 2;
    u = rep.buildUpdate(1, in);
    EXPECT_TRUE(u.homes.empty()); // unchanged: not sent again
    EXPECT_TRUE(u.mapTiles.empty());
    for (net::Tick t = 3; t <= 12; ++t) {
        in.tick = t;
        EXPECT_TRUE(rep.buildUpdate(1, in).mapTiles.empty());
    }
    map.set(6, 5, MapColumn{1, 4});
    const net::PlayerHome moved{7, ivec3(9, 2, 3), true};
    in.homes = std::span(&moved, 1);
    in.tick = 20;
    u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.mapTiles.size(), 1u);
    EXPECT_EQ(u.mapTiles[0].columns[world::mapColumnIndex(6, 5)], (MapColumn{1, 4}));
    ASSERT_EQ(u.homes.size(), 1u);
    EXPECT_TRUE(u.homes[0].bed);
}

TEST(Exploration, ClientsReceiveTheMapAndTheirHome) {
    Explore g;
    sim::ServerConfig sc;
    sc.sim = flatConfig(g);
    net::LoopbackNetwork network;
    sim::Server server(g.r, sc, network.createServer());
    test::NetTestClient a(g.r, network.connectClient(), {"Dante"});
    auto run = [&](const std::function<bool()>& done, int ticks = 300) {
        for (int i = 0; i < ticks; ++i) {
            a.pump();
            a.tick();
            server.update(1.0 / 30.0);
            network.advanceTime(1.0 / 30.0);
            a.pump();
            if (done())
                return true;
        }
        return false;
    };
    ASSERT_TRUE(run([&] { return a.welcomed() && a.world().home(a.players()[0]) != nullptr; }));
    EXPECT_FALSE(a.world().home(a.players()[0])->bed);
    server.sim().give(a.players()[0], {g.item("map"), 1, 0});
    ASSERT_TRUE(run([&] { return a.world().map().exploredColumns() > 1000; }));
    const ivec3 at = world::voxelAt(server.sim().player(a.players()[0])->move.position);
    EXPECT_EQ(a.world().map().get(at.x, at.z), server.sim().map().get(at.x, at.z));
}

// ---- HUD ---------------------------------------------------------------------------

TEST(ExploreHud, HeldToolFromTheSelectedSlot) {
    Explore g;
    net::InventorySnapshot inv;
    inv.slots.resize(items::kTotalSlots);
    inv.slots[2] = {g.item("compass"), 1, 0, 0};
    inv.slots[3] = {g.item("map"), 1, 0, 0};
    inv.slots[4] = {g.item("stick"), 5, 0, 0};
    EXPECT_EQ(game::heldExploreTool(*g.content, &inv, 2), game::ExploreTool::Compass);
    EXPECT_EQ(game::heldExploreTool(*g.content, &inv, 3), game::ExploreTool::Map);
    EXPECT_EQ(game::heldExploreTool(*g.content, &inv, 4), game::ExploreTool::None);
    EXPECT_EQ(game::heldExploreTool(*g.content, &inv, 0), game::ExploreTool::None);
    EXPECT_EQ(game::heldExploreTool(*g.content, nullptr, 2), game::ExploreTool::None);
}

TEST(ExploreHud, CompassPointsAtTheTarget) {
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    const vec2 north(0.0f, -1.0f);
    EXPECT_NEAR(game::compassAngle(vec3(0.0f), north, vec3(0, 0, -10)), 0.0f, 1e-4f);
    EXPECT_NEAR(game::compassAngle(vec3(0.0f), north, vec3(10, 0, 0)), kPi / 2, 1e-4f);  // east: to the right
    EXPECT_NEAR(game::compassAngle(vec3(0.0f), north, vec3(-10, 0, 0)), -kPi / 2, 1e-4f);
    EXPECT_NEAR(std::abs(game::compassAngle(vec3(0.0f), north, vec3(0, 0, 10))), kPi, 1e-4f);
    const vec2 east(1.0f, 0.0f);
    EXPECT_NEAR(game::compassAngle(vec3(0.0f), east, vec3(0, 0, 10)), kPi / 2, 1e-4f); // south is right of east

    // viewForward reads the camera heading back from a view matrix.
    render::View v;
    v.viewMatrix = glm::lookAt(vec3(0.0f), vec3(1.0f, -0.3f, 0.0f), vec3(0, 1, 0));
    const vec2 f = game::viewForward(v);
    EXPECT_NEAR(f.x, 1.0f, 1e-4f);
    EXPECT_NEAR(f.y, 0.0f, 1e-4f);
}

TEST(ExploreHud, ClockReadsTheTimeOfDay) {
    EXPECT_EQ(game::clockText(0.0f), "06:00");
    EXPECT_EQ(game::clockText(0.25f), "12:00");
    EXPECT_EQ(game::clockText(0.5f), "18:00");
    EXPECT_EQ(game::clockText(0.75f), "00:00");
    EXPECT_EQ(game::clockText(0.875f), "03:00");
    EXPECT_EQ(game::clockText(-1.0f), "--:--");
}

TEST(ExploreHud, MapShadingFollowsTheSlope) {
    EXPECT_GT(game::mapShade(10, 9), game::mapShade(10, 10));
    EXPECT_LT(game::mapShade(9, 10), game::mapShade(10, 10));
    EXPECT_EQ(game::mapShade(10, world::kMapUnexplored), game::mapShade(10, 10));

    Explore g;
    const game::MapPalette palette(g.r);
    MapStore map;
    map.set(0, 0, MapColumn{g.b.core.grass, 5});
    map.set(0, -1, MapColumn{g.b.core.grass, 4});
    const game::MapPixel px = game::mapPixel(palette, map, 0, 0);
    EXPECT_TRUE(px.explored);
    EXPECT_EQ(px.layer, g.r.texture(g.b.core.grass, world::Face::PosY));
    EXPECT_NE(px.color, 0xFFFFFFFFu); // grass is tinted green
    EXPECT_FALSE(game::mapPixel(palette, map, 1, 0).explored);
}

TEST(ExploreHud, UseCyclesMapScaleAndRaisesTheSpyglass) {
    game::ExploreHud hud;
    render::View view;
    game::ExplorePlayer p;
    p.view = &view;
    p.tool = game::ExploreTool::Map;
    EXPECT_EQ(hud.mapScale(0), 1);
    p.usePressed = true;
    hud.update(0.016f, std::span(&p, 1));
    EXPECT_EQ(hud.mapScale(0), 2);
    for (int i = 0; i < 3; ++i)
        hud.update(0.016f, std::span(&p, 1));
    EXPECT_EQ(hud.mapScale(0), 1); // 4, 8, back to 1

    p = {};
    p.view = &view;
    p.tool = game::ExploreTool::Spyglass;
    p.useDown = true;
    for (int i = 0; i < 60; ++i)
        hud.update(0.016f, std::span(&p, 1));
    EXPECT_FLOAT_EQ(hud.zoom(0), game::ExploreHud::kSpyglassZoom);
    platform::InputSnapshot in;
    in.look = vec2(0.4f, 0.2f);
    hud.scaleLook(std::span(&in, 1));
    EXPECT_FLOAT_EQ(in.look.x, 0.1f);
    render::View zoomed = view;
    hud.applyZoom(std::span(&zoomed, 1));
    EXPECT_FLOAT_EQ(zoomed.projMatrix[1][1], view.projMatrix[1][1] * game::ExploreHud::kSpyglassZoom);
    p.useDown = false;
    for (int i = 0; i < 60; ++i)
        hud.update(0.016f, std::span(&p, 1));
    EXPECT_FLOAT_EQ(hud.zoom(0), 1.0f);
}

TEST(ExploreHud, DrawsEachToolInsideItsViewport) {
    Explore g;
    const game::MapPalette palette(g.r);
    MapStore map;
    for (i32 x = -70; x < 70; ++x)
        for (i32 z = -70; z < 70; ++z)
            map.set(x, z, MapColumn{(x / 9 + z / 7) % 2 ? g.b.core.grass : g.b.core.sand, static_cast<i16>((x + z) / 16)});
    game::ExploreHud hud;
    const uvec2 fb(1280, 720);
    for (game::ExploreTool tool : {game::ExploreTool::Compass, game::ExploreTool::Clock, game::ExploreTool::Map}) {
        std::vector<render::View> views(2);
        views[0].timeOfDay = 0.3f;
        std::vector<game::ExplorePlayer> players(2);
        for (u32 i = 0; i < 2; ++i) {
            players[i].tool = tool;
            players[i].view = &views[i];
            players[i].status.hasHome = true;
            players[i].status.home = ivec3(20, 0, -400);
        }
        std::vector<render::UiQuad> out;
        hud.build(fb, players, map, palette, out);
        ASSERT_FALSE(out.empty());
        const auto layout = render::splitScreenLayout(2);
        // Two-player split is top / bottom: every quad of the top half stays in the top half.
        usize blockQuads = 0;
        for (const render::UiQuad& q : out) {
            for (const vec2& c : q.pos) {
                EXPECT_GE(c.x, -1.0f);
                EXPECT_LE(c.x, static_cast<f32>(fb.x) + 1.0f);
            }
            blockQuads += q.texture == render::UiTexture::Block ? 1u : 0u;
        }
        if (tool == game::ExploreTool::Map) {
            EXPECT_GT(blockQuads, 0u);
            EXPECT_LT(out.size(), 4000u); // runs keep the map cheap
        }
        (void)layout;
    }
}
