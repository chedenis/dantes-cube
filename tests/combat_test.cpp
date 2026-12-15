// Weapons and combat: content (weapon stats, loot, recipes), server-side
// melee and bows, knockback, kills and loot, monster attacks, and the wire.

#include "blocks.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

// Flat, cave-free world with the game's content; no natural spawns.
struct Arena {
    Game g;
    sim::Sim sim{g.r, [this] {
                     sim::SimConfig c;
                     c.viewRadiusChunks = 2;
                     c.generator.surfaceAmplitude = 0;
                     c.generator.caveDensity = 0.0f;
                     c.content = g.content;
                     c.spawnCreatures = false;
                     return c;
                 }()};
    net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    f32 yaw = 0.0f, pitch = 0.0f;
    vec2 walk{0.0f};

    Arena() { settle(); }

    sim::TickResult send(bool attack = false, bool use = false, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.move.yaw = yaw;
        c.move.move = walk;
        c.pitch = pitch;
        c.attack = attack;
        c.use = use;
        c.selectedSlot = slot;
        return sim.tick(std::span(&c, 1));
    }
    void settle() {
        for (int i = 0; i < 30; ++i)
            send();
    }
    void hold(const char* item, u8 slot = 0) {
        sim.give(p, {g.item(item), 1, 0});
        (void)slot;
    }
    const sim::PlayerInfo& me() const { return *sim.player(p); }
    vec3 feet() const { return me().move.position; }
    // Spawns a creature `dist` metres in front of the player (looking down -Z).
    net::EntityId spawnAhead(const char* name, f32 dist, f32 side = 0.0f) {
        const auto id = sim.creatureSystem().catalog().find(name);
        EXPECT_TRUE(id.has_value()) << name;
        return sim.creatureSystem().spawn(*id, feet() + vec3(side, 0.0f, -dist));
    }
    u16 health(net::EntityId id) const {
        auto info = sim.creatureSystem().info(id);
        return info ? info->state.health : 0;
    }
    bool alive(net::EntityId id) const {
        auto info = sim.creatureSystem().info(id);
        return info && info->state.health > 0;
    }
};

} // namespace

TEST(CombatContent, WeaponsLoadWithStats) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    const items::ItemDesc& sword = g.content->items.info(g.item("iron_sword"));
    EXPECT_EQ(sword.kind, items::ItemKind::Weapon);
    EXPECT_EQ(sword.weapon.type, items::WeaponClass::Sword);
    EXPECT_EQ(sword.weapon.damageMin, 4);
    EXPECT_EQ(sword.weapon.damageMax, 6);
    EXPECT_EQ(sword.maxStack, 1);
    const items::ItemDesc& axe = g.content->items.info(g.item("iron_war_axe"));
    EXPECT_EQ(axe.weapon.type, items::WeaponClass::Axe);
    EXPECT_GT(axe.weapon.arc, 90.0f);
    const items::ItemDesc& bow = g.content->items.info(g.item("hunting_bow"));
    EXPECT_EQ(bow.weapon.type, items::WeaponClass::Bow);
    EXPECT_EQ(bow.weapon.ammo, g.item("arrow"));
    EXPECT_FALSE(g.content->items.info(g.item("stick")).isWeapon());
    EXPECT_EQ(g.content->items.info(g.item("stick")).weaponOrFist().damageMax, items::kFistStats.damageMax);
}

TEST(CombatContent, EveryWeaponAndArrowIsCraftable) {
    Game g;
    for (usize i = 1; i < g.content->items.size(); ++i) {
        const items::ItemDesc& d = g.content->items.info(static_cast<items::ItemId>(i));
        if (!d.isWeapon() && d.name != "arrow")
            continue;
        EXPECT_FALSE(g.content->recipes.producing(static_cast<items::ItemId>(i)).empty()) << d.name;
    }
}

TEST(CombatContent, LootNamesRealCreatures) {
    Game g;
    ASSERT_FALSE(g.content->loot.empty());
    const creatures::Catalog& c = creatures::defaultCatalog();
    for (const items::LootTable& t : g.content->loot) {
        // Tables named *_chest fill structure chests (docs/structures.md), not creatures.
        const bool chest = t.creature.ends_with("_chest");
        EXPECT_TRUE(chest || c.find(t.creature).has_value()) << t.creature;
        EXPECT_FALSE(t.drops.empty()) << t.creature;
    }
    const items::LootTable* chicken = g.content->lootFor("chicken");
    ASSERT_NE(chicken, nullptr);
    EXPECT_EQ(chicken->drops[0].item, g.item("feather"));
    EXPECT_EQ(chicken->drops[0].min, 1);
    EXPECT_EQ(chicken->drops[0].max, 2);
    const items::LootTable* knight = g.content->lootFor("bone_knight");
    ASSERT_NE(knight, nullptr);
    EXPECT_NEAR(knight->drops[1].chance, 0.25f, 1e-6f);
}

