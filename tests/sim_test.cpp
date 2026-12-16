#include "dc/sim/server.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/fluid.hpp"
#include "dc/worldgen/generator.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <chrono>
#include <filesystem>
#include <thread>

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

TEST(Sim, NoBossWithoutALair) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    SimConfig config;
    EXPECT_FALSE(config.bossLair.has_value());
    EXPECT_EQ(config.boss.creature, "hollow_king");
    Sim sim(r, config);
    sim.tick({});
    const BossStatus s = sim.bossStatus();
    EXPECT_FALSE(s.configured);
    EXPECT_FALSE(s.defeated);
    EXPECT_EQ(s.entity, net::kInvalidEntity);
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
                c.spawnCreatures = false; // these tests count player entities only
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

// ---- Saving and loading ----------------------------------------------------

namespace {
// Flat, cave-free terrain with the top block at y = -1, so players spawn at y = 0.
worldgen::GeneratorParams flatTerrain() {
    worldgen::GeneratorParams g;
    g.seaLevel = -1;
    g.surfaceAmplitude = 0;
    g.caveDensity = 0.0f;
    g.oreDensity = 0.0f;
    return g;
}

std::filesystem::path freshSaveDir(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_sim_save_test" / name;
    std::filesystem::remove_all(dir);
    return dir;
}

SimConfig savingConfig(const std::filesystem::path& dir, u64 seed) {
    SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator = flatTerrain();
    c.saveDir = dir;
    c.seed.value = seed;
    return c;
}

void settle(Sim& sim, net::PlayerId p, u32& seq, net::EditRequest edit = {}, world::MoveInput move = {}) {
    net::PlayerCommand c;
    c.player = p;
    c.sequence = ++seq;
    c.move = move;
    c.edit = edit;
    sim.tick(std::span(&c, 1));
}
} // namespace

TEST(Sim, SavedEditsLoadBackInANewSession) {
    const auto dir = freshSaveDir("reload");
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    const ivec3 placed{3, 0, 0};
    {
        Sim sim(r, savingConfig(dir, 1234));
        const net::PlayerId p = sim.addPlayer("Dante");
        u32 seq = 0;
        for (int i = 0; i < 20; ++i)
            settle(sim, p, seq);
        settle(sim, p, seq, {net::EditKind::Place, {3, -1, 0}, {0, 1, 0}, b.stone});
        settle(sim, p, seq, {net::EditKind::Break, {2, -1, 0}, {}, {}});
        ASSERT_EQ(sim.world().getBlock(placed), b.stone);
        ASSERT_TRUE(sim.save());
    }
    // The second session asks for another seed: the saved world's seed wins.
    Sim sim(r, savingConfig(dir, 999));
    EXPECT_EQ(sim.config().seed.value, 1234u);
    const net::PlayerId p = sim.addPlayer("Virgil");
    u32 seq = 0;
    for (int i = 0; i < 20; ++i)
        settle(sim, p, seq);
    EXPECT_EQ(sim.world().getBlock(placed), b.stone);
    EXPECT_EQ(sim.world().getBlock({2, -1, 0}), world::kAir);
    EXPECT_GT(sim.currentTick(), 20u); // the tick counter continues from the save
}

TEST(Sim, EditedChunksAreWrittenWhenUnloaded) {
    const auto dir = freshSaveDir("unload");
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    Sim sim(r, savingConfig(dir, 77));
    const net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 20; ++i)
        settle(sim, p, seq);
    settle(sim, p, seq, {net::EditKind::Place, {3, -1, 0}, {0, 1, 0}, b.stone});
    // Fly away until the edited chunk unloads; it must be on disk without save().
    world::MoveInput fly;
    fly.fly = true;
    fly.sprint = true;
    fly.move = {0.0f, 1.0f};
    for (int i = 0; i < 800; ++i) // ~150 m
        settle(sim, p, seq, {}, fly);
    ASSERT_FALSE(sim.world().hasChunk({0, 0, 0}));
    // Walking back streams the chunk in from the save, edit included.
    fly.move = {0.0f, -1.0f};
    for (int i = 0; i < 800; ++i)
        settle(sim, p, seq, {}, fly);
    ASSERT_TRUE(sim.world().hasChunk({0, 0, 0}));
    EXPECT_EQ(sim.world().getBlock({3, 0, 0}), b.stone);
}

