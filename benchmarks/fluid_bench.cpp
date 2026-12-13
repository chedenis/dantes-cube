// Fluids: server flow sim throughput and the fluid surface mesher.

#include <benchmark/benchmark.h>

#include <vector>

#include "dc/meshing/mesher.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "fluid_sim.hpp"

using namespace dc;
using namespace dc::world;

namespace {

struct FluidBenchBlocks {
    BlockRegistry reg;
    CoreBlocks core;
    FluidBlocks fluid;
    FluidBenchBlocks() {
        core = registerCoreBlocks(reg);
        reg.add(BlockDesc::uniform("cobblestone", "cobblestone"));
        worldgen::registerWorldgenBlocks(reg);
        fluid = findFluidBlocks(reg);
    }
};

// One water source on a flat 128x128 stone floor, flowing until it settles
// (~113 cells, ~7 spread steps). Measures a whole flood, steps and writes.
void BM_FluidSimFlood(benchmark::State& state) {
    FluidBenchBlocks b;
    for (auto _ : state) {
        state.PauseTiming();
        World w{b.reg};
        for (i32 z = -2; z < 2; ++z)
            for (i32 x = -2; x < 2; ++x) {
                w.insertChunk(ChunkCoord(x, -1, z), ChunkData(b.core.stone));
                w.insertChunk(ChunkCoord(x, 0, z), ChunkData(kAir));
            }
        sim::FluidSim fs{b.reg};
        std::vector<net::BlockEdit> edits;
        w.setBlock({0, 0, 0}, b.fluid.water.source);
        fs.onBlockChanged(w, {0, 0, 0}, 0);
        state.ResumeTiming();
        u32 steps = 0;
        for (net::Tick t = 1; t <= 60; ++t)
            steps += fs.step(w, t, 100000, edits);
        benchmark::DoNotOptimize(steps);
    }
}
BENCHMARK(BM_FluidSimFlood)->Unit(benchmark::kMicrosecond);

// An ocean surface chunk: sand floor at y=4, water up to y=24, air above.
void BM_MeshOceanChunk(benchmark::State& state) {
    FluidBenchBlocks b;
    const BlockId sand = b.reg.find("sand").value_or(b.core.stone);
    ChunkNeighborhood n;
    n.coord = ChunkCoord(0, 0, 0);
    for (i32 y = -1; y <= kChunkSize; ++y)
        for (i32 z = -1; z <= kChunkSize; ++z)
            for (i32 x = -1; x <= kChunkSize; ++x) {
                BlockId id = kAir;
                if (y <= 4 + ((x * 7 + z * 3) & 3))
                    id = sand;
                else if (y <= 24)
                    id = b.fluid.water.source;
                n.set(x, y, z, id);
            }
    for (auto _ : state) {
        const meshing::MeshData m = meshing::meshChunk(n, b.reg);
        benchmark::DoNotOptimize(m.translucentVertices.data());
    }
}
BENCHMARK(BM_MeshOceanChunk)->Unit(benchmark::kMicrosecond);

} // namespace
