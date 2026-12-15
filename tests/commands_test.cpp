// Chat, commands, difficulty and game rules in the sim (workstream Q1).

#include "blocks.hpp"
#include "chat_ui.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

sim::SimConfig flatConfig(const Game& g, bool cheats, std::filesystem::path save = {}) {
    sim::SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.content = g.content;
    c.spawnCreatures = false;
    c.cheats = cheats;
    c.saveDir = std::move(save);
    return c;
}

struct World {
    Game g;
    sim::Sim sim;
    net::PlayerId a, b;
    std::vector<net::ChatMessage> heard; // everything the server said, in order
    u32 seqA = 0, seqB = 0;

    explicit World(bool cheats = true) : sim(g.r, flatConfig(g, cheats)) {
        a = sim.addPlayer("Dante");
        b = sim.addPlayer("Beatrice");
        for (int i = 0; i < 20; ++i)
            tick();
        heard.clear();
    }
    sim::TickResult tick(std::string chatA = {}) {
        net::PlayerCommand cmds[2];
        cmds[0].player = a;
        cmds[0].sequence = ++seqA;
        cmds[0].chat = std::move(chatA);
        cmds[1].player = b;
        cmds[1].sequence = ++seqB;
        sim::TickResult r = sim.tick(cmds);
        heard.insert(heard.end(), r.chat.begin(), r.chat.end());
        return r;
    }
    // Lines addressed to `who` (or everyone) with this kind.
    std::vector<std::string> lines(net::ChatKind kind, net::PlayerId who = net::kInvalidPlayer) const {
        std::vector<std::string> out;
        for (const net::ChatMessage& m : heard)
            if (m.kind == kind && (who == net::kInvalidPlayer || m.to == who || m.to == net::kInvalidPlayer))
                out.push_back(m.text);
        return out;
    }
    u32 count(net::PlayerId p, const char* item) const {
        u32 n = 0;
        for (const items::ItemStack& st : sim.player(p)->inventory.slots())
            if (st.item == g.item(item))
                n += st.count;
        return n;
    }
};

} // namespace

TEST(Chat, PlainLinesGoToEveryone) {
    World w;
    w.tick("  hello\tworld  ");
    ASSERT_EQ(w.heard.size(), 1u);
    EXPECT_EQ(w.heard[0].kind, net::ChatKind::Chat);
    EXPECT_EQ(w.heard[0].from, w.a);
    EXPECT_EQ(w.heard[0].to, net::kInvalidPlayer);
    EXPECT_EQ(w.heard[0].fromName, "Dante");
    EXPECT_EQ(w.heard[0].text, "helloworld");
}

TEST(Chat, JoinAndLeaveAreAnnounced) {
    World w;
    const net::PlayerId c = w.sim.addPlayer("Virgil");
    w.tick();
    w.sim.removePlayer(c);
    w.tick();
    const auto sys = w.lines(net::ChatKind::System);
    ASSERT_EQ(sys.size(), 2u);
    EXPECT_EQ(sys[0], "Virgil joined the game");
    EXPECT_EQ(sys[1], "Virgil left the game");
}

TEST(Chat, WhisperReachesOnlyTheTarget) {
    World w;
    w.tick("/msg beatrice meet me at the well");
    ASSERT_EQ(w.heard.size(), 2u);
    EXPECT_EQ(w.heard[0].kind, net::ChatKind::Whisper);
    EXPECT_EQ(w.heard[0].to, w.b);
    EXPECT_EQ(w.heard[0].text, "meet me at the well");
    EXPECT_EQ(w.heard[1].kind, net::ChatKind::Feedback);
    EXPECT_EQ(w.heard[1].to, w.a);
}

TEST(Commands, UnknownCommandIsAnErrorToTheSender) {
    World w;
    w.tick("/fly");
    ASSERT_EQ(w.heard.size(), 1u);
    EXPECT_EQ(w.heard[0].kind, net::ChatKind::Error);
    EXPECT_EQ(w.heard[0].to, w.a);
}