// ---- Background chunk loading (SimConfig::chunkWorkerThreads) -------------

namespace {
bool allNearLoaded(const Sim& sim, net::PlayerId p) {
    for (const world::ChunkCoord& c : sim.chunksNear(p))
        if (!sim.world().hasChunk(c))
            return false;
    return true;
}

// Ticks (giving the loader threads time) until every chunk near `p` is in the world.
bool tickUntilLoaded(Sim& sim, net::PlayerId p, u32& seq, world::MoveInput move = {}) {
    for (int i = 0; i < 3000; ++i) {
        settle(sim, p, seq, {}, move);
        if (allNearLoaded(sim, p))
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

SimConfig backgroundConfig(u32 threads) {
    SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator = flatTerrain();
    c.generator.oreDensity = worldgen::GeneratorParams{}.oreDensity; // some variety to compare
    c.spawnCreatures = false;
    c.seed.value = 4242;
    c.chunkWorkerThreads = threads;
    return c;
}
} // namespace

TEST(Sim, BackgroundChunksMatchChunksMadeOnTheSimThread) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Sim onSimThread(r, backgroundConfig(0));
    Sim background(r, backgroundConfig(3));
    const net::PlayerId a = onSimThread.addPlayer("Dante");
    const net::PlayerId b = background.addPlayer("Dante");
    u32 seqA = 0;
    u32 seqB = 0;
    settle(onSimThread, a, seqA); // the sim thread loads all 33 chunks in one tick
    ASSERT_TRUE(allNearLoaded(onSimThread, a));
    ASSERT_TRUE(tickUntilLoaded(background, b, seqB));
    const auto chunks = onSimThread.chunksNear(a);
    ASSERT_EQ(chunks, background.chunksNear(b));
    for (const world::ChunkCoord& c : chunks) {
        const world::ChunkData* x = onSimThread.world().findChunk(c);
        const world::ChunkData* y = background.world().findChunk(c);
        ASSERT_TRUE(x && y);
        EXPECT_EQ(world::encodeChunk(*x), world::encodeChunk(*y)) << c.v.x << "," << c.v.y << "," << c.v.z;
    }
}

TEST(Sim, BackgroundChunksArriveOnALaterTick) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Sim sim(r, backgroundConfig(1));
    const net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    settle(sim, p, seq); // only queues work: the tick never waits for terrain
    EXPECT_FALSE(allNearLoaded(sim, p));
    EXPECT_TRUE(tickUntilLoaded(sim, p, seq));
}

