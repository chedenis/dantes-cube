// The bottom of hell (workstream M, Phase 4): abyss stone under the ninth
// circle, hell fortresses, the Hollow King's lair (game::HellPass) and the
// boss fight the sim runs there (dc/sim/boss.hpp).
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <tuple>

#include <glm/glm.hpp>

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/sim/sim.hpp"
#include "hell.hpp"
#include "item_content.hpp"

// Private sim helpers (white box).
#include "boss_sim.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

constexpr worldgen::Seed kSeed{0xC0FFEEull};

struct Worldgen {
    Game game;
    std::shared_ptr<game::HellPass> hell = std::make_shared<game::HellPass>(game.r);
    worldgen::Generator g{game.r, kSeed};
    Worldgen() { g.addFeaturePass(hell); }
    world::BlockId at(ivec3 v) const {
        const world::ChunkCoord c = world::chunkOf(v);
        return g.generate(c).get(v - c.origin());
    }
};

bool contains(const std::vector<world::BlockId>& list, world::BlockId b) {
    return std::find(list.begin(), list.end(), b) != list.end();
}

} // namespace

// ---- blocks and content --------------------------------------------------------

TEST(HellBlocks, AbyssIsUnbreakableAndBricksAreObtainable) {
    Game g;
    ASSERT_NE(g.b.hell.abyssStone, world::kInvalidBlock);
    EXPECT_LT(g.r.info(g.b.hell.abyssStone).hardness, 0.0f);
    EXPECT_TRUE(contains(g.content->unobtainable, g.b.hell.abyssStone));
    EXPECT_TRUE(contains(g.content->unobtainable, g.b.hell.spawnerCinderKnight));
    EXPECT_FALSE(contains(g.content->unobtainable, g.b.hell.hellBrick));
    EXPECT_GT(g.r.info(g.b.hell.hellLantern).lightEmission, 10);
    // Hell bricks come from the furnace too, not only from fortress walls.
    bool smelted = false;
    for (const items::Recipe& rc : g.content->recipes.all())
        smelted |= rc.output.item == g.item("hell_brick") && rc.smelting;
    EXPECT_TRUE(smelted);
}

TEST(HellContent, LootTablesAndSpawners) {
    Game g;
    for (const char* t : {"fortress_chest", "fortress_tower_chest", "cinder_knight", "hollow_king"})
        EXPECT_NE(g.content->lootFor(t), nullptr) << t;
    const items::LootTable* king = g.content->lootFor("hollow_king");
    ASSERT_NE(king, nullptr);
    bool crown = false;
    for (const items::LootDrop& d : king->drops)
        crown |= d.item == g.item("hollow_crown") && d.chance >= 1.0f;
    EXPECT_TRUE(crown) << "the boss always drops its crown";
    EXPECT_NE(g.item("fireball"), items::kNoItem);
    const std::vector<sim::SpawnerRule> rules = game::hellSpawnerRules(g.r);
    ASSERT_EQ(rules.size(), 4u);
    for (const sim::SpawnerRule& rule : rules)
        EXPECT_TRUE(creatures::defaultCatalog().find(rule.creature).has_value()) << rule.creature;
    const creatures::ArchetypeDesc& boss =
        creatures::defaultCatalog().get(*creatures::defaultCatalog().find("hollow_king"));
    EXPECT_TRUE(boss.fireproof);
    EXPECT_TRUE(boss.spawns.empty()); // only the sim makes it
    EXPECT_GE(boss.maxHealth, 200);
}

// ---- the floor and the lair ----------------------------------------------------

TEST(HellPass, AbyssStoneBelowTheNinthCircle) {
    Worldgen w;
    const worldgen::GeneratorParams& gp = w.g.params();
    const i32 A = w.hell->abyssTop(gp);
    EXPECT_EQ(A, gp.hellStart - 9 * gp.hellCircleThickness - 1);
    EXPECT_EQ(w.g.hellCircle(A + 1), 9);
    // A chunk wholly below the floor, far from the lair: all abyss.
    const ivec3 L = w.hell->lair(kSeed, gp).centre;
    const world::ChunkData deep = w.g.generate(world::chunkOf(ivec3(L.x + 300, A - 100, L.z - 300)));
    EXPECT_TRUE(deep.isUniform());
    EXPECT_EQ(deep.get(ivec3(0)), w.game.b.hell.abyssStone);
    // The chunk the floor runs through: abyss at and below it.
    const ivec3 col(-333, A, 517);
    EXPECT_EQ(w.at(col), w.game.b.hell.abyssStone);
    EXPECT_EQ(w.at(col - ivec3(0, 5, 0)), w.game.b.hell.abyssStone);
}

