// Gameplay balance (docs/gameplay-plan.md): block hardness by hand, tool
// speeds, and the tool progression wood -> stone -> iron -> garnet -> hellfire
// worked out from the real content file and block registry.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

#include "blocks.hpp"
#include "dc/items/tools.hpp"
#include "item_content.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    items::ItemStack held(const char* name) const {
        const auto id = content->items.find(name);
        return id ? items::ItemStack{*id, 1, 0, 0} : items::ItemStack{};
    }
    f32 hand(const char* name) const { return items::breakSeconds(*content, r, block(name), {}); }
    f32 with(const char* tool, const char* name) const {
        return items::breakSeconds(*content, r, block(name), held(tool));
    }
};

// Everything a player can get when the best tools they can use are capped at
// `tierCap` (-1: bare hands only): natural blocks they can harvest, then any
// recipe whose inputs and station they have, until nothing new appears.
std::vector<bool> reachable(const Game& g, i32 tierCap) {
    const items::Content& c = *g.content;
    std::vector<bool> have(c.items.size(), false);
    auto best = [&](items::ToolType type) {
        i32 tier = -1;
        for (items::ItemId i = 1; i < c.items.size(); ++i) {
            const items::ItemDesc& d = c.items.info(i);
            if (have[i] && d.tool.type == type && static_cast<i32>(d.tool.tier) <= tierCap)
                tier = std::max(tier, static_cast<i32>(d.tool.tier));
        }
        return tier;
    };
    for (bool changed = true; changed;) {
        changed = false;
        auto give = [&](items::ItemId i) {
            if (i != items::kNoItem && i < have.size() && !have[i])
                have[i] = changed = true;
        };
        for (world::BlockId b : c.natural) {
            const items::MiningRule rule = b < c.mining.size() ? c.mining[b] : items::MiningRule{};
            if (rule.minTier >= 0 && best(rule.tool) < rule.minTier)
                continue;
            give(c.items.dropFor(b).item);
        }
        for (const items::Recipe& rec : c.recipes.all()) {
            const bool inputs = std::all_of(rec.inputs.begin(), rec.inputs.end(),
                                            [&](const items::ItemStack& s) { return s.item < have.size() && have[s.item]; });
            const bool station =
                rec.station.empty() || (rec.stationBlock != world::kInvalidBlock &&
                                        have[std::max<items::ItemId>(c.items.itemForBlock(rec.stationBlock), 0)]);
            if (inputs && station)
                give(rec.output.item);
        }
    }
    return have;
}

} // namespace

// Ches: leaves break faster than dirt, which breaks faster than bark (logs), by hand.
TEST(Progression, BareHandsBreakLeavesThenDirtThenLogs) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    EXPECT_LT(g.hand("oak_leaves"), g.hand("dirt"));
    EXPECT_LT(g.hand("dirt"), g.hand("grass"));
    EXPECT_LT(g.hand("grass"), g.hand("oak_log"));
    EXPECT_LT(g.hand("sand"), g.hand("oak_log"));
    EXPECT_LT(g.hand("oak_log"), g.hand("stone")); // stone needs a pickaxe: slow and no drop by hand
    for (const char* log : {"oak_log", "pine_log", "birch_log", "jungle_log", "acacia_log", "dark_oak_log", "cherry_log"})
        EXPECT_FLOAT_EQ(g.hand(log), 3.0f) << log;
    for (const char* leaves : {"oak_leaves", "pine_needles", "birch_leaves", "cherry_leaves"})
        EXPECT_LT(g.hand(leaves), 0.5f) << leaves;
    // Minecraft-like feel: dirt under a second, a log about three, stone by hand painfully slow.
    EXPECT_LT(g.hand("dirt"), 1.0f);
    EXPECT_GT(g.hand("stone"), 5.0f);
}

