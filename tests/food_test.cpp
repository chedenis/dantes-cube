// Food and hunger (workstream D): the hunger rules (dc/items/hunger.hpp),
// food values in the game's content file, campfires (dc/items/campfire.hpp),
// the server eating, healing, starving and cooking, saves and the wire.

#include <gtest/gtest.h>

#include <filesystem>

#include "blocks.hpp"
#include "dc/items/campfire.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/player_save.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

using namespace dc;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
    const items::ItemDesc& info(const char* name) const { return content->items.info(item(name)); }
};

items::FoodStats food(u8 points, f32 sat) {
    items::FoodStats f;
    f.points = points;
    f.saturation = sat;
    return f;
}

} // namespace

// ---- Hunger rules -------------------------------------------------------------

TEST(Hunger, ExhaustionTakesSaturationFirstThenFood) {
    items::HungerState h;
    h.saturation = 2.0f;
    items::addExhaustion(h, 4.0f);
    EXPECT_EQ(h.food, 20);
    EXPECT_FLOAT_EQ(h.saturation, 1.0f);
    items::addExhaustion(h, 3.0f);
    EXPECT_FLOAT_EQ(h.exhaustion, 3.0f);
    items::addExhaustion(h, 10.0f); // three more points: saturation 1 -> 0, then food twice
    EXPECT_FLOAT_EQ(h.saturation, 0.0f);
    EXPECT_EQ(h.food, 18);
    EXPECT_NEAR(h.exhaustion, 1.0f, 1e-5f);
}

TEST(Hunger, FullBarHealsFastThenSlowAndCostsFood) {
    items::HungerState h;
    h.saturation = 5.0f;
    u16 health = 10;
    for (int t = 0; t < 30; ++t) // one second
        health = static_cast<u16>(health + items::stepHunger(h, health, 20, kDt).heal);
    EXPECT_EQ(health, 12); // a point every 0.5 s while saturated
    // Each heal costs 6 exhaustion: 1.5 saturation points each.
    EXPECT_LT(h.saturation, 5.0f);

    items::HungerState slow;
    slow.food = 20; // no saturation left: the slow heal (food 18 and up)
    slow.saturation = 0.0f;
    health = 10;
    for (int t = 0; t < 30 * 8; ++t) // eight seconds
        health = static_cast<u16>(health + items::stepHunger(slow, health, 20, kDt).heal);
    EXPECT_EQ(health, 12); // a point every 4 s
    EXPECT_EQ(slow.food, 17); // two heals: 12 exhaustion, 3 points

    items::HungerState peckish;
    peckish.food = 17;
    EXPECT_EQ(items::stepHunger(peckish, 10, 20, 10.0f).heal, 0); // under 18: no healing
    items::HungerState full;
    EXPECT_EQ(items::stepHunger(full, 20, 20, 10.0f).heal, 0);    // nothing to heal
}

TEST(Hunger, StarvingStopsAtTheFloor) {
    items::HungerState h;
    h.food = 0;
    h.saturation = 0.0f;
    u16 health = 4;
    for (int t = 0; t < 30 * 60; ++t)
        health = static_cast<u16>(health - items::stepHunger(h, health, 20, kDt).starve);
    EXPECT_EQ(health, 1); // normal: never below 1
    items::HungerRules hard;
    hard.starveFloor = 0;
    health = 4;
    for (int t = 0; t < 30 * 17; ++t)
        health = static_cast<u16>(health - items::stepHunger(h, health, 20, kDt, hard).starve);
    EXPECT_EQ(health, 0);
}

TEST(Hunger, EatingAddsFoodAndCappedSaturation) {
    items::HungerState h;
    h.food = 10;
    h.saturation = 0.0f;
    EXPECT_TRUE(items::canEat(h, food(5, 0.6f)));
    items::eat(h, food(5, 0.6f));
    EXPECT_EQ(h.food, 15);
    EXPECT_FLOAT_EQ(h.saturation, 6.0f);
    items::eat(h, food(8, 0.8f));
    EXPECT_EQ(h.food, 20);
    EXPECT_FLOAT_EQ(h.saturation, 18.8f);
    items::eat(h, food(8, 0.8f));
    EXPECT_FLOAT_EQ(h.saturation, 20.0f); // never above the food bar
    EXPECT_FALSE(items::canEat(h, food(5, 0.6f)));
    items::FoodStats gilded = food(4, 1.2f);
    gilded.alwaysEdible = true;
    EXPECT_TRUE(items::canEat(h, gilded));
    EXPECT_FALSE(items::canEat(items::HungerState{}, items::FoodStats{})); // not food
    EXPECT_TRUE(items::canSprint(7));
    EXPECT_FALSE(items::canSprint(6));
}

