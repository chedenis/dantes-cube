// Block breaking effects, every frame on the client: a screen full of chips
// moved, landed and turned into billboards for four split-screen views, and
// the crack quads of a block being mined.

#include "block_effects.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/world.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <benchmark/benchmark.h>

using namespace dc;

static void BM_BlockEffectsFrame(benchmark::State& state) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    world::World w(r);
    world::ChunkData c;
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x)
            c.set(ivec3(x, 0, z), b.stone);
    w.insertChunk({0, 0, 0}, std::move(c));

    client::BlockEffects fx;
    std::vector<client::EffectView> views;
    for (u32 i = 0; i < 4; ++i) {
        const vec3 eye(16.0f + static_cast<f32>(i), 4.0f, 24.0f);
        views.push_back(client::effectView(glm::lookAt(eye, vec3(16, 1, 16), vec3(0, 1, 0)), eye, 1u << i));
    }
    std::vector<render::WorldQuad> quads;
    quads.reserve(client::BlockEffects::kMaxParticles * 4);
    u32 n = 0;
    for (auto _ : state) {
        // Keep the pool full: a break every frame somewhere on the floor.
        while (fx.particles().size() + client::BlockEffects::kChipsPerBreak <= client::BlockEffects::kMaxParticles) {
            fx.blockBroken(r, ivec3(static_cast<i32>(n % 24) + 4, 1, static_cast<i32>((n / 24) % 24) + 4), b.dirt, false);
            ++n;
        }
        fx.update(1.0f / 60.0f, w);
        quads.clear();
        fx.appendQuads(quads, views);
        benchmark::DoNotOptimize(quads.data());
    }
    state.counters["quads"] = static_cast<double>(quads.size());
}
BENCHMARK(BM_BlockEffectsFrame)->Unit(benchmark::kMicrosecond);

static void BM_AppendCracks(benchmark::State& state) {
    std::vector<render::WorldQuad> quads;
    quads.reserve(1024);
    for (auto _ : state) {
        quads.clear();
        client::appendCracks(quads, ivec3(12, -40, 7), 0.95f, 1u);
        benchmark::DoNotOptimize(quads.data());
    }
    state.counters["quads"] = static_cast<double>(quads.size());
}
BENCHMARK(BM_AppendCracks)->Unit(benchmark::kMicrosecond);
