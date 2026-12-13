// CI time budget for chunk meshing (docs/performance-budgets.md).
//
// Meshes fixed realistic chunks many times on one thread and fails (exit 1)
// if the median time per chunk exceeds the budget. The median of many short
// batches keeps it stable on shared CI runners, and each case gets up to
// three attempts (a neighbour's burst of load can cover a whole attempt; a
// real slowdown fails all three). Registered as the ctest
// `perf.meshing_budget` on release builds only.
//
// DC_BUDGET_SCALE=<float> multiplies every budget (e.g. 2 on a slow laptop).

#include "dc/meshing/mesher.hpp"
#include "support/meshing_fixtures.hpp"
#include "support/shape_fixtures.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace dc;

namespace {

struct Case {
    const char* name;
    world::ChunkNeighborhood chunk;
    double budgetUs;
    const world::BlockRegistry* reg = nullptr; // nullptr = core blocks only
};

double medianUsPerChunk(const world::ChunkNeighborhood& n, const world::BlockRegistry& reg) {
    constexpr int kBatches = 31;
    constexpr int kPerBatch = 20;
    u64 sink = 0;
    for (int i = 0; i < 10; ++i) // warm caches and the allocator
        sink += meshing::meshChunk(n, reg).quadCount();
    std::vector<double> samples;
    samples.reserve(kBatches);
    for (int b = 0; b < kBatches; ++b) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kPerBatch; ++i)
            sink += meshing::meshChunk(n, reg).quadCount();
        const auto t1 = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count() / kPerBatch);
    }
    std::nth_element(samples.begin(), samples.begin() + kBatches / 2, samples.end());
    if (sink == 0)
        std::puts("(no geometry)");
    return samples[kBatches / 2];
}

} // namespace

int main() {
    double scale = 1.0;
    if (const char* s = std::getenv("DC_BUDGET_SCALE"))
        scale = std::max(0.1, std::atof(s));

    world::BlockRegistry reg;
    const auto b = world::registerCoreBlocks(reg);
    // The game registry also has shaped blocks, which takes the slower opacity-row path.
    world::BlockRegistry shapedReg;
    world::registerCoreBlocks(shapedReg);
    const auto shapes = fixtures::addShapeFamilies(shapedReg);

    world::ChunkNeighborhood flat;
    for (i32 y = -1; y < 16; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                flat.set(x, y, z, y == 15 ? b.grass : b.stone);

    // Budgets: 100 us for a typical surface chunk (docs/performance-budgets.md).
    // The busy hillside (~3.4k quads, 1.6x typical), the cave chunk and lit
    // chunks (smooth light adds per-face work and splits some merges) get 1.5x.
    // The village (typical terrain with ~200 stairs, slabs, fences, ladders and
    // plants, 1.7x typical quads) gets 2x; shaped voxels are meshed one by one.
    // The same typical chunk with light, as the game meshes it.
    world::ChunkNeighborhood lit = fixtures::terrainNeighborhood(b, world::ChunkCoord(0, 0, 0));
    lit.light.resize(world::ChunkNeighborhood::kVolume);
    for (i32 y = -1; y <= world::kChunkSize; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                lit.light[world::ChunkNeighborhood::index(x, y, z)] =
                    static_cast<u8>((std::clamp(y - 4, 0, 15) << 4) | ((x * 7 + z) % 11 == 0 ? 12 : 0));

    const Case cases[] = {
        {"flat surface", flat, 100.0},
        {"typical surface", fixtures::terrainNeighborhood(b, world::ChunkCoord(0, 0, 0)), 100.0},
        {"typical, lit", lit, 150.0},
        {"busy hillside", fixtures::terrainNeighborhood(b, world::ChunkCoord(3, 0, -2)), 150.0},
        {"caves", fixtures::terrainNeighborhood(b, world::ChunkCoord(0, -2, 0)), 150.0},
        {"typical + shape ids", fixtures::terrainNeighborhood(b, world::ChunkCoord(0, 0, 0)), 100.0, &shapedReg},
        {"village", fixtures::villageNeighborhood(shapedReg, b, shapes, world::ChunkCoord(0, 0, 0)), 200.0,
         &shapedReg},
    };

    bool ok = true;
    for (const Case& c : cases) {
        const double budget = c.budgetUs * scale;
        const world::BlockRegistry& r = c.reg ? *c.reg : reg;
        double us = medianUsPerChunk(c.chunk, r);
        for (int attempt = 1; attempt < 3 && us > budget; ++attempt)
            us = std::min(us, medianUsPerChunk(c.chunk, r));
        const bool pass = us <= budget;
        ok = ok && pass;
        std::printf("%-20s %8.1f us  (budget %6.1f us)  %s\n", c.name, us, budget,
                    pass ? "ok" : "OVER BUDGET");
    }
    return ok ? 0 : 1;
}