TEST(CombatContent, LoaderRejectsBadWeaponKeys) {
    world::BlockRegistry r;
    items::Content c;
    auto res = items::loadContent("[item x]\nweapon = spoon\n", r, c);
    EXPECT_FALSE(res.ok());
    res = items::loadContent("[item x]\nweapon = sword\ndamage = 5-2\n", r, c);
    EXPECT_FALSE(res.ok());
    res = items::loadContent("[item a]\n[item x]\nweapon = bow\nammo = a\n[loot rabbit]\ndrop = a 2-3 40%\n", r, c);
    EXPECT_TRUE(res.ok());
    EXPECT_EQ(c.items.info(*c.items.find("x")).weapon.ammo, *c.items.find("a"));
    ASSERT_EQ(c.loot.size(), 1u);
    EXPECT_EQ(c.loot[0].drops[0].min, 2);
    EXPECT_EQ(c.loot[0].drops[0].max, 3);
    EXPECT_NEAR(c.loot[0].drops[0].chance, 0.4f, 1e-6f);
}

TEST(CombatCatalog, CaveMonstersAreHostileAndDeeperIsTougher) {
    const creatures::Catalog& c = creatures::defaultCatalog();
    const auto g = c.find("gloomling"), k = c.find("bone_knight"), imp = c.find("ash_imp");
    ASSERT_TRUE(g && k && imp);
    for (auto id : {*g, *k}) {
        EXPECT_EQ(c.get(id).kind, net::EntityKind::Monster);
        EXPECT_EQ(c.get(id).temperament, creatures::Temperament::Hostile);
    }
    EXPECT_LT(c.get(*g).maxHealth, c.get(*k).maxHealth);
    EXPECT_GT(c.get(*k).knockbackResistance, 0.0f);
}

TEST(Melee, SwordHitsAndKillsWhatIsInFront) {
    Arena a;
    a.hold("iron_sword");
    const net::EntityId rabbit = a.spawnAhead("rabbit", 1.8f);
    a.pitch = -0.68f; // look down at it
    a.send();
    ASSERT_TRUE(a.alive(rabbit));
    a.send(true);
    // 3 health, iron sword does 4-6: one hit kills.
    EXPECT_FALSE(a.alive(rabbit));
    a.send();
    EXPECT_EQ(a.me().kills, 1u);
}

TEST(Melee, FistsAreWeakAndCooldownLimitsSwings) {
    Arena a;
    const net::EntityId knight = a.spawnAhead("bone_knight", 1.6f);
    a.send();
    const u16 before = a.health(knight);
    // 10 ticks of holding attack = 0.33 s; fists swing every 0.4 s, so one hit.
    for (int i = 0; i < 10; ++i)
        a.send(true);
    EXPECT_EQ(a.health(knight), before - 1);
    EXPECT_GT(a.me().attackCooldown, 0.0f);
}

TEST(Melee, VillagersAreNeverHit) {
    Arena a;
    a.hold("iron_sword");
    const net::EntityId v = a.spawnAhead("villager", 1.8f);
    a.send();
    const u16 before = a.health(v);
    for (int i = 0; i < 30; ++i)
        a.send(true);
    EXPECT_EQ(a.health(v), before);
}

TEST(Melee, WallsStopTheBlow) {
    Arena a;
    // A wall between the player and a knight, both inside sword reach.
    const net::EntityId knight = a.spawnAhead("bone_knight", 2.6f);
    a.send();
    const ivec3 base = world::voxelAt(a.feet() + vec3(0.0f, 0.0f, -1.4f));
    auto& w = const_cast<world::World&>(a.sim.world()); // test-only: build a wall directly
    for (i32 x = -2; x <= 2; ++x)
        for (i32 y = 0; y <= 2; ++y)
            w.setBlock(base + ivec3(x, y, 0), a.g.b.core.stone);
    a.hold("iron_sword");
    const u16 before = a.health(knight);
    for (int i = 0; i < 30; ++i)
        a.send(true);
    EXPECT_EQ(a.health(knight), before);
}

TEST(Melee, AxesCleaveSwordsDoNot) {
    for (const char* weapon : {"iron_sword", "iron_war_axe"}) {
        Arena a;
        a.hold(weapon);
        const net::EntityId left = a.spawnAhead("bone_knight", 1.5f, -0.9f);
        const net::EntityId right = a.spawnAhead("bone_knight", 1.5f, 0.9f);
        a.send();
        const u16 full = a.health(left);
        a.send(true);
        const int hurt = (a.health(left) < full ? 1 : 0) + (a.health(right) < full ? 1 : 0);
        EXPECT_EQ(hurt, std::string(weapon) == "iron_war_axe" ? 2 : 0) << weapon;
    }
}

