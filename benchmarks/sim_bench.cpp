// Sim tick time while a player flies into new terrain: chunk loading and
// generation inside tick() (Arg 0) against background loader threads (Arg > 0).
// With threads, a tick only adds finished chunks and queues more.

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>

#include "dc/sim/sim.hpp"
#include "dc/world/block.hpp"

using namespace dc;

static void BM_SimTickFlyingIntoNewTerrain(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c;
    c.viewRadiusChunks = 4;
    c.spawnCreatures = false;
    c.chunkWorkerThreads = static_cast<u32>(state.range(0));
    sim::Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    net::PlayerCommand cmd;
    cmd.player = p;
    cmd.move.fly = true;
    cmd.move.sprint = true;
    cmd.move.move = {0.0f, 1.0f};
    f64 worst = 0.0; // the stall a player feels, which the mean hides
    for (auto _ : state) {
        ++cmd.sequence;
        const auto start = std::chrono::steady_clock::now();
        benchmark::DoNotOptimize(sim.tick(std::span(&cmd, 1)));
        worst = std::max(worst, std::chrono::duration<f64, std::micro>(std::chrono::steady_clock::now() - start).count());
    }
    state.counters["worst_tick_us"] = worst;
}
BENCHMARK(BM_SimTickFlyingIntoNewTerrain)->Arg(0)->Arg(2)->Unit(benchmark::kMicrosecond)->Iterations(300);
