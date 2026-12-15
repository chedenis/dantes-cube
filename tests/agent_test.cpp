// Agent play (game/agent): command parsing, route planning over hand-built
// terrain (holes, puddles, deep water, walls), the agent driving a player in
// a real Sim, the text/JSON reports, and the HUD font layout.

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "agent.hpp"
#include "blocks.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/coords.hpp"
#include "hud_text.hpp"
#include "nav.hpp"
#include "report.hpp"
#include "sim_driver.hpp"

using namespace dc;

namespace {

struct Terrain {
    world::BlockRegistry registry;
    world::BlockId stone = 0, water = 0, bedrock = 0;
    std::unique_ptr<world::World> world;

    Terrain() {
        game::registerGameBlocks(registry);
        stone = *registry.find("stone");
        water = *registry.find("water");
        world = std::make_unique<world::World>(registry);
        // 2x2x2 chunks around the origin, stone up to y = -1, air above.
        for (i32 cx = -1; cx <= 0; ++cx)
            for (i32 cy = -1; cy <= 0; ++cy)
                for (i32 cz = -1; cz <= 0; ++cz)
                    world->insertChunk(world::ChunkCoord(cx, cy, cz),
                                       cy < 0 ? world::ChunkData(stone) : world::ChunkData());
    }
    void set(ivec3 v, world::BlockId b) { world->setBlock(v, b); }
    void fill(ivec3 lo, ivec3 hi, world::BlockId b) {
        for (i32 y = lo.y; y <= hi.y; ++y)
            for (i32 z = lo.z; z <= hi.z; ++z)
                for (i32 x = lo.x; x <= hi.x; ++x)
                    set({x, y, z}, b);
    }
    agent::TerrainView view() const { return {*world, registry}; }
};

bool usesMove(const agent::NavResult& r, agent::MoveKind k) {
    return std::any_of(r.steps.begin(), r.steps.end(), [&](const agent::NavStep& s) { return s.kind == k; });
}

} // namespace

// ---- commands ----------------------------------------------------------------

TEST(AgentCommands, ParsesEveryVerb) {
    std::string err;
    auto c = agent::parseCommand("goto 12 64 -3", err);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->kind, agent::CommandKind::Goto);
    EXPECT_EQ(c->cell, ivec3(12, 64, -3));
    EXPECT_EQ(c->relative, ivec3(0));

    c = agent::parseCommand("  goto ~5 ~ ~-2   # relative", err);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->cell, ivec3(5, 0, -2));
    EXPECT_EQ(c->relative, ivec3(1));

    c = agent::parseCommand("near 1,2,3 5", err);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->kind, agent::CommandKind::Near);
    EXPECT_FLOAT_EQ(c->value, 5.0f);

    c = agent::parseCommand("look 90 -20", err);
    ASSERT_TRUE(c);
    EXPECT_FLOAT_EQ(c->value, 90.0f);
    EXPECT_FLOAT_EQ(c->value2, -20.0f);

    EXPECT_EQ(agent::parseCommand("dig off", err)->kind, agent::CommandKind::SetDig);
    EXPECT_EQ(agent::parseCommand("dig 1 2 3", err)->kind, agent::CommandKind::Dig);
    EXPECT_EQ(agent::parseCommand("digdown 3", err)->kind, agent::CommandKind::DigDown);
    EXPECT_EQ(agent::parseCommand("say hello there", err)->text, "hello there");

    EXPECT_FALSE(agent::parseCommand("# just a comment", err));
    EXPECT_TRUE(err.empty());
    EXPECT_FALSE(agent::parseCommand("goto 1 2", err));
    EXPECT_FALSE(err.empty());
    EXPECT_FALSE(agent::parseCommand("fly 1 2 3", err));
    EXPECT_NE(err.find("unknown"), std::string::npos);
}

TEST(AgentCommands, BadScriptLinesBecomeErrorEvents) {
    world::BlockRegistry registry;
    agent::Agent a(registry);
    EXPECT_FALSE(a.enqueueScript("wait 1\nteleport 1 2 3\n"));
    const auto events = a.takeEvents();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].kind, "error");
    EXPECT_NE(events[0].text.find("line 2"), std::string::npos);
    EXPECT_FALSE(a.idle()); // "wait 1" is still queued
}

