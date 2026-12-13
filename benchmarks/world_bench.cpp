#include <benchmark/benchmark.h>

#include "dc/world/chunk.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

using namespace dc;

static void BM_ChunkSetGet(benchmark::State& state) {
    world::ChunkData c;
    u32 i = 0;
    for (auto _ : state) {
        c.set(i & (world::kChunkVolume - 1), static_cast<world::BlockId>(i & 7));
        benchmark::DoNotOptimize(c.get((i * 7) & (world::kChunkVolume - 1)));
        ++i;
    }
}
BENCHMARK(BM_ChunkSetGet);

static void BM_GenerateChunk(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    worldgen::Generator g(r, worldgen::Seed{1});
    i32 x = 0;
    for (auto _ : state)
        benchmark::DoNotOptimize(g.generate({x++, -1, 0}));
}
BENCHMARK(BM_GenerateChunk);