// The lair used to sit straight under spawn, so "dig down where you woke" was
// the whole route. It now lies 600..1000 m out in a seeded direction.
TEST(HellPass, LairLiesAwayFromSpawn) {
    Worldgen w;
    const worldgen::GeneratorParams& gp = w.g.params();
    const i32 A = w.hell->abyssTop(gp);
    std::vector<ivec3> centres;
    for (u64 seed : {1ull, 2ull, 3ull, 0xC0FFEEull, 0xDA17E5C0BEull}) {
        const sim::BossLair lair = w.hell->lair(worldgen::Seed{seed}, gp);
        EXPECT_EQ(lair.centre.y, A);
        const f32 d = glm::length(vec2(static_cast<f32>(lair.centre.x), static_cast<f32>(lair.centre.z)));
        EXPECT_GE(d, 600.0f) << seed;
        EXPECT_LE(d, 1000.0f) << seed;
        EXPECT_EQ(lair.centre, w.hell->lair(worldgen::Seed{seed}, gp).centre) << "same seed, same place";
        centres.push_back(lair.centre);
    }
    std::sort(centres.begin(), centres.end(),
              [](ivec3 a, ivec3 b) { return std::tie(a.x, a.z) < std::tie(b.x, b.z); });
    EXPECT_EQ(std::unique(centres.begin(), centres.end()), centres.end()) << "every seed its own place";
    // Nothing of it under the origin: the abyss floor there is bare.
    EXPECT_EQ(w.at(ivec3(0, A, 0)), w.game.b.hell.abyssStone);
    const auto [lo, hi] = w.hell->lairBounds(kSeed, gp);
    const ivec3 L = w.hell->lair(kSeed, gp).centre;
    EXPECT_LE(lo.x, L.x - 30);
    EXPECT_GE(hi.x, L.x + 30);
    EXPECT_FALSE(lo.x <= 0 && hi.x >= 0 && lo.z <= 0 && hi.z >= 0);
}

TEST(HellPass, LairIsBuiltAtItsCentre) {
    Worldgen w;
    const worldgen::GeneratorParams& gp = w.g.params();
    const sim::BossLair lair = w.hell->lair(kSeed, gp);
    const i32 A = w.hell->abyssTop(gp);
    const ivec3 L(lair.centre.x, 0, lair.centre.z);
    auto at = [&](i32 x, i32 y, i32 z) { return w.at(L + ivec3(x, y, z)); };
    const world::BlockId brick = w.game.b.hell.hellBrick, cracked = w.game.b.hell.crackedHellBrick;
    auto isBrick = [&](world::BlockId b) { return b == brick || b == cracked; };
    // Brick floor, open hall above it, abyss under it.
    EXPECT_TRUE(isBrick(at(0, A, 0)));
    for (i32 y = 1; y <= w.hell->params().lairHeight; ++y)
        EXPECT_EQ(at(3, A + y, 5), world::kAir) << y;
    EXPECT_EQ(at(0, A - 1, 0), w.game.b.hell.abyssStone);
    // Roof and walls.
    EXPECT_TRUE(isBrick(at(0, A + w.hell->params().lairHeight + 1, 0)));
    EXPECT_TRUE(isBrick(at(-22, A + 3, -22))); // r ~ 31.1: the wall
    // The lava channel, bridged at the gates.
    const world::BlockId lava = w.game.block("lava");
    EXPECT_TRUE(isBrick(at(0, A, -24))); // the north gate's bridge
    EXPECT_EQ(at(17, A, -17), lava);     // r ~ 24.04
    // Gates: an open corridor through the wall to the east, capped at the far end.
    EXPECT_EQ(at(34, A + 2, 0), world::kAir);
    EXPECT_TRUE(isBrick(at(42, A + 2, 0)));
    // Lanterns light the hall.
    u32 lanterns = 0;
    for (i32 x = -32; x <= 32; ++x)
        for (i32 z = -32; z <= 32; ++z)
            lanterns += at(x, A + 5, z) == w.game.b.hell.hellLantern ? 1u : 0u;
    EXPECT_GE(lanterns, 8u);
}