TEST(AgentCommands, CompassFollowsTheYawConvention) {
    EXPECT_EQ(agent::compass(0.0f), "N"); // -Z
    EXPECT_EQ(agent::compass(-1.5707964f), "E"); // +X
    EXPECT_EQ(agent::compass(3.1415927f), "S");
    EXPECT_EQ(agent::compass(1.5707964f), "W");
    EXPECT_NEAR(agent::headingDegrees(-0.7853982f), 45.0f, 1e-3f);
    EXPECT_NEAR(agent::yawToward(1.0f, 0.0f), -1.5707964f, 1e-5f); // facing +X
}

// ---- navigation --------------------------------------------------------------

TEST(AgentNav, WalksAcrossFlatGround) {
    Terrain t;
    agent::Navigator nav;
    const auto r = nav.find(t.view(), {0, 0, 0}, {10, 0, -6}, {});
    ASSERT_TRUE(r.complete);
    EXPECT_EQ(r.steps.back().cell, ivec3(10, 0, -6));
    EXPECT_LE(r.steps.size(), 11u); // diagonals
    EXPECT_FALSE(usesMove(r, agent::MoveKind::Dig));
}

TEST(AgentNav, ClimbsOneBlockStepsButNotTwo) {
    Terrain t;
    t.fill({3, 0, -3}, {3, 0, 3}, t.stone);  // a 1-high wall: jump over it
    agent::NavOptions opt;
    opt.allowDig = false;
    opt.allowPillar = false;
    agent::Navigator nav;
    auto r = nav.find(t.view(), {0, 0, 0}, {6, 0, 0}, opt);
    ASSERT_TRUE(r.complete);
    EXPECT_TRUE(usesMove(r, agent::MoveKind::Jump));

    t.fill({3, 1, -20}, {3, 1, 20}, t.stone); // now 2 high and long: no way round within range
    opt.maxRange = 12;
    r = nav.find(t.view(), {0, 0, 0}, {6, 0, 0}, opt);
    EXPECT_FALSE(r.complete);
    opt.allowDig = true; // digging through works
    r = nav.find(t.view(), {0, 0, 0}, {6, 0, 0}, opt);
    ASSERT_TRUE(r.complete);
    EXPECT_TRUE(usesMove(r, agent::MoveKind::Dig));
}

TEST(AgentNav, GetsOutOfAHoleByPillarOrDigging) {
    Terrain t;
    t.fill({0, -3, 0}, {0, -1, 0}, world::kAir); // a 3-deep shaft; feet at y = -3
    agent::Navigator nav;
    agent::NavOptions none;
    none.allowDig = false;
    none.allowPillar = false;
    EXPECT_FALSE(nav.find(t.view(), {0, -3, 0}, {4, 0, 0}, none).complete);

    agent::NavOptions pillar = none;
    pillar.allowPillar = true;
    const auto p = nav.find(t.view(), {0, -3, 0}, {4, 0, 0}, pillar);
    ASSERT_TRUE(p.complete);
    EXPECT_TRUE(usesMove(p, agent::MoveKind::Pillar));

    agent::NavOptions dig = none;
    dig.allowDig = true;
    const auto d = nav.find(t.view(), {0, -3, 0}, {4, 0, 0}, dig);
    ASSERT_TRUE(d.complete);
    EXPECT_TRUE(usesMove(d, agent::MoveKind::Dig));
}

TEST(AgentNav, FloatsOnlyOnWaterDeepEnoughToSwim) {
    Terrain t;
    // A one-deep puddle at x = 2 and a three-deep pool at x = -4.
    t.set({2, -1, 0}, t.water);
    t.fill({-4, -3, 0}, {-4, -1, 0}, t.water);
    const agent::TerrainView v = t.view();
    EXPECT_TRUE(v.standable({2, -1, 0}));  // wading on the puddle's floor
    EXPECT_FALSE(v.standable({2, 0, 0}));  // not floating on top of it
    EXPECT_TRUE(v.standable({-4, 0, 0}));  // floating at the pool's surface
    EXPECT_TRUE(v.standable({-4, -3, 0})); // and at its bottom
}

TEST(AgentNav, NeverPlansThroughLava) {
    Terrain t;
    const world::BlockId lava = *t.registry.find("lava");
    t.fill({2, -1, -10}, {2, -1, 10}, world::kAir);
    t.fill({2, -2, -10}, {2, -2, 10}, lava); // a lava trench: walls of air over lava
    agent::NavOptions opt;
    opt.maxRange = 14;
    agent::Navigator nav;
    const auto r = nav.find(t.view(), {0, 0, 0}, {4, 0, 0}, opt);
    for (const agent::NavStep& s : r.steps) {
        EXPECT_NE(t.view().at(s.cell), agent::Terrain::Lava);
        for (u8 i = 0; i < s.digCount; ++i)
            EXPECT_TRUE(t.view().diggable(s.digs[i]));
    }
}

