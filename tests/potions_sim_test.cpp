// Potions, status effects and shields in the running sim (workstream L):
// drinking, splash potions, filling bottles, brewing stands as containers,
// shields blocking hits, /effect, effects on movement and breath, saves.

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>

#include "blocks.hpp"
#include "dc/items/brewing.hpp"
#include "dc/items/effects.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/commands.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
};

struct PotionSim {
    Game g;
    std::filesystem::path dir;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    u32 seq = 0;
    ivec3 at{0};

    explicit PotionSim(std::filesystem::path saveDir = {}) : dir(std::move(saveDir)) { start(); }
    void start() {
        sim::SimConfig c;
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.spawnCreatures = false;
        c.content = g.content;
        c.saveDir = dir;
        c.cheats = true;
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
        for (int i = 0; i < 20; ++i)
            send();
        const vec3 pos = sim->player(p)->move.position;
        at = ivec3(static_cast<i32>(std::floor(pos.x)) + 2, static_cast<i32>(std::floor(pos.y)),
                   static_cast<i32>(std::floor(pos.z)));
    }
    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0, bool use = false,
                         world::MoveInput move = {}, f32 pitch = 0.0f) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        c.use = use;
        c.move = move;
        c.pitch = pitch;
        return sim->tick(std::span(&c, 1));
    }
    // Types a chat command as the player; errors from it land in lastErrors.
    std::vector<std::string> lastErrors;
    sim::TickResult say(std::string_view line) {
        const sim::CommandResult res = sim->runCommand(p, line);
        lastErrors = res.errors;
        return send();
    }
    const sim::PlayerInfo& me() const { return *sim->player(p); }
    const items::Inventory& inv() const { return me().inventory; }
    u8 slotOf(const char* name) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (inv().slot(i).item == g.item(name))
                return i;
        return 255;
    }
    void useFor(f32 seconds, u8 slot, f32 pitch = 0.0f) {
        for (int t = 0; t < static_cast<int>(seconds * 30.0f + 0.5f); ++t)
            send({}, {}, slot, true, {}, pitch);
    }
    void idle(f32 seconds) {
        for (int t = 0; t < static_cast<int>(seconds * 30.0f + 0.5f); ++t)
            send();
    }
    const items::EffectState& effects() const { return me().effects; }
    static net::InventoryRequest open(ivec3 v) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenContainer;
        r.container = v;
        return r;
    }
    static net::InventoryRequest move(u32 from, u32 to, u8 count = 0) {
        return {count ? net::InventoryOp::MoveCount : net::InventoryOp::MoveSlot, 0, count ? count : u8{1},
                static_cast<u8>(from), static_cast<u8>(to)};
    }
};

std::filesystem::path tempDir(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() /
                     (std::string(name) + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
    std::filesystem::remove_all(dir);
    return dir;
}

constexpr u32 kStand = net::kContainerSlotBase;

} // namespace

TEST(PotionSim, DrinkingTakesTimeGivesTheEffectAndLeavesTheBottle) {
    PotionSim s;
    s.sim->give(s.p, s.g.stack("swiftness_potion", 1));
    s.send();
    const u8 slot = s.slotOf("swiftness_potion");
    ASSERT_NE(slot, 255);
    s.useFor(1.0f, slot); // not long enough
    EXPECT_FALSE(s.effects().has(items::EffectType::Speed));
    s.send({}, {}, slot); // letting go starts over
    s.useFor(1.0f, slot);
    EXPECT_FALSE(s.effects().has(items::EffectType::Speed));
    const sim::TickResult r = s.send({}, {}, slot, true);
    s.useFor(0.7f, slot);
    EXPECT_TRUE(s.effects().has(items::EffectType::Speed));
    EXPECT_EQ(s.inv().slot(slot), s.g.stack("glass_bottle", 1));
    (void)r;
    // On the wire: the bit on the player's entity and a snapshot to the owner.
    const sim::TickResult after = s.send();
    bool bit = false;
    for (const net::EntityState& e : after.entities)
        if (e.kind == net::EntityKind::Player && e.owner == s.p)
            bit = (e.effects & items::effectBit(items::EffectType::Speed)) != 0;
    EXPECT_TRUE(bit);
}