// ---- fortresses ------------------------------------------------------------------

TEST(HellPass, FortressesInEveryCircleWithSpawnersChestsAndASign) {
    Worldgen w;
    const worldgen::GeneratorParams& gp = w.g.params();
    const i32 A = w.hell->abyssTop(gp);
    const ivec3 L = w.hell->lair(kSeed, gp).centre;
    const std::vector<game::FortressInfo> forts =
        w.hell->fortressesIn(w.g, ivec3(-1200, A, -1200), ivec3(1200, gp.hellStart, 1200));
    ASSERT_GE(forts.size(), 40u); // ~0.35 per 176 m cell per circle
    std::array<u32, 10> perCircle{};
    for (const game::FortressInfo& f : forts) {
        const i32 circle = w.g.hellCircle(f.origin.y);
        ASSERT_GE(circle, 1);
        ASSERT_LE(circle, 9);
        ++perCircle[static_cast<usize>(circle)];
        EXPECT_GE(f.bridges, 2u);
        EXPECT_LE(f.bridges, 4u);
        EXPECT_FALSE(f.spawners.empty());
        EXPECT_FALSE(f.chests.empty());
        ASSERT_EQ(f.signs.size(), 1u);
        EXPECT_EQ(f.signs[0].lines[0], "THE HOLLOW KING");
        EXPECT_EQ(f.signs[0].lines[2], "X " + std::to_string(L.x) + "  Z " + std::to_string(L.z));
        EXPECT_EQ(f.signs[0].lines[3], "Y " + std::to_string(A + 1));
        for (const std::string& line : f.signs[0].lines)
            EXPECT_LE(line.size(), world::kSignLineChars);
        EXPECT_GT(f.lo.y, A); // never into the floor
    }
    for (i32 c = 1; c <= 9; ++c)
        EXPECT_GT(perCircle[static_cast<usize>(c)], 0u) << "circle " << c;
    // None crowd the lair.
    for (const game::FortressInfo& f : forts)
        if (w.g.hellCircle(f.origin.y) == 9) {
            EXPECT_TRUE(std::abs(f.origin.x - L.x) > 100 || std::abs(f.origin.z - L.z) > 100);
        }
}

TEST(HellPass, FortressIsStampedWithItsSpawnerChestsAndSign) {
    Worldgen w;
    const worldgen::GeneratorParams& gp = w.g.params();
    const std::vector<game::FortressInfo> forts =
        w.hell->fortressesIn(w.g, ivec3(-600, gp.hellStart - 96, -600), ivec3(600, gp.hellStart, 600));
    ASSERT_FALSE(forts.empty());
    const game::FortressInfo& f = forts.front();
    EXPECT_EQ(w.at(f.origin + ivec3(0, 1, 0)), w.game.b.hell.spawnerCinderKnight);
    for (const sim::GeneratedChest& c : f.chests)
        EXPECT_EQ(w.at(c.voxel), w.game.b.storage.chest) << c.loot;
    const world::BlockId sign = w.at(f.signs[0].voxel);
    EXPECT_EQ(w.game.r.info(sign).family, *w.game.r.find("blackwood_sign"));
    // Lanterns on the hall's pillars; keep walls of hell brick; the hall inside is open.
    EXPECT_EQ(w.at(f.origin + ivec3(4, 4, 4)), w.game.b.hell.hellLantern);
    EXPECT_EQ(w.at(f.origin + ivec3(-3, 3, 2)), world::kAir);
    const world::BlockId wall = w.at(f.origin + ivec3(-8, 3, 5));
    EXPECT_TRUE(wall == w.game.b.hell.hellBrick || wall == w.game.b.hell.crackedHellBrick);
    // The chest and sign hooks list them in their chunks.
    std::vector<sim::GeneratedChest> chests;
    w.hell->chestsInChunk(w.g, world::chunkOf(f.chests[0].voxel), chests);
    EXPECT_TRUE(std::any_of(chests.begin(), chests.end(), [&](const sim::GeneratedChest& c) { return c.voxel == f.chests[0].voxel; }));
    std::vector<world::SignText> signs;
    w.hell->signsInChunk(w.g, world::chunkOf(f.signs[0].voxel), signs);
    ASSERT_FALSE(signs.empty());
    EXPECT_EQ(signs[0].lines, f.signs[0].lines);
}

