// Circuits (docs/circuits.md): re-powering a long wire when its lever flips.

#include <benchmark/benchmark.h>

#include <vector>

#include "circuit_sim.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/world.hpp"

using namespace dc;
using namespace dc::world;

namespace {

struct CircuitBenchWorld {
    BlockRegistry reg;
    CoreBlocks core = registerCoreBlocks(reg);
    CircuitBlocks c = addCircuitBlocks(reg);
    World w{reg};
    CircuitBenchWorld() {
        for (i32 z = -2; z < 2; ++z)
            for (i32 x = -2; x < 2; ++x) {
                w.insertChunk(ChunkCoord(x, -1, z), ChunkData(core.stone));
                w.insertChunk(ChunkCoord(x, 0, z), ChunkData(kAir));
            }
    }
};

// A lever and a 1000-wire zig-zag on a stone floor with lamps along it; each
// iteration flips the lever and steps until everything has followed.
void BM_CircuitLongWireToggle(benchmark::State& state) {
    CircuitBenchWorld b;
    const CircuitTable t(b.reg);
    sim::CircuitSim cs{b.reg};
    b.w.setBlock({-40, 0, -40}, b.c.lever);
    u32 wires = 0;
    for (i32 z = -40; z < 40 && wires < 1000; z += 2)
        for (i32 x = -39; x < 40 && wires < 1000; ++x, ++wires) {
            b.w.setBlock({x, 0, z}, b.c.wire);
            if (x == 39 || x == -39) {
                b.w.setBlock({x, 0, z + 1}, b.c.wire);
                ++wires;
            }
            if (x % 8 == 0)
                b.w.setBlock({x, 0, z + 1}, b.c.lamp);
        }
    std::vector<net::BlockEdit> edits;
    sim::CircuitHooks hooks;
    net::Tick now = 1;
    for (auto _ : state) {
        const BlockId lever = b.w.getBlock({-40, 0, -40});
        b.w.setBlock({-40, 0, -40}, t.withOn(lever, !t.part(lever).on));
        cs.onBlockChanged({-40, 0, -40});
        edits.clear();
        for (int i = 0; i < 3; ++i)
            cs.step(b.w, now++, {}, hooks, edits);
        benchmark::DoNotOptimize(edits.size());
    }
}
BENCHMARK(BM_CircuitLongWireToggle)->Unit(benchmark::kMicrosecond);

} // namespace