TEST(Melee, KnockbackPushesAwayAndClubsPushHarder) {
    f32 pushed[2] = {};
    int i = 0;
    for (const char* weapon : {"iron_sword", "iron_mace"}) {
        Arena a;
        a.hold(weapon);
        const net::EntityId knight = a.spawnAhead("bone_knight", 1.8f);
        a.send();
        const vec3 start = a.sim.creatureSystem().info(knight)->state.position;
        a.send(true);
        for (int t = 0; t < 4; ++t)
            a.send();
        const vec3 end = a.sim.creatureSystem().info(knight)->state.position;
        pushed[i++] = start.z - end.z; // away from the player is -Z
    }
    EXPECT_GT(pushed[0], 0.1f);
    EXPECT_GT(pushed[1], pushed[0]);
}

TEST(Loot, KillingAChickenDropsFeathers) {
    Arena a;
    a.hold("iron_sword");
    const net::EntityId chicken = a.spawnAhead("chicken", 1.5f);
    a.pitch = -0.7f;
    a.send();
    a.send(true);
    ASSERT_FALSE(a.alive(chicken));
    a.send();
    const auto items = a.sim.droppedItems();
    ASSERT_FALSE(items.empty());
    EXPECT_EQ(items[0].stack.item, a.g.item("feather"));
    // It pops out, then the player walks over it and picks it up.
    for (int t = 0; t < 20; ++t)
        a.send();
    a.walk = {0.0f, 0.3f};
    for (int t = 0; t < 40; ++t)
        a.send();
    EXPECT_GE(a.me().inventory.count(a.g.item("feather")), 1u);
}

TEST(Bow, DrawReleaseShootsAndUsesAnArrow) {
    Arena a;
    a.hold("hunting_bow");
    a.sim.give(a.p, {a.g.item("arrow"), 3, 0});
    const net::EntityId knight = a.spawnAhead("bone_knight", 10.0f);
    a.pitch = 0.05f;
    a.send();
    const u16 before = a.health(knight);
    for (int t = 0; t < 30; ++t) // full draw (0.9 s)
        a.send(false, true);
    EXPECT_GT(a.me().drawSeconds, 0.8f);
    auto r = a.send(false, false); // let go
    EXPECT_EQ(a.me().inventory.count(a.g.item("arrow")), 2u);
    ASSERT_EQ(a.sim.projectiles().size(), 1u);
    bool replicated = std::any_of(r.entities.begin(), r.entities.end(),
                                  [](const net::EntityState& e) { return e.kind == net::EntityKind::Projectile; });
    EXPECT_TRUE(replicated);
    for (int t = 0; t < 30 && a.sim.projectiles().size() == 1; ++t)
        r = a.send();
    EXPECT_LT(a.health(knight), before);
    EXPECT_TRUE(a.sim.projectiles().empty());
}

TEST(Bow, NoArrowsNoShotAndArrowsStickInWalls) {
    Arena a;
    a.hold("hunting_bow");
    for (int t = 0; t < 20; ++t)
        a.send(false, true);
    a.send();
    EXPECT_TRUE(a.sim.projectiles().empty());

    a.sim.give(a.p, {a.g.item("arrow"), 1, 0});
    a.pitch = -0.6f; // into the ground
    for (int t = 0; t < 20; ++t)
        a.send(false, true);
    a.send();
    ASSERT_EQ(a.sim.projectiles().size(), 1u);
    for (int t = 0; t < 30; ++t)
        a.send();
    ASSERT_EQ(a.sim.projectiles().size(), 1u);
    EXPECT_TRUE(a.sim.projectiles()[0].stuck);
}

TEST(MonsterAttack, HostilesHurtAndKnockBackThePlayer) {
    Arena a;
    a.spawnAhead("gloomling", 1.2f);
    u16 lowest = a.me().health;
    f32 fastest = 0.0f;
    for (int t = 0; t < 90; ++t) {
        a.send();
        lowest = std::min(lowest, a.me().health);
        fastest = std::max(fastest, glm::length(vec2(a.me().move.velocity.x, a.me().move.velocity.z)));
    }
    EXPECT_LT(lowest, a.me().maxHealth);
    EXPECT_GT(fastest, 1.0f);
}

TEST(CombatProtocol, AttackUseAndProjectilesRoundTrip) {
    net::ClientCommands cc;
    net::PlayerCommand c;
    c.player = 3;
    c.attack = true;
    c.use = true;
    cc.commands.push_back(c);
    auto back = net::decodeMessage(net::encodeMessage(cc));
    ASSERT_TRUE(back);
    const auto& got = std::get<net::ClientCommands>(*back).commands.at(0);
    EXPECT_TRUE(got.attack);
    EXPECT_TRUE(got.use);

    net::ServerUpdate u;
    net::EntityState e;
    e.kind = net::EntityKind::Projectile;
    e.item = 42;
    e.anim = net::kAnimDrawingBow | 5;
    u.entities.push_back(e);
    back = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(back);
    const auto& ge = std::get<net::ServerUpdate>(*back).entities.at(0);
    EXPECT_EQ(ge.kind, net::EntityKind::Projectile);
    EXPECT_EQ(ge.item, 42);
    EXPECT_EQ(ge.anim, net::kAnimDrawingBow | 5);
}