// ---- Content ------------------------------------------------------------------

TEST(FoodContent, FoodValuesFollowMinecraft) {
    Game g;
    EXPECT_EQ(g.info("cooked_venison").food.points, 8);
    EXPECT_FLOAT_EQ(g.info("cooked_venison").food.saturation, 0.8f);
    EXPECT_EQ(g.info("bread").food.points, 5);
    EXPECT_EQ(g.info("apple").food.points, 4);
    EXPECT_EQ(g.info("raw_chicken").food.points, 2);
    EXPECT_TRUE(g.info("gilded_apple").food.alwaysEdible);
    EXPECT_EQ(g.info("harvest_stew").food.leftover, g.item("bowl"));
    EXPECT_EQ(g.info("harvest_stew").maxStack, 1);
    EXPECT_FALSE(g.info("bowl").isFood());
    EXPECT_FALSE(g.info("stick").isFood());
    for (const items::ItemDesc* d : {&g.info("bread"), &g.info("raw_fish"), &g.info("apple")})
        EXPECT_TRUE(d->hasTag("food")) << d->name;
}

TEST(FoodContent, BadFoodLinesAreErrors) {
    world::BlockRegistry r;
    items::Content c;
    EXPECT_FALSE(items::loadContent("[item x]\nfood = 0 0.5\n", r, c).ok());
    EXPECT_FALSE(items::loadContent("[item x]\nfood = 30 0.5\n", r, c).ok());
    EXPECT_FALSE(items::loadContent("[item x]\nfood = 3\n", r, c).ok());
    EXPECT_FALSE(items::loadContent("[item x]\nalways_edible = true\n", r, c).ok());
    const items::ContentLoadResult ok = items::loadContent("[item bowl]\n[item soup]\nfood = 6 0.6\nleftover = bowl\n"
                                                           "eat_seconds = 2\n", r, c);
    EXPECT_TRUE(ok.ok());
    const items::ItemDesc& soup = c.items.info(*c.items.find("soup"));
    EXPECT_EQ(soup.food.leftover, *c.items.find("bowl"));
    EXPECT_FLOAT_EQ(soup.food.eatSeconds, 2.0f);
}

TEST(FoodContent, EveryRawFoodCooksInAFurnaceAndOnACampfire) {
    Game g;
    for (const char* raw : {"raw_venison", "raw_rabbit", "raw_chicken", "raw_duck", "raw_fish", "raw_crab", "raw_beef", "raw_mutton"}) {
        const items::RecipeId id = items::campfireRecipeFor(*g.content, g.item(raw));
        ASSERT_NE(id, items::kNoRecipe) << raw;
        EXPECT_TRUE(g.content->recipes.get(id).smelting) << raw;
        EXPECT_TRUE(g.content->items.info(g.content->recipes.get(id).output.item).isFood()) << raw;
        EXPECT_GT(g.content->items.info(g.content->recipes.get(id).output.item).food.points, g.info(raw).food.points);
    }
    // Ore smelts in a furnace but never on a campfire.
    EXPECT_EQ(items::campfireRecipeFor(*g.content, g.item("iron_ore")), items::kNoRecipe);
    EXPECT_TRUE(g.content->isCampfire(g.b.food.campfire));
    EXPECT_EQ(g.content->campfireBlock, g.b.food.campfire);
    EXPECT_EQ(g.r.info(g.b.food.campfire).lightEmission, 14);
    EXPECT_FALSE(g.r.isSolid(g.b.food.campfire));
}

