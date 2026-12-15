// Client sound events (engine/client/src/sound_tracker.cpp): footsteps,
// landings, health, pickups, swings, bows, containers and idle calls, fed
// with hand-made states; then end to end through a loopback server.
#include <gtest/gtest.h>

#include <algorithm>

#include "dc/client/client.hpp"
#include "dc/core/jobs.hpp"
#include "dc/items/content.hpp"
#include "dc/items/inventory.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/window.hpp"
#include "dc/sim/server.hpp"
#include "dc/world/fluid.hpp"
#include "sound_tracker.hpp"

using namespace dc;
using namespace dc::client;

namespace {

constexpr f32 kDt = 1.0f / 60.0f;

// Stone below y = 0; a water pool (y 0..2) for x >= 100; air elsewhere.
struct Fake {
    world::BlockRegistry reg;
    world::CoreBlocks core = world::registerCoreBlocks(reg);
    world::FluidBlocks fluids = world::registerFluidBlocks(reg);
    SoundTracker t{reg, [this](ivec3 v) {
                       if (v.y < 0)
                           return core.stone;
                       if (v.x >= 100 && v.y < 3)
                           return fluids.water.source;
                       return world::kAir;
                   }};
    std::vector<net::PlayerId> ids{7};

    Fake() { t.setLocalPlayers(ids); }

    usize count(SoundKind k) const {
        return static_cast<usize>(std::count_if(t.events().begin(), t.events().end(),
                                                [k](const SoundEvent& e) { return e.kind == k; }));
    }
    const SoundEvent* first(SoundKind k) const {
        for (const SoundEvent& e : t.events())
            if (e.kind == k)
                return &e;
        return nullptr;
    }
};

net::EntityState creature(net::EntityId id, vec3 pos, u16 health, u16 archetype = 3) {
    net::EntityState e;
    e.id = id;
    e.kind = net::EntityKind::Creature;
    e.position = pos;
    e.health = health;
    e.maxHealth = 10;
    e.archetype = archetype;
    return e;
}

net::ServerUpdate update(net::Tick tick, std::vector<net::EntityState> entities,
                         std::vector<net::EntityId> despawned = {}) {
    net::ServerUpdate u;
    u.tick = tick;
    u.entities = std::move(entities);
    u.despawned = std::move(despawned);
    return u;
}

} // namespace

TEST(SoundTracker, FootstepsEveryStrideOnTheGround) {
    Fake f;
    // Walk 16 m at 4 m/s on stone: the first step after half a stride, then one per stride.
    usize steps = 0;
    vec3 feet(0.0f, 0.0f, 0.0f);
    for (int i = 0; i <= 240; ++i) {
        f.t.beginFrame();
        f.t.localMove(0, feet, vec3(4.0f, 0.0f, 0.0f), true, kDt);
        steps += f.count(SoundKind::Footstep);
        if (const SoundEvent* e = f.first(SoundKind::Footstep)) {
            EXPECT_EQ(e->block, f.core.stone);
            EXPECT_EQ(e->local, 0u);
            EXPECT_EQ(e->entity, net::EntityKind::Player);
        }
        feet.x += 4.0f * kDt;
    }
    EXPECT_EQ(steps, 10u); // at 0.8, 2.4, ... 15.2 m
}

TEST(SoundTracker, NoStepsStandingOrAirborne) {
    Fake f;
    for (int i = 0; i < 120; ++i) { // standing still
        f.t.beginFrame();
        f.t.localMove(0, vec3(0.0f), vec3(0.0f), true, kDt);
        EXPECT_TRUE(f.t.events().empty());
    }
    // Gliding through the air at the same height for 10 m (never touching down).
    vec3 feet(0.0f, 5.0f, 0.0f);
    for (int i = 0; i < 150; ++i) {
        f.t.beginFrame();
        f.t.localMove(0, feet, vec3(4.0f, 0.0f, 0.0f), false, kDt);
        EXPECT_EQ(f.count(SoundKind::Footstep), 0u);
        feet.x += 4.0f * kDt;
    }
}

