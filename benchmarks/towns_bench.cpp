// Surface towns. Stamping a town into a chunk should cost a fraction of
// generating the chunk (< 150 us budget for the whole generate()); planning a
// town is a one-off per town (cached), dominated by sampling the terrain height
// for every column of the town.

#include <benchmark/benchmark.h>

#include <memory>

#include "dc/worldgen/generator.hpp"
#include "towns.hpp"

using namespace dc;

namespace {

struct Fixture {
    world::BlockRegistry registry;
    std::shared_ptr<game::TownPass> towns;
    worldgen::Generator gen;
    game::TownInfo home;
    Fixture() : towns(init(registry)), gen(registry, worldgen::Seed{1}) {
        home = *towns->townInCell(gen, {0, 0});
    }
    static std::shared_ptr<game::TownPass> init(world::BlockRegistry& r) {
        world::registerCoreBlocks(r);
        worldgen::registerWorldgenBlocks(r);
        return std::make_shared<game::TownPass>(r);
    }
};

Fixture& fixture() {
    static Fixture f;
    return f;
}

} // namespace

// apply() on the chunk under the home plaza (town already planned).
static void BM_TownStampChunk(benchmark::State& state) {
    Fixture& f = fixture();
    const world::ChunkCoord c = world::chunkOf(f.home.centre);
    world::ChunkData chunk = f.gen.generate(c);
    for (auto _ : state) {
        f.towns->apply(f.gen, c, chunk);
        benchmark::DoNotOptimize(chunk);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TownStampChunk);

// apply() far from any town: the common case, must be near free.
static void BM_TownApplyWilderness(benchmark::State& state) {
    Fixture& f = fixture();
    const world::ChunkCoord c{12, -1, 0}; // inside the home cell, outside the town
    world::ChunkData chunk = f.gen.generate(c);
    for (auto _ : state) {
        f.towns->apply(f.gen, c, chunk);
        benchmark::DoNotOptimize(chunk);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TownApplyWilderness);

// Planning a town from scratch (site search, terrain sampling, layout).
static void BM_TownPlan(benchmark::State& state) {
    Fixture& f = fixture();
    i32 i = 0;
    for (auto _ : state) {
        game::TownPass fresh(f.registry);
        benchmark::DoNotOptimize(fresh.townInCell(f.gen, {0, (i++ & 1)}));
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TownPlan)->Unit(benchmark::kMillisecond);