TEST(FoodContent, AnimalsDropMeat) {
    Game g;
    const auto drops = [&](const char* creature, const char* item) {
        const items::LootTable* t = g.content->lootFor(creature);
        if (!t)
            return false;
        for (const items::LootDrop& d : t->drops)
            if (d.item == g.item(item))
                return true;
        return false;
    };
    EXPECT_TRUE(drops("chicken", "feather")); // the first section's drops stay
    EXPECT_TRUE(drops("chicken", "raw_chicken"));
    EXPECT_TRUE(drops("duck", "raw_duck"));
    EXPECT_TRUE(drops("fawn", "raw_venison"));
    EXPECT_TRUE(drops("fawn", "leather"));
    EXPECT_TRUE(drops("rabbit", "raw_rabbit"));
    EXPECT_TRUE(drops("minnow", "raw_fish"));
    EXPECT_TRUE(drops("reef_fish", "raw_fish"));
    EXPECT_TRUE(drops("crab", "raw_crab"));
    EXPECT_TRUE(drops("cow", "raw_beef")); // playtest: farm animals gave no meat
    EXPECT_TRUE(drops("cow", "leather"));
    EXPECT_TRUE(drops("sheep", "raw_mutton"));
    EXPECT_TRUE(drops("sheep", "cloth_white"));
    // Rabbits always drop meat (was 0-1, so under half the time).
    for (const items::LootTable& t : g.content->loot) {
        if (t.creature != "rabbit")
            continue;
        for (const items::LootDrop& d : t.drops) {
            if (d.item == g.item("raw_rabbit")) {
                EXPECT_GE(d.min, 1u);
            }
        }
    }
    u32 chickens = 0;
    for (const items::LootTable& t : g.content->loot)
        chickens += t.creature == "chicken" ? 1u : 0u;
    EXPECT_EQ(chickens, 1u); // merged into one table
}

// ---- Campfire rules -----------------------------------------------------------

TEST(Campfire, CooksFourAtOnceWithoutFuel) {
    Game g;
    items::CampfireState c;
    for (int i = 0; i < 4; ++i)
        EXPECT_TRUE(items::addToCampfire(*g.content, c, g.item("raw_fish")));
    EXPECT_FALSE(items::addToCampfire(*g.content, c, g.item("raw_fish"))); // full
    items::CampfireState other;
    EXPECT_FALSE(items::addToCampfire(*g.content, other, g.item("iron_ore")));
    EXPECT_FALSE(items::addToCampfire(*g.content, other, g.item("bread"))); // cooked already
    std::vector<items::ItemStack> done;
    for (int t = 0; t < 30 * 30 - 2; ++t)
        items::stepCampfire(*g.content, c, kDt, 30.0f, done);
    EXPECT_TRUE(done.empty());
    for (int t = 0; t < 3; ++t)
        items::stepCampfire(*g.content, c, kDt, 30.0f, done);
    ASSERT_EQ(done.size(), 4u);
    EXPECT_EQ(done[0], g.stack("cooked_fish", 1));
    EXPECT_TRUE(c.empty());
}

TEST(Campfire, SaveRoundTrip) {
    Game g;
    items::SavedCampfire s;
    s.voxel = {3, -7, 12};
    s.state.spots[1] = g.item("raw_venison");
    s.state.cooked[1] = 12.5f;
    const std::string text = items::encodeCampfires(std::span(&s, 1), g.content->items);
    std::vector<std::string> warnings;
    const auto back = items::decodeCampfires(text + "campfire 1 2\nspot 0 nothing 1\n", g.content->items, &warnings);
    ASSERT_GE(back.size(), 1u);
    EXPECT_EQ(back[0].voxel, s.voxel);
    EXPECT_EQ(back[0].state, s.state);
    EXPECT_EQ(warnings.size(), 2u); // bad position, then a spot outside a campfire
}

TEST(Hunger, PlayerSaveKeepsTheFoodBar) {
    Game g;
    items::SavedPlayer p;
    p.name = "Dante";
    p.hasHunger = true;
    p.hunger.food = 13;
    p.hunger.saturation = 2.5f;
    p.hunger.exhaustion = 1.25f;
    const auto back = items::decodeSavedPlayers(items::encodeSavedPlayers(std::span(&p, 1), g.content->items),
                                                g.content->items);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_TRUE(back[0].hasHunger);
    EXPECT_EQ(back[0].hunger.food, 13);
    EXPECT_FLOAT_EQ(back[0].hunger.saturation, 2.5f);
    EXPECT_FLOAT_EQ(back[0].hunger.exhaustion, 1.25f);
    // Older saves have no food line: a full bar.
    const auto old = items::decodeSavedPlayers("dcplayers 1\nplayer Old\nhotbar 0\nend\n", g.content->items);
    ASSERT_EQ(old.size(), 1u);
    EXPECT_FALSE(old[0].hasHunger);
}

// ---- The server ---------------------------------------------------------------

namespace {

struct FoodSim {
    Game g;
    std::filesystem::path dir;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    u32 seq = 0;
    ivec3 at{0};
    bool hunger = true;

