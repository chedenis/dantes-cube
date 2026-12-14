// Day and night: the day-cycle maths, the sim's clock (ticks, setTimeOfDay,
// save/load), the day clock on the wire and in ClientWorld, the surface sky
// at night, and night monsters (spawn only in the dark at night, torches keep
// them away, shades burn at dawn, bramble hounds fade).
#include <gtest/gtest.h>

#include <filesystem>
#include <vector>

#include "atmosphere.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/creatures/system.hpp"
#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/day_cycle.hpp"
#include "dc/world/region.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

using namespace dc;
using namespace dc::creatures;

// ---- Day-cycle maths -----------------------------------------------------------

TEST(DayCycle, DaylightFollowsTheSun) {
    EXPECT_FLOAT_EQ(world::daylightAt(world::kNoon), 1.0f);
    EXPECT_FLOAT_EQ(world::daylightAt(world::kMidnight), 0.0f);
    EXPECT_NEAR(world::daylightAt(world::kSunrise), 0.5f, 1e-4f);
    EXPECT_NEAR(world::daylightAt(world::kSunset), 0.5f, 1e-4f);
    EXPECT_FLOAT_EQ(world::daylightAt(world::kSunrise + world::kTwilight), 1.0f);
    EXPECT_FLOAT_EQ(world::daylightAt(world::kSunset + world::kTwilight), 0.0f);
    // Continuous and monotonic through dusk.
    f32 prev = 1.0f;
    for (f32 t = 0.4f; t < 0.6f; t += 0.001f) {
        const f32 d = world::daylightAt(t);
        EXPECT_LE(d, prev + 1e-6f) << t;
        prev = d;
    }
    // Wraps.
    EXPECT_FLOAT_EQ(world::daylightAt(1.25f), 1.0f);
    EXPECT_FLOAT_EQ(world::daylightAt(-0.25f), 0.0f);
    EXPECT_FLOAT_EQ(world::wrapTimeOfDay(2.5f), 0.5f);
}

TEST(DayCycle, SkyLightClockAndSun) {
    EXPECT_EQ(world::effectiveSkyLight(15, 1.0f), 15u);
    EXPECT_EQ(world::effectiveSkyLight(15, 0.0f), world::kNightSkyLight);
    EXPECT_EQ(world::effectiveSkyLight(2, 0.0f), 2u);
    EXPECT_EQ(world::effectiveSkyLight(12, 1.0f), 12u);

    EXPECT_FLOAT_EQ(world::clockHours(world::kSunrise), 6.0f);
    EXPECT_FLOAT_EQ(world::clockHours(world::kNoon), 12.0f);
    EXPECT_FLOAT_EQ(world::clockHours(world::kMidnight), 0.0f);

    EXPECT_GT(world::sunDirectionAt(world::kNoon).y, 0.9f);
    EXPECT_LT(world::sunDirectionAt(world::kMidnight).y, -0.9f);
    EXPECT_GT(world::sunDirectionAt(0.1f).x, 0.0f); // rises in +X
    EXPECT_NEAR(glm::length(world::sunDirectionAt(0.3f)), 1.0f, 1e-5f);

    EXPECT_FLOAT_EQ(world::timeOfDayAt(150, 600), 0.25f);
    EXPECT_FLOAT_EQ(world::timeOfDayAt(750, 600), 0.25f);
    EXPECT_FLOAT_EQ(world::timeOfDayAt(123, 0), world::kNoon);
}

// ---- Sim clock -----------------------------------------------------------------

namespace {
sim::SimConfig quietConfig() {
    sim::SimConfig c;
    c.viewRadiusChunks = 1;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    return c;
}
} // namespace

