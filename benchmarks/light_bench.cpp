// Voxel light propagation: runs once per meshing job, on worker threads.

#include <benchmark/benchmark.h>

#include <cmath>

#include "dc/world/light.hpp"
#include "dc/world/world.hpp"

using namespace dc;
using namespace dc::world;

namespace {

struct Setup {
    BlockRegistry reg;
    CoreBlocks core;
    BlockId lava;
    Setup() {
        core = registerCoreBlocks(reg);
        BlockDesc l = BlockDesc::uniform("bench_lava", "lava");
        l.lightEmission = 15;
        lava = reg.add(l);
    }
};

constexpr i32 kLo = -LightRegion::kMargin, kHi = kChunkSize + LightRegion::kMargin;

// Rolling terrain under open sky: the common surface case.
LightRegion surface(const Setup& s) {
    LightRegion r;
    for (i32 z = kLo; z < kHi; ++z)
        for (i32 x = kLo; x < kHi; ++x) {
            const i32 h = 16 + static_cast<i32>(6.0 * std::sin(x * 0.2) * std::cos(z * 0.15));
            for (i32 y = kLo; y < h; ++y)
                r.set(x, y, z, y < h - 3 ? s.core.stone : s.core.dirt);
        }
    return r;
}

// Deep cave network lit by lava, no sky: the hell case.
LightRegion lavaCaves(const Setup& s) {
    LightRegion r;
    std::fill(r.skyOpen.begin(), r.skyOpen.end(), u8{0});
    for (i32 y = kLo; y < kHi; ++y)
        for (i32 z = kLo; z < kHi; ++z)
            for (i32 x = kLo; x < kHi; ++x) {
                const f64 n = std::sin(x * 0.21) + std::sin(y * 0.17 + 1.0) + std::sin(z * 0.23 + 2.0);
                BlockId b = n > 0.6 ? kAir : s.core.stone;
                if (b == s.core.stone && n > 0.45 && ((x ^ z) & 7) == 0)
                    b = s.lava;
                r.set(x, y, z, b);
            }
    return r;
}

} // namespace

static void BM_ComputeLightSurface(benchmark::State& state) {
    Setup s;
    const LightRegion r = surface(s);
    std::vector<u8> out;
    for (auto _ : state) {
        computeNeighborhoodLight(r, s.reg, out);
        benchmark::DoNotOptimize(out.data());
    }
}
BENCHMARK(BM_ComputeLightSurface)->Unit(benchmark::kMicrosecond);

static void BM_ComputeLightLavaCaves(benchmark::State& state) {
    Setup s;
    const LightRegion r = lavaCaves(s);
    std::vector<u8> out;
    for (auto _ : state) {
        computeNeighborhoodLight(r, s.reg, out);
        benchmark::DoNotOptimize(out.data());
    }
}
BENCHMARK(BM_ComputeLightLavaCaves)->Unit(benchmark::kMicrosecond);

static void BM_GatherLightRegion(benchmark::State& state) {
    Setup s;
    World w(s.reg);
    for (i32 y = -1; y <= 3; ++y)
        for (i32 z = -1; z <= 1; ++z)
            for (i32 x = -1; x <= 1; ++x) {
                ChunkData c(y < 1 ? s.core.stone : kAir);
                c.set(ivec3(3, 3, 3), kAir); // not uniform
                w.insertChunk(ChunkCoord(x, y, z), c);
            }
    for (auto _ : state) {
        LightRegion r = gatherLightRegion(w, ChunkCoord(0, 0, 0));
        benchmark::DoNotOptimize(r.blocks.data());
    }
}
BENCHMARK(BM_GatherLightRegion)->Unit(benchmark::kMicrosecond);