// ---- the agent driving a sim player --------------------------------------------

namespace {

struct FlatSim {
    world::BlockRegistry registry;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId player = 0;

    FlatSim() {
        game::registerGameBlocks(registry);
        sim::SimConfig sc;
        sc.viewRadiusChunks = 2;
        sc.generator.seaLevel = -1; // flat, cave-free: top block at y = -1, spawn at y = 0
        sc.generator.surfaceAmplitude = 0;
        sc.generator.caveDensity = 0.0f;
        sc.generator.lakeDensity = 0.0f;
        sc.generator.lavaPoolDensity = 0.0f;
        sc.spawnCreatures = false;
        sim = std::make_unique<sim::Sim>(registry, sc);
        player = sim->addPlayer("Agent");
        for (int i = 0; i < 60; ++i)
            sim->tick({});
    }
    world::BlockId cobble() const { return *registry.find("cobblestone"); }
};

} // namespace

TEST(AgentPlay, WalksToAGoal) {
    FlatSim f;
    agent::Agent a(f.registry);
    agent::SimDriver d(*f.sim, f.player, a, f.cobble());
    a.enqueueScript("goto ~8 ~ ~-5");
    ASSERT_TRUE(d.runUntilIdle(20.0f));
    EXPECT_EQ(a.stats().commandsDone, 1u);
    EXPECT_EQ(a.stats().commandsFailed, 0u);
    const vec3 feet = f.sim->player(f.player)->move.position;
    EXPECT_NEAR(feet.x, 8.5f, 0.5f);
    EXPECT_NEAR(feet.z, -4.5f, 0.5f);
}

TEST(AgentPlay, DigsIntoAHoleAndClimbsOut) {
    for (const bool pillar : {true, false}) {
        FlatSim f;
        agent::Agent a(f.registry);
        agent::SimDriver d(*f.sim, f.player, a, f.cobble());
        a.enqueueScript(pillar ? "digdown 3" : "pillar off\ndigdown 3");
        ASSERT_TRUE(d.runUntilIdle(20.0f));
        EXPECT_NEAR(f.sim->player(f.player)->move.position.y, -3.0f, 0.05f) << (pillar ? "pillar" : "dig");
        a.enqueueScript("goto 5 0 0");
        ASSERT_TRUE(d.runUntilIdle(40.0f));
        EXPECT_EQ(a.stats().commandsFailed, 0u) << (pillar ? "pillar" : "dig");
        const vec3 feet = f.sim->player(f.player)->move.position;
        EXPECT_NEAR(feet.y, 0.0f, 0.05f);
        EXPECT_NEAR(feet.x, 5.5f, 0.5f);
    }
}

TEST(AgentPlay, BreaksAndPlacesAtTargets) {
    FlatSim f;
    agent::Agent a(f.registry);
    agent::SimDriver d(*f.sim, f.player, a, f.cobble());
    a.enqueueScript("dig 6 -1 2\nplace 3 0 -3");
    ASSERT_TRUE(d.runUntilIdle(30.0f));
    EXPECT_EQ(a.stats().commandsFailed, 0u);
    EXPECT_EQ(f.sim->world().getBlock({6, -1, 2}), world::kAir);
    EXPECT_EQ(f.sim->world().getBlock({3, 0, -3}), f.cobble());
}

TEST(AgentPlay, GivesUpWithAReasonWhenNothingCanWork) {
    FlatSim f;
    agent::AgentConfig cfg;
    cfg.commandTimeout = 5.0f;
    agent::Agent a(f.registry, cfg);
    agent::SimDriver d(*f.sim, f.player, a, f.cobble());
    a.enqueueScript("goto 0 0 900"); // far outside the loaded world
    ASSERT_TRUE(d.runUntilIdle(30.0f));
    EXPECT_EQ(a.stats().commandsFailed, 1u);
    bool reported = false;
    for (const agent::AgentEvent& e : a.takeEvents())
        if (e.kind == "failed")
            reported = e.text.find("at ") != std::string::npos; // says where
    EXPECT_TRUE(reported);
}

// ---- reports ------------------------------------------------------------------