TEST(Sim, BackgroundChunksLoadEditsBackFromTheSave) {
    const auto dir = freshSaveDir("background");
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    SimConfig config = savingConfig(dir, 77);
    config.chunkWorkerThreads = 2;
    Sim sim(r, config);
    const net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    ASSERT_TRUE(tickUntilLoaded(sim, p, seq));
    for (int i = 0; i < 20; ++i) // land on the ground
        settle(sim, p, seq);
    settle(sim, p, seq, {net::EditKind::Place, {3, -1, 0}, {0, 1, 0}, b.stone});
    ASSERT_EQ(sim.world().getBlock({3, 0, 0}), b.stone);
    // Fly away until the edited chunk unloads (chunks not loaded yet stop the
    // player like walls, so keep going until it has gone rather than counting ticks).
    world::MoveInput fly;
    fly.fly = true;
    fly.sprint = true;
    fly.move = {0.0f, 1.0f};
    for (int i = 0; i < 6000 && sim.world().hasChunk({0, 0, 0}); ++i) {
        settle(sim, p, seq, {}, fly);
        if (i % 8 == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(sim.world().hasChunk({0, 0, 0}));
    // Back again: a loader thread reads the chunk, edit included, from the save.
    fly.move = {0.0f, -1.0f};
    for (int i = 0; i < 6000 && !sim.world().hasChunk({0, 0, 0}); ++i) {
        settle(sim, p, seq, {}, fly);
        if (i % 8 == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_TRUE(sim.world().hasChunk({0, 0, 0}));
    EXPECT_EQ(sim.world().getBlock({3, 0, 0}), b.stone);
}

TEST(Sim, StopsCleanlyWhileChunksAreLoading) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    SimConfig c = backgroundConfig(2);
    c.viewRadiusChunks = 8;
    c.generator = {}; // real terrain: slower chunks, still queued when the Sim goes
    {
        Sim sim(r, c);
        const net::PlayerId p = sim.addPlayer("Dante");
        u32 seq = 0;
        settle(sim, p, seq);
        settle(sim, p, seq);
    }
    SUCCEED();
}

// ---- Fluids: breath and drowning --------------------------------------------

TEST(Sim, BreathRunsOutUnderwaterAndRefillsInAir) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    const worldgen::WorldgenBlocks wg = worldgen::registerWorldgenBlocks(r);
    SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.lakeDensity = c.generator.lavaPoolDensity = 0.0f;
    c.maxReach = 8.0f;
    Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    const i32 y = sim.generator().surfaceHeight(0, 0);
    u32 seq = 0;
    auto send = [&](net::EditRequest e, world::MoveInput m) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        cmd.move = m;
        cmd.edit = e;
        return sim.tick(std::span(&cmd, 1));
    };
    for (int i = 0; i < 20; ++i)
        send({}, {});
    // A 2x1 well four deep at x = 2..3, filled with water sources from the sides.
    for (i32 x = 2; x <= 3; ++x)
        for (i32 d = 0; d < 4; ++d)
            ASSERT_EQ(send({net::EditKind::Break, {x, y - d, 0}, {}, {}}, {}).edits.size(), 1u);
    for (i32 d = 3; d >= 0; --d) {
        ASSERT_EQ(send({net::EditKind::Place, {1, y - d, 0}, {1, 0, 0}, wg.water}, {}).edits.size(), 1u) << d;
        ASSERT_EQ(send({net::EditKind::Place, {4, y - d, 0}, {-1, 0, 0}, wg.water}, {}).edits.size(), 1u) << d;
    }
    EXPECT_EQ(sim.player(p)->breath, kMaxBreathTicks);
    // Walk in and hold crouch at the bottom: breath runs down.
    world::MoveInput walk;
    walk.move = {1.0f, 0.0f}; // strafe right = +x at yaw 0
    for (int i = 0; i < 14; ++i)
        send({}, walk);
    world::MoveInput dive;
    dive.crouch = true;
    for (int i = 0; i < 120; ++i)
        send({}, dive);
    const PlayerInfo* pi = sim.player(p);
    EXPECT_LT(pi->move.position.y, static_cast<f32>(y - 1)) << "sank into the well, x " << pi->move.position.x;
    EXPECT_LT(pi->breath, kMaxBreathTicks - 60);
    // Let go: floats up with the head out, breath refills.
    for (int i = 0; i < 150; ++i)
        send({}, {});
    EXPECT_EQ(sim.player(p)->breath, kMaxBreathTicks);
    (void)b;
}

// Ches: never start in the water. With real terrain (oceans at sea level) the
// spawn is dry, flat land above the sea.
TEST(Sim, SpawnIsOnDryLand) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    worldgen::registerWorldgenBlocks(r);
    for (u64 seed : {1ull, 7ull, 99ull, 0xDA17E5C0BEull}) {
        SimConfig c;
        c.seed = worldgen::Seed{seed};
        c.viewRadiusChunks = 1;
        Sim sim(r, c);
        const net::PlayerId p = sim.addPlayer("Dante");
        const vec3 at = sim.player(p)->move.position;
        const i32 x = static_cast<i32>(std::floor(at.x)), z = static_cast<i32>(std::floor(at.z));
        const i32 y = static_cast<i32>(std::floor(at.y));
        EXPECT_GT(y, c.generator.seaLevel) << seed;
        EXPECT_EQ(sim.generator().surfaceHeight(x, z) + 1, y) << seed;
        // Once its chunks load: solid ground under the feet, no fluid around them.
        for (int i = 0; i < 40; ++i)
            sim.tick({});
        const world::World& w = sim.world();
        EXPECT_EQ(r.info(w.getBlock({x, y, z})).fluid, world::Fluid::None) << seed;
        EXPECT_TRUE(r.isSolid(w.getBlock({x, y - 1, z}))) << seed;
    }
}


