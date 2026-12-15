// Creature hot paths: one server tick with a crowd of creatures, A* searches
// (open field and a maze), and client-side posing of many models.

#include <benchmark/benchmark.h>

#include "dc/creatures/catalog.hpp"
#include "dc/creatures/model.hpp"
#include "dc/creatures/pathfinding.hpp"
#include "dc/creatures/system.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "dc/world/fluid.hpp"

using namespace dc;

using namespace dc::creatures;

namespace {

struct FlatWorld {
    world::BlockRegistry reg;
    world::CoreBlocks core = world::registerCoreBlocks(reg);
    world::BlockId water = world::registerFluidBlocks(reg).water.source;
    world::World world{reg};
    worldgen::Generator gen{reg, worldgen::Seed{3}, {}};
    explicit FlatWorld(i32 radius) {
        for (i32 cz = -radius; cz < radius; ++cz)
            for (i32 cx = -radius; cx < radius; ++cx) {
                world::ChunkData ground(core.dirt);
                for (i32 z = 0; z < 32; ++z)
                    for (i32 x = 0; x < 32; ++x)
                        ground.set(ivec3(x, 31, z), core.grass);
                world.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
                world.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
                world.insertChunk(world::ChunkCoord(cx, 1, cz), world::ChunkData(world::kAir));
            }
    }
};

} // namespace

// 200 creatures (walkers, hoppers and a school of fish) around one player, steady state.
static void BM_CreatureTick200(benchmark::State& state) {
    FlatWorld fw(3);
    for (i32 z = -10; z <= 10; ++z)
        for (i32 x = 20; x <= 40; ++x)
            for (i32 y = -6; y <= -1; ++y)
                fw.world.setBlock(ivec3(x, y, z), fw.water);
    net::EntityId next = 1;
    CreatureEnv env;
    env.world = &fw.world;
    env.generator = &fw.gen;
    env.allocateId = [&] { return next++; };
    env.seed = 1;
    CreatureConfig cfg;
    cfg.capPerPlayer.fill(0);
    CreatureSystem sys(std::move(env), cfg);
    const Catalog& c = sys.catalog();
    const ArchetypeId walkers[] = {*c.find("fawn"), *c.find("rabbit"), *c.find("hedgehog"), *c.find("villager")};
    for (int i = 0; i < 160; ++i)
        sys.spawn(walkers[i % 4], vec3(static_cast<f32>(i % 16) * 3.0f - 24.0f, 0.0f, static_cast<f32>(i / 16) * 3.0f - 15.0f));
    for (int i = 0; i < 40; ++i)
        sys.spawn(*c.find("minnow"), vec3(30.0f + static_cast<f32>(i % 8) * 0.5f, -3.0f, static_cast<f32>(i / 8) * 0.5f));
    const Observer player{1, 1, vec3(0.5f, 0.0f, 30.5f)};
    net::Tick tick = 0;
    for (int i = 0; i < 60; ++i)
        sys.tick(++tick, 1.0f / 30.0f, std::span(&player, 1));
    for (auto _ : state)
        sys.tick(++tick, 1.0f / 30.0f, std::span(&player, 1));
    state.counters["creatures"] = static_cast<double>(sys.count());
}
BENCHMARK(BM_CreatureTick200)->Unit(benchmark::kMicrosecond);

// Night spawning: every attempt finds open ground and checks the spot's light
// (sky at night plus a scan for lamps within 8 blocks). Monsters are cleared
// each iteration so the cap never stops the attempts.
static void BM_NightMonsterSpawning(benchmark::State& state) {
    FlatWorld fw(3);
    net::EntityId next = 1;
    CreatureEnv env;
    env.world = &fw.world;
    env.generator = &fw.gen;
    env.allocateId = [&] { return next++; };
    env.seed = 2;
    env.daylight = [] { return 0.0f; };
    CreatureConfig cfg;
    cfg.capPerPlayer.fill(0);
    cfg.capPerPlayer[static_cast<usize>(SpawnCategory::Monster)] = 64;
    CreatureSystem sys(std::move(env), cfg);
    const Observer player{1, 1, vec3(0.5f, 0.0f, 0.5f)};
    net::Tick tick = 0;
    for (auto _ : state) {
        sys.tick(++tick, 1.0f / 30.0f, std::span(&player, 1));
        state.PauseTiming();
        if (sys.count() > 48)
            sys.clear();
        state.ResumeTiming();
    }
    state.counters["spawned"] = static_cast<double>(sys.stats().spawnedTotal);
}
BENCHMARK(BM_NightMonsterSpawning)->Unit(benchmark::kMicrosecond);