TEST(DayNightSim, ClockTicksAndSkipsForward) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c = quietConfig();
    c.dayLengthSeconds = 20.0f; // 600 ticks
    c.startTimeOfDay = world::kNoon;
    sim::Sim s(r, c);
    EXPECT_EQ(s.dayLengthTicks(), 600u);
    EXPECT_EQ(s.dayClock(), 150u);
    EXPECT_FLOAT_EQ(s.daylight(), 1.0f);
    for (int i = 0; i < 30; ++i)
        s.tick({});
    EXPECT_EQ(s.dayClock(), 180u);
    EXPECT_EQ(s.dayNumber(), 0u);

    s.setTimeOfDay(world::kMidnight);
    EXPECT_NEAR(s.timeOfDay(), world::kMidnight, 1e-3f);
    EXPECT_FLOAT_EQ(s.daylight(), 0.0f);
    EXPECT_EQ(s.dayNumber(), 0u);
    // Going "back" to morning means the next morning: the day count moves on.
    s.setTimeOfDay(0.02f);
    EXPECT_EQ(s.dayNumber(), 1u);
    EXPECT_NEAR(s.timeOfDay(), 0.02f, 1e-3f);
    const u32 before = s.dayClock();
    s.setTimeOfDay(s.timeOfDay()); // same time: no change
    EXPECT_EQ(s.dayClock(), before);
}

TEST(DayNightSim, NoCycleIsAlwaysDay) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c = quietConfig();
    c.dayLengthSeconds = 0.0f;
    sim::Sim s(r, c);
    s.tick({});
    s.setTimeOfDay(world::kMidnight);
    EXPECT_EQ(s.dayLengthTicks(), 0u);
    EXPECT_EQ(s.dayClock(), 0u);
    EXPECT_FLOAT_EQ(s.daylight(), 1.0f);
}

TEST(DayNightSim, ClockIsSavedWithTheWorld) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_day_night_save";
    std::filesystem::remove_all(dir);
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c = quietConfig();
    c.saveDir = dir;
    c.dayLengthSeconds = 20.0f;
    u32 saved = 0;
    {
        sim::Sim s(r, c);
        s.setTimeOfDay(world::kSunset);
        s.setTimeOfDay(world::kSunrise); // next day
        for (int i = 0; i < 7; ++i)
            s.tick({});
        saved = s.dayClock();
        ASSERT_TRUE(s.save());
    }
    {
        c.startTimeOfDay = world::kMidnight; // only for new worlds
        sim::Sim s(r, c);
        EXPECT_EQ(s.dayClock(), saved);
        EXPECT_EQ(s.dayNumber(), 1u);
    }
    std::filesystem::remove_all(dir);
}

TEST(DayNightSim, OldMetaWithoutClockLoadsAtSunrise) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_day_night_old_meta";
    std::filesystem::remove_all(dir);
    {
        auto store = world::RegionStore::open(dir);
        ASSERT_TRUE(store);
        world::WorldMeta m;
        m.seed = 99;
        m.gameTick = 1234;
        ASSERT_TRUE(store->saveMeta(m)); // dayClock 0, as older saves wrote it
        const auto back = store->loadMeta();
        ASSERT_TRUE(back);
        EXPECT_EQ(back->dayClock, 0u);
        EXPECT_EQ(back->gameTick, 1234u);
    }
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c = quietConfig();
    c.saveDir = dir;
    sim::Sim s(r, c);
    EXPECT_EQ(s.dayClock(), 0u);
    EXPECT_NEAR(s.daylight(), 0.5f, 1e-3f);
    std::filesystem::remove_all(dir);
}

// ---- Wire and client ---------------------------------------------------------

TEST(DayNightNet, UpdateCarriesTheClock) {
    net::ServerUpdate u;
    u.tick = 9;
    u.dayClock = 123456;
    u.dayLength = 36000;
    const auto back = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(back);
    const auto& d = std::get<net::ServerUpdate>(*back);
    EXPECT_EQ(d.dayClock, 123456u);
    EXPECT_EQ(d.dayLength, 36000u);

    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    net::ClientWorld cw(r);
    cw.apply(d);
    EXPECT_EQ(cw.dayClock(), 123456u);
    EXPECT_EQ(cw.dayLength(), 36000u);
    net::ServerUpdate stale;
    stale.tick = 3;
    stale.dayClock = 5;
    stale.dayLength = 36000;
    cw.apply(stale); // late unreliable packet: ignored
    EXPECT_EQ(cw.dayClock(), 123456u);
}

