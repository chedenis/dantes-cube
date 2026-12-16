// Fixes from the blind playthrough (2026-12-16): food in hell, no swings
// behind a raised shield, beds in low tunnels, dropped items kept in the save,
// and an easier (but still hard) Hollow King.

#include "blocks.hpp"
#include "chests.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/items/content.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
};

sim::SimConfig flatConfig(const Game& g) {
    sim::SimConfig c;
    c.checkBreakTime = false;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.biomes = false;
    c.spawnCreatures = false;
    c.content = g.content;
    return c;
}

struct Player {
    sim::Sim& sim;
    net::PlayerId p;
    u32 seq = 0;
    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0, bool use = false,
                         bool attack = false, f32 yaw = 0.0f, f32 pitch = 0.0f) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        c.use = use;
        c.attack = attack;
        c.move.yaw = yaw;
        c.pitch = pitch;
        return sim.tick(std::span(&c, 1));
    }
    u8 slotOf(items::ItemId item) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (sim.player(p)->inventory.slot(i).item == item)
                return i;
        return 255;
    }
    ivec3 feet() const { return ivec3(glm::floor(sim.player(p)->move.position)); }
};

bool drops(const items::LootTable* t, items::ItemId item) {
    if (!t)
        return false;
    for (const items::LootDrop& d : t->drops)
        if (d.item == item)
            return true;
    return false;
}

} // namespace

// ---- food in hell ------------------------------------------------------------

TEST(BlindPlaytest, HellHasFood) {
    Game g;
    const items::Content& c = *g.content;
    // Cinder knights carry rations, ember eels come out of the lava cooked, and
    // fortress chests hold food.
    EXPECT_TRUE(drops(c.lootFor("cinder_knight"), g.item("bread")));
    EXPECT_TRUE(drops(c.lootFor("ember_eel"), g.item("cooked_fish")));
    EXPECT_TRUE(drops(c.lootFor("fortress_chest"), g.item("bread")));
    EXPECT_TRUE(drops(c.lootFor("fortress_chest"), g.item("steak")));
    EXPECT_TRUE(drops(c.lootFor("fortress_tower_chest"), g.item("cooked_mutton")));
    for (const char* food : {"bread", "cooked_fish", "steak", "cooked_mutton"})
        EXPECT_TRUE(c.items.info(g.item(food)).isFood()) << food;
}

// ---- shields ---------------------------------------------------------------------

TEST(BlindPlaytest, NoSwingBehindARaisedShield) {
    Game g;
    sim::SimConfig cfg = flatConfig(g);
    sim::Sim sim(g.r, cfg);
    Player pl{sim, sim.addPlayer("Dante")};
    sim.give(pl.p, g.stack("shield", 1));
    sim.give(pl.p, g.stack("iron_sword", 1));
    pl.send();
    const u8 shield = pl.slotOf(g.item("shield"));
    ASSERT_NE(shield, 255);
    pl.send({}, {net::InventoryOp::MoveSlot, 0, 1, shield, static_cast<u8>(items::kOffhandSlot)});
    ASSERT_EQ(sim.player(pl.p)->inventory.offhand().item, g.item("shield"));
    const u8 sword = pl.slotOf(g.item("iron_sword"));
    ASSERT_NE(sword, 255);

    // A cow right in front (yaw 0 looks down -Z).
    const vec3 at = sim.player(pl.p)->move.position + vec3(0.0f, 0.0f, -1.6f);
    const net::EntityId cow = sim.creatureSystem().spawn(*sim.creatureSystem().catalog().find("cow"), at);
    ASSERT_NE(cow, net::kInvalidEntity);
    const u16 full = sim.creatureSystem().info(cow)->state.health;

    // Look straight at it every tick (it may shuffle about).
    auto swing = [&](bool raised) {
        const std::optional<creatures::CreatureInfo> ci = sim.creatureSystem().info(cow);
        if (!ci)
            return;
        const vec3 eye = sim.player(pl.p)->move.position + vec3(0.0f, 1.6f, 0.0f);
        const vec3 d = ci->state.position + vec3(0.0f, 0.6f, 0.0f) - eye;
        const f32 yaw = std::atan2(-d.x, -d.z);
        const f32 pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z));
        pl.send({}, {}, sword, raised, true, yaw, pitch);
    };

    // Shield up, attack held: no swing lands.
    for (int i = 0; i < 20; ++i)
        swing(true);
    EXPECT_GT(sim.player(pl.p)->shieldUpSeconds, 0.0f);
    ASSERT_TRUE(sim.creatureSystem().info(cow).has_value());
    EXPECT_EQ(sim.creatureSystem().info(cow)->state.health, full) << "hit from behind a raised shield";
    // Lowered, the same attack hits.
    for (int i = 0; i < 3; ++i)
        swing(false);
    const std::optional<creatures::CreatureInfo> after = sim.creatureSystem().info(cow);
    EXPECT_TRUE(!after || after->state.health < full);
}