// 200 townsfolk packed into a 15 m square plaza: body collision (spatial hash)
// runs every tick with many touching pairs.
static void BM_CreatureCrowdTick200(benchmark::State& state) {
    FlatWorld fw(2);
    net::EntityId next = 1;
    CreatureEnv env;
    env.world = &fw.world;
    env.generator = &fw.gen;
    env.allocateId = [&] { return next++; };
    env.seed = 2;
    CreatureConfig cfg;
    cfg.capPerPlayer.fill(0);
    CreatureSystem sys(std::move(env), cfg);
    const ArchetypeId villager = *sys.catalog().find("villager");
    for (int i = 0; i < 200; ++i)
        sys.spawn(villager, vec3(static_cast<f32>(i % 15) + 0.5f, 0.0f, static_cast<f32>(i / 15) + 0.5f),
                  static_cast<u8>(i));
    const Observer player{1, 1, vec3(7.5f, 0.0f, 7.5f)};
    net::Tick tick = 0;
    for (int i = 0; i < 30; ++i)
        sys.tick(++tick, 1.0f / 30.0f, std::span(&player, 1));
    for (auto _ : state)
        sys.tick(++tick, 1.0f / 30.0f, std::span(&player, 1));
    state.counters["creatures"] = static_cast<double>(sys.count());
}
BENCHMARK(BM_CreatureCrowdTick200)->Unit(benchmark::kMicrosecond);

static void BM_PathfindOpenField(benchmark::State& state) {
    FlatWorld fw(2);
    const MediumTable media(fw.reg);
    Pathfinder pf;
    PathRequest r;
    r.start = {0, 0, 0};
    r.goal = {20, 0, 14};
    for (auto _ : state) {
        PathResult p = pf.find(fw.world, media, r);
        benchmark::DoNotOptimize(p.cells.data());
    }
}
BENCHMARK(BM_PathfindOpenField)->Unit(benchmark::kMicrosecond);

// Rows of walls with alternating gaps: the worst case is a full-budget search.
static void BM_PathfindMaze(benchmark::State& state) {
    FlatWorld fw(2);
    for (i32 z = -2; z >= -30; z -= 4)
        for (i32 x = -30; x <= 30; ++x)
            if ((z / 4) % 2 == 0 ? x < 26 : x > -26)
                for (i32 y = 0; y < 3; ++y)
                    fw.world.setBlock(ivec3(x, y, z), fw.core.stone);
    const MediumTable media(fw.reg);
    Pathfinder pf;
    PathRequest r;
    r.start = {0, 0, 0};
    r.goal = {0, 0, -31};
    r.maxNodes = 768;
    for (auto _ : state) {
        PathResult p = pf.find(fw.world, media, r);
        benchmark::DoNotOptimize(p.cells.data());
    }
}
BENCHMARK(BM_PathfindMaze)->Unit(benchmark::kMicrosecond);

// Client side: pose 200 creatures (about 2,500 boxes).
static void BM_PoseCreatures200(benchmark::State& state) {
    const Catalog& c = defaultCatalog();
    std::vector<PosedBox> out;
    out.reserve(4096);
    for (auto _ : state) {
        out.clear();
        for (int i = 0; i < 200; ++i) {
            PoseInput p;
            p.position = vec3(static_cast<f32>(i), 0.0f, 0.0f);
            p.yaw = static_cast<f32>(i) * 0.1f;
            p.anim = static_cast<Anim>(i % 4);
            p.walkPhase = static_cast<f32>(i);
            p.time = 1.0f;
            poseModel(c.get(static_cast<ArchetypeId>(1 + i % (c.size() - 1))).model, p, out);
        }
        benchmark::DoNotOptimize(out.data());
    }
    state.counters["boxes"] = static_cast<double>(out.size());
}
BENCHMARK(BM_PoseCreatures200)->Unit(benchmark::kMicrosecond);
