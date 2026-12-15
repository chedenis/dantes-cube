// Statistics, advancements, game modes and hardcore in the sim, the game's
// advancement file, and the advancements screen (workstream Q2).

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"
#include "progress_ui.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <map>

using namespace dc;
using world::GameMode;

namespace {

constexpr std::string_view kBook = R"(
[advancement root]
title = Getting Wood
need = mined.dirt|mined.grass 1

[advancement digger]
title = Digger
parent = root
frame = goal
need = mined.* 3

[advancement holder]
title = Torch Bearer
parent = root
need = obtained.torch 5
)";

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

std::shared_ptr<const items::AdvancementBook> testBook() {
    auto book = std::make_shared<items::AdvancementBook>();
    EXPECT_TRUE(items::parseAdvancements(kBook, *book).ok());
    return book;
}

sim::SimConfig flatConfig(const Game& g, std::filesystem::path save = {}) {
    sim::SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.content = g.content;
    c.spawnCreatures = false;
    c.cheats = true;
    c.checkBreakTime = false;
    c.advancements = testBook();
    c.saveDir = std::move(save);
    return c;
}

struct World {
    Game g;
    sim::Sim sim;
    net::PlayerId a;
    u32 seq = 0;
    std::vector<net::ChatMessage> heard;
    std::vector<net::ProgressSnapshot> progress;

    explicit World(sim::SimConfig c) : sim(g.r, c) { start(); }
    explicit World(bool hardcore = false) : sim(g.r, [&] {
        sim::SimConfig c = flatConfig(g);
        c.hardcore = hardcore;
        return c;
    }()) {
        start();
    }
    void start() {
        a = sim.addPlayer("Dante");
        for (int i = 0; i < 30; ++i)
            tick();
        heard.clear();
        progress.clear();
    }
    sim::TickResult tick(net::PlayerCommand c = {}) {
        c.player = a;
        c.sequence = ++seq;
        sim::TickResult r = sim.tick(std::span(&c, 1));
        heard.insert(heard.end(), r.chat.begin(), r.chat.end());
        progress.insert(progress.end(), r.progress.begin(), r.progress.end());
        return r;
    }
    const sim::PlayerInfo& me() const { return *sim.player(a); }
    // The voxel under the player's feet.
    ivec3 below() const { return ivec3(glm::floor(me().move.position)) - ivec3(0, 1, 0); }
    bool breakAt(ivec3 v) {
        net::PlayerCommand c;
        c.edit = {net::EditKind::Break, v, {0, 1, 0}, world::kAir};
        c.attack = true;
        return !tick(c).edits.empty();
    }
    bool said(std::string_view text) const {
        return std::any_of(heard.begin(), heard.end(), [&](const net::ChatMessage& m) {
            return m.text.find(text) != std::string::npos;
        });
    }
    u32 count(const char* item) const { return me().inventory.count(g.item(item)); }
};

} // namespace

TEST(Statistics, CountMiningTimeAndWalking) {
    World w;
    const ivec3 v = w.below() + ivec3(1, 0, 0);
    const std::string name = w.g.r.info(w.sim.world().getBlock(v)).name;
    ASSERT_TRUE(w.breakAt(v));
    EXPECT_EQ(w.me().stats.get("mined." + name), 1u);
    EXPECT_GT(w.me().stats.get("play_time"), 30u);
    const u64 walkedBefore = w.me().stats.get("walk_cm");
    net::PlayerCommand walk;
    walk.move.move = vec2(0.0f, 1.0f);
    for (int i = 0; i < 30; ++i)
        w.tick(walk);
    EXPECT_GT(w.me().stats.get("walk_cm"), walkedBefore + 200u); // a second of walking is metres
    // Modules add their own.
    w.sim.addStat(w.a, "trades", 2);
    EXPECT_EQ(w.me().stats.get("trades"), 2u);
}