TEST(PotionSim, EffectSnapshotsGoToTheOwnerWhenTheyChange) {
    PotionSim s;
    const sim::TickResult r = s.say("/effect speed 2 5");
    EXPECT_TRUE(s.effects().has(items::EffectType::Speed));
    EXPECT_EQ(s.effects().level(items::EffectType::Speed), 2u);
    bool snap = false;
    for (int t = 0; t < 3 && !snap; ++t) {
        const sim::TickResult q = t == 0 ? r : s.send();
        for (const net::EffectsSnapshot& fx : q.effects)
            if (fx.player == s.p && fx.effects.size() == 1 &&
                fx.effects[0].type == static_cast<u8>(items::EffectType::Speed))
                snap = true;
    }
    EXPECT_TRUE(snap);
    s.idle(5.5f); // wears off
    EXPECT_FALSE(s.effects().has(items::EffectType::Speed));
    s.say("/effect poison");
    EXPECT_TRUE(s.effects().has(items::EffectType::Poison));
    s.say("/effect clear");
    EXPECT_FALSE(s.effects().any());
    s.say("/effect sparkles");
    EXPECT_FALSE(s.lastErrors.empty());
    s.say("/effect speed 0");
    EXPECT_FALSE(s.lastErrors.empty());
}

TEST(PotionSim, SpeedAndSlownessChangeHowFarYouWalk) {
    auto walked = [](const char* effect) {
        PotionSim s;
        if (effect)
            s.say(std::string("/effect ") + effect + " 2 60");
        world::MoveInput m;
        m.move = {0.0f, 1.0f};
        const vec3 start = s.me().move.position;
        for (int t = 0; t < 60; ++t)
            s.send({}, {}, 0, false, m);
        const vec3 d = s.me().move.position - start;
        return glm::length(vec2(d.x, d.z));
    };
    const f32 plain = walked(nullptr);
    EXPECT_GT(walked("speed"), plain * 1.25f);
    EXPECT_LT(walked("slowness"), plain * 0.8f);
}

TEST(PotionSim, PoisonHurtsButNeverKillsAndRegenerationHeals) {
    PotionSim s;
    s.say("/effect poison 2 30");
    s.idle(20.0f);
    EXPECT_EQ(s.me().health, 1);
    EXPECT_EQ(s.me().deaths, 0u);
    s.say("/effect clear");
    s.say("/effect regeneration 2 10");
    s.idle(5.0f);
    EXPECT_GT(s.me().health, 1);
}

TEST(PotionSim, SplashPotionsThrownAtYourFeetHitYou) {
    PotionSim s;
    s.sim->give(s.p, s.g.stack("splash_slowness_potion", 1));
    s.send();
    const u8 slot = s.slotOf("splash_slowness_potion");
    ASSERT_NE(slot, 255);
    s.send({}, {}, slot, true, {}, -1.5f); // straight down
    EXPECT_EQ(s.inv().count(s.g.item("splash_slowness_potion")), 0u);
    EXPECT_EQ(s.inv().count(s.g.item("glass_bottle")), 0u); // the bottle breaks
    s.idle(1.0f);
    EXPECT_TRUE(s.effects().has(items::EffectType::Slowness));
}