TEST(Commands, CheatsOffBlocksCheatCommandsButNotTheConsole) {
    World w(false);
    w.tick("/give oak_log 3");
    EXPECT_EQ(w.count(w.a, "oak_log"), 0u);
    ASSERT_FALSE(w.lines(net::ChatKind::Error, w.a).empty());
    // /help hides cheat commands; /difficulty can still be read.
    EXPECT_TRUE(w.sim.runCommand(w.a, "/difficulty").ok);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/difficulty hard").ok);
    const sim::CommandResult help = w.sim.runCommand(w.a, "help");
    ASSERT_FALSE(help.replies.empty());
    EXPECT_EQ(help.replies[0].find("/give"), std::string::npos);
    // The server console always may.
    EXPECT_TRUE(w.sim.runCommand(net::kInvalidPlayer, "give Dante oak_log 3").ok);
    EXPECT_EQ(w.count(w.a, "oak_log"), 3u);
}

TEST(Commands, GiveToSelfOthersAndEveryone) {
    World w;
    EXPECT_TRUE(w.sim.runCommand(w.a, "/give torch 70").ok); // more than one stack
    EXPECT_EQ(w.count(w.a, "torch"), 70u);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/give Beatrice oak_log").ok);
    EXPECT_EQ(w.count(w.b, "oak_log"), 1u);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/give @a cobblestone 2").ok);
    EXPECT_EQ(w.count(w.a, "cobblestone"), 2u);
    EXPECT_EQ(w.count(w.b, "cobblestone"), 2u);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/give unobtainium").ok);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/give torch 0").ok);
}

TEST(Commands, TeleportAbsoluteRelativeAndToPlayer) {
    World w;
    EXPECT_TRUE(w.sim.runCommand(w.a, "/tp 10 20 -30").ok);
    EXPECT_EQ(w.sim.player(w.a)->move.position, vec3(10.0f, 20.0f, -30.0f));
    EXPECT_TRUE(w.sim.runCommand(w.a, "/tp ~1 ~ ~-2.5").ok);
    EXPECT_EQ(w.sim.player(w.a)->move.position, vec3(11.0f, 20.0f, -32.5f));
    EXPECT_TRUE(w.sim.runCommand(w.a, "/tp Beatrice Dante").ok);
    EXPECT_EQ(w.sim.player(w.b)->move.position, vec3(11.0f, 20.0f, -32.5f));
    EXPECT_FALSE(w.sim.runCommand(w.a, "/tp nobody").ok);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/tp 1 x 2").ok);
}

TEST(Commands, KillAndKeepInventory) {
    World w;
    w.sim.runCommand(w.a, "/give oak_log 5");
    const vec3 where = w.sim.player(w.a)->move.position;
    EXPECT_TRUE(w.sim.runCommand(w.a, "/kill").ok);
    EXPECT_EQ(w.sim.player(w.a)->deaths, 1u);
    EXPECT_EQ(w.count(w.a, "oak_log"), 0u); // keepInventory is off: it spilled
    const auto dropped = w.sim.droppedItems();
    ASSERT_EQ(dropped.size(), 1u);
    EXPECT_LT(glm::distance(dropped[0].position, where), 2.0f);
    w.tick();
    EXPECT_FALSE(w.lines(net::ChatKind::System).empty());

    EXPECT_TRUE(w.sim.runCommand(w.a, "/gamerule keepInventory true").ok);
    EXPECT_TRUE(w.sim.rules().keepInventory);
    w.sim.runCommand(w.a, "/give torch 4");
    w.sim.runCommand(w.a, "/kill");
    EXPECT_EQ(w.count(w.a, "torch"), 4u);
}

TEST(Commands, ClearRemovesItems) {
    World w;
    w.sim.runCommand(w.a, "/give torch 4");
    w.sim.runCommand(w.a, "/give oak_log 2");
    EXPECT_TRUE(w.sim.runCommand(w.a, "/clear @s torch").ok);
    EXPECT_EQ(w.count(w.a, "torch"), 0u);
    EXPECT_EQ(w.count(w.a, "oak_log"), 2u);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/clear").ok);
    EXPECT_EQ(w.count(w.a, "oak_log"), 0u);
}

TEST(Commands, GameRuleQueryAndBadValues) {
    World w;
    const sim::CommandResult q = w.sim.runCommand(w.a, "/gamerule doTileDrops");
    ASSERT_TRUE(q.ok);
    EXPECT_EQ(q.replies[0], "doTileDrops is true");
    EXPECT_FALSE(w.sim.runCommand(w.a, "/gamerule doTileDrops sometimes").ok);
    EXPECT_FALSE(w.sim.runCommand(w.a, "/gamerule flying true").ok);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/gamerule pvp on").ok);
    EXPECT_TRUE(w.sim.config().pvp); // combat follows the rule
}