TEST(SoundTracker, LandAfterAFallButNotAfterAHop) {
    Fake f;
    auto fall = [&](f32 height, f32 speed) {
        f.t.beginFrame();
        f.t.localMove(0, vec3(0.0f), vec3(0.0f), true, kDt);
        f.t.localMove(0, vec3(0.0f, height, 0.0f), vec3(0.0f), false, kDt); // took off
        for (int i = 0; i < 20; ++i)
            f.t.localMove(0, vec3(0.0f, height * (1.0f - static_cast<f32>(i) / 20.0f), 0.0f),
                          vec3(0.0f, -speed, 0.0f), false, kDt);
        f.t.beginFrame();
        f.t.localMove(0, vec3(0.0f), vec3(0.0f), true, kDt);
        return f.count(SoundKind::Land);
    };
    EXPECT_EQ(fall(3.0f, 10.0f), 1u);    // three blocks
    EXPECT_EQ(f.first(SoundKind::Land)->block, f.core.stone);
    EXPECT_EQ(fall(1.0f, 7.5f), 0u);     // one block down, no thump
    EXPECT_EQ(f.count(SoundKind::Footstep), 1u); // a soft landing is a step
    EXPECT_EQ(fall(1.2f, 10.0f), 1u);    // short but fast (pushed down)
}

TEST(SoundTracker, SplashIntoWaterThenSwim) {
    Fake f;
    f.t.beginFrame();
    f.t.localMove(0, vec3(100.5f, 5.0f, 0.5f), vec3(0.0f, -8.0f, 0.0f), false, kDt);
    f.t.localMove(0, vec3(100.5f, 2.0f, 0.5f), vec3(0.0f, -8.0f, 0.0f), false, kDt);
    ASSERT_EQ(f.count(SoundKind::Splash), 1u);
    EXPECT_EQ(f.first(SoundKind::Splash)->block, f.fluids.water.source);
    usize strokes = 0;
    vec3 feet(100.5f, 1.0f, 0.5f);
    for (int i = 0; i < 240; ++i) { // 4 s swimming
        f.t.beginFrame();
        f.t.localMove(0, feet, vec3(0.0f, 0.0f, 2.0f), false, kDt);
        strokes += f.count(SoundKind::Swim);
        EXPECT_EQ(f.count(SoundKind::Splash), 0u);
        feet.z += 2.0f * kDt;
    }
    EXPECT_EQ(strokes, 5u);
}

TEST(SoundTracker, RemotePlayersStepFromUpdates) {
    Fake f;
    net::EntityState p;
    p.id = 50;
    p.kind = net::EntityKind::Player;
    p.owner = 99; // not ours
    p.onGround = true;
    p.velocity = vec3(4.0f, 0.0f, 0.0f);
    usize steps = 0;
    for (net::Tick tick = 1; tick <= 121; ++tick) { // 4 s at 30 Hz, 16 m
        f.t.beginFrame();
        f.t.observe(update(tick, {p}));
        steps += f.count(SoundKind::Footstep);
        if (const SoundEvent* e = f.first(SoundKind::Footstep)) {
            EXPECT_EQ(e->local, kNoLocalPlayer);
        }
        p.position.x += 4.0f / 30.0f;
    }
    EXPECT_EQ(steps, 10u);
}

