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

#include "held_item.hpp"

// Held items, every frame: four split-screen players each holding a tool in
// first person, seen in the other three views in third person (sprite
// extrusion is the heaviest item to draw).
static void BM_HeldItemsFrame(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content content;
    items::loadContent("[item iron_pickaxe]\nkind = tool\ntool = pickaxe\ntier = iron\n", r, content);
    client::HeldThing pick;
    pick.item = content.items.find("iron_pickaxe").value();
    std::vector<render::WorldQuad> quads;
    f32 t = 0.0f;
    for (auto _ : state) {
        quads.clear();
        t += 1.0f / 60.0f;
        const f32 swing = std::fmod(t, 0.5f) / 0.5f;
        for (u32 i = 0; i < 4; ++i) {
            const vec3 eye(static_cast<f32>(i) * 3.0f, 65.6f, 0.0f);
            client::appendHeldItem(quads, &content, r, pick,
                                   client::firstPersonHeldTransform(eye, 0.3f * static_cast<f32>(i), -0.2f, swing, t, 1.0f, false),
                                   0.4f, 1u << i);
            client::appendHeldItem(quads, &content, r, pick,
                                   client::thirdPersonHeldTransform(eye - vec3(0, 1.6f, 0), 0.3f, 1.8f, swing, false),
                                   0.8f, 0xFu & ~(1u << i));
        }
        benchmark::DoNotOptimize(quads.data());
    }
    state.counters["quads"] = static_cast<f64>(quads.size());
}
BENCHMARK(BM_HeldItemsFrame);

#include "armor_view.hpp"

// Worn armour, every frame: 16 players (4 local, 12 remote) in full iron,
// walking (boots step), drawn in every view.
static void BM_WornArmorFrame(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content content;
    items::loadContent("[item iron_helmet]\nkind = armor\narmor = head\ndefense = 2\n"
                       "[item iron_chestplate]\nkind = armor\narmor = chest\ndefense = 6\n"
                       "[item iron_leggings]\nkind = armor\narmor = legs\ndefense = 5\n"
                       "[item iron_boots]\nkind = armor\narmor = feet\ndefense = 2\n",
                       r, content);
    std::array<u16, 4> worn{};
    const char* names[4] = {"iron_helmet", "iron_chestplate", "iron_leggings", "iron_boots"};
    for (u32 k = 0; k < 4; ++k)
        worn[k] = content.items.find(names[k]).value();
    std::vector<render::WorldQuad> quads;
    f32 t = 0.0f;
    for (auto _ : state) {
        quads.clear();
        t += 1.0f / 60.0f;
        for (u32 i = 0; i < 16; ++i) {
            render::ModelInstance pose;
            pose.position = vec3(static_cast<f32>(i) * 2.0f, 64.0f, 0.0f);
            pose.rotation = vec4(0.0f, std::sin(t * 0.5f), 0.0f, std::cos(t * 0.5f));
            pose.walkPhase = t * 7.0f + static_cast<f32>(i);
            pose.stepHeight = 0.1f;
            client::appendWornArmor(quads, content, worn, pose, 1.8f, 0xFu);
        }
        benchmark::DoNotOptimize(quads.data());
    }
    state.counters["quads"] = static_cast<f64>(quads.size());
}
BENCHMARK(BM_WornArmorFrame);