TEST(Commands, ModulesCanAddCommands) {
    World w;
    int calls = 0;
    w.sim.commands().add({"ping", "/ping", "Answers pong", false, {}}, [&](sim::CommandContext& c) {
        ++calls;
        c.reply("pong " + std::string(c.rest));
    });
    const sim::CommandResult r = w.sim.runCommand(w.a, "/PING  a b");
    EXPECT_EQ(calls, 1);
    ASSERT_EQ(r.replies.size(), 1u);
    EXPECT_EQ(r.replies[0], "pong a b");
}

TEST(Difficulty, ScalesMonsterDamage) {
    World w;
    const auto hurt = [&](world::Difficulty d) {
        w.sim.setDifficulty(d);
        sim::PlayerInfo before = *w.sim.player(w.a);
        w.sim.runCommand(net::kInvalidPlayer, "/kill Dante"); // full health
        for (int i = 0; i < 30; ++i)
            w.tick(); // hurt immunity wears off
        w.sim.damagePlayer(w.a, 6, creatures::DamageCause::Creature);
        (void)before;
        return static_cast<int>(w.sim.player(w.a)->maxHealth - w.sim.player(w.a)->health);
    };
    EXPECT_EQ(hurt(world::Difficulty::Easy), 4);
    EXPECT_EQ(hurt(world::Difficulty::Normal), 6);
    EXPECT_EQ(hurt(world::Difficulty::Hard), 9);
}

TEST(Difficulty, PeacefulRemovesMonstersStopsTheirSpawningAndHeals) {
    World w;
    const auto gloom = w.sim.creatureSystem().catalog().find("gloomling");
    const auto rabbit = w.sim.creatureSystem().catalog().find("rabbit");
    ASSERT_TRUE(gloom && rabbit);
    const vec3 at = w.sim.player(w.a)->move.position + vec3(4.0f, 0.0f, 0.0f);
    const net::EntityId m = w.sim.creatureSystem().spawn(*gloom, at);
    const net::EntityId r = w.sim.creatureSystem().spawn(*rabbit, at);
    w.sim.damagePlayer(w.a, 5, creatures::DamageCause::Generic);
    w.sim.setDifficulty(world::Difficulty::Peaceful);
    EXPECT_EQ(w.sim.creatureSystem().spawnCaps()[static_cast<usize>(creatures::SpawnCategory::Monster)], 0);
    for (int i = 0; i < 30 * 3; ++i)
        w.tick();
    EXPECT_FALSE(w.sim.creatureSystem().info(m));
    EXPECT_TRUE(w.sim.creatureSystem().info(r));
    EXPECT_GT(w.sim.player(w.a)->health, 15); // healed at least one point
    EXPECT_FALSE(w.sim.runCommand(w.a, "/summon gloomling").ok);
    EXPECT_TRUE(w.sim.runCommand(w.a, "/summon rabbit").ok);
    const auto sys = w.lines(net::ChatKind::System);
    EXPECT_NE(std::find(sys.begin(), sys.end(), "The difficulty is now peaceful"), sys.end());
}

TEST(Difficulty, RulesAndDifficultySurviveASave) {
    const auto dir = std::filesystem::temp_directory_path() / "dc_rules_save_test";
    std::filesystem::remove_all(dir);
    Game g;
    {
        sim::Sim s(g.r, flatConfig(g, true, dir));
        s.runCommand(net::kInvalidPlayer, "difficulty hard");
        s.runCommand(net::kInvalidPlayer, "gamerule keepInventory true");
        s.runCommand(net::kInvalidPlayer, "gamerule randomTickSpeed 10");
        ASSERT_TRUE(s.save());
    }
    {
        sim::Sim s(g.r, flatConfig(g, false, dir)); // the saved world wins over the config
        EXPECT_EQ(s.difficulty(), world::Difficulty::Hard);
        EXPECT_TRUE(s.rules().keepInventory);
        EXPECT_EQ(s.rules().randomTickSpeed, 10);
        EXPECT_TRUE(s.cheatsAllowed());
    }
    std::filesystem::remove_all(dir);
}