TEST(SoundTracker, HealthDropsHurtAndKillWithArchetype) {
    Fake f;
    f.t.beginFrame();
    f.t.localMove(0, vec3(0.0f), vec3(0.0f), true, kDt);
    f.t.observe(update(1, {creature(5, vec3(2.0f, 0.0f, 0.0f), 10, 4), creature(6, vec3(30.0f, 0.0f, 0.0f), 10, 9)}));
    EXPECT_TRUE(f.t.events().empty()); // first sighting is the baseline

    f.t.beginFrame();
    f.t.observe(update(2, {creature(5, vec3(2.0f, 0.0f, 0.0f), 6, 4), creature(6, vec3(30.0f, 0.0f, 0.0f), 7, 9)}));
    EXPECT_EQ(f.count(SoundKind::CreatureHurt), 2u);
    ASSERT_EQ(f.count(SoundKind::MeleeHit), 1u); // only the one in reach of a player
    EXPECT_EQ(f.first(SoundKind::MeleeHit)->local, 0u);
    EXPECT_EQ(f.first(SoundKind::MeleeHit)->archetype, 4u);
    EXPECT_EQ(f.first(SoundKind::CreatureHurt)->archetype, 4u);
    EXPECT_EQ(f.first(SoundKind::CreatureHurt)->entity, net::EntityKind::Creature);

    f.t.beginFrame();
    f.t.observe(update(3, {creature(5, vec3(2.0f, 0.0f, 0.0f), 0, 4)}));
    EXPECT_EQ(f.count(SoundKind::CreatureDeath), 1u);
    EXPECT_EQ(f.count(SoundKind::CreatureHurt), 0u);
    f.t.beginFrame();
    f.t.observe(update(4, {}, {5})); // despawns after dying: no second death
    EXPECT_EQ(f.count(SoundKind::CreatureDeath), 0u);

    // Health rising is not a sound; vanishing at 0 health unseen is a death.
    f.t.beginFrame();
    f.t.observe(update(5, {creature(6, vec3(30.0f, 0.0f, 0.0f), 9, 9)}));
    EXPECT_TRUE(f.t.events().empty());
    f.t.beginFrame();
    f.t.observe(update(6, {}, {6}));
    EXPECT_EQ(f.count(SoundKind::CreatureDeath), 0u); // last health was 9: just left view
}

TEST(SoundTracker, PlayerHurtAndDeathNameTheLocalPlayer) {
    Fake f;
    net::EntityState me;
    me.id = 1;
    me.kind = net::EntityKind::Player;
    me.owner = 7; // local player 0
    me.health = 20;
    net::EntityState other = me;
    other.id = 2;
    other.owner = 8;
    f.t.observe(update(1, {me, other}));
    me.health = 15;
    other.health = 0;
    f.t.beginFrame();
    f.t.observe(update(2, {me, other}));
    ASSERT_EQ(f.count(SoundKind::PlayerHurt), 1u);
    EXPECT_EQ(f.first(SoundKind::PlayerHurt)->local, 0u);
    ASSERT_EQ(f.count(SoundKind::PlayerDeath), 1u);
    EXPECT_EQ(f.first(SoundKind::PlayerDeath)->local, kNoLocalPlayer);
}

TEST(SoundTracker, ItemsVanishingNearAPlayerArePickedUp) {
    Fake f;
    f.t.setLocalPlayers(std::vector<net::PlayerId>{7, 8});
    f.t.localMove(0, vec3(0.0f), vec3(0.0f), true, kDt);
    f.t.localMove(1, vec3(1.5f, 0.0f, 0.0f), vec3(0.0f), true, kDt);
    net::EntityState near;
    near.id = 10;
    near.kind = net::EntityKind::Item;
    near.position = vec3(1.4f, 0.2f, 0.0f);
    net::EntityState far = near;
    far.id = 11;
    far.position = vec3(10.0f, 0.0f, 0.0f);
    f.t.observe(update(1, {near, far}));
    f.t.beginFrame();
    f.t.observe(update(2, {}, {10, 11}));
    ASSERT_EQ(f.count(SoundKind::ItemPickup), 1u);
    EXPECT_EQ(f.first(SoundKind::ItemPickup)->local, 1u); // the nearer player
}