TEST(Statistics, ObtainedCountsItemsArrivingByAnyRoute) {
    World w;
    EXPECT_TRUE(w.sim.runCommand(w.a, "/give torch 3").ok);
    w.tick();
    EXPECT_EQ(w.me().stats.get("obtained.torch"), 3u);
    w.sim.runCommand(w.a, "/give torch 2");
    w.tick();
    w.tick(); // advancement checks run every few ticks
    for (int i = 0; i < 12; ++i)
        w.tick();
    EXPECT_EQ(w.me().stats.get("obtained.torch"), 5u);
}

TEST(Statistics, AnsweredOnlyWhenAskedAndThrottled) {
    World w;
    net::PlayerCommand ask;
    ask.wantStats = true;
    w.tick(ask);
    const auto withStats = [&] {
        return std::count_if(w.progress.begin(), w.progress.end(), [](const net::ProgressSnapshot& s) { return s.hasStats; });
    };
    ASSERT_EQ(withStats(), 1);
    const net::ProgressSnapshot& s =
        *std::find_if(w.progress.begin(), w.progress.end(), [](const net::ProgressSnapshot& p) { return p.hasStats; });
    EXPECT_TRUE(std::is_sorted(s.stats.begin(), s.stats.end(),
                               [](const net::StatValue& x, const net::StatValue& y) { return x.key < y.key; }));
    EXPECT_TRUE(std::any_of(s.stats.begin(), s.stats.end(), [](const net::StatValue& v) { return v.key == "play_time"; }));
    for (int i = 0; i < 5; ++i)
        w.tick(ask);
    EXPECT_EQ(withStats(), 1); // at most two answers a second
    for (int i = 0; i < 15; ++i)
        w.tick(ask);
    EXPECT_GE(withStats(), 2);
}

TEST(Advancements, EarnedFromStatsAnnouncedAndSent) {
    World w;
    // The joining snapshot carries the (empty) list.
    for (int i = 0; i < 3 && !w.breakAt(w.below() + ivec3(1 + i, 0, 0)); ++i) {
    }
    for (int i = 0; i < 12; ++i)
        w.tick();
    const auto& earned = w.me().advancements;
    ASSERT_FALSE(earned.empty());
    EXPECT_EQ(earned[0], "root");
    EXPECT_TRUE(w.said("Dante has made the advancement [Getting Wood]"));
    ASSERT_FALSE(w.progress.empty());
    EXPECT_TRUE(w.progress.back().hasAdvancements);
    EXPECT_EQ(w.progress.back().advancements, earned);
    // Two more blocks make the goal.
    w.breakAt(w.below() + ivec3(0, 0, 1));
    w.breakAt(w.below() + ivec3(0, 0, -1));
    for (int i = 0; i < 12; ++i)
        w.tick();
    EXPECT_NE(std::find(earned.begin(), earned.end(), "digger"), earned.end());
    EXPECT_TRUE(w.said("Dante has reached the goal [Digger]"));
}

TEST(Advancements, AnnouncementFollowsTheGameRule) {
    World w;
    w.sim.runCommand(w.a, "/gamerule announceAdvancements false");
    w.heard.clear();
    w.breakAt(w.below() + ivec3(1, 0, 0));
    for (int i = 0; i < 12; ++i)
        w.tick();
    EXPECT_FALSE(w.me().advancements.empty());
    EXPECT_FALSE(w.said("has made the advancement"));
}

TEST(Advancements, GrantAndRevokeCommands) {
    World w;
    // A child needs its parent.
    EXPECT_FALSE(w.sim.runCommand(w.a, "/advancement grant Dante digger").ok);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/advancement grant Dante everything").ok);
    EXPECT_EQ(w.me().advancements.size(), 3u);
    const sim::CommandResult shown = w.sim.runCommand(w.a, "/advancement");
    ASSERT_FALSE(shown.replies.empty());
    EXPECT_NE(shown.replies[0].find("3 of 3"), std::string::npos);
    // Revoking the root takes its children with it.
    EXPECT_TRUE(w.sim.runCommand(w.a, "/advancement revoke @s root").ok);
    EXPECT_TRUE(w.me().advancements.empty());
    EXPECT_FALSE(w.sim.runCommand(w.a, "/advancement grant Dante nope").ok);
}

