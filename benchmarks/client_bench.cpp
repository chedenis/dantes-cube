// WS7 hot path: one client frame once the world around the player has loaded
// (network pump, reconciliation, crosshair raycast, mesh scheduling, views),
// with an in-process server and a renderer that discards uploads.

#include "dc/client/client.hpp"
#include "dc/core/jobs.hpp"
#include "dc/net/transport.hpp"
#include "dc/render/renderer.hpp"
#include "dc/sim/server.hpp"

#include <benchmark/benchmark.h>

using namespace dc;

namespace {
class DiscardRenderer final : public render::Renderer {
public:
    bool loadBlockTextures(std::span<const std::string>, const std::filesystem::path&) override { return true; }
    void upload(world::ChunkCoord, const meshing::MeshData&) override {}
    void remove(world::ChunkCoord) override {}
    void setEntityBoxes(std::span<const render::EntityBox>) override {}
    render::ModelId addModel(const render::ModelMesh&) override { return 1; }
    void setModelInstances(std::span<const render::ModelInstance>) override {}
    void render(std::span<const render::View>) override {}
    void resize(u32, u32) override {}
    render::RenderStats stats() const override { return {}; }
    void setClimateTint(const render::ClimateTint&) override {}
    bool isNull() const override { return true; }
};
} // namespace

static void BM_ClientFrameSteady(benchmark::State& state) {
    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    net::LoopbackNetwork network;
    sim::ServerConfig sc;
    sc.sim.viewRadiusChunks = 3;
    sc.sim.spawnCreatures = false; // creatures have their own benchmarks (creatures_bench.cpp)
    sim::Server server(registry, sc, network.createServer());
    DiscardRenderer renderer;
    JobSystem jobs;
    client::ClientConfig cc;
    cc.localPlayerNames = {"P1", "P2"};
    client::Client c({&registry, &renderer, &jobs, network.connectClient()}, cc);
    std::vector<platform::InputSnapshot> inputs(2);
    for (auto& in : inputs)
        in.connected = true;
    const f32 dt = 1.0f / 144.0f;
    for (int i = 0; i < 1500; ++i) { // ~10 s: everything in range streamed and meshed
        server.update(dt);
        c.frame(dt, inputs, 16.0f / 9.0f);
    }
    jobs.wait(jobs.submit([] {}));
    for (auto _ : state) {
        inputs[0].look = {0.001f, 0.0f};
        server.update(dt);
        auto views = c.frame(dt, inputs, 16.0f / 9.0f);
        benchmark::DoNotOptimize(views.data());
    }
}
BENCHMARK(BM_ClientFrameSteady)->Unit(benchmark::kMicrosecond);