TEST(SoundTracker, SwingCountersAndBowBits) {
    Fake f;
    f.t.beginFrame();
    f.t.localSwings(0, 3, vec3(0.0f));
    EXPECT_TRUE(f.t.events().empty()); // the first count is the baseline
    f.t.localSwings(0, 4, vec3(0.0f));
    f.t.localSwings(0, 4, vec3(0.0f));
    EXPECT_EQ(f.count(SoundKind::Swing), 1u);
    EXPECT_EQ(f.first(SoundKind::Swing)->local, 0u);

    f.t.beginFrame();
    f.t.localBow(0, true, vec3(0.0f));
    f.t.localBow(0, true, vec3(0.0f));
    f.t.localBow(0, false, vec3(0.0f));
    EXPECT_EQ(f.count(SoundKind::BowDraw), 1u);
    EXPECT_EQ(f.count(SoundKind::BowShoot), 1u);

    // A remote player's replicated counter and bow bit.
    net::EntityState p;
    p.id = 3;
    p.kind = net::EntityKind::Player;
    p.owner = 50;
    p.anim = 5;
    f.t.observe(update(1, {p}));
    f.t.beginFrame();
    p.anim = 6 | net::kAnimDrawingBow;
    f.t.observe(update(2, {p}));
    EXPECT_EQ(f.count(SoundKind::Swing), 1u);
    EXPECT_EQ(f.count(SoundKind::BowDraw), 1u);
    f.t.beginFrame();
    p.anim = 6;
    f.t.observe(update(3, {p}));
    EXPECT_EQ(f.count(SoundKind::BowShoot), 1u);
    EXPECT_EQ(f.count(SoundKind::Swing), 0u);
    EXPECT_EQ(f.first(SoundKind::BowShoot)->local, kNoLocalPlayer);
}

TEST(SoundTracker, ArrowsHitWhenTheyStopOrVanishInFlight) {
    Fake f;
    net::EntityState a;
    a.id = 20;
    a.kind = net::EntityKind::Projectile;
    a.position = vec3(3.5f, 0.1f, 0.5f);
    a.velocity = vec3(0.0f, -20.0f, 0.0f);
    f.t.observe(update(1, {a}));
    a.velocity = vec3(0.0f);
    f.t.beginFrame();
    f.t.observe(update(2, {a}));
    ASSERT_EQ(f.count(SoundKind::ArrowHit), 1u);
    EXPECT_EQ(f.first(SoundKind::ArrowHit)->block, f.core.stone); // stuck in the ground
    f.t.beginFrame();
    f.t.observe(update(3, {}, {20})); // picked up / despawned later: no second hit
    EXPECT_EQ(f.count(SoundKind::ArrowHit), 0u);

    a.id = 21;
    a.position = vec3(3.5f, 5.0f, 0.5f);
    a.velocity = vec3(20.0f, 0.0f, 0.0f);
    f.t.observe(update(4, {a}));
    f.t.beginFrame();
    f.t.observe(update(5, {}, {21})); // hit a creature in mid air
    ASSERT_EQ(f.count(SoundKind::ArrowHit), 1u);
    EXPECT_EQ(f.first(SoundKind::ArrowHit)->block, world::kAir);
}

TEST(SoundTracker, SplashPotionsBurstWhereTheyVanish) {
    Fake f;
    items::Content content;
    ASSERT_TRUE(items::loadContent("[item splash_x]\nkind = consumable\ndrink = 1\nsplash = true\n[item dart]\n", f.reg,
                                   content)
                    .ok());
    f.t.setContent(&content);
    net::EntityState a;
    a.id = 30;
    a.kind = net::EntityKind::Projectile;
    a.position = vec3(3.5f, 2.0f, 0.5f);
    a.velocity = vec3(0.0f, -1.0f, 0.0f); // slow: an arrow this slow would make no sound
    a.item = content.items.find("splash_x").value();
    f.t.observe(update(1, {a}));
    f.t.beginFrame();
    f.t.observe(update(2, {}, {30}));
    EXPECT_EQ(f.count(SoundKind::PotionSplash), 1u);
    EXPECT_EQ(f.count(SoundKind::ArrowHit), 0u);
}