TEST(Advancements, StatsCommandSummarises) {
    World w;
    w.breakAt(w.below() + ivec3(1, 0, 0));
    const sim::CommandResult r = w.sim.runCommand(w.a, "/stats");
    ASSERT_EQ(r.replies.size(), 2u);
    EXPECT_NE(r.replies[1].find("Mined 1 blocks"), std::string::npos);
    const sim::CommandResult mined = w.sim.runCommand(w.a, "/stats Dante mined.");
    ASSERT_EQ(mined.replies.size(), 1u);
    EXPECT_NE(mined.replies[0].find("mined."), std::string::npos);
}

TEST(GameModes, SpectatorsFlyThroughBlocksAndTouchNothing) {
    World w;
    w.sim.runCommand(w.a, "/give torch 1");
    w.tick();
    EXPECT_TRUE(w.sim.runCommand(w.a, "/gamemode spectator").ok);
    EXPECT_EQ(w.me().mode, GameMode::Spectator);
    // Unhurt by anything but /kill.
    const u16 hp = w.me().health;
    w.sim.damagePlayer(w.a, 5, creatures::DamageCause::Creature);
    EXPECT_EQ(w.me().health, hp);
    // Can't break.
    EXPECT_FALSE(w.breakAt(w.below()));
    // Crouch sinks through the ground.
    const f32 y0 = w.me().move.position.y;
    net::PlayerCommand down;
    down.move.crouch = true;
    for (int i = 0; i < 30; ++i)
        w.tick(down);
    EXPECT_LT(w.me().move.position.y, y0 - 2.0f);
    // Replicated with the mode, for clients to hide them.
    const sim::TickResult r = w.tick();
    const auto e = std::find_if(r.entities.begin(), r.entities.end(), [&](const net::EntityState& s) {
        return s.kind == net::EntityKind::Player && s.owner == w.a;
    });
    ASSERT_NE(e, r.entities.end());
    EXPECT_EQ(e->mode, static_cast<u8>(GameMode::Spectator));
    // Thrown items aren't picked up by spectators... back to survival picks them up.
    EXPECT_TRUE(w.sim.runCommand(w.a, "/gamemode s").ok);
    EXPECT_EQ(w.me().mode, GameMode::Survival);
}

TEST(GameModes, CreativeBreaksWithoutDropsAndPlacesForFree) {
    World w;
    EXPECT_TRUE(w.sim.runCommand(w.a, "/gamemode creative").ok);
    // Take a stack from the creative palette.
    net::PlayerCommand take;
    take.inventory.op = net::InventoryOp::CreativeTake;
    take.inventory.item = w.g.item("oak_planks");
    take.inventory.to = 0;
    take.inventory.times = 64;
    w.tick(take);
    EXPECT_EQ(w.count("oak_planks"), 64u);
    // Place: nothing is spent.
    const ivec3 floor = w.below() + ivec3(2, 0, 0);
    net::PlayerCommand place;
    place.selectedSlot = 0;
    place.edit = {net::EditKind::Place, floor, {0, 1, 0}, *w.g.r.find("oak_planks")};
    EXPECT_FALSE(w.tick(place).edits.empty());
    EXPECT_EQ(w.count("oak_planks"), 64u);
    // Break: no drop on the ground.
    EXPECT_TRUE(w.breakAt(floor + ivec3(0, 1, 0)));
    for (int i = 0; i < 5; ++i)
        w.tick();
    EXPECT_TRUE(w.sim.droppedItems().empty());
    // Unhurt.
    const u16 hp = w.me().health;
    w.sim.damagePlayer(w.a, 5, creatures::DamageCause::Fall);
    EXPECT_EQ(w.me().health, hp);
    // The palette is creative-only.
    w.sim.runCommand(w.a, "/gamemode survival");
    take.inventory.to = 1;
    w.tick(take);
    EXPECT_EQ(w.count("oak_planks"), 64u);
}