TEST(HellPass, CombinedSourcesCallBoth) {
    u32 a = 0, b = 0;
    sim::GeneratedChestSource sa = [&](const worldgen::Generator&, world::ChunkCoord, std::vector<sim::GeneratedChest>&) { ++a; };
    sim::GeneratedChestSource sb = [&](const worldgen::Generator&, world::ChunkCoord, std::vector<sim::GeneratedChest>&) { ++b; };
    Game g;
    worldgen::Generator gen(g.r, kSeed);
    std::vector<sim::GeneratedChest> out;
    game::combineChestSources(sa, sb)(gen, world::ChunkCoord{}, out);
    game::combineChestSources({}, sb)(gen, world::ChunkCoord{}, out);
    EXPECT_EQ(a, 1u);
    EXPECT_EQ(b, 2u);
    EXPECT_FALSE(static_cast<bool>(game::combineSignSources({}, {})));
}

// ---- the boss fight ----------------------------------------------------------------

TEST(BossState, RoundTrips) {
    EXPECT_EQ(sim::decodeBossState(sim::encodeBossState(true)), std::optional<bool>(true));
    EXPECT_EQ(sim::decodeBossState(sim::encodeBossState(false)), std::optional<bool>(false));
    EXPECT_FALSE(sim::decodeBossState("rubbish").has_value());
}

namespace {

// A flat world with the lair's centre 10 m east of where the player starts.
struct BossFight {
    Game g;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = net::kInvalidPlayer;
    u32 seq = 0;
    sim::SimConfig c;

    BossFight() {
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.generator.biomes = false;
        c.spawnCreatures = false;
        c.content = g.content;
        c.boss.resetSeconds = 3.0f;
    }
    void start(ivec3 offset = ivec3(10, 0, 0)) {
        { // where players start in this world
            sim::Sim probe(g.r, c);
            const net::PlayerId q = probe.addPlayer("probe");
            probe.tick({});
            const vec3 feet = probe.player(q)->move.position;
            sim::BossLair lair;
            lair.centre = ivec3(glm::floor(feet)) - ivec3(0, 1, 0) + offset;
            c.bossLair = lair;
        }
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
    }
    sim::TickResult step() {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        return sim->tick(std::span(&cmd, 1));
    }
    void run(f32 seconds) {
        for (u32 i = 0; i < static_cast<u32>(seconds * 30.0f); ++i)
            step();
    }
    sim::BossStatus status() const { return sim->bossStatus(); }
};

} // namespace

TEST(BossFight, SleepsUntilAPlayerComesNear) {
    BossFight f;
    f.start(ivec3(200, 0, 0));
    f.run(1.0f);
    const sim::BossStatus s = f.status();
    EXPECT_TRUE(s.configured);
    EXPECT_FALSE(s.awake);
    EXPECT_EQ(s.entity, net::kInvalidEntity);
}

TEST(BossFight, WakesAndThrowsFireballs) {
    BossFight f;
    f.start();
    f.step();
    sim::BossStatus s = f.status();
    ASSERT_TRUE(s.awake);
    EXPECT_EQ(s.health, s.maxHealth);
    EXPECT_GE(s.maxHealth, 200);
    const std::optional<creatures::CreatureInfo> info = f.sim->creatureSystem().info(s.entity);
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->state.archetype, *f.sim->creatureSystem().catalog().find("hollow_king"));
    // The first volley comes after two seconds; fireballs fly as projectiles.
    bool seen = false, replicated = false;
    for (u32 i = 0; i < 90 && !seen; ++i) {
        const sim::TickResult r = f.step();
        for (const sim::Sim::Projectile& pr : f.sim->projectiles())
            seen |= pr.item == f.g.item("fireball") && pr.owner == net::kInvalidPlayer;
        for (const net::EntityState& e : r.entities)
            replicated |= e.kind == net::EntityKind::Projectile && e.item == f.g.item("fireball");
    }
    EXPECT_TRUE(seen);
    EXPECT_TRUE(replicated);
    EXPECT_GE(f.status().fireballs, 1u);
}

