// WS8 hot paths: movement step, protocol encode/decode, replication, sim tick.

#include "dc/net/protocol.hpp"
#include "dc/net/replicator.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/physics.hpp"

#include <benchmark/benchmark.h>

using namespace dc;

static void BM_StepMovement(benchmark::State& state) {
    const world::SolidQuery floor = [](ivec3 v) { return v.y < 0; };
    world::MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    world::MoveInput in;
    in.move = {0.4f, 1.0f};
    in.sprint = true;
    for (auto _ : state) {
        in.yaw += 0.01f;
        s = world::stepMovement(s, in, floor, 1.0f / 30.0f);
        benchmark::DoNotOptimize(s);
    }
}
BENCHMARK(BM_StepMovement);

// Walking back and forth over slabs and stairs: shaped collision and step-up.
static void BM_StepMovementShapes(benchmark::State& state) {
    world::VoxelCollision full, slab, stairs;
    full.boxes[0] = {vec3(0.0f), vec3(1.0f)};
    full.count = 1;
    slab.boxes[0] = {vec3(0.0f), vec3(1.0f, 0.5f, 1.0f)};
    slab.count = 1;
    stairs = slab;
    stairs.boxes[1] = {vec3(0.0f, 0.5f, 0.0f), vec3(1.0f, 1.0f, 0.5f)};
    stairs.count = 2;
    const world::CollisionQuery q = [&](ivec3 v) {
        if (v.y < 0)
            return full;
        if (v.y == 0 && (v.z & 3) == 1)
            return slab;
        if (v.y == 0 && (v.z & 3) == 2)
            return stairs;
        return world::VoxelCollision{};
    };
    world::MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    world::MoveInput in;
    in.move = {0.0f, 1.0f};
    int i = 0;
    for (auto _ : state) {
        in.yaw = (++i / 60) % 2 ? 3.14159f : 0.0f;
        s = world::stepMovement(s, in, q, 1.0f / 30.0f);
        benchmark::DoNotOptimize(s);
    }
}
BENCHMARK(BM_StepMovementShapes);

// A typical per-tick unreliable update: 16 entities and 4 acks.
static net::ServerUpdate entityUpdate() {
    net::ServerUpdate u;
    u.tick = 1234;
    for (u32 i = 0; i < 16; ++i)
        u.entities.push_back({i + 1, net::EntityKind::Player, i + 1, vec3(static_cast<f32>(i)), vec3(1.0f),
                              0.5f, 0.1f, true, false});
    for (u32 i = 0; i < 4; ++i)
        u.acks.push_back({i + 1, 99, {}});
    return u;
}

static void BM_EncodeEntityUpdate(benchmark::State& state) {
    const net::Message m{entityUpdate()};
    for (auto _ : state)
        benchmark::DoNotOptimize(net::encodeMessage(m));
}
BENCHMARK(BM_EncodeEntityUpdate);

static void BM_DecodeEntityUpdate(benchmark::State& state) {
    const auto bytes = net::encodeMessage(net::Message{entityUpdate()});
    for (auto _ : state)
        benchmark::DoNotOptimize(net::decodeMessage(bytes));
}
BENCHMARK(BM_DecodeEntityUpdate);

static void BM_ReplicatorSteadyState(benchmark::State& state) {
    world::BlockRegistry r;
    const auto b = world::registerCoreBlocks(r);
    world::World w(r);
    const auto wanted = sim::chunksInRadius({}, 8);
    for (const auto& c : wanted)
        w.insertChunk(c, world::ChunkData(c.v.y < 0 ? b.stone : world::kAir));
    net::Replicator rep(net::ReplicatorSettings{100000, 1u << 30});
    rep.addClient(1);
    const auto entities = entityUpdate().entities;
    net::ReplicationInput in;
    in.world = &w;
    in.wantedChunks = wanted;
    in.entities = entities;
    benchmark::DoNotOptimize(rep.buildUpdate(1, in)); // initial stream
    for (auto _ : state) {
        ++in.tick;
        benchmark::DoNotOptimize(rep.buildUpdate(1, in));
    }
}
BENCHMARK(BM_ReplicatorSteadyState);

static void BM_SimTickFourPlayers(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig cfg;
    cfg.viewRadiusChunks = 4;
    cfg.spawnCreatures = false; // creatures have their own benchmarks (creatures_bench.cpp)
    sim::Sim s(r, cfg);
    std::vector<net::PlayerCommand> cmds(4);
    for (u32 i = 0; i < 4; ++i)
        cmds[i].player = s.addPlayer("p");
    for (int i = 0; i < 200; ++i) // stream the area in first
        s.tick({});
    for (auto _ : state) {
        for (auto& c : cmds) {
            ++c.sequence;
            c.move.move = {0.0f, 1.0f};
            c.move.yaw += 0.05f;
        }
        benchmark::DoNotOptimize(s.tick(cmds));
    }
}
BENCHMARK(BM_SimTickFourPlayers);
