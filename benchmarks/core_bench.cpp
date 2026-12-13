#include <benchmark/benchmark.h>

#include "dc/core/arena.hpp"

static void BM_FrameArenaAllocate(benchmark::State& state) {
    dc::FrameArena arena(1 << 20);
    for (auto _ : state) {
        for (int i = 0; i < 1000; ++i)
            benchmark::DoNotOptimize(arena.allocate(64, 16));
        arena.reset();
    }
    state.SetItemsProcessed(state.iterations() * 1000);
}
BENCHMARK(BM_FrameArenaAllocate);