// ---- Sky ---------------------------------------------------------------------

TEST(DayNightSky, NightDarkensTheSurfaceOnly) {
    using namespace dc::render;
    const auto bands = defaultDepthBands();
    const Atmosphere surface = sampleAtmosphere(bands, 64.0f);
    const Atmosphere unchanged = applyTimeOfDay(surface, 64.0f, -1.0f);
    EXPECT_EQ(unchanged.daylight, surface.daylight);
    EXPECT_EQ(unchanged.skyZenith, surface.skyZenith);

    const Atmosphere noon = applyTimeOfDay(surface, 64.0f, world::kNoon);
    EXPECT_NEAR(noon.daylight, surface.daylight, 1e-5f);
    EXPECT_NEAR(luminance(noon.skyZenith), luminance(surface.skyZenith), 1e-4f);

    const Atmosphere night = applyTimeOfDay(surface, 64.0f, world::kMidnight);
    EXPECT_LT(night.daylight, surface.daylight * 0.3f);
    EXPECT_GT(night.daylight, 0.1f); // moonlit, still readable
    EXPECT_LT(luminance(night.skyZenith), luminance(surface.skyZenith) * 0.2f);
    EXPECT_GT(night.skyZenith.b, night.skyZenith.r); // storybook navy

    const Atmosphere dusk = applyTimeOfDay(surface, 64.0f, world::kSunset);
    EXPECT_GT(dusk.skyHorizon.r, surface.skyHorizon.r); // warm glow on the horizon

    // Deep underground, day and night look the same.
    const Atmosphere stone = sampleAtmosphere(bands, -160.0f);
    const Atmosphere stoneNight = applyTimeOfDay(stone, -160.0f, world::kMidnight);
    EXPECT_EQ(stoneNight.daylight, stone.daylight);
    EXPECT_EQ(stoneNight.skyZenith, stone.skyZenith);

    EXPECT_GT(sunDirectionFor(world::kNoon).y, 0.9f);
    EXPECT_EQ(sunDirectionFor(-1.0f), sunDirection());
}

// ---- Night monsters ------------------------------------------------------------

namespace {
constexpr f32 kDt = 1.0f / 30.0f;

// Flat grass at y = -1 (feet at y = 0), with a torch-like block registered.
struct NightWorld {
    world::BlockRegistry reg;
    world::CoreBlocks core = world::registerCoreBlocks(reg);
    world::BlockId lamp = [this] {
        world::BlockDesc d = world::BlockDesc::uniform("lamp", "lamp");
        d.solid = true;
        d.opaque = true;
        d.lightEmission = 14;
        return reg.add(d);
    }();
    world::World world{reg};
    worldgen::Generator gen{reg, worldgen::Seed{7}, {}};
    NightWorld() {
        for (i32 cz = -3; cz < 3; ++cz)
            for (i32 cx = -3; cx < 3; ++cx) {
                world::ChunkData ground(core.dirt);
                for (i32 z = 0; z < 32; ++z)
                    for (i32 x = 0; x < 32; ++x)
                        ground.set(ivec3(x, 31, z), core.grass);
                world.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
                world.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
                world.insertChunk(world::ChunkCoord(cx, 1, cz), world::ChunkData(world::kAir));
            }
        std::vector<world::ChunkCoord> dirty;
        world.drainDirty(dirty);
    }
};

struct NightHarness {
    NightWorld nw;
    f32 daylight = 1.0f;
    net::EntityId nextId = 1000;
    std::unique_ptr<CreatureSystem> sys;
    net::Tick tick = 0;
    explicit NightHarness(bool monsters) {
        CreatureConfig cfg;
        cfg.capPerPlayer.fill(0);
        if (monsters)
            cfg.capPerPlayer[static_cast<usize>(SpawnCategory::Monster)] = 8;
        cfg.spawnAttemptsPerTick = 8;
        CreatureEnv env;
        env.world = &nw.world;
        env.generator = &nw.gen;
        env.allocateId = [this] { return nextId++; };
        env.damagePlayer = [](net::PlayerId, u16, DamageCause) {};
        env.seed = 5;
        env.daylight = [this] { return daylight; };
        sys = std::make_unique<CreatureSystem>(std::move(env), cfg);
    }
    void run(u32 ticks, std::span<const Observer> players) {
        for (u32 i = 0; i < ticks; ++i)
            sys->tick(++tick, kDt, players);
    }
    u32 monsters() const {
        std::vector<net::EntityState> all;
        sys->appendStates(all);
        u32 n = 0;
        for (const net::EntityState& e : all)
            n += e.kind == net::EntityKind::Monster;
        return n;
    }
};

const Observer kPlayer{1, 1, vec3(0.5f, 0.0f, 0.5f)};
} // namespace

