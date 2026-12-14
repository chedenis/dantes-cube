// Client sound events (engine/client/src/sound_tracker.cpp): one server update
// of 200 entities (moving players, creatures losing health, arrows, items)
// diffed against the last, plus the per-frame idle timers.

#include "sound_tracker.hpp"

#include <benchmark/benchmark.h>

using namespace dc;

static void BM_SoundTrackerUpdate200(benchmark::State& state) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    client::SoundTracker t(r, [&](ivec3 v) { return v.y < 0 ? b.stone : world::kAir; });
    const std::vector<net::PlayerId> ids{1, 2};
    t.setLocalPlayers(ids);

    net::ServerUpdate u;
    for (u32 i = 0; i < 200; ++i) {
        net::EntityState e;
        e.id = i + 10;
        const u32 k = i % 10;
        e.kind = k < 2   ? net::EntityKind::Player
                 : k < 7 ? net::EntityKind::Creature
                 : k < 9 ? net::EntityKind::Projectile
                         : net::EntityKind::Item;
        e.owner = e.kind == net::EntityKind::Player ? 100 + i : net::kInvalidPlayer;
        e.position = vec3(static_cast<f32>(i % 20) * 1.5f, 0.0f, static_cast<f32>(i / 20) * 1.5f);
        e.velocity = vec3(4.0f, 0.0f, 0.0f);
        e.onGround = true;
        e.health = e.maxHealth = 1000;
        e.archetype = static_cast<u16>(k);
        u.entities.push_back(e);
    }
    net::Tick tick = 1;
    for (auto _ : state) {
        t.beginFrame();
        t.localMove(0, vec3(10.0f, 0.0f, 5.0f), vec3(0.0f), true, 1.0f / 60.0f);
        u.tick = tick++;
        for (net::EntityState& e : u.entities) {
            e.position.x += 4.0f / 30.0f;
            e.anim = static_cast<u8>((e.anim + 1) & net::kAnimSwingMask);
            if (e.kind == net::EntityKind::Creature)
                e.health = static_cast<u16>(e.health > 1 ? e.health - 1 : 1000);
        }
        t.observe(u);
        t.update(1.0f / 60.0f);
        benchmark::DoNotOptimize(t.events().data());
    }
    state.SetItemsProcessed(state.iterations() * 200);
}
BENCHMARK(BM_SoundTrackerUpdate200);
