// Game modes, statistics, advancement definitions, saved progress and their
// wire fields (workstream Q2).
#include <gtest/gtest.h>

#include <set>
#include <tuple>

#include "dc/items/progress.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/rules.hpp"

using namespace dc;
using items::AdvancementBook;
using items::PlayerStats;
using world::GameMode;

namespace {

template <class T> T roundTrip(const T& msg) {
    const std::vector<std::byte> bytes = net::encodeMessage(net::Message{msg});
    const std::optional<net::Message> decoded = net::decodeMessage(bytes);
    EXPECT_TRUE(decoded.has_value());
    if (!decoded || !std::holds_alternative<T>(*decoded))
        return T{};
    return std::get<T>(*decoded);
}

constexpr std::string_view kBook = R"(# test book
[advancement root]
title = Dante's Cube
text = Punch a tree
icon = oak_log
need = mined.oak_log|mined.birch_log 1

[advancement stone_age]
title = Stone Age
text = Mine stone
parent = root
need = mined.stone 1

[advancement hunter]
parent = root
frame = goal
need = killed.* 3
need = crafted.wooden_sword 1

[advancement secret]
parent = stone_age
frame = challenge
hidden = true
need = max_depth 100
)";

} // namespace

TEST(GameMode, NamesRoundTrip) {
    for (u32 i = 0; i < world::kGameModeCount; ++i) {
        const auto m = static_cast<GameMode>(i);
        EXPECT_EQ(world::parseGameMode(world::gameModeName(m)), m);
        EXPECT_EQ(world::parseGameMode(std::string(1, static_cast<char>('0' + i))), m);
    }
    EXPECT_EQ(world::parseGameMode("SPECTATOR"), GameMode::Spectator);
    EXPECT_EQ(world::parseGameMode("sp"), GameMode::Spectator);
    EXPECT_EQ(world::parseGameMode("c"), GameMode::Creative);
    EXPECT_EQ(world::parseGameMode("s"), GameMode::Survival);
    EXPECT_FALSE(world::parseGameMode("adventure"));
    EXPECT_TRUE(world::canBeHurt(GameMode::Survival));
    EXPECT_FALSE(world::canBeHurt(GameMode::Creative));
    EXPECT_FALSE(world::canBeHurt(GameMode::Spectator));
    EXPECT_TRUE(world::touchesWorld(GameMode::Creative));
    EXPECT_FALSE(world::touchesWorld(GameMode::Spectator));
}

TEST(GameMode, AnnounceAdvancementsIsAGameRule) {
    world::GameRules rules;
    EXPECT_EQ(world::gameRuleValue(rules, "announceAdvancements"), "true");
    EXPECT_TRUE(world::setGameRule(rules, "announceAdvancements", "false"));
    EXPECT_FALSE(rules.announceAdvancements);
}

TEST(Stats, AddRaiseSetAndSumPatterns) {
    PlayerStats s;
    s.add("killed.gloomling", 2);
    s.add("killed.bone_knight");
    s.add("killed_by.gloomling"); // not under the "killed." prefix
    s.add("mined.stone", 5);
    s.raise("max_depth", 40);
    s.raise("max_depth", 12);
    EXPECT_EQ(s.get("max_depth"), 40u);
    EXPECT_EQ(s.sum("killed.*"), 3u);
    EXPECT_EQ(s.sum("mined.stone|killed.gloomling"), 7u);
    EXPECT_EQ(s.sum("mined.dirt"), 0u);
    s.set("mined.stone", 0);
    EXPECT_EQ(s.values().count("mined.stone"), 0u);
    s.add("", 3); // ignored
    EXPECT_EQ(s.values().size(), 4u);
}

TEST(Advancements, ParsesTheBook) {
    AdvancementBook book;
    const auto r = items::parseAdvancements(kBook, book);
    ASSERT_TRUE(r.ok()) << r.errors.front();
    ASSERT_EQ(book.size(), 4u);
    const items::Advancement* hunter = book.find("hunter");
    ASSERT_NE(hunter, nullptr);
    EXPECT_EQ(hunter->title, "hunter"); // defaults to the name
    EXPECT_EQ(hunter->frame, items::AdvancementFrame::Goal);
    ASSERT_EQ(hunter->needs.size(), 2u);
    EXPECT_EQ(hunter->needs[0].stats, "killed.*");
    EXPECT_EQ(hunter->needs[0].amount, 3u);
    EXPECT_TRUE(book.find("secret")->hidden);
    EXPECT_EQ(book.find("root")->icon, "oak_log");
}

TEST(Advancements, ReportsBadLines) {
    AdvancementBook book;
    const auto r = items::parseAdvancements("[advancement a]\nparent = later\n[advancement a]\nframe = epic\n"
                                            "need = mined.stone\nwhat\n[item b]\n",
                                            book);
    EXPECT_GE(r.errors.size(), 5u);
}