TEST(NightMonsters, RosterRules) {
    const Catalog& c = defaultCatalog();
    for (const char* name : {"shade", "bramble_hound"}) {
        const ArchetypeDesc& a = c.get(*c.find(name));
        EXPECT_EQ(a.kind, net::EntityKind::Monster) << name;
        EXPECT_EQ(a.temperament, Temperament::Hostile) << name;
        ASSERT_FALSE(a.spawns.empty());
        EXPECT_TRUE(a.spawns[0].nightOnly) << name;
        EXPECT_LE(a.spawns[0].maxLight, 7) << name;
    }
    EXPECT_EQ(c.get(*c.find("shade")).daylight, DaylightReaction::Burn);
    EXPECT_EQ(c.get(*c.find("bramble_hound")).daylight, DaylightReaction::Fade);
    // Cave monsters keep away from torches too.
    EXPECT_LE(c.get(*c.find("gloomling")).spawns[0].maxLight, 7);
}

TEST(NightMonsters, SpawnAtNightNotByDay) {
    NightHarness day(true);
    day.daylight = 1.0f;
    day.run(600, std::span(&kPlayer, 1));
    EXPECT_EQ(day.monsters(), 0u);

    NightHarness night(true);
    night.daylight = 0.0f;
    night.run(600, std::span(&kPlayer, 1));
    EXPECT_GT(night.monsters(), 0u);
    std::vector<net::EntityState> all;
    night.sys->appendStates(all);
    const Catalog& c = defaultCatalog();
    for (const net::EntityState& e : all) {
        const std::string& n = c.get(e.archetype).name;
        EXPECT_TRUE(n == "shade" || n == "bramble_hound") << n;
    }
}

TEST(NightMonsters, TorchesKeepThemAway) {
    NightHarness h(true);
    h.daylight = 0.0f;
    // A lamp in the ground every 4 blocks: every spot on the grass is within
    // 2 + 2 + 1 = 5 (Manhattan) of one, so its light is at least 9 > 7.
    for (i32 z = -96; z <= 96; z += 4)
        for (i32 x = -96; x <= 96; x += 4)
            h.nw.world.setBlock(ivec3(x, -1, z), h.nw.lamp);
    h.run(600, std::span(&kPlayer, 1));
    EXPECT_EQ(h.monsters(), 0u);
}