TEST(Sim, SpawnsOnDryLandNeverInWater) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    worldgen::registerWorldgenBlocks(r);
    world::registerFluidBlocks(r); // no-op if worldgen already added them
    int wetOrigins = 0;
    for (u64 seed = 0; seed <= 40; ++seed) {
        SimConfig c; // seed 0 here means the game's default seed
        if (seed != 0)
            c.seed.value = seed;
        c.spawnCreatures = false;
        Sim sim(r, c);
        const worldgen::Generator& g = sim.generator();
        const auto blockAt = [&](ivec3 v) { return g.generate(world::chunkOf(v)).get(world::localOf(v)); };
        // Where the old rule (the surface estimate at the origin) put players.
        const i32 old = std::max(g.surfaceHeight(0, 0), g.params().seaLevel);
        if (r.fluid(blockAt({0, old, 0})) != world::Fluid::None ||
            r.fluid(blockAt({0, old + 1, 0})) != world::Fluid::None)
            ++wetOrigins;
        const vec3 at = sim.player(sim.addPlayer("Dante"))->move.position;
        const ivec3 feet = world::voxelAt(at + vec3(0.0f, 0.1f, 0.0f));
        EXPECT_EQ(blockAt(feet), world::kAir) << "seed " << seed;
        EXPECT_EQ(blockAt(feet + ivec3(0, 1, 0)), world::kAir) << "seed " << seed;
        const world::BlockId ground = blockAt(feet - ivec3(0, 1, 0));
        EXPECT_TRUE(r.isSolid(ground)) << "seed " << seed;
        EXPECT_EQ(r.fluid(ground), world::Fluid::None) << "seed " << seed;
    }
    EXPECT_GT(wetOrigins, 0) << "no seed put the old spawn in water; the test proves nothing";
}

namespace {
// Stand-in for the home town: a dry 11x11 stone plaza at the origin, one
// block above the sea or the ground, with the air cleared above it.
class PlazaPass final : public worldgen::FeaturePass {
public:
    explicit PlazaPass(world::BlockId floor) : m_floor(floor) {}
    void apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const override {
        const i32 top = plazaTop(g);
        for (i32 z = -5; z <= 5; ++z)
            for (i32 x = -5; x <= 5; ++x)
                for (i32 y = top - 3; y <= top + 6; ++y) {
                    const ivec3 v(x, y, z);
                    if (world::chunkOf(v) == coord)
                        chunk.set(world::localOf(v), y <= top ? m_floor : world::kAir);
                }
    }
    static i32 plazaTop(const worldgen::Generator& g) {
        return std::max(g.surfaceHeight(0, 0), g.params().seaLevel) + 1;
    }

private:
    world::BlockId m_floor;
};
} // namespace

