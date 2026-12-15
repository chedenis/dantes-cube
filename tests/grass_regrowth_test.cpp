// Grass blocks break into dirt (the grass stays behind, Gentle keeps it),
// bare dirt next to grass grows grass back, and grass covered by a block
// turns to dirt.

#include "blocks.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <span>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

struct GrassSim {
    Game g;
    sim::Sim sim{g.r, [this] {
                     sim::SimConfig c;
                     c.checkBreakTime = false;
                     c.viewRadiusChunks = 2;
                     c.generator.surfaceAmplitude = 0;
                     c.generator.caveDensity = 0.0f;
                     c.content = g.content;
                     return c;
                 }()};
    net::PlayerId p = sim.addPlayer("Dante");
    i32 y = sim.generator().surfaceHeight(0, 0);
    u32 seq = 0;

    sim::TickResult send(net::EditRequest edit = {}, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.selectedSlot = slot;
        return sim.tick(std::span(&c, 1));
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i)
            send();
    }
    world::BlockId at(ivec3 v) const { return sim.world().getBlock(v); }
};

} // namespace

TEST(GrassRegrowth, GrassBlockDropsDirt) {
    Game g;
    EXPECT_EQ(g.content->dropFor(g.b.core.grass).item, g.item("dirt"));
    EXPECT_EQ(items::harvestDrops(*g.content, g.b.core.grass, {}, 1).at(0).item, g.item("dirt"));
}

TEST(GrassRegrowth, GentleKeepsTheGrassBlock) {
    Game g;
    items::ItemStack shovel{g.item("iron_shovel"), 1, 0};
    ASSERT_NE(shovel.item, items::kNoItem);
    ASSERT_TRUE(items::addEnchant(shovel, {static_cast<u8>(items::EnchantId::Gentle), 1}));
    const std::vector<items::ItemStack> drops = items::harvestDrops(*g.content, g.b.core.grass, shovel, 1);
    ASSERT_EQ(drops.size(), 1u);
    EXPECT_EQ(drops[0].item, g.content->items.itemForBlock(g.b.core.grass));
}

TEST(GrassRegrowth, BareDirtBesideGrassGrowsBack) {
    GrassSim s;
    s.run(20);
    ASSERT_EQ(s.at({3, s.y, 0}), s.g.b.core.grass);
    // Break the grass block: dirt drops and the dirt under it is bare.
    ASSERT_FALSE(s.send({net::EditKind::Break, {3, s.y, 0}, {0, 1, 0}, world::kAir}).edits.empty());
    ASSERT_FALSE(s.sim.droppedItems().empty());
    EXPECT_EQ(s.sim.droppedItems()[0].stack.item, s.g.item("dirt"));
    const ivec3 under{3, s.y - 1, 0};
    ASSERT_EQ(s.at(under), s.g.b.core.dirt);
    // Grass all around one block up spreads down into it within 40 s.
    bool regrew = false;
    for (int i = 0; i < 45 * 20 && !regrew; ++i) {
        s.send();
        regrew = s.at(under) == s.g.b.core.grass;
    }
    EXPECT_TRUE(regrew);
}

TEST(GrassRegrowth, CoveredGrassTurnsToDirt) {
    GrassSim s;
    s.run(20);
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("cobblestone"), 1, 0}), 0u);
    const ivec3 ground{4, s.y, 0};
    ASSERT_EQ(s.at(ground), s.g.b.core.grass);
    ASSERT_FALSE(
        s.send({net::EditKind::Place, ground, {0, 1, 0}, s.g.content->items.info(s.g.item("cobblestone")).block}).edits.empty());
    bool died = false;
    for (int i = 0; i < 15 * 20 && !died; ++i) {
        s.send();
        died = s.at(ground) == s.g.b.core.dirt;
    }
    EXPECT_TRUE(died);
}
