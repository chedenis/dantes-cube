// Difficulty, game rules, chat on the wire and command parsing (workstream Q1).
#include <gtest/gtest.h>

#include "dc/net/protocol.hpp"
#include "dc/sim/commands.hpp"
#include "dc/world/rules.hpp"

using namespace dc;
using world::Difficulty;

TEST(Rules, DifficultyNamesRoundTrip) {
    for (u32 i = 0; i < world::kDifficultyCount; ++i) {
        const auto d = static_cast<Difficulty>(i);
        EXPECT_EQ(world::parseDifficulty(world::difficultyName(d)), d);
    }
    EXPECT_EQ(world::parseDifficulty("HARD"), Difficulty::Hard);
    EXPECT_EQ(world::parseDifficulty("p"), Difficulty::Peaceful);
    EXPECT_EQ(world::parseDifficulty("1"), Difficulty::Easy);
    EXPECT_FALSE(world::parseDifficulty("nightmare"));
}

TEST(Rules, MonsterDamageScales) {
    EXPECT_EQ(world::monsterDamage(Difficulty::Peaceful, 6), 0);
    EXPECT_EQ(world::monsterDamage(Difficulty::Easy, 6), 4);
    EXPECT_EQ(world::monsterDamage(Difficulty::Easy, 1), 1);
    EXPECT_EQ(world::monsterDamage(Difficulty::Normal, 6), 6);
    EXPECT_EQ(world::monsterDamage(Difficulty::Hard, 6), 9);
    EXPECT_FALSE(world::monstersAllowed(Difficulty::Peaceful));
    EXPECT_TRUE(world::monstersAllowed(Difficulty::Easy));
    EXPECT_EQ(world::starvationFloor(Difficulty::Easy), 10);
    EXPECT_EQ(world::starvationFloor(Difficulty::Hard), 0);
    EXPECT_EQ(world::hungerDrainScale(Difficulty::Peaceful), 0.0f);
}

TEST(Rules, GameRulesByName) {
    world::GameRules r;
    EXPECT_EQ(world::gameRuleValue(r, "keepInventory"), "false");
    EXPECT_TRUE(world::setGameRule(r, "keepinventory", "true"));
    EXPECT_TRUE(r.keepInventory);
    EXPECT_TRUE(world::setGameRule(r, "randomTickSpeed", "10"));
    EXPECT_EQ(r.randomTickSpeed, 10);
    EXPECT_FALSE(world::setGameRule(r, "randomTickSpeed", "-1"));
    EXPECT_FALSE(world::setGameRule(r, "doMobSpawning", "maybe"));
    EXPECT_FALSE(world::setGameRule(r, "noSuchRule", "true"));
    EXPECT_EQ(r.randomTickSpeed, 10);
    for (std::string_view name : world::gameRuleNames())
        EXPECT_TRUE(world::gameRuleValue(r, name)) << name;
}

TEST(Rules, ChatRoundTripsOnTheWire) {
    net::PlayerCommand c;
    c.player = 3;
    c.sequence = 9;
    c.chat = "/give Ches oak_log 4";
    net::ClientCommands cmds;
    cmds.commands.push_back(c);
    cmds.commands.push_back(net::PlayerCommand{}); // no chat
    const auto decoded = net::decodeMessage(net::encodeMessage(cmds));
    ASSERT_TRUE(decoded);
    const auto& back = std::get<net::ClientCommands>(*decoded);
    ASSERT_EQ(back.commands.size(), 2u);
    EXPECT_EQ(back.commands[0].chat, c.chat);
    EXPECT_TRUE(back.commands[1].chat.empty());

    net::ServerUpdate u;
    u.chat.push_back({net::ChatKind::Chat, 3, net::kInvalidPlayer, "Ches", "hello"});
    u.chat.push_back({net::ChatKind::Error, net::kInvalidPlayer, 3, "", "Unknown command"});
    const auto du = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(du);
    EXPECT_EQ(std::get<net::ServerUpdate>(*du).chat, u.chat);
}

TEST(Rules, SanitizeChat) {
    EXPECT_EQ(net::sanitizeChat("  hi\tthere\n "), "hithere");
    EXPECT_EQ(net::sanitizeChat(std::string(400, 'a')).size(), net::kMaxChatChars);
    EXPECT_EQ(net::sanitizeChat("   "), "");
}

TEST(Commands, SplitsWordsAndQuotes) {
    const auto w = sim::splitCommandWords("  tp \"Big Bob\"  ~ ~2 -5 ");
    ASSERT_EQ(w.size(), 5u);
    EXPECT_EQ(w[0], "tp");
    EXPECT_EQ(w[1], "Big Bob");
    EXPECT_EQ(w[4], "-5");
}

TEST(Commands, Coordinates) {
    EXPECT_EQ(sim::parseCoordinate("~", 4.5f), 4.5f);
    EXPECT_EQ(sim::parseCoordinate("~-2", 4.5f), 2.5f);
    EXPECT_EQ(sim::parseCoordinate("10.5", 4.5f), 10.5f);
    EXPECT_FALSE(sim::parseCoordinate("x", 0.0f));
    EXPECT_FALSE(sim::parseCoordinate("~1e30", 0.0f));
    EXPECT_EQ(sim::parseInteger("+7"), 7);
    EXPECT_FALSE(sim::parseInteger("7a"));
}

TEST(Commands, RegistryFindsAliases) {
    sim::CommandRegistry reg;
    reg.add({"msg", "/msg <player> <text>", "Whisper", false, {"tell", "w"}}, [](sim::CommandContext&) {});
    reg.add({"Give", "/give", "Give items", true, {}}, [](sim::CommandContext&) {});
    EXPECT_EQ(reg.find("TELL")->name, "msg");
    EXPECT_EQ(reg.find("give")->name, "give");
    EXPECT_TRUE(reg.handler("w"));
    EXPECT_FALSE(reg.find("nope"));
    ASSERT_EQ(reg.list().size(), 2u);
    EXPECT_EQ(reg.list()[0]->name, "give");
}