// With the home town on, players start on its plaza at the origin, even where
// the bare terrain there is shoreline.
TEST(Sim, SpawnPrefersADryPlazaAtTheOrigin) {
    world::BlockRegistry r;
    const world::BlockId floor = world::registerCoreBlocks(r).stone;
    worldgen::registerWorldgenBlocks(r);
    for (u64 seed : {1ull, 7ull, 99ull, 0xDA17E5C0BEull}) {
        SimConfig c;
        c.seed = worldgen::Seed{seed};
        c.viewRadiusChunks = 1;
        c.spawnCreatures = false;
        c.featurePasses.push_back(std::make_shared<PlazaPass>(floor));
        Sim sim(r, c);
        const vec3 at = sim.player(sim.addPlayer("Dante"))->move.position;
        EXPECT_FLOAT_EQ(at.x, 0.5f) << seed;
        EXPECT_FLOAT_EQ(at.z, 0.5f) << seed;
        EXPECT_FLOAT_EQ(at.y, static_cast<f32>(PlazaPass::plazaTop(sim.generator()) + 1)) << seed;
    }
}

// ---- Fall damage ----------------------------------------------------------------

namespace {
// Builds a stone pillar `height` blocks tall at x = 5, stands the player on it,
// then walks them off the +x side and lets them land. Returns health lost.
int fallFromPillar(i32 height, bool fallDamage = true, bool creativeUntilAirborne = false) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    SimConfig c;
    c.viewRadiusChunks = 2;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.lakeDensity = c.generator.lavaPoolDensity = 0.0f;
    c.maxReach = 64.0f;
    c.rules.fallDamage = fallDamage;
    Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    const i32 y = sim.generator().surfaceHeight(0, 0);
    u32 seq = 0;
    auto send = [&](net::EditRequest e, world::MoveInput m) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        cmd.move = m;
        cmd.edit = e;
        return sim.tick(std::span(&cmd, 1));
    };
    for (int i = 0; i < 20; ++i)
        send({}, {});
    for (i32 k = 0; k < height; ++k)
        EXPECT_EQ(send({net::EditKind::Place, {5, y + k, 0}, {0, 1, 0}, b.stone}, {}).edits.size(), 1u) << k;
    sim.teleport(p, vec3(5.5f, static_cast<f32>(y + height + 1), 0.5f));
    for (int i = 0; i < 30; ++i)
        send({}, {});
    EXPECT_TRUE(sim.player(p)->move.onGround);
    EXPECT_NEAR(sim.player(p)->move.position.y, static_cast<f32>(y + height + 1), 1e-3f);
    const int before = sim.player(p)->health;
    world::MoveInput walk;
    walk.move = {1.0f, 0.0f}; // strafe right = +x at yaw 0
    if (creativeUntilAirborne)
        sim.setGameMode(p, world::GameMode::Creative);
    for (int i = 0; i < 20; ++i)
        send({}, walk);
    if (creativeUntilAirborne) {
        EXPECT_FALSE(sim.player(p)->move.onGround) << "still falling";
        sim.setGameMode(p, world::GameMode::Survival);
    }
    for (int i = 0; i < 60; ++i)
        send({}, {});
    EXPECT_NEAR(sim.player(p)->move.position.y, static_cast<f32>(y + 1), 1e-3f) << "landed on the ground";
    return before - static_cast<int>(sim.player(p)->health);
}
} // namespace

TEST(Sim, FallDamageStartsPastThreeMetres) {
    EXPECT_EQ(fallFromPillar(3), 0); // a 3 m drop is safe
    EXPECT_EQ(fallFromPillar(4), 1);
    EXPECT_EQ(fallFromPillar(10), 7);
}

TEST(Sim, FallDamageRuleOffAndTeleportsDoNotHurt) {
    EXPECT_EQ(fallFromPillar(10, false), 0);
    // A fall that began in creative (flying, or switched mid-air) never counts.
    EXPECT_EQ(fallFromPillar(10, true, true), 0);
    // A teleport into the air (/tp, respawn) is not a fall.
    SimFixture f;
    f.settle();
    f.sim.teleport(f.p, vec3(0.5f, static_cast<f32>(f.y + 20), 0.5f));
    for (int i = 0; i < 90; ++i)
        f.send();
    EXPECT_TRUE(f.sim.player(f.p)->move.onGround);
    EXPECT_EQ(f.sim.player(f.p)->health, 20);
}