TEST(SoundTracker, ShieldWearIsABlock) {
    Fake f;
    items::Content content;
    ASSERT_TRUE(items::loadContent("[item shield]\nkind = shield\ndurability = 336\nshield = 0.25\n", f.reg, content).ok());
    const items::ItemId shield = content.items.find("shield").value();
    net::InventorySnapshot inv;
    inv.slots.resize(items::kTotalSlots);
    inv.slots[items::kOffhandSlot] = {shield, 1, 0, 0};
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    inv.slots[items::kOffhandSlot].wear = 5;
    f.t.beginFrame();
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    EXPECT_EQ(f.count(SoundKind::ShieldBlock), 1u);
    // Taking it off is silent.
    std::swap(inv.slots[items::kOffhandSlot], inv.slots[3]);
    f.t.beginFrame();
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    EXPECT_EQ(f.count(SoundKind::ShieldBlock), 0u);
}

TEST(SoundTracker, ContainerOpenAndClose) {
    Fake f;
    net::ContainerSnapshot c;
    c.kind = net::ContainerKind::Furnace;
    c.voxel = ivec3(4, -1, 2);
    f.t.beginFrame();
    f.t.localContainer(0, nullptr);
    EXPECT_TRUE(f.t.events().empty());
    f.t.localContainer(0, &c);
    f.t.localContainer(0, &c);
    ASSERT_EQ(f.count(SoundKind::ContainerOpen), 1u);
    const SoundEvent& open = *f.first(SoundKind::ContainerOpen);
    EXPECT_EQ(open.block, f.core.stone);
    EXPECT_EQ(open.position, vec3(4.5f, -0.5f, 2.5f));
    EXPECT_EQ(open.local, 0u);
    f.t.beginFrame();
    f.t.localContainer(0, nullptr);
    ASSERT_EQ(f.count(SoundKind::ContainerClose), 1u);
    EXPECT_EQ(f.first(SoundKind::ContainerClose)->block, f.core.stone);
}

TEST(SoundTracker, ToolBreaksWhenAWornToolVanishes) {
    Fake f;
    items::Content content;
    ASSERT_TRUE(items::loadContent("[item pick]\nkind = tool\ntool = pickaxe\ntier = wood\nspeed = 2\ndurability = 10\n",
                                   f.reg, content)
                    .ok());
    const items::ItemId pick = content.items.find("pick").value_or(items::kNoItem);
    ASSERT_NE(pick, items::kNoItem);
    net::InventorySnapshot inv;
    inv.slots.resize(9);
    inv.slots[0] = {pick, 1, 42, 9};
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    // Moved to another slot: no sound.
    std::swap(inv.slots[0], inv.slots[3]);
    f.t.beginFrame();
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    EXPECT_TRUE(f.t.events().empty());
    // Worn out.
    inv.slots[3] = {};
    f.t.beginFrame();
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    EXPECT_EQ(f.count(SoundKind::ToolBreak), 1u);
    // A fresh tool dropped or moved away is not a break.
    inv.slots[1] = {pick, 1, 43, 0};
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    inv.slots[1] = {};
    f.t.beginFrame();
    f.t.localInventory(0, &inv, nullptr, &content, vec3(0.0f));
    EXPECT_TRUE(f.t.events().empty());
}

TEST(SoundTracker, IdleCallsAreDeterministicAndNeedAListener) {
    for (net::EntityId id = 1; id < 200; ++id) {
        const f32 d = SoundTracker::idleDelay(id, 0);
        EXPECT_GE(d, SoundTracker::kIdleMinSeconds);
        EXPECT_LE(d, SoundTracker::kIdleMaxSeconds);
        EXPECT_EQ(d, SoundTracker::idleDelay(id, 0));
    }
    EXPECT_NE(SoundTracker::idleDelay(1, 0), SoundTracker::idleDelay(2, 0));

    auto calls = [](vec3 listener) {
        Fake f;
        f.t.localMove(0, listener, vec3(0.0f), true, kDt);
        f.t.observe(update(1, {creature(9, vec3(5.0f, 0.0f, 0.0f), 10, 2), creature(10, vec3(9.0f, 0.0f, 3.0f), 0, 2)}));
        std::vector<f32> at;
        f32 time = 0.0f;
        for (int i = 0; i < 60 * 60; ++i) { // one minute
            f.t.beginFrame();
            f.t.update(kDt);
            time += kDt;
            for (const SoundEvent& e : f.t.events()) {
                EXPECT_EQ(e.kind, SoundKind::CreatureIdle);
                EXPECT_EQ(e.archetype, 2u);
                at.push_back(time);
            }
        }
        return at;
    };
    const std::vector<f32> a = calls(vec3(0.0f));
    EXPECT_GE(a.size(), 3u); // 8..20 s apart: 3..7 calls a minute, only from the living one
    EXPECT_LE(a.size(), 7u);
    EXPECT_NEAR(a.front(), SoundTracker::idleDelay(9, 0), 2.0f * kDt);
    EXPECT_EQ(a, calls(vec3(0.0f)));          // same timers every run
    EXPECT_TRUE(calls(vec3(100.0f, 0.0f, 0.0f)).empty()); // nobody near to hear
}

