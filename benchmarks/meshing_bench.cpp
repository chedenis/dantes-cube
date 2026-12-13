#include <benchmark/benchmark.h>

#include "dc/meshing/mesher.hpp"
#include "dc/world/world.hpp"

using namespace dc;

// Budget (docs/performance-budgets.md): < 100 us per typical surface chunk, single thread.
static void BM_MeshSurfaceChunk(benchmark::State& state) {
    world::BlockRegistry r;
    const auto b = world::registerCoreBlocks(r);
    world::ChunkNeighborhood n;
    for (i32 y = -1; y < 16; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                n.set(x, y, z, y == 15 ? b.grass : b.stone);
    for (auto _ : state)
        benchmark::DoNotOptimize(meshing::meshChunk(n, r));
}
BENCHMARK(BM_MeshSurfaceChunk);