TEST(NightMonsters, ShadesBurnInSunlightButNotInShade) {
    NightHarness h(false);
    h.daylight = 1.0f;
    const ArchetypeId shade = *h.sys->catalog().find("shade");
    const net::EntityId open = h.sys->spawn(shade, vec3(30.5f, 0.0f, 0.5f));
    // A sealed stone hut for the second one (shade blocks the sun).
    const ivec3 hut(-30, 0, 0);
    for (i32 y = 0; y <= 3; ++y)
        for (i32 z = -2; z <= 2; ++z)
            for (i32 x = -2; x <= 2; ++x)
                if (y == 3 || std::abs(x) == 2 || std::abs(z) == 2)
                    h.nw.world.setBlock(hut + ivec3(x, y, z), h.nw.core.stone);
    const net::EntityId sheltered = h.sys->spawn(shade, vec3(hut) + vec3(0.5f, 0.0f, 0.5f));
    const Observer far{1, 1, vec3(0.5f, 0.0f, 60.5f)}; // keeps them active, out of their sense radius
    h.run(30 * 30, std::span(&far, 1));
    EXPECT_FALSE(h.sys->info(open).has_value()); // 20 health at 1 per second
    ASSERT_TRUE(h.sys->info(sheltered).has_value());
    EXPECT_EQ(h.sys->info(sheltered)->state.health, h.sys->info(sheltered)->state.maxHealth);

    // At night nobody burns.
    NightHarness n(false);
    n.daylight = 0.0f;
    const net::EntityId nightShade = n.sys->spawn(shade, vec3(30.5f, 0.0f, 0.5f));
    n.run(30 * 30, std::span(&far, 1));
    ASSERT_TRUE(n.sys->info(nightShade).has_value());
    EXPECT_EQ(n.sys->info(nightShade)->state.health, n.sys->info(nightShade)->state.maxHealth);
}

TEST(NightMonsters, HoundsFadeAtDawnAwayFromPlayers) {
    NightHarness h(false);
    h.daylight = 0.0f;
    const ArchetypeId hound = *h.sys->catalog().find("bramble_hound");
    const Observer player{1, 1, vec3(0.5f, 0.0f, 0.5f)};
    const net::EntityId farHound = h.sys->spawn(hound, vec3(60.5f, 0.0f, 0.5f));
    h.run(30 * 10, std::span(&player, 1));
    EXPECT_TRUE(h.sys->info(farHound).has_value()); // night: stays
    h.daylight = 1.0f;
    h.run(30 * 120, std::span(&player, 1));
    EXPECT_FALSE(h.sys->info(farHound).has_value());
}

TEST(DayNightSim, GameRuleStopsTheClockAndTimeCommandSetsIt) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    sim::SimConfig c = quietConfig();
    c.dayLengthSeconds = 20.0f;
    c.startTimeOfDay = world::kNoon;
    c.rules.doDaylightCycle = false;
    sim::Sim s(r, c);
    const u32 before = s.dayClock();
    for (int i = 0; i < 10; ++i)
        s.tick({});
    EXPECT_EQ(s.dayClock(), before);

    const sim::CommandHandler* time = s.commands().handler("time");
    ASSERT_NE(time, nullptr);
    ASSERT_NE(s.commands().find("time"), nullptr);
    EXPECT_TRUE(s.commands().find("time")->cheat);
    auto run = [&](std::vector<std::string_view> args) {
        sim::CommandContext ctx{s, net::kInvalidPlayer, "time", args, "", {}, {}};
        (*time)(ctx);
        return ctx;
    };
    EXPECT_TRUE(run({"set", "midnight"}).errors.empty());
    EXPECT_NEAR(s.timeOfDay(), world::kMidnight, 1e-3f);
    EXPECT_TRUE(run({"set", "day"}).errors.empty());
    EXPECT_GT(s.daylight(), 0.9f);
    EXPECT_EQ(s.dayNumber(), 1u);
    EXPECT_TRUE(run({"add", "150"}).errors.empty());
    EXPECT_NEAR(s.timeOfDay(), 0.05f + 0.25f, 2e-3f);
    const sim::CommandContext q = run({"query"});
    ASSERT_EQ(q.replies.size(), 1u);
    EXPECT_NE(q.replies[0].find("Day 2"), std::string::npos);
    EXPECT_FALSE(run({"set", "teatime"}).errors.empty());
}