    explicit FoodSim(std::filesystem::path saveDir = {}, bool hungerOn = true) : dir(std::move(saveDir)), hunger(hungerOn) {
        start();
    }
    void start() {
        sim::SimConfig c;
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.spawnCreatures = false;
        c.content = g.content;
        c.saveDir = dir;
        c.hunger = hunger;
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
        for (int i = 0; i < 20; ++i)
            send();
        const vec3 pos = sim->player(p)->move.position;
        at = ivec3(static_cast<i32>(std::floor(pos.x)) + 2, static_cast<i32>(std::floor(pos.y)),
                   static_cast<i32>(std::floor(pos.z)));
    }
    sim::TickResult send(net::EditRequest edit = {}, u8 slot = 0, bool use = false, world::MoveInput move = {}) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.selectedSlot = slot;
        c.use = use;
        c.move = move;
        return sim->tick(std::span(&c, 1));
    }
    const sim::PlayerInfo& me() const { return *sim->player(p); }
    const items::Inventory& inv() const { return me().inventory; }
    u8 slotOf(const char* name) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (inv().slot(i).item == g.item(name))
                return i;
        return 255;
    }
    // Hunger is private to the sim; tests set it through a save (FoodSimSave) or by play.
    void eatFor(f32 seconds, u8 slot) {
        for (int t = 0; t < static_cast<int>(seconds * 30.0f + 0.5f); ++t)
            send({}, slot, true);
    }
    void sprint(f32 seconds) {
        world::MoveInput m;
        m.move = {0.0f, 1.0f};
        m.sprint = true;
        for (int t = 0; t < static_cast<int>(seconds * 30.0f + 0.5f); ++t) {
            m.yaw = static_cast<f32>(t / 60) * 1.5707964f; // turn now and then: stay on the flat world
            send({}, 0, false, m);
        }
    }
};

std::filesystem::path tempDir(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() /
                     (std::string(name) + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
    std::filesystem::remove_all(dir);
    return dir;
}

// A world whose saved player "Dante" starts with this food bar and health is not
// possible (health is not saved), so: a save with the food bar only.
void writeHungrySave(const Game& g, const std::filesystem::path& dir, u8 food, f32 sat) {
    {
        FoodSim first(dir);
        first.sim->save();
    }
    items::SavedPlayer sp;
    sp.name = "Dante";
    sp.hasHunger = true;
    sp.hunger.food = food;
    sp.hunger.saturation = sat;
    std::filesystem::path f = dir / "players.dcp";
    std::FILE* out = std::fopen(f.string().c_str(), "wb");
    ASSERT_NE(out, nullptr);
    const std::string text = items::encodeSavedPlayers(std::span(&sp, 1), g.content->items);
    std::fwrite(text.data(), 1, text.size(), out);
    std::fclose(out);
}

} // namespace

TEST(HungerSim, PlayersStartFullAndTheBarGoesOnTheWire) {
    FoodSim s;
    EXPECT_EQ(s.me().hunger.food, 20);
    const sim::TickResult r = s.send();
    bool found = false;
    for (const net::EntityState& e : r.entities)
        if (e.kind == net::EntityKind::Player && e.owner == s.p) {
            EXPECT_EQ(e.food, 20);
            found = true;
        }
    EXPECT_TRUE(found);
}

TEST(HungerSim, SprintingMakesYouHungry) {
    FoodSim s;
    s.sprint(60.0f); // ~340 m of sprinting: 34 exhaustion, more than the 5 saturation
    EXPECT_LT(s.me().hunger.food, 20);
    EXPECT_FLOAT_EQ(s.me().hunger.saturation, 0.0f);
}

TEST(HungerSim, EatingTakesTimeAndUsesTheItem) {
    const auto dir = tempDir("dc_food_eat_");
    Game g;
    writeHungrySave(g, dir, 10, 0.0f);
    FoodSim s(dir);
    ASSERT_EQ(s.me().hunger.food, 10);
    s.sim->give(s.p, s.g.stack("bread", 3));
    s.send();
    const u8 slot = s.slotOf("bread");
    s.eatFor(1.0f, slot); // not long enough
    EXPECT_EQ(s.inv().count(s.g.item("bread")), 3u);
    s.send(); // letting go starts over
    EXPECT_EQ(s.me().eatSeconds, 0.0f);
    s.eatFor(1.0f, slot);
    EXPECT_EQ(s.inv().count(s.g.item("bread")), 3u);
    s.eatFor(0.7f, slot);
    EXPECT_EQ(s.inv().count(s.g.item("bread")), 2u);
    EXPECT_EQ(s.me().hunger.food, 15);
    EXPECT_FLOAT_EQ(s.me().hunger.saturation, 6.0f);
    s.eatFor(1.7f, slot);
    EXPECT_EQ(s.me().hunger.food, 20);
    // Full: the last bread stays.
    s.eatFor(3.0f, slot);
    EXPECT_EQ(s.inv().count(s.g.item("bread")), 1u);
    std::filesystem::remove_all(dir);
}