// ---- beds ------------------------------------------------------------------------

TEST(BlindPlaytest, BedInATwoHighTunnelIsTheRespawnPoint) {
    Game g;
    sim::SimConfig cfg = flatConfig(g);
    cfg.maxReach = 12.0f;
    sim::Sim sim(g.r, cfg);
    Player pl{sim, sim.addPlayer("Dante")};
    for (int i = 0; i < 20; ++i)
        pl.send();
    const ivec3 start = pl.feet();
    // A 1-wide, 2-high tunnel running east under the flat ground (dug out with
    // the long test reach), the bed across its floor.
    const ivec3 o = start + ivec3(3, -4, 0);
    for (i32 x = -2; x <= 2; ++x)
        for (i32 y = 0; y < 2; ++y)
            pl.send({net::EditKind::Break, o + ivec3(x, y, 0), {0, 1, 0}, world::kAir});
    for (i32 x = -2; x <= 2; ++x)
        for (i32 y = 0; y < 2; ++y)
            ASSERT_EQ(sim.world().getBlock(o + ivec3(x, y, 0)), world::kAir);
    ASSERT_TRUE(g.r.isSolid(sim.world().getBlock(o + ivec3(0, 2, 0)))); // the roof
    const ivec3 bed = o;
    sim.give(pl.p, g.stack("bed_red", 1));
    pl.send();
    pl.send({net::EditKind::Place, bed - ivec3(0, 1, 0), {0, 1, 0}, g.block("bed_red")}, {},
            pl.slotOf(g.item("bed_red")));
    ASSERT_EQ(sim.world().getBlock(bed), g.block("bed_red"));
    const sim::TickResult r = pl.send({net::EditKind::Place, bed, {0, 1, 0}, world::kAir}, {}, 0);
    ASSERT_TRUE(sim.player(pl.p)->hasBed);
    bool told = false;
    for (const net::ChatMessage& m : r.chat)
        told |= m.to == pl.p && m.text.find("Respawn point set") != std::string::npos;
    EXPECT_TRUE(told);

    sim.damagePlayer(pl.p, 100, creatures::DamageCause::Lava);
    const vec3 back = sim.player(pl.p)->move.position;
    EXPECT_TRUE(sim.player(pl.p)->hasBed);
    EXPECT_LT(glm::distance(back, vec3(bed) + vec3(0.5f, 0.0f, 0.5f)), 1.6f);
    EXPECT_EQ(static_cast<i32>(std::floor(back.y)), bed.y); // on the tunnel floor, not in the roof
}

// ---- dropped items survive a save --------------------------------------------------

TEST(BlindPlaytest, DroppedItemsRoundTrip) {
    Game g;
    std::vector<sim::SavedDropped> in(2);
    in[0].position = vec3(1.5f, -1376.25f, -884.5f);
    in[0].ticksLeft = 4800;
    in[0].stack = g.stack("hellfire_sword", 1);
    in[0].stack.wear = 17;
    in[1].position = vec3(0.0f, 2.0f, 0.0f);
    in[1].ticksLeft = 9;
    in[1].stack = g.stack("bread", 12);
    const std::string text = sim::encodeDropped(in, g.content->items);
    std::vector<std::string> warnings;
    const std::vector<sim::SavedDropped> out = sim::decodeDropped(text, g.content->items, &warnings);
    EXPECT_TRUE(warnings.empty());
    ASSERT_EQ(out.size(), 2u);
    for (usize i = 0; i < 2; ++i) {
        EXPECT_EQ(out[i].stack, in[i].stack);
        EXPECT_EQ(out[i].ticksLeft, in[i].ticksLeft);
        EXPECT_LT(glm::distance(out[i].position, in[i].position), 0.01f);
    }
    EXPECT_TRUE(sim::decodeDropped("dcdropped 1\nitem 0 0 0 5 no_such_item 1\n", g.content->items, &warnings).empty());
}

