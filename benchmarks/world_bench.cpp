#include <benchmark/benchmark.h>

#include <cmath>
#include <filesystem>
#include <random>

#include "dc/world/chunk.hpp"
#include "dc/world/region.hpp"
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

// ---- WS2 hot paths ------------------------------------------------------------

namespace {
// A terrain-like chunk: stone below, a few ores and air pockets (4-bit palette).
world::ChunkData terrainChunk() {
    world::ChunkData c;
    std::mt19937 rng(1);
    for (u32 i = 0; i < world::kChunkVolume; ++i) {
        const auto y = static_cast<i32>(i >> 10);
        world::BlockId id = y < 20 ? 1 : y < 24 ? 2 : 0;
        if (id == 1 && rng() % 50 == 0)
            id = static_cast<world::BlockId>(3 + rng() % 6);
        c.set(i, id);
    }
    return c;
}
} // namespace

static void BM_ChunkGetPalette(benchmark::State& state) {
    const world::ChunkData c = terrainChunk();
    u32 i = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(c.get(i & (world::kChunkVolume - 1)));
        i += 7919;
    }
}
BENCHMARK(BM_ChunkGetPalette);

static void BM_ChunkCopyTo(benchmark::State& state) {
    const world::ChunkData c = terrainChunk();
    std::vector<world::BlockId> dense(world::kChunkVolume);
    for (auto _ : state) {
        c.copyTo(dense);
        benchmark::DoNotOptimize(dense.data());
    }
    state.SetItemsProcessed(state.iterations() * world::kChunkVolume);
}
BENCHMARK(BM_ChunkCopyTo);

static void BM_ChunkEncodeDecode(benchmark::State& state) {
    const world::ChunkData c = terrainChunk();
    for (auto _ : state) {
        auto bytes = world::encodeChunk(c);
        benchmark::DoNotOptimize(world::decodeChunk(bytes));
    }
}
BENCHMARK(BM_ChunkEncodeDecode);

namespace {
struct BenchWorld {
    world::BlockRegistry registry;
    world::World w{registry};
    BenchWorld() {
        world::registerCoreBlocks(registry);
        for (i32 y = -2; y < 2; ++y)
            for (i32 z = -2; z < 2; ++z)
                for (i32 x = -2; x < 2; ++x)
                    w.insertChunk({x, y, z}, terrainChunk());
        std::vector<world::ChunkCoord> sink;
        w.drainDirty(sink);
    }
};
} // namespace

static void BM_WorldGetBlock(benchmark::State& state) {
    BenchWorld b;
    i32 n = 0;
    for (auto _ : state) {
        // Walk along X so most lookups hit the cached chunk, as raycasts and physics do.
        benchmark::DoNotOptimize(b.w.getBlock({(n & 127) - 64, (n >> 7 & 63) - 32, 5}));
        ++n;
    }
}
BENCHMARK(BM_WorldGetBlock);

static void BM_WorldSetBlock(benchmark::State& state) {
    BenchWorld b;
    std::vector<world::ChunkCoord> dirty;
    dirty.reserve(64);
    i32 n = 0;
    for (auto _ : state) {
        b.w.setBlock({(n * 13) % 120 - 60, (n * 7) % 120 - 60, (n * 3) % 120 - 60},
                     static_cast<world::BlockId>(n & 3));
        if ((++n & 63) == 0) {
            dirty.clear();
            b.w.drainDirty(dirty);
        }
    }
}
BENCHMARK(BM_WorldSetBlock);

static void BM_Raycast8m(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    world::World w(r);
    w.insertChunk({0, 0, 0}, world::ChunkData{});
    w.insertChunk({0, 0, -1}, world::ChunkData{});
    f32 a = 0.0f;
    for (auto _ : state) {
        // Crosshair pick through open air (worst case: no hit, full 8 m walk).
        const vec3 dir{std::sin(a), 0.1f, -std::cos(a)};
        benchmark::DoNotOptimize(w.raycast({{16.5f, 10.6f, 0.5f}, dir}, 8.0f));
        a += 0.01f;
    }
}
BENCHMARK(BM_Raycast8m);

static void BM_GatherNeighborhood(benchmark::State& state) {
    BenchWorld b;
    for (auto _ : state)
        benchmark::DoNotOptimize(b.w.gatherNeighborhood({0, 0, 0}));
}
BENCHMARK(BM_GatherNeighborhood);

static void BM_RegionSaveLoad(benchmark::State& state) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_bench_region";
    std::filesystem::remove_all(dir);
    const world::ChunkData c = terrainChunk();
    {
        auto store = world::RegionStore::open(dir);
        i32 n = 0;
        for (auto _ : state) {
            const world::ChunkCoord at{n % 16, 0, (n / 16) % 16};
            store->saveChunk(at, c);
            if ((++n & 15) == 0)
                store->flush();
            benchmark::DoNotOptimize(store->loadChunk(at));
        }
    }
    std::filesystem::remove_all(dir);
}
BENCHMARK(BM_RegionSaveLoad);