TEST(BossFight, FireballsHurt) {
    BossFight f;
    f.c.boss.fireballDamage = 3;
    f.start();
    f.run(4.0f); // a volley at the player standing in the arena (and the boss closing in)
    EXPECT_LT(f.sim->player(f.p)->health + f.sim->player(f.p)->deaths * 20u, 20u);
}

TEST(BossFight, EnragedItSummonsMinions) {
    BossFight f;
    f.start();
    f.step();
    const sim::BossStatus s = f.status();
    ASSERT_TRUE(s.awake);
    ASSERT_TRUE(f.sim->creatureSystem().damage(s.entity, static_cast<u16>(s.maxHealth * 6 / 10), creatures::DamageCause::Generic));
    f.step();
    EXPECT_TRUE(f.status().enraged);
    f.run(2.0f);
    EXPECT_GE(f.status().minions, 1u);
    EXPECT_LE(f.status().minions, f.c.boss.maxMinions);
}

TEST(BossFight, ResetsWhenEveryoneLeaves) {
    BossFight f;
    f.start();
    f.step();
    const net::EntityId first = f.status().entity;
    ASSERT_NE(first, net::kInvalidEntity);
    f.sim->creatureSystem().damage(first, 50, creatures::DamageCause::Generic);
    // Everyone leaves (the only player logs off).
    f.sim->removePlayer(f.p);
    for (u32 i = 0; i < static_cast<u32>((f.c.boss.resetSeconds + 1.0f) * 30.0f); ++i)
        f.sim->tick({});
    EXPECT_FALSE(f.status().awake);
    EXPECT_FALSE(f.sim->creatureSystem().info(first).has_value());
    // Back in: a fresh, fully healed boss.
    f.p = f.sim->addPlayer("Dante");
    f.run(0.5f);
    const sim::BossStatus s = f.status();
    EXPECT_TRUE(s.awake);
    EXPECT_NE(s.entity, first);
    EXPECT_EQ(s.health, s.maxHealth);
}

TEST(BossFight, NoBossInPeaceful) {
    BossFight f;
    f.c.difficulty = world::Difficulty::Peaceful;
    f.start();
    f.run(1.0f);
    EXPECT_FALSE(f.status().awake);
}

TEST(BossFight, DefeatedForGoodAndSaved) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_boss_defeat";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        BossFight f;
        f.c.saveDir = dir;
        f.start();
        f.step();
        const sim::BossStatus s = f.status();
        ASSERT_TRUE(s.awake);
        creatures::Hit hit;
        hit.amount = 1000;
        hit.cause = creatures::DamageCause::Melee;
        hit.attacker = f.p;
        hit.from = f.sim->player(f.p)->move.position;
        ASSERT_TRUE(f.sim->creatureSystem().hit(s.entity, hit));
        f.run(1.0f);
        EXPECT_TRUE(f.status().defeated);
        EXPECT_FALSE(f.status().awake);
        // Its loot lies on the floor: the crown among it.
        bool crown = false;
        for (const sim::Sim::DroppedItem& d : f.sim->droppedItems())
            crown |= d.stack.item == f.g.item("hollow_crown");
        EXPECT_TRUE(crown);
        f.run(5.0f);
        EXPECT_FALSE(f.status().awake); // never again
        ASSERT_TRUE(f.sim->save());
    }
    const std::optional<std::string> text = fs::readText(dir / "boss.dcb");
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(sim::decodeBossState(*text), std::optional<bool>(true));
    {
        BossFight f;
        f.c.saveDir = dir;
        f.start();
        f.run(1.0f);
        EXPECT_TRUE(f.status().defeated);
        EXPECT_FALSE(f.status().awake);
    }
    std::filesystem::remove_all(dir);
}