TEST(Hardcore, DeathMakesASpectatorAndHardStaysHard) {
    World w(true);
    EXPECT_TRUE(w.sim.hardcore());
    EXPECT_EQ(w.sim.difficulty(), world::Difficulty::Hard);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/difficulty easy").ok);
    EXPECT_EQ(w.sim.difficulty(), world::Difficulty::Hard);
    const vec3 where = w.me().move.position;
    w.sim.damagePlayer(w.a, 100, creatures::DamageCause::Fall);
    EXPECT_EQ(w.me().mode, GameMode::Spectator);
    EXPECT_EQ(w.me().deaths, 1u);
    EXPECT_EQ(w.me().stats.get("deaths"), 1u);
    EXPECT_EQ(w.me().stats.get("killed_by.fall"), 1u);
    EXPECT_LT(glm::distance(w.me().move.position, where), 0.01f); // stays where they fell
    w.tick();
    EXPECT_TRUE(w.said("now watches as a spectator"));
}

TEST(Hardcore, SavedWorldStaysHardcoreAndProgressPersists) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_q2_hardcore_save";
    std::filesystem::remove_all(dir);
    {
        Game g;
        sim::SimConfig c = flatConfig(g, dir);
        c.hardcore = true;
        World w(c);
        w.breakAt(w.below() + ivec3(1, 0, 0));
        for (int i = 0; i < 12; ++i)
            w.tick();
        w.sim.runCommand(w.a, "/gamemode spectator");
        ASSERT_TRUE(w.sim.save());
    }
    const std::optional<std::string> rules = fs::readText(dir / "rules.dcr");
    ASSERT_TRUE(rules);
    EXPECT_NE(rules->find("hardcore true"), std::string::npos);
    {
        Game g;
        sim::SimConfig c = flatConfig(g, dir); // asks for a normal world: the save wins
        World w(c);
        EXPECT_TRUE(w.sim.hardcore());
        EXPECT_EQ(w.me().mode, GameMode::Spectator);
        EXPECT_GE(w.me().stats.sum("mined.*"), 1u);
        EXPECT_FALSE(w.me().advancements.empty());
    }
    std::filesystem::remove_all(dir);
}

TEST(GameAdvancements, FileParsesAndNamesRealThings) {
    const std::optional<std::string> text = fs::readText(DC_ADVANCEMENTS_FILE);
    ASSERT_TRUE(text);
    items::AdvancementBook book;
    const items::AdvancementLoadResult r = items::parseAdvancements(*text, book);
    ASSERT_TRUE(r.ok()) << r.errors.front();
    EXPECT_GE(book.size(), 40u);
    Game g;
    const auto knownItem = [&](std::string_view n) { return g.content->items.find(n).has_value(); };
    const auto knownBlock = [&](std::string_view n) { return g.r.find(n).has_value(); };
    // Counters other workstreams bump (sleep, trades, ...) have no thing to check.
    for (const items::Advancement& a : book.all()) {
        EXPECT_FALSE(a.text.empty()) << a.name;
        if (!a.icon.empty()) {
            EXPECT_TRUE(knownItem(a.icon) || knownBlock(a.icon)) << a.name << " icon " << a.icon;
        }
        for (const items::AdvancementNeed& n : a.needs) {
            std::string_view rest = n.stats;
            while (!rest.empty()) {
                const usize bar = rest.find('|');
                const std::string_view alt = rest.substr(0, bar);
                rest = bar == std::string_view::npos ? std::string_view{} : rest.substr(bar + 1);
                const usize dot = alt.find('.');
                if (dot == std::string_view::npos || alt.back() == '*')
                    continue;
                const std::string_view kind = alt.substr(0, dot), thing = alt.substr(dot + 1);
                if (kind == "mined" || kind == "placed") {
                    EXPECT_TRUE(knownBlock(thing)) << a.name << ": " << alt;
                } else if (kind == "obtained" || kind == "crafted" || kind == "eaten") {
                    EXPECT_TRUE(knownItem(thing)) << a.name << ": " << alt;
                }
            }
        }
    }
}