TEST(Progression, BetterPickaxesMineFasterAndDeeper) {
    Game g;
    const char* picks[] = {"wooden_pickaxe", "stone_pickaxe", "iron_pickaxe", "garnet_pickaxe", "hellfire_pickaxe"};
    for (usize i = 1; i < std::size(picks); ++i)
        EXPECT_LT(g.with(picks[i], "stone"), g.with(picks[i - 1], "stone")) << picks[i];
    EXPECT_LT(g.with("wooden_pickaxe", "stone"), 1.5f);
    EXPECT_LT(g.with("golden_pickaxe", "stone"), g.with("hellfire_pickaxe", "stone")); // gold: fastest, fragile
    // Obsidian: about ten seconds with a garnet pickaxe, like diamond on obsidian.
    EXPECT_NEAR(g.with("garnet_pickaxe", "obsidian"), 9.4f, 0.5f);
    // Ores get harder with depth.
    EXPECT_LT(g.hand("coal_ore"), g.hand("garnet_ore"));
    EXPECT_LT(g.hand("garnet_ore"), g.hand("hellfire_ore"));
    // An axe is the right tool for logs, a shovel for dirt.
    EXPECT_LT(g.with("wooden_axe", "oak_log"), g.hand("oak_log"));
    EXPECT_LT(g.with("wooden_shovel", "dirt"), g.hand("dirt"));
}

// Each pickaxe tier needs the one before it: start with bare hands and punch a
// tree; wood gives a wooden pickaxe; that mines cobblestone for stone; stone
// mines iron; iron mines gold and garnet; garnet mines obsidian and hellfire.
TEST(Progression, EachPickaxeTierNeedsThePreviousOne) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    auto id = [&](const char* n) { return *g.content->items.find(n); };
    const std::array<const char*, 5> picks = {"wooden_pickaxe", "stone_pickaxe", "iron_pickaxe", "garnet_pickaxe",
                                              "hellfire_pickaxe"};
    for (i32 cap = -1; cap < 5; ++cap) {
        const std::vector<bool> have = reachable(g, cap);
        for (i32 t = 0; t < 5; ++t) {
            const bool expect = t <= cap + 1;
            EXPECT_EQ(have[id(picks[static_cast<usize>(t)])], expect)
                << picks[static_cast<usize>(t)] << " with tools up to tier " << cap;
        }
    }
    // Bare hands alone: logs, planks, sticks and a workbench.
    const std::vector<bool> bare = reachable(g, -1);
    for (const char* n : {"oak_log", "oak_planks", "stick", "workbench", "wooden_pickaxe", "wooden_axe", "wooden_shovel"})
        EXPECT_TRUE(bare[id(n)]) << n;
    EXPECT_FALSE(bare[id("cobblestone")]);
    // With every tier, every tool in the game can be made.
    const std::vector<bool> all = reachable(g, 4);
    for (items::ItemId i = 1; i < g.content->items.size(); ++i) {
        if (g.content->items.info(i).tool.type != items::ToolType::None) {
            EXPECT_TRUE(all[i]) << g.content->items.info(i).name;
        }
    }
}

// The later ores (workstream B): copper and azurite need a stone pickaxe, jade
// an iron one, like Minecraft's copper, lapis and emerald. What they make comes
// with them: copper ingots, lanterns and buckets; azurite and blue dye; jade.
TEST(Progression, LaterOresNeedTheirPickaxes) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    auto id = [&](const char* n) {
        const auto i = g.content->items.find(n);
        EXPECT_TRUE(i.has_value()) << n;
        return i.value_or(items::kNoItem);
    };
    const char* copperAge[] = {"copper_ore", "copper_ingot", "copper_lantern", "copper_bucket",
                               "azurite_ore", "azurite"}; // blue dye also comes from cornflowers
    const std::vector<bool> wood = reachable(g, 0);
    const std::vector<bool> stone = reachable(g, 1);
    const std::vector<bool> iron = reachable(g, 2);
    for (const char* n : copperAge) {
        EXPECT_FALSE(wood[id(n)]) << n << " with only a wooden pickaxe";
        EXPECT_TRUE(stone[id(n)]) << n << " with a stone pickaxe";
    }
    for (const char* n : {"jade_ore", "jade"}) {
        EXPECT_FALSE(stone[id(n)]) << n << " with a stone pickaxe";
        EXPECT_TRUE(iron[id(n)]) << n << " with an iron pickaxe";
    }
    // Ore hardness is Minecraft's x1.5, like iron ore; the right pickaxe is much faster than a fist.
    for (const char* ore : {"copper_ore", "azurite_ore", "jade_ore"}) {
        EXPECT_FLOAT_EQ(g.r.info(g.block(ore)).hardness, g.r.info(g.block("iron_ore")).hardness) << ore;
        EXPECT_LT(g.with("iron_pickaxe", ore), g.hand(ore) / 3.0f) << ore;
    }
    // The copper lantern lights like the iron one.
    EXPECT_EQ(g.r.info(g.block("copper_lantern")).lightEmission, g.r.info(g.block("lantern")).lightEmission);
}