TEST(HungerSim, StewLeavesTheBowlAndGildedApplesAlwaysGoDown) {
    FoodSim s;
    s.sim->give(s.p, s.g.stack("gilded_apple", 1));
    s.sim->give(s.p, s.g.stack("harvest_stew", 1));
    s.send();
    s.eatFor(1.7f, s.slotOf("gilded_apple")); // full bar, eaten anyway
    EXPECT_EQ(s.inv().count(s.g.item("gilded_apple")), 0u);
    // Stew on a full bar: refused.
    const u8 stew = s.slotOf("harvest_stew");
    s.eatFor(2.0f, stew);
    EXPECT_EQ(s.inv().count(s.g.item("harvest_stew")), 1u);
    s.sprint(180.0f); // burn off the gilded apple's saturation too
    ASSERT_LT(s.me().hunger.food, 20);
    s.eatFor(1.7f, stew);
    EXPECT_EQ(s.inv().count(s.g.item("harvest_stew")), 0u);
    EXPECT_EQ(s.inv().slot(stew), s.g.stack("bowl", 1)); // the bowl stays in hand
}

TEST(HungerSim, FedPlayersHealAndStarvingOnesDoNotDie) {
    FoodSim s;
    s.sim->damagePlayer(s.p, 6, creatures::DamageCause::Generic);
    EXPECT_EQ(s.me().health, 14);
    for (int t = 0; t < 30 * 2; ++t)
        s.send();
    EXPECT_EQ(s.me().health, 18); // full bar with saturation: fast healing, until the saturation is gone
    EXPECT_FLOAT_EQ(s.me().hunger.saturation, 0.0f);
    for (int t = 0; t < 30 * 9; ++t)
        s.send();
    EXPECT_EQ(s.me().health, 20); // then a point every 4 s, each costing food
    EXPECT_LT(s.me().hunger.food, 20);

    const auto dir = tempDir("dc_food_starve_");
    Game g;
    writeHungrySave(g, dir, 0, 0.0f);
    FoodSim hungry(dir);
    ASSERT_EQ(hungry.me().hunger.food, 0);
    for (int t = 0; t < 30 * 120; ++t)
        hungry.send();
    EXPECT_EQ(hungry.me().health, 1);
    EXPECT_EQ(hungry.me().deaths, 0u);
    std::filesystem::remove_all(dir);
}

TEST(HungerSim, TooHungryToSprint) {
    const auto dir = tempDir("dc_food_slow_");
    Game g;
    writeHungrySave(g, dir, 6, 0.0f);
    const auto run = [](FoodSim& s) {
        const vec3 from = s.me().move.position;
        world::MoveInput m;
        m.move = {0.0f, 1.0f};
        m.sprint = true;
        for (int t = 0; t < 30; ++t)
            s.send({}, 0, false, m);
        const vec3 d = s.me().move.position - from;
        return glm::length(vec2(d.x, d.z));
    };
    FoodSim hungry(dir);
    FoodSim fed;
    const f32 slow = run(hungry);
    const f32 fast = run(fed);
    EXPECT_GT(fast, slow * 1.2f);
    std::filesystem::remove_all(dir);
}

TEST(HungerSim, HungerOffKeepsTheBarFull) {
    FoodSim s({}, false);
    s.sprint(30.0f);
    EXPECT_EQ(s.me().hunger.food, 20);
    s.sim->give(s.p, s.g.stack("bread", 1));
    s.send();
    s.sim->damagePlayer(s.p, 4, creatures::DamageCause::Generic);
    s.eatFor(3.0f, s.slotOf("bread"));
    EXPECT_EQ(s.inv().count(s.g.item("bread")), 1u); // nothing to eat for
    EXPECT_EQ(s.me().health, 16);                    // and no healing from food
}