TEST(AgentReport, HudShowsCoordinatesFacingAndGround) {
    FlatSim f;
    const agent::Observation obs = agent::observe(*f.sim, *f.sim->player(f.player), -1.5707964f);
    const std::string hud = agent::hudText(obs, &f.sim->world(), f.registry, nullptr);
    EXPECT_NE(hud.find("X 0.5"), std::string::npos) << hud;
    EXPECT_NE(hud.find("block 0 0 0"), std::string::npos) << hud;
    EXPECT_NE(hud.find("chunk 0 0 0"), std::string::npos) << hud;
    EXPECT_NE(hud.find("Facing E 90"), std::string::npos) << hud;
    EXPECT_NE(hud.find("Standing on grass"), std::string::npos) << hud;
    // Without a world (remote server) only position and facing.
    EXPECT_EQ(agent::hudText(obs, nullptr, f.registry, nullptr).find("Standing"), std::string::npos);
}

// Playtest: at a block's edge, with the feet cell over air but the player's
// box still resting on the block beside it, the HUD said "Standing on air".
TEST(AgentReport, HudGroundAtABlockEdge) {
    Terrain t;
    t.set({1, -1, 0}, world::kAir); // a hole east of the block at (0, -1, 0)
    agent::Observation obs;
    obs.feet = vec3(1.15f, 0.0f, 0.5f); // feet cell (1, 0, 0), box from x 0.85: 0.15 m still on (0, -1, 0)
    obs.onGround = true;
    const std::string hud = agent::hudText(obs, t.world.get(), t.registry, nullptr);
    EXPECT_NE(hud.find("Standing on stone"), std::string::npos) << hud;
    obs.feet = vec3(1.5f, 5.0f, 0.5f); // in the air over the hole: really nothing below
    t.set({1, 4, 0}, world::kAir);
    EXPECT_NE(agent::hudText(obs, t.world.get(), t.registry, nullptr).find("Standing on air"), std::string::npos);
}

TEST(AgentReport, MapAndJson) {
    FlatSim f;
    const agent::Observation obs = agent::observe(*f.sim, *f.sim->player(f.player), 0.0f);
    const std::string map = agent::asciiMap(f.sim->world(), f.registry, obs.feet, 3);
    // Header, 7 rows of 7 and a legend; the player in the middle of flat ground.
    EXPECT_NE(map.find("...@..."), std::string::npos) << map;
    const std::string json = agent::stateJson(obs, f.sim->world(), f.registry, nullptr, 1.5, 45);
    EXPECT_EQ(json.front(), '{');
    EXPECT_EQ(json.back(), '}');
    EXPECT_NE(json.find("\"facing\":\"N\""), std::string::npos) << json;
    EXPECT_NE(json.find("\"under\":\"grass\""), std::string::npos) << json;
    EXPECT_EQ(agent::jsonString("a\"b\\c\n"), "\"a\\\"b\\\\c\\n\"");
}

// ---- HUD font -----------------------------------------------------------------

TEST(HudText, LaysOutGlyphsWithAShadow) {
    // 'I': a full 7-pixel bar with serifs, i.e. 5 vertical runs.
    u32 lines = 0, shadow = 0;
    f32 maxX = 0.0f, maxY = 0.0f;
    render::layoutHudText("I", 1, vec2(0.0f), [&](vec2 a, vec2 b, u32 rgba) {
        ++lines;
        shadow += rgba == 0xFF101010u ? 1u : 0u;
        maxX = std::max(maxX, a.x);
        maxY = std::max(maxY, b.y);
        EXPECT_EQ(a.x, b.x); // vertical runs
    });
    EXPECT_EQ(lines, 10u); // 5 runs, shadow + text
    EXPECT_EQ(shadow, 5u);
    EXPECT_FLOAT_EQ(maxY, 8.0f); // shadow is one pixel lower than the 7-pixel glyph
    // Scale 2 doubles every run into two lines; a new line moves down 10 font pixels.
    u32 scaled = 0;
    f32 lowest = 0.0f;
    render::layoutHudText("I\nI", 2, vec2(0.0f), [&](vec2, vec2 b, u32) {
        ++scaled;
        lowest = std::max(lowest, b.y);
    });
    EXPECT_EQ(scaled, 40u);
    EXPECT_FLOAT_EQ(lowest, 2.0f * (10.0f + 7.0f) + 2.0f);
    EXPECT_EQ(render::hudGlyph('\x01'), render::hudGlyph('?'));
    EXPECT_EQ(render::hudScale(450), 1u);
    EXPECT_EQ(render::hudScale(900), 2u);
    EXPECT_EQ(render::hudScale(1440), 3u);
}