TEST(Advancements, EarnsChainsParentsFirst) {
    AdvancementBook book;
    ASSERT_TRUE(items::parseAdvancements(kBook, book).ok());
    PlayerStats s;
    std::vector<std::string> earned;
    EXPECT_TRUE(book.newlyEarned(s, earned).empty());
    s.add("mined.stone");
    // Stone Age's needs hold, but its parent (root) is not earned yet.
    EXPECT_TRUE(book.newlyEarned(s, earned).empty());
    s.add("mined.birch_log");
    auto got = book.newlyEarned(s, earned);
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0]->name, "root");
    EXPECT_EQ(got[1]->name, "stone_age");
    earned = {"root", "stone_age"};
    EXPECT_TRUE(book.newlyEarned(s, earned).empty());
    s.add("killed.gloomling", 3);
    EXPECT_NEAR(AdvancementBook::progress(*book.find("hunter"), s), 0.5f, 1e-6f);
    s.add("crafted.wooden_sword");
    got = book.newlyEarned(s, earned);
    ASSERT_EQ(got.size(), 1u);
    EXPECT_EQ(got[0]->name, "hunter");
}

TEST(Advancements, SavedProgressRoundTrips) {
    items::SavedProgress a;
    a.name = "Dante Alighieri";
    a.mode = GameMode::Spectator;
    a.stats.add("mined.stone", 12);
    a.stats.add("play_time", 9000);
    a.advancements = {"root", "stone_age"};
    items::SavedProgress b;
    b.name = "Virgil";
    const std::vector<items::SavedProgress> all{a, b};
    std::vector<std::string> warnings;
    const auto back = items::decodeSavedProgress(items::encodeSavedProgress(all), &warnings);
    EXPECT_TRUE(warnings.empty());
    EXPECT_EQ(back, all);
    const auto bad = items::decodeSavedProgress("dcprogress 1\nstat x 1\nplayer P\nmode flying\nstat y\nend\n", &warnings);
    ASSERT_EQ(bad.size(), 1u);
    EXPECT_EQ(bad[0].mode, GameMode::Survival);
    EXPECT_EQ(warnings.size(), 3u);
}

TEST(Protocol, ProgressFieldsRoundTrip) {
    net::ServerUpdate u;
    net::ProgressSnapshot p;
    p.player = 2;
    p.hasAdvancements = true;
    p.advancements = {"root", "stone_age"};
    p.hasStats = true;
    p.stats = {{"mined.stone", 12}, {"play_time", 1ull << 40}};
    net::ProgressSnapshot q;
    q.player = 3;
    q.hasStats = true; // empty statistics are still an answer
    u.progress = {p, q};
    net::EntityState e;
    e.kind = net::EntityKind::Player;
    e.mode = static_cast<u8>(GameMode::Spectator);
    u.entities = {e};
    const auto back = roundTrip(u);
    EXPECT_EQ(back.progress, u.progress);
    ASSERT_EQ(back.entities.size(), 1u);
    EXPECT_EQ(back.entities[0].mode, e.mode);

    net::ServerWelcome w;
    w.hardcore = true;
    EXPECT_TRUE(roundTrip(w).hardcore);

    net::ClientCommands c;
    net::PlayerCommand cmd;
    cmd.player = 1;
    cmd.wantStats = true;
    cmd.inventory.op = net::InventoryOp::CreativeTake;
    cmd.inventory.item = 77;
    cmd.inventory.to = 4;
    c.commands = {cmd};
    const auto cb = roundTrip(c);
    ASSERT_EQ(cb.commands.size(), 1u);
    EXPECT_TRUE(cb.commands[0].wantStats);
    EXPECT_EQ(cb.commands[0].inventory.op, net::InventoryOp::CreativeTake);
    EXPECT_EQ(cb.commands[0].inventory.item, 77);
}

TEST(Protocol, RejectsAnUnknownGameMode) {
    net::ServerUpdate u;
    net::EntityState e;
    e.kind = net::EntityKind::Player;
    e.mode = 7;
    u.entities = {e};
    EXPECT_FALSE(net::decodeMessage(net::encodeMessage(net::Message{u})).has_value());
}

TEST(Physics, NoclipFliesThroughBlocks) {
    // A solid wall of blocks everywhere except where the player starts.
    const world::SolidQuery solid = [](ivec3 v) { return v != ivec3(0, 0, 0) && v != ivec3(0, 1, 0); };
    world::MoveState s;
    s.position = vec3(0.5f, 0.0f, 0.5f);
    world::MoveInput in;
    in.move = vec2(0.0f, 1.0f); // forward, -Z
    in.noclip = true;
    for (int i = 0; i < 60; ++i)
        s = world::stepMovement(s, in, solid, 1.0f / 30.0f);
    EXPECT_LT(s.position.z, -2.0f); // went through the wall
    EXPECT_NEAR(s.position.y, 0.0f, 0.01f); // no gravity while flying
    EXPECT_FALSE(s.onGround);
    in.move = vec2(0.0f);
    in.crouch = true; // crouch flies down, through the floor
    for (int i = 0; i < 30; ++i)
        s = world::stepMovement(s, in, solid, 1.0f / 30.0f);
    EXPECT_LT(s.position.y, -1.0f);
    EXPECT_FALSE(s.crouching);

    // Without noclip the same input stops at the wall.
    world::MoveState w;
    w.position = vec3(0.5f, 0.0f, 0.5f);
    world::MoveInput walk;
    walk.move = vec2(0.0f, 1.0f);
    walk.fly = true;
    for (int i = 0; i < 60; ++i)
        w = world::stepMovement(w, walk, solid, 1.0f / 30.0f);
    EXPECT_GT(w.position.z, 0.0f);
}