TEST(CampfireSim, RawFoodCooksOnACampfireAndPopsOff) {
    FoodSim s;
    s.sim->give(s.p, s.g.stack("campfire", 1));
    s.sim->give(s.p, s.g.stack("raw_venison", 5));
    s.send();
    ASSERT_EQ(s.send({net::EditKind::Place, s.at - ivec3(0, 1, 0), {0, 1, 0}, s.g.b.food.campfire}, s.slotOf("campfire"))
                  .edits.size(),
              1u);
    const u8 meat = s.slotOf("raw_venison");
    for (int i = 0; i < 5; ++i)
        EXPECT_TRUE(s.send({net::EditKind::Place, s.at, {0, 1, 0}, world::kAir}, meat).edits.empty());
    EXPECT_EQ(s.inv().count(s.g.item("raw_venison")), 1u); // four spots
    const items::CampfireState* c = s.sim->campfire(s.at);
    ASSERT_NE(c, nullptr);
    EXPECT_TRUE(c->spots[3] != items::kNoItem);
    for (int t = 0; t < 30 * 31; ++t)
        s.send();
    EXPECT_EQ(s.sim->campfire(s.at), nullptr);
    // Popped off next to the player, who walks into them and picks them up.
    u32 cooked = s.inv().count(s.g.item("cooked_venison"));
    for (const sim::Sim::DroppedItem& d : s.sim->droppedItems())
        cooked += d.stack.item == s.g.item("cooked_venison") ? d.stack.count : 0u;
    EXPECT_EQ(cooked, 4u);
}

TEST(CampfireSim, BreakingACampfireGivesTheRawFoodBackAndItBurns) {
    FoodSim s;
    s.sim->give(s.p, s.g.stack("campfire", 1));
    s.sim->give(s.p, s.g.stack("raw_fish", 2));
    s.send();
    s.send({net::EditKind::Place, s.at - ivec3(0, 1, 0), {0, 1, 0}, s.g.b.food.campfire}, s.slotOf("campfire"));
    s.send({net::EditKind::Place, s.at, {0, 1, 0}, world::kAir}, s.slotOf("raw_fish"));
    ASSERT_NE(s.sim->campfire(s.at), nullptr);
    ASSERT_EQ(s.send({net::EditKind::Break, s.at, {0, 1, 0}, world::kAir}).edits.size(), 1u);
    EXPECT_EQ(s.sim->campfire(s.at), nullptr);
    u32 fish = 0, fires = 0;
    for (const sim::Sim::DroppedItem& d : s.sim->droppedItems()) {
        fish += d.stack.item == s.g.item("raw_fish") ? d.stack.count : 0u;
        fires += d.stack.item == s.g.item("campfire") ? d.stack.count : 0u;
    }
    EXPECT_EQ(fish, 1u);
    EXPECT_EQ(fires, 1u);
}

TEST(CampfireSim, CampfiresAndHungerAreSavedWithTheWorld) {
    const auto dir = tempDir("dc_food_save_");
    ivec3 at;
    {
        FoodSim s(dir);
        s.sprint(60.0f);
        ASSERT_LT(s.me().hunger.food, 20);
        for (int t = 0; t < 30; ++t)
            s.send(); // come to a stop
        const vec3 pos = s.me().move.position;
        at = ivec3(static_cast<i32>(std::floor(pos.x)) + 2, static_cast<i32>(std::floor(pos.y)),
                   static_cast<i32>(std::floor(pos.z)));
        s.sim->give(s.p, s.g.stack("campfire", 1));
        s.sim->give(s.p, s.g.stack("raw_rabbit", 1));
        s.send();
        ASSERT_EQ(s.send({net::EditKind::Place, at - ivec3(0, 1, 0), {0, 1, 0}, s.g.b.food.campfire}, s.slotOf("campfire"))
                      .edits.size(),
                  1u);
        s.send({net::EditKind::Place, at, {0, 1, 0}, world::kAir}, s.slotOf("raw_rabbit"));
        ASSERT_NE(s.sim->campfire(at), nullptr);
        ASSERT_TRUE(s.sim->save());
        EXPECT_TRUE(std::filesystem::exists(dir / "campfires.dcf"));
    }
    FoodSim s(dir);
    const items::CampfireState* c = s.sim->campfire(at);
    ASSERT_NE(c, nullptr);
    EXPECT_EQ(c->spots[0], s.g.item("raw_rabbit"));
    EXPECT_LT(s.me().hunger.food, 20);
    std::filesystem::remove_all(dir);
}