TEST(SoundTracker, PendingEventsArriveNextFrame) {
    Fake f;
    SoundEvent e;
    e.kind = SoundKind::ItemDrop;
    e.local = 0;
    f.t.raiseLater(e);
    EXPECT_TRUE(f.t.events().empty());
    f.t.beginFrame();
    EXPECT_EQ(f.count(SoundKind::ItemDrop), 1u);
    f.t.beginFrame();
    EXPECT_TRUE(f.t.events().empty());
}

// End to end: a loopback server and the real client, creative (no content).
TEST(ClientSounds, BreakingABlockSoundsAndEarsFollowEachPlayer) {
    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    net::LoopbackNetwork network;
    sim::ServerConfig sc;
    sc.sim.viewRadiusChunks = 2;
    sc.sim.generator.seaLevel = -1; // flat: top block at y = -1
    sc.sim.generator.surfaceAmplitude = 0;
    sc.sim.generator.caveDensity = 0.0f;
    sc.sim.spawnCreatures = false;
    sim::Server server(registry, sc, network.createServer());
    auto window = platform::Window::create({});
    auto renderer = render::Renderer::create(*window);
    JobSystem jobs;
    ClientConfig cc;
    cc.localPlayerNames = {"P1", "P2"};
    Client client({&registry, renderer.get(), &jobs, network.connectClient()}, cc);
    std::vector<platform::InputSnapshot> inputs(2);
    for (auto& in : inputs) {
        in.connected = true;
        in.device = platform::DeviceKind::KeyboardMouse;
    }
    auto frame = [&] {
        server.update(kDt);
        network.advanceTime(kDt);
        client.frame(kDt, inputs, 16.0f / 9.0f);
        for (auto& in : inputs) {
            in.look = vec2(0.0f);
            in.pressed.reset();
        }
    };
    for (int i = 0; i < 60; ++i)
        frame();
    ASSERT_EQ(client.ears().size(), 2u);
    for (const Client::Ear& ear : client.ears()) {
        EXPECT_NEAR(ear.position.y, 1.62f, 0.05f); // eye height over the ground at y = 0
        EXPECT_NEAR(glm::length(ear.forward), 1.0f, 1e-3f);
    }

    inputs[0].look = {0.0f, -1.2f}; // look down at the ground in front
    frame();
    EXPECT_LT(client.ears()[0].forward.y, -0.5f);
    EXPECT_NEAR(client.ears()[1].forward.y, 0.0f, 1e-3f);
    inputs[0].pressed.set(static_cast<usize>(platform::Action::Break));
    inputs[0].down.set(static_cast<usize>(platform::Action::Break));
    frame();
    inputs[0].down.reset();
    const auto events = client.soundEvents();
    const auto it = std::find_if(events.begin(), events.end(),
                                 [](const SoundEvent& e) { return e.kind == SoundKind::BlockBreak; });
    ASSERT_NE(it, events.end());
    EXPECT_EQ(it->local, 0u);
    EXPECT_NE(it->block, world::kAir);
    EXPECT_NEAR(it->position.y, -0.5f, 1e-4f);
    frame();
    for (const SoundEvent& e : client.soundEvents())
        EXPECT_NE(e.kind, SoundKind::BlockBreak); // once
}
