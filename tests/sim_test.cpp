#include "dc/sim/server.hpp"
#include "dc/sim/sim.hpp"

#include <gtest/gtest.h>

using namespace dc;
using namespace dc::sim;

TEST(ChunksInRadius, NearestFirstAndSpherical) {
    const auto chunks = chunksInRadius(world::ChunkCoord(10, -3, 2), 2);
    ASSERT_FALSE(chunks.empty());
    EXPECT_EQ(chunks.front(), world::ChunkCoord(10, -3, 2));
    EXPECT_EQ(chunks.size(), 33u); // lattice points with x^2+y^2+z^2 <= 4
    EXPECT_TRUE(chunksInRadius({}, -1).empty());
}

TEST(Sim, TicksAndTracksPlayers) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Sim sim(r, SimConfig{});
    const net::PlayerId p = sim.addPlayer("Dante");
    EXPECT_NE(p, net::kInvalidPlayer);
    net::PlayerCommand cmd;
    cmd.player = p;
    cmd.sequence = 3;
    const TickResult res = sim.tick(std::span(&cmd, 1));
    EXPECT_EQ(res.tick, 1u);
    ASSERT_EQ(res.acks.size(), 1u);
    EXPECT_EQ(res.acks[0].lastSequence, 3u);
    EXPECT_FALSE(sim.chunksNear(p).empty());
    sim.removePlayer(p);
    EXPECT_EQ(sim.player(p), nullptr);
}

TEST(Server, RunsFixedTicks) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Server server(r, ServerConfig{}, nullptr);
    server.update(1.0 / 30.0 + 1e-6);
    server.update(1.0 / 30.0);
    EXPECT_EQ(server.stats().tick, 2u);
}

// ---- Authoritative edits and movement ---------------------------------------

namespace {
struct SimFixture {
    world::BlockRegistry r;
    world::CoreBlocks b = world::registerCoreBlocks(r);
    Sim sim{r, [] {
                SimConfig c;
                c.viewRadiusChunks = 2;
                c.generator.surfaceAmplitude = 0; // flat, cave-free terrain
                c.generator.caveDensity = 0.0f;
                return c;
            }()};
    net::PlayerId p = sim.addPlayer("Dante");
    i32 y = sim.generator().surfaceHeight(0, 0); // top solid voxel (flat terrain)
    u32 seq = 0;

    TickResult send(net::EditRequest edit = {}, world::MoveInput move = {}) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.move = move;
        c.edit = edit;
        return sim.tick(std::span(&c, 1));
    }
    void settle() {
        for (int i = 0; i < 20; ++i)
            send();
    }
};
} // namespace

TEST(Sim, StreamsChunksAndPlayerStandsOnGround) {
    SimFixture f;
    f.settle();
    EXPECT_TRUE(f.sim.world().hasChunk(world::chunkOf({0, f.y, 0})));
    EXPECT_EQ(f.sim.world().chunkCount(), chunksInRadius({}, 2).size());
    const PlayerInfo* p = f.sim.player(f.p);
    EXPECT_NEAR(p->move.position.y, static_cast<f32>(f.y + 1), 1e-3f);
    EXPECT_TRUE(p->move.onGround);
}

TEST(Sim, ValidatesEdits) {
    SimFixture f;
    f.settle();
    const ivec3 ground{3, f.y, 0};
    const i32 up = f.y + 1;
    // Valid place.
    TickResult r = f.send({net::EditKind::Place, ground, {0, 1, 0}, f.b.stone});
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(r.edits[0].voxel, ivec3(3, up, 0));
    EXPECT_EQ(r.edits[0].cause, f.p);
    EXPECT_EQ(f.sim.world().getBlock({3, up, 0}), f.b.stone);
    // Occupied target.
    EXPECT_TRUE(f.send({net::EditKind::Place, ground, {0, 1, 0}, f.b.dirt}).edits.empty());
    // Into the player's own body.
    EXPECT_TRUE(f.send({net::EditKind::Place, {0, f.y, 0}, {0, 1, 0}, f.b.stone}).edits.empty());
    // Out of reach.
    EXPECT_TRUE(f.send({net::EditKind::Place, {20, f.y, 0}, {0, 1, 0}, f.b.stone}).edits.empty());
    // Bad normal and bad block ids.
    EXPECT_TRUE(f.send({net::EditKind::Place, ground, {1, 1, 0}, f.b.stone}).edits.empty());
    EXPECT_TRUE(f.send({net::EditKind::Place, {2, f.y, 0}, {0, 1, 0}, world::kAir}).edits.empty());
    EXPECT_TRUE(f.send({net::EditKind::Place, {2, f.y, 0}, {0, 1, 0}, 999}).edits.empty());
    // Break air fails; break the placed block works.
    EXPECT_TRUE(f.send({net::EditKind::Break, {2, up, 0}, {}, {}}).edits.empty());
    r = f.send({net::EditKind::Break, {3, up, 0}, {}, {}});
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(f.sim.world().getBlock({3, up, 0}), world::kAir);
}

TEST(Sim, StaleAndForeignCommandsIgnored) {
    SimFixture f;
    f.settle();
    const vec3 before = f.sim.player(f.p)->move.position;
    net::PlayerCommand stale;
    stale.player = f.p;
    stale.sequence = 1; // already applied
    stale.move.move = {0.0f, 1.0f};
    net::PlayerCommand unknown = stale;
    unknown.player = 999;
    unknown.sequence = 1000;
    const net::PlayerCommand cmds[] = {stale, unknown};
    f.sim.tick(cmds);
    EXPECT_EQ(f.sim.player(f.p)->move.position, before);
}

TEST(Sim, WalkingMovesPlayerAndRemovalDespawns) {
    SimFixture f;
    f.settle();
    world::MoveInput fwd;
    fwd.move = {0.0f, 1.0f};
    for (int i = 0; i < 30; ++i)
        f.send({}, fwd);
    EXPECT_LT(f.sim.player(f.p)->move.position.z, -3.0f);
    const net::EntityId e = f.sim.player(f.p)->entity;
    f.sim.removePlayer(f.p);
    const TickResult r = f.sim.tick({});
    EXPECT_EQ(r.despawned, std::vector<net::EntityId>{e});
    EXPECT_TRUE(r.entities.empty());
}

TEST(Sim, UnloadsChunksNobodyIsNear) {
    SimFixture f;
    f.settle();
    world::MoveInput fly;
    fly.fly = true;
    fly.move = {0.0f, 1.0f};
    fly.sprint = true;
    for (int i = 0; i < 800; ++i) // ~150 m: beyond radius + unload margin from any spawn height
        f.send({}, fly);
    EXPECT_FALSE(f.sim.world().hasChunk(world::chunkOf({0, f.y, 0})));
}