namespace {

struct FakeChat final : game::ChatAccess {
    std::vector<std::pair<u32, std::string>> sent;
    std::vector<net::ChatMessage> incoming;
    void sendChat(u32 local, std::string text) override { sent.emplace_back(local, std::move(text)); }
    std::vector<net::ChatMessage> takeChat(u32) override { return std::exchange(incoming, {}); }
};

platform::InputSnapshot keyboard() {
    platform::InputSnapshot in;
    in.connected = true;
    in.device = platform::DeviceKind::KeyboardMouse;
    return in;
}
platform::InputSnapshot pressing(platform::Action a) {
    platform::InputSnapshot in = keyboard();
    in.pressed.set(static_cast<usize>(a));
    in.down.set(static_cast<usize>(a));
    return in;
}

} // namespace

TEST(ChatUi, OpensTypesSendsAndBlocksOtherInput) {
    FakeChat fake;
    game::ChatUi ui(fake, 1);
    platform::InputSnapshot in = pressing(platform::Action::Command);
    ui.handleInput(0, in, "/", {});
    EXPECT_TRUE(ui.isOpen(0));
    EXPECT_EQ(ui.draft(0), "/"); // the opening key's character is not typed twice
    EXPECT_FALSE(in.wasPressed(platform::Action::Command));

    in = pressing(platform::Action::Jump);
    in.move = vec2(0.0f, 1.0f);
    ui.handleInput(0, in, "givx\be torch", {});
    EXPECT_EQ(ui.draft(0), "/give torch");
    EXPECT_FALSE(in.isDown(platform::Action::Jump)); // typing a space does not jump
    EXPECT_EQ(in.move, vec2(0.0f));

    in = keyboard();
    ui.handleInput(0, in, "\n", {});
    EXPECT_FALSE(ui.isOpen(0));
    ASSERT_EQ(fake.sent.size(), 1u);
    EXPECT_EQ(fake.sent[0].second, "/give torch");

    // Up brings the last line back; Esc closes without sending.
    in = pressing(platform::Action::Chat);
    ui.handleInput(0, in, "", {});
    in = keyboard();
    ui.handleInput(0, in, "", {platform::ControlKind::Key, 82});
    EXPECT_EQ(ui.draft(0), "/give torch");
    in = pressing(platform::Action::Pause);
    ui.handleInput(0, in, "", {});
    EXPECT_FALSE(ui.isOpen(0));
    EXPECT_FALSE(in.wasPressed(platform::Action::Pause)); // Esc does not also open the pause menu
    EXPECT_EQ(fake.sent.size(), 1u);
}

TEST(ChatUi, GamepadPlayersOnlyRead) {
    FakeChat fake;
    game::ChatUi ui(fake, 2);
    platform::InputSnapshot in = pressing(platform::Action::Chat);
    in.device = platform::DeviceKind::Gamepad;
    ui.handleInput(1, in, "", {});
    EXPECT_FALSE(ui.isOpen(1));
    fake.incoming.push_back({net::ChatKind::Chat, 1, 0, "Dante", "hi"});
    ui.update(0.016f);
    EXPECT_EQ(ui.history(0).size(), 1u); // FakeChat hands its queue to whoever asks first
}

TEST(ChatUi, FormatsAndWrapsLines) {
    EXPECT_EQ(game::formatChat({net::ChatKind::Chat, 1, 0, "Dante", "hi"}).text, "<Dante> hi");
    EXPECT_EQ(game::formatChat({net::ChatKind::Emote, 1, 0, "Dante", "waves"}).text, "* Dante waves");
    EXPECT_EQ(game::formatChat({net::ChatKind::Whisper, 1, 2, "Dante", "psst"}).text, "Dante whispers: psst");
    const auto lines = game::wrapChat("the quick brown fox jumps over the lazy dog", 12);
    ASSERT_GE(lines.size(), 4u);
    for (const std::string& l : lines)
        EXPECT_LE(l.size(), 12u);
    EXPECT_EQ(lines[0], "the quick");

    FakeChat fake;
    game::ChatUi ui(fake, 1);
    fake.incoming.push_back({net::ChatKind::System, 0, 0, "", "Dante joined the game"});
    ui.update(0.0f);
    std::vector<render::UiQuad> quads;
    ui.build(uvec2(1280, 720), quads);
    EXPECT_FALSE(quads.empty());
    ui.update(game::ChatUi::kShowSeconds + 1.0f); // faded away while closed
    quads.clear();
    ui.build(uvec2(1280, 720), quads);
    EXPECT_TRUE(quads.empty());
}
