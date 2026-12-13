#include <benchmark/benchmark.h>

#include <atomic>
#include <vector>

#include "dc/core/arena.hpp"
#include "dc/core/frame_arenas.hpp"
#include "dc/core/jobs.hpp"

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

// Round trip of one tiny job: submit, run on a worker (or the waiter), wait.
static void BM_JobSubmitWait(benchmark::State& state) {
    dc::JobSystem jobs({.workerThreads = 3});
    std::atomic<int> sink{0};
    for (auto _ : state) {
        auto h = jobs.submit([&] { sink.fetch_add(1, std::memory_order_relaxed); });
        jobs.wait(h);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_JobSubmitWait)->UseRealTime();

// Scheduling overhead of a frame-sized parallel loop (e.g. 32k chunk visibility tests).
static void BM_JobParallelFor32k(benchmark::State& state) {
    dc::JobSystem jobs({.workerThreads = 3});
    std::vector<float> data(32768, 1.0f);
    for (auto _ : state) {
        auto h = jobs.parallelFor(static_cast<dc::u32>(data.size()), 1024, [&](dc::u32 b, dc::u32 e) {
            for (dc::u32 i = b; i < e; ++i)
                data[i] = data[i] * 0.5f + 1.0f;
        });
        jobs.wait(h);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(data.size()));
}
BENCHMARK(BM_JobParallelFor32k)->UseRealTime();

// Per-thread scratch inside a parallel loop: arena lookup + allocation per range.
static void BM_ThreadFrameArenasParallelFor(benchmark::State& state) {
    dc::JobSystem jobs({.workerThreads = 3});
    dc::ThreadFrameArenas scratch(jobs, 1 << 20);
    for (auto _ : state) {
        auto h = jobs.parallelFor(32768, 256, [&](dc::u32 b, dc::u32 e) {
            auto tmp = scratch.local().allocateArray<dc::u32>(e - b);
            for (dc::u32 i = 0; i < tmp.size(); ++i)
                tmp[i] = b + i;
            benchmark::DoNotOptimize(tmp.data());
        });
        jobs.wait(h);
        scratch.resetAll();
    }
    state.SetItemsProcessed(state.iterations() * 32768);
}
BENCHMARK(BM_ThreadFrameArenasParallelFor)->UseRealTime();
