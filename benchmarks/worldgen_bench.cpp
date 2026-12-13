// WS5 generation benchmarks. Budget (docs/performance-budgets.md): < 150 us per
// chunk on one thread. BM_GenerateChunk (world_bench.cpp) is the surface case.

#include <benchmark/benchmark.h>

#include "dc/worldgen/generator.hpp"

using namespace dc;

namespace {

struct Fixture {
    world::BlockRegistry registry;
    worldgen::Generator gen;
    Fixture() : gen(init(registry), worldgen::Seed{1}) {}
    static const world::BlockRegistry& init(world::BlockRegistry& r) {
        world::registerCoreBlocks(r);
        worldgen::registerWorldgenBlocks(r);
        return r;
    }
};

void generateAt(benchmark::State& state, i32 chunkY) {
    static Fixture f;
    i32 x = static_cast<i32>(state.thread_index()) * 1000000;
    for (auto _ : state)
        benchmark::DoNotOptimize(f.gen.generate({x++, chunkY, 0}));
    state.SetItemsProcessed(state.iterations());
}

} // namespace

static void BM_GenerateSky(benchmark::State& s) { generateAt(s, 2); }
static void BM_GenerateSurface(benchmark::State& s) { generateAt(s, -1); }
static void BM_GenerateStone(benchmark::State& s) { generateAt(s, -3); }
static void BM_GenerateDeep(benchmark::State& s) { generateAt(s, -10); }
static void BM_GenerateHellBoundary(benchmark::State& s) { generateAt(s, -16); }
static void BM_GenerateHell(benchmark::State& s) { generateAt(s, -25); }
BENCHMARK(BM_GenerateSky);
BENCHMARK(BM_GenerateSurface);
BENCHMARK(BM_GenerateStone);
BENCHMARK(BM_GenerateDeep);
BENCHMARK(BM_GenerateHellBoundary);
BENCHMARK(BM_GenerateHell);
BENCHMARK(BM_GenerateSurface)->Threads(4)->UseRealTime();