namespace {

struct FakeProgress final : game::ProgressAccess {
    std::vector<std::string> earned, fresh;
    std::vector<net::StatValue> values;
    int asked = 0;
    std::vector<std::string> advancements(u32) override { return earned; }
    std::vector<std::string> takeNewAdvancements(u32) override { return std::exchange(fresh, {}); }
    void requestStats(u32) override { ++asked; }
    std::vector<net::StatValue> stats(u32) override { return values; }
};

} // namespace

TEST(ProgressUi, ToastsQueueAndExpire) {
    FakeProgress access;
    const auto book = testBook();
    game::ProgressUi ui(access, book.get(), nullptr, nullptr, 1);
    access.fresh = {"root", "digger", "not_in_book"};
    ui.update(0.0f);
    EXPECT_EQ(ui.toasts(0), (std::vector<std::string>{"root", "digger"}));
    ui.update(game::ProgressUi::kToastSeconds + 0.1f);
    EXPECT_EQ(ui.toasts(0), (std::vector<std::string>{"digger"}));
    std::vector<render::UiQuad> quads;
    ui.build({1280, 720}, quads);
    EXPECT_FALSE(quads.empty());
}

TEST(ProgressUi, OpensOnLSwitchesTabsAndAsksForStats) {
    FakeProgress access;
    const auto book = testBook();
    game::ProgressUi ui(access, book.get(), nullptr, nullptr, 1);
    platform::InputSnapshot in;
    in.connected = true;
    in.pressed.set(static_cast<usize>(platform::Action::Advancements));
    ui.handleInput(0, in);
    EXPECT_TRUE(ui.isOpen(0));
    EXPECT_EQ(ui.tab(0), game::ProgressUi::Tab::Advancements);
    EXPECT_GE(access.asked, 1);
    platform::InputSnapshot two;
    two.connected = true;
    two.pressed.set(static_cast<usize>(platform::Action::Hotbar2));
    two.move = vec2(0.0f, 1.0f);
    ui.handleInput(0, two);
    EXPECT_EQ(ui.tab(0), game::ProgressUi::Tab::Statistics);
    EXPECT_EQ(two.move, vec2(0.0f)); // the player stands still
    access.values = {{"mined.stone", 4}, {"play_time", 30 * 125}, {"walk_cm", 123456}};
    ui.update(0.016f);
    std::vector<render::UiQuad> quads;
    ui.build({1280, 720}, quads);
    EXPECT_GT(quads.size(), 20u);
    platform::InputSnapshot esc;
    esc.pressed.set(static_cast<usize>(platform::Action::Pause));
    ui.handleInput(0, esc);
    EXPECT_FALSE(ui.isOpen(0));
}

TEST(ProgressUi, StatRowsReadNicely) {
    const std::vector<net::StatValue> stats{{"killed.gloomling", 3}, {"mined.oak_log", 7}, {"mined.stone", 40},
                                            {"play_time", 30 * 3725}, {"walk_cm", 250000}};
    const std::vector<game::StatRow> rows = game::statRows(stats);
    std::map<std::string, std::string> byLabel;
    for (const game::StatRow& r : rows)
        byLabel[r.label] = r.value;
    EXPECT_EQ(byLabel["Time played"], "1 h 02 min");
    EXPECT_EQ(byLabel["Walked"], "2.50 km");
    EXPECT_EQ(byLabel["Blocks mined"], "47");
    EXPECT_EQ(byLabel["Stone"], "40");
    EXPECT_EQ(byLabel["Gloomling"], "3");
    // Most mined first.
    const auto stone = std::find_if(rows.begin(), rows.end(), [](const game::StatRow& r) { return r.label == "Stone"; });
    const auto log = std::find_if(rows.begin(), rows.end(), [](const game::StatRow& r) { return r.label == "Oak log"; });
    EXPECT_LT(stone, log);
}