TEST(BlindPlaytest, DroppedItemsAreSavedWithTheWorld) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_dropped_save_test";
    std::filesystem::remove_all(dir);
    Game g;
    vec3 where{0.0f};
    {
        sim::SimConfig cfg = flatConfig(g);
        cfg.saveDir = dir;
        sim::Sim sim(g.r, cfg);
        Player pl{sim, sim.addPlayer("Dante")};
        sim.give(pl.p, g.stack("garnet_sword", 1));
        sim.give(pl.p, g.stack("bread", 5));
        pl.send();
        // Dying spills the inventory on the ground.
        sim.damagePlayer(pl.p, 100, creatures::DamageCause::Generic);
        for (int i = 0; i < 30; ++i)
            pl.send();
        ASSERT_GE(sim.droppedItems().size(), 2u);
        where = sim.droppedItems()[0].position;
        ASSERT_TRUE(sim.save());
    }
    sim::SimConfig cfg = flatConfig(g);
    cfg.saveDir = dir;
    sim::Sim sim(g.r, cfg);
    bool sword = false, bread = false;
    for (const sim::Sim::DroppedItem& d : sim.droppedItems()) {
        sword |= d.stack.item == g.item("garnet_sword");
        bread |= d.stack.item == g.item("bread") && d.stack.count == 5;
    }
    EXPECT_TRUE(sword);
    EXPECT_TRUE(bread);
    std::filesystem::remove_all(dir);
    (void)where;
}

// ---- the Hollow King ---------------------------------------------------------------

TEST(BlindPlaytest, HollowKingIsEased) {
    const creatures::ArchetypeDesc& king =
        creatures::defaultCatalog().get(*creatures::defaultCatalog().find("hollow_king"));
    // Melee damage per second (before armour) down from 5 to 3.5.
    EXPECT_LE(static_cast<f32>(king.attackDamage) / king.attackCooldown, 3.6f);
    EXPECT_GE(king.maxHealth, 400); // still a long fight
}

TEST(BlindPlaytest, GateCorridorIsPartOfTheFight) {
    Game g;
    sim::SimConfig cfg = flatConfig(g);
    cfg.boss.resetSeconds = 2.0f;
    // The player starts in a gate corridor: 10 m past the hall's edge.
    sim::BossLair lair;
    {
        sim::Sim probe(g.r, cfg);
        const net::PlayerId q = probe.addPlayer("probe");
        probe.tick({});
        lair.centre = ivec3(glm::floor(probe.player(q)->move.position)) - ivec3(0, 1, 0) +
                      ivec3(static_cast<i32>(lair.radius) + 10, 0, 0);
    }
    cfg.bossLair = lair;
    sim::Sim sim(g.r, cfg);
    Player pl{sim, sim.addPlayer("Dante")};
    pl.send();
    // Wake him from inside the hall, then step back out into the corridor.
    const vec3 corridor = sim.player(pl.p)->move.position;
    sim.teleport(pl.p, vec3(lair.centre) + vec3(0.5f, 1.0f, 0.5f) + vec3(-10.0f, 0.0f, 0.0f));
    pl.send();
    ASSERT_TRUE(sim.bossStatus().awake);
    const net::EntityId first = sim.bossStatus().entity;
    sim.teleport(pl.p, corridor);
    for (int i = 0; i < 30 * 4; ++i) // twice the reset time
        pl.send();
    EXPECT_TRUE(sim.bossStatus().awake) << "went back to sleep with a player in the corridor";
    EXPECT_EQ(sim.bossStatus().entity, first);
}