// ---- Pillaring: jump and place a block under yourself -----------------------

TEST(Sim, JumpAndPlaceUnderYourselfPillarsUp) {
    SimFixture f;
    f.settle();
    const vec3 start = f.sim.player(f.p)->move.position;
    const ivec3 feet(static_cast<i32>(std::floor(start.x)), f.y + 1, static_cast<i32>(std::floor(start.z)));
    const net::EditRequest place{net::EditKind::Place, feet - ivec3(0, 1, 0), {0, 1, 0}, f.b.stone};
    // Standing on the ground the voxel is the player's own: refused.
    EXPECT_TRUE(f.send(place).edits.empty());
    world::MoveInput jump;
    jump.jump = true;
    f.send({}, jump);
    bool placed = false;
    for (int i = 0; i < 30 && !placed; ++i)
        placed = !f.send(place).edits.empty();
    ASSERT_TRUE(placed) << "never cleared the voxel during the jump";
    f.settle();
    EXPECT_EQ(f.sim.world().getBlock(feet), f.b.stone);
    const PlayerInfo* p = f.sim.player(f.p);
    EXPECT_NEAR(p->move.position.y, static_cast<f32>(f.y + 2), 1e-3f); // standing on it
    EXPECT_TRUE(p->move.onGround);
}

// The client checks a place against where it stood before the command's
// step; on the way down that step can sink the feet into the new block's
// top. The server accepts it as the client did and stands the player on it.
TEST(Sim, PillarPlaceOnTheWayDownLiftsThePlayerOntoTheBlock) {
    SimFixture f;
    f.settle();
    const vec3 start = f.sim.player(f.p)->move.position;
    const ivec3 feet(static_cast<i32>(std::floor(start.x)), f.y + 1, static_cast<i32>(std::floor(start.z)));
    const f32 top = static_cast<f32>(feet.y + 1);
    world::MoveInput jump;
    jump.jump = true;
    f.send({}, jump);
    bool found = false;
    for (int i = 0; i < 30 && !found; ++i) {
        const world::MoveState now = f.sim.player(f.p)->move;
        const world::MoveState next = world::stepMovement(now, {}, f.sim.world(), f.sim.tickSeconds());
        if (now.velocity.y < 0.0f && now.position.y >= top && next.position.y < top) {
            found = true;
            EXPECT_EQ(f.send({net::EditKind::Place, feet - ivec3(0, 1, 0), {0, 1, 0}, f.b.stone}).edits.size(), 1u);
            const PlayerInfo* p = f.sim.player(f.p);
            EXPECT_FLOAT_EQ(p->move.position.y, top);
            EXPECT_TRUE(p->move.onGround);
        } else {
            f.send();
        }
    }
    ASSERT_TRUE(found) << "no step sank into the voxel's top";
    f.settle();
    EXPECT_EQ(f.sim.world().getBlock(feet), f.b.stone);
    EXPECT_NEAR(f.sim.player(f.p)->move.position.y, top, 1e-3f);
}

// Still refused: a voxel the player was inside when they clicked, and one
// another player stands in.
TEST(Sim, PillarPlaceStillRefusesABodyInTheWay) {
    SimFixture f;
    f.settle();
    const vec3 start = f.sim.player(f.p)->move.position;
    const ivec3 feet(static_cast<i32>(std::floor(start.x)), f.y + 1, static_cast<i32>(std::floor(start.z)));
    world::MoveInput jump;
    jump.jump = true;
    // The first tick of the jump: still inside the voxel.
    EXPECT_TRUE(f.send({net::EditKind::Place, feet - ivec3(0, 1, 0), {0, 1, 0}, f.b.stone}, jump).edits.empty());
    f.settle();
    // Head height: the voxel holding the player's upper body.
    EXPECT_TRUE(f.send({net::EditKind::Place, feet + ivec3(1, 1, 0), {-1, 0, 0}, f.b.stone}).edits.empty());
}
