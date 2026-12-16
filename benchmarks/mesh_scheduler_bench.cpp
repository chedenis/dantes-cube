// Client re-mesh after a light-neutral change (water or lava flowing a step):
// with stored light the scheduler copies no light region and runs no flood
// fill, only the mesher. Reports the frame-thread part (update calls) and the
// whole change, until the new mesh is uploaded.

#include "dc/core/jobs.hpp"
#include "dc/render/renderer.hpp"
#include "dc/world/world.hpp"
#include "mesh_scheduler.hpp"

#include <benchmark/benchmark.h>

#include <chrono>
#include <thread>

using namespace dc;

namespace {
class UploadCounter final : public render::Renderer {
public:
    bool loadBlockTextures(std::span<const std::string>, const std::filesystem::path&) override { return true; }
    void upload(world::ChunkCoord, const meshing::MeshData&) override { ++uploads; }
    void remove(world::ChunkCoord) override {}
    void setEntityBoxes(std::span<const render::EntityBox>) override {}
    render::ModelId addModel(const render::ModelMesh&) override { return 1; }
    void setModelInstances(std::span<const render::ModelInstance>) override {}
    void render(std::span<const render::View>) override {}
    void resize(u32, u32) override {}
    render::RenderStats stats() const override { return {}; }
    void setClimateTint(const render::ClimateTint&) override {}
    bool isNull() const override { return true; }
    u64 uploads = 0;
};
} // namespace

static void BM_MeshSchedulerLightNeutralChange(benchmark::State& state) {
    world::BlockRegistry reg;
    const world::CoreBlocks core = world::registerCoreBlocks(reg);
    world::BlockDesc clear;
    clear.name = "bench_clear"; // light passes, like water
    clear.opaque = false;
    const world::BlockId glass = reg.add(clear);
    world::BlockDesc lamp;
    lamp.name = "bench_lamp";
    lamp.lightEmission = 14;
    const world::BlockId glow = reg.add(lamp);
    world::World w(reg);
    // A cave: stone everywhere with a hollow room in the centre chunk, lit by lamps.
    for (i32 y = -1; y <= 1; ++y)
        for (i32 z = -1; z <= 1; ++z)
            for (i32 x = -1; x <= 1; ++x) {
                world::ChunkData d;
                d.fill(core.stone);
                if (x == 0 && y == 0 && z == 0)
                    for (i32 ly = 4; ly < 28; ++ly)
                        for (i32 lz = 4; lz < 28; ++lz)
                            for (i32 lx = 4; lx < 28; ++lx)
                                d.set(ivec3(lx, ly, lz), (lx % 8 == 0 && lz % 8 == 0 && ly == 4) ? glow : world::kAir);
                w.insertChunk(world::ChunkCoord(ivec3(x, y, z)), std::move(d));
            }
    UploadCounter renderer;
    JobSystem jobs;
    client::MeshScheduler mesher(w, renderer, &jobs);
    const ivec3 player(16, 16, 16);
    auto settle = [&](f64& frameSeconds) {
        for (;;) {
            const auto t = std::chrono::steady_clock::now();
            mesher.update({&player, 1}, 8, 64);
            frameSeconds += std::chrono::duration<f64>(std::chrono::steady_clock::now() - t).count();
            const client::MeshSchedulerStats s = mesher.stats();
            if (s.queued == 0 && s.inFlight == 0)
                return;
            std::this_thread::yield();
        }
    };
    f64 ignored = 0.0;
    settle(ignored);
    f64 frameSeconds = 0.0;
    u64 changes = 0;
    bool filled = false;
    const ivec3 v(16, 5, 16);
    for (auto _ : state) {
        const world::BlockId before = w.getBlock(v);
        w.setBlock(v, filled ? world::kAir : glass);
        filled = !filled;
        mesher.voxelChanged(v, before, false);
        settle(frameSeconds);
        ++changes;
    }
    state.counters["frame_thread_us"] = frameSeconds * 1e6 / static_cast<f64>(changes);
}
BENCHMARK(BM_MeshSchedulerLightNeutralChange)->Unit(benchmark::kMicrosecond)->UseRealTime();
