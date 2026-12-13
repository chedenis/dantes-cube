// Avatars: per-frame posing of every visible player (client hot path) and the
// one-off GLB load at startup.

#include <benchmark/benchmark.h>

#include <vector>

#include "avatar.hpp"
#include "figures.hpp"
#include "dc/assets/gltf.hpp"

using namespace dc;

static void BM_PoseAvatars64(benchmark::State& state) {
    std::vector<render::ModelInstance> out;
    out.reserve(64);
    f32 t = 0.0f;
    for (auto _ : state) {
        out.clear();
        for (u32 i = 0; i < 64; ++i) {
            client::AvatarPose p;
            p.feet = vec3(static_cast<f32>(i), 10.0f, 0.0f);
            p.yaw = 0.1f * static_cast<f32>(i);
            p.horizontalSpeed = static_cast<f32>(i % 6);
            p.walkPhase = t + static_cast<f32>(i);
            p.time = t;
            out.push_back(client::poseAvatar(1, p, 1.8f, i < 4 ? 1u << i : 0u));
        }
        t += 0.016f;
        benchmark::DoNotOptimize(out.data());
    }
    state.SetItemsProcessed(state.iterations() * 64);
}
BENCHMARK(BM_PoseAvatars64);

// A busy town: 64 townsfolk and chickens posed per frame.
static void BM_PoseFigures64(benchmark::State& state) {
    const auto specs = client::townsfolkSpecs();
    std::vector<render::ModelInstance> out;
    out.reserve(64);
    f32 t = 0.0f;
    for (auto _ : state) {
        out.clear();
        for (u32 i = 0; i < 64; ++i) {
            client::FigurePose p;
            p.feet = vec3(static_cast<f32>(i), 10.0f, 0.0f);
            p.yaw = 0.1f * static_cast<f32>(i);
            p.speed = static_cast<f32>(i % 3);
            p.anim = static_cast<creatures::Anim>(i % static_cast<u32>(creatures::Anim::Count));
            p.walkPhase = t + static_cast<f32>(i);
            p.time = t + static_cast<f32>(i);
            out.push_back(client::poseFigure(1, specs[i % specs.size()], p, 1.8f));
        }
        t += 0.016f;
        benchmark::DoNotOptimize(out.data());
    }
    state.SetItemsProcessed(state.iterations() * 64);
}
BENCHMARK(BM_PoseFigures64);

static void BM_LoadAvatarGlb(benchmark::State& state) {
    for (auto _ : state) {
        auto m = assets::loadGltf(DC_AVATAR_GLB);
        if (m)
            assets::fitToHeight(*m, {1.8f, 180.0f});
        benchmark::DoNotOptimize(m);
    }
}
BENCHMARK(BM_LoadAvatarGlb)->Unit(benchmark::kMillisecond);