TEST(PotionSim, BrewingStandsBrewThreeBottlesWithFuel) {
    PotionSim s;
    s.sim->give(s.p, s.g.stack("brewing_stand", 1));
    s.send();
    ASSERT_EQ(s.send({net::EditKind::Place, s.at - ivec3(0, 1, 0), {0, 1, 0}, s.g.b.brewing.stand}, {},
                     s.slotOf("brewing_stand"))
                  .edits.size(),
              1u);
    const sim::TickResult r = s.send({}, PotionSim::open(s.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::BrewingStand);
    EXPECT_EQ(r.containers[0].slots.size(), items::kBrewSlots);

    s.sim->give(s.p, s.g.stack("water_bottle", 3));
    s.sim->give(s.p, s.g.stack("brimstone_dust", 2));
    s.sim->give(s.p, s.g.stack("cobblestone", 1));
    s.send();
    // Bottles hold one each; cobblestone is not an ingredient.
    s.send({}, PotionSim::move(s.slotOf("water_bottle"), kStand + 0, 1));
    EXPECT_EQ(s.sim->brewingStand(s.at)->slots[0].count, 1u);
    s.send({}, PotionSim::move(s.slotOf("water_bottle"), kStand + 1, 1));
    s.send({}, PotionSim::move(s.slotOf("water_bottle"), kStand + 2, 1));
    s.send({}, PotionSim::move(s.slotOf("cobblestone"), kStand + items::kBrewIngredient));
    EXPECT_TRUE(s.sim->brewingStand(s.at)->slots[items::kBrewIngredient].empty());
    s.send({}, PotionSim::move(s.slotOf("brimstone_dust"), kStand + items::kBrewIngredient, 1));
    s.send({}, PotionSim::move(s.slotOf("brimstone_dust"), kStand + items::kBrewFuel));
    s.idle(10.0f);
    EXPECT_EQ(s.sim->brewingStand(s.at)->slots[0].item, s.g.item("water_bottle")); // halfway
    EXPECT_EQ(s.sim->player(s.p)->stats.get("brewed"), 0u);
    s.idle(11.0f);
    EXPECT_EQ(s.sim->player(s.p)->stats.get("brewed"), 1u); // the advancement's statistic
    const items::BrewingState& b = *s.sim->brewingStand(s.at);
    for (u32 i = 0; i < 3; ++i)
        EXPECT_EQ(b.slots[i].item, s.g.item("murky_potion")) << i;
    EXPECT_TRUE(b.slots[items::kBrewIngredient].empty());
    EXPECT_EQ(b.fuel, 19u); // one dust powers twenty brews
    // Take a potion back out.
    s.send({}, PotionSim::move(kStand + 0, 20));
    EXPECT_EQ(s.inv().slot(20).item, s.g.item("murky_potion"));
}

TEST(PotionSim, BrewingStandsAreSavedWithTheWorld) {
    const auto dir = tempDir("dc_brewing_save_");
    ivec3 at;
    {
        PotionSim s(dir);
        at = s.at;
        s.sim->give(s.p, s.g.stack("brewing_stand", 1));
        s.sim->give(s.p, s.g.stack("water_bottle", 1));
        s.send();
        s.send({net::EditKind::Place, s.at - ivec3(0, 1, 0), {0, 1, 0}, s.g.b.brewing.stand}, {}, s.slotOf("brewing_stand"));
        s.send({}, PotionSim::open(s.at));
        s.send({}, PotionSim::move(s.slotOf("water_bottle"), kStand + 1));
        ASSERT_TRUE(s.sim->save());
    }
    PotionSim s(dir);
    ASSERT_NE(s.sim->brewingStand(at), nullptr);
    EXPECT_EQ(s.sim->brewingStand(at)->slots[1].item, s.g.item("water_bottle"));
    std::filesystem::remove_all(dir);
}

TEST(PotionSim, EffectsAreSavedWithThePlayerAndClearedOnDeath) {
    const auto dir = tempDir("dc_effects_save_");
    {
        PotionSim s(dir);
        s.say("/effect night_vision 1 300");
        ASSERT_TRUE(s.sim->save());
    }
    {
        PotionSim s(dir);
        EXPECT_TRUE(s.effects().has(items::EffectType::NightVision));
        s.sim->damagePlayer(s.p, 100, creatures::DamageCause::Generic);
        EXPECT_FALSE(s.effects().any());
    }
    std::filesystem::remove_all(dir);
}

TEST(PotionSim, ShieldsGoInTheOffhandAndBlockHitsFromTheFront) {
    PotionSim s;
    ASSERT_NE(s.g.item("shield"), items::kNoItem);
    s.sim->give(s.p, s.g.stack("shield", 1));
    s.sim->give(s.p, s.g.stack("cobblestone", 1));
    s.send();
    // Only shields fit the offhand.
    s.send({}, PotionSim::move(s.slotOf("cobblestone"), items::kOffhandSlot));
    EXPECT_TRUE(s.inv().offhand().empty());
    s.send({}, PotionSim::move(s.slotOf("shield"), items::kOffhandSlot));
    ASSERT_EQ(s.inv().offhand().item, s.g.item("shield"));
    // An empty hand: use raises it; it blocks once up.
    const u8 empty = 8;
    s.useFor(0.5f, empty);
    ASSERT_GT(s.me().shieldUpSeconds, 0.25f);
    const sim::TickResult r = s.send({}, {}, empty, true);
    bool blocking = false;
    for (const net::EntityState& e : r.entities)
        if (e.kind == net::EntityKind::Player && e.owner == s.p) {
            blocking = e.blocking;
            EXPECT_EQ(e.shield, s.g.item("shield"));
        }
    EXPECT_TRUE(blocking);
    // A monster in front (the player looks down -Z): its hit is stopped and the shield wears.
    const auto gloom = s.sim->creatureSystem().catalog().find("gloomling");
    ASSERT_TRUE(gloom.has_value());
    const net::EntityId front = s.sim->creatureSystem().spawn(*gloom, s.me().move.position + vec3(0.0f, 0.0f, -2.0f));
    const u16 before = s.me().health;
    s.sim->damagePlayer(s.p, 4, creatures::DamageCause::Creature);
    EXPECT_EQ(s.me().health, before);
    EXPECT_GT(s.inv().offhand().wear, 0u);
    // From behind it gets through.
    s.sim->creatureSystem().despawn(front);
    s.sim->creatureSystem().spawn(*gloom, s.me().move.position + vec3(0.0f, 0.0f, 2.0f));
    s.send({}, {}, empty, true);
    const u16 mid = s.me().health;
    s.sim->damagePlayer(s.p, 4, creatures::DamageCause::Creature);
    EXPECT_LT(s.me().health, mid);
    // Lowered, it does nothing.
    s.send({}, {}, empty, false);
    EXPECT_EQ(s.me().shieldUpSeconds, 0.0f);
}

TEST(PotionSim, WaterBreathingStopsDrowning) {
    // Creative rules (no content) so water can be placed by hand.
    Game g;
    sim::SimConfig c;
    c.checkBreakTime = false;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.spawnCreatures = false;
    sim::Sim sim(g.r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    auto tick = [&](net::EditRequest e = {}) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        cmd.edit = e;
        sim.tick(std::span(&cmd, 1));
    };
    for (int i = 0; i < 20; ++i)
        tick();
    const world::BlockId water = g.r.find("water").value();
    const ivec3 feet = world::voxelAt(sim.player(p)->move.position);
    // Bury the player's head in water: place a column over the feet.
    for (i32 y = 0; y < 3; ++y)
        tick({net::EditKind::Place, feet + ivec3(0, y - 1, 0), {0, 1, 0}, water});
    ASSERT_TRUE(sim.applyEffect(sim.player(p)->entity, {items::EffectType::WaterBreathing, 0, 120.0f, 1.0f}));
    for (int t = 0; t < 30 * 30; ++t)
        tick();
    EXPECT_EQ(sim.player(p)->deaths, 0u);
    EXPECT_EQ(sim.player(p)->health, sim.player(p)->maxHealth);
}

TEST(PotionSim, MilkClearsEffects) {
    PotionSim s;
    s.say("/effect poison 1 60");
    s.say("/effect speed 1 60");
    ASSERT_TRUE(s.effects().any());
    s.sim->give(s.p, s.g.stack("milk_bucket", 1));
    s.send();
    const u8 slot = s.slotOf("milk_bucket");
    ASSERT_NE(slot, 255);
    s.useFor(1.8f, slot);
    EXPECT_FALSE(s.effects().any());
}
