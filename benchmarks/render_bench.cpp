// Renderer hot paths (WS1): arena allocation, chunk table churn, the CPU
// reference of the per-chunk cull, and a full offscreen frame of the
// 10,000-chunk test world (skipped without a Vulkan 1.3 device).

#include <benchmark/benchmark.h>

#include <random>

#include "atmosphere.hpp"
#include "chunk_table.hpp"
#include "dc/world/block.hpp"
#include "range_allocator.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"
#include "view_math.hpp"

using namespace dc;
using namespace dc::render;

// Steady-state chunk streaming: free one mesh, allocate another of a random size.
static void BM_RangeAllocatorChurn(benchmark::State& state) {
    RangeAllocator a(1u << 24, 65536);
    std::mt19937 rng(1);
    std::vector<RangeAllocator::Allocation> live;
    for (int i = 0; i < 20000; ++i)
        live.push_back(a.allocate(1 + static_cast<u32>(rng() % 2000)));
    usize i = 0;
    for (auto _ : state) {
        a.free(live[i]);
        live[i] = a.allocate(1 + static_cast<u32>(rng() % 2000));
        benchmark::DoNotOptimize(live[i]);
        i = (i + 1) % live.size();
    }
}
BENCHMARK(BM_RangeAllocatorChurn);

static void BM_ChunkTableReplaceAndRemove(benchmark::State& state) {
    ChunkTable t(65536, 1u << 24);
    for (i32 x = 0; x < 100; ++x)
        for (i32 z = 0; z < 100; ++z)
            t.place(world::ChunkCoord(x, 0, z), 500);
    std::mt19937 rng(2);
    for (auto _ : state) {
        const world::ChunkCoord c(static_cast<i32>(rng() % 100), 0, static_cast<i32>(rng() % 100));
        t.remove(c);
        benchmark::DoNotOptimize(t.place(c, 100 + static_cast<u32>(rng() % 900)));
    }
}
BENCHMARK(BM_ChunkTableReplaceAndRemove);

// What the GPU cull does per view, on the CPU: 10,000 chunks, frustum + distance + face mask.
static void BM_CpuCullReference10k(benchmark::State& state) {
    const View v = makeLookAtView({-60, 110, 260}, {40, 0, 0}, Viewport{}, {1920, 1080});
    const GpuView g = makeGpuView(v, 0, {1920, 1080});
    std::vector<world::ChunkCoord> chunks;
    for (i32 y = -15; y <= 0; ++y)
        for (i32 z = -12; z < 13; ++z)
            for (i32 x = -12; x < 13; ++x)
                chunks.emplace_back(x, y, z);
    for (auto _ : state) {
        u32 visible = 0, faces = 0;
        for (const world::ChunkCoord& c : chunks) {
            if (chunkPassesFrustum(c, g)) {
                ++visible;
                faces += visibleFaceMask(chunkRelativeMin(c, g));
            }
        }
        benchmark::DoNotOptimize(visible);
        benchmark::DoNotOptimize(faces);
    }
    state.SetItemsProcessed(static_cast<i64>(state.iterations()) * static_cast<i64>(chunks.size()));
}
BENCHMARK(BM_CpuCullReference10k);

// Full frame (cull, two-phase occlusion, draw) of the 10,000-chunk world.
// GPU time is reported as a counter; wall time includes waiting for the GPU.
static void BM_RenderFrame10kChunks(benchmark::State& state) {
    OffscreenDesc d;
    d.width = 640;
    d.height = 360;
    d.renderer.maxChunks = 16384;
    d.renderer.meshArenaBytes = 64ull << 20;
    auto r = createOffscreenRenderer(d);
    if (!r) {
        state.SkipWithError("no Vulkan 1.3 device");
        return;
    }
    world::BlockRegistry blocks;
    world::registerCoreBlocks(blocks);
    for (const meshing::MeshData& m : buildTestScene({}).chunks)
        r->upload(m.coord, m);
    const View v = makeLookAtView({-60, 110, 260}, {40, 0, 0}, Viewport{}, {d.width, d.height});
    r->render(std::span(&v, 1));
    f64 gpuMs = 0;
    for (auto _ : state) {
        r->render(std::span(&v, 1));
        r->waitIdle();
        gpuMs += r->stats().gpuFrameMs;
    }
    state.counters["gpu_ms"] = benchmark::Counter(gpuMs, benchmark::Counter::kAvgIterations);
    state.counters["chunks_drawn"] = static_cast<f64>(r->stats().chunksDrawn);
}
BENCHMARK(BM_RenderFrame10kChunks)->Unit(benchmark::kMillisecond)->Iterations(5);

// Per view, per frame: blend the depth bands at the camera's height and fill the GPU view.
static void BM_SampleAtmosphere(benchmark::State& state) {
    const auto bands = defaultDepthBands();
    GpuView g;
    f32 y = 40.0f;
    for (auto _ : state) {
        applyAtmosphere(g, sampleAtmosphere(bands, y));
        benchmark::DoNotOptimize(g);
        y = y < -1500.0f ? 40.0f : y - 3.7f;
    }
}
BENCHMARK(BM_SampleAtmosphere);

// The same with day/night on top (View::timeOfDay >= 0), sweeping the clock.
static void BM_SampleAtmosphereTimeOfDay(benchmark::State& state) {
    const auto bands = defaultDepthBands();
    GpuView g;
    f32 y = 40.0f, t = 0.0f;
    for (auto _ : state) {
        applyAtmosphere(g, applyTimeOfDay(sampleAtmosphere(bands, y), y, t), sunDirectionFor(t));
        benchmark::DoNotOptimize(g);
        y = y < -60.0f ? 40.0f : y - 0.7f;
        t = t > 1.0f ? 0.0f : t + 0.013f;
    }
}
BENCHMARK(BM_SampleAtmosphereTimeOfDay);
