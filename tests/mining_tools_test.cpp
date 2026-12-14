// Mining tools: content parsing ([mining], [till], tool keys), break time,
// harvest tiers, wear, the wire and save formats, and the held-item drawing
// (engine/client/src/held_item.cpp).
#include <gtest/gtest.h>

#include <set>

#include "dc/items/content.hpp"
#include "dc/items/player_save.hpp"
#include "dc/items/tools.hpp"
#include "dc/net/protocol.hpp"
#include "held_item.hpp"

using namespace dc;

namespace {

struct Mini {
    world::BlockRegistry r;
    world::BlockId rock, soil, ore;
    items::Content c;
    items::ContentLoadResult load;

    explicit Mini(std::string_view extra = "") {
        world::BlockDesc d = world::BlockDesc::uniform("rock", "rock");
        d.hardness = 2.0f;
        rock = r.add(d);
        soil = r.add(world::BlockDesc::uniform("soil", "soil"));
        world::BlockDesc o = world::BlockDesc::uniform("ore", "ore");
        o.hardness = 3.0f;
        ore = r.add(o);
        std::string text = R"(
[natural]
blocks = rock soil ore
[item stick]
kind = material
[item rock_pick]
kind = tool
tool = pickaxe
tier = stone
speed = 4
durability = 10
[mining pickaxe]
wood = rock
iron = ore
[till]
soil = rock
[recipe stick]
in = soil
out = 2 stick
)";
        text += extra;
        load = items::loadContent(text, r, c);
    }
    items::ItemStack pick() const { return {*c.items.find("rock_pick"), 1, 0}; }
};

} // namespace

TEST(MiningTools, ContentParsesToolsMiningAndTilling) {
    Mini m;
    ASSERT_TRUE(m.load.ok()) << m.load.errors[0];
    const items::ItemDesc& d = m.c.items.info(m.pick().item);
    EXPECT_EQ(d.kind, items::ItemKind::Tool);
    EXPECT_EQ(d.tool.type, items::ToolType::Pickaxe);
    EXPECT_EQ(d.tool.tier, items::kTierStone);
    EXPECT_FLOAT_EQ(d.tool.speed, 4.0f);
    EXPECT_EQ(d.durability, 10);
    EXPECT_EQ(d.maxStack, 1); // worn items never stack
    EXPECT_EQ(m.c.miningFor(m.rock).tool, items::ToolType::Pickaxe);
    EXPECT_EQ(m.c.miningFor(m.rock).minTier, items::kTierWood);
    EXPECT_EQ(m.c.miningFor(m.ore).minTier, items::kTierIron);
    EXPECT_EQ(m.c.miningFor(m.soil).minTier, -1);
    EXPECT_EQ(m.c.tilledFrom(m.soil), m.rock);
    EXPECT_EQ(m.c.tilledFrom(m.rock), world::kInvalidBlock);
}

TEST(MiningTools, BadToolKeysAreErrors) {
    for (const char* bad : {"[item x]\nkind = tool\ntool = spoon\n", "[item x]\ntier = mithril\n",
                            "[item x]\nspeed = -1\n", "[item x]\ndurability = 99999\n", "[mining spoon]\nhand = rock\n",
                            "[mining axe]\nmithril = rock\n"}) {
        Mini m(bad);
        EXPECT_FALSE(m.load.ok()) << bad;
    }
}

TEST(MiningTools, BreakTimeAndHarvest) {
    Mini m;
    const items::ItemStack hand{};
    EXPECT_FLOAT_EQ(items::breakSeconds(m.c, m.r, m.rock, hand), 2.0f * items::kUnharvestablePenalty);
    EXPECT_FLOAT_EQ(items::breakSeconds(m.c, m.r, m.rock, m.pick()), 0.5f);
    EXPECT_FLOAT_EQ(items::breakSeconds(m.c, m.r, m.soil, m.pick()), 1.0f); // not the right tool
    EXPECT_FLOAT_EQ(items::breakSeconds(m.c, m.r, m.ore, m.pick()), 3.0f / 4.0f * items::kUnharvestablePenalty);
    EXPECT_TRUE(items::canHarvest(m.c, m.rock, m.pick()));
    EXPECT_FALSE(items::canHarvest(m.c, m.rock, hand));
    EXPECT_FALSE(items::canHarvest(m.c, m.ore, m.pick())); // needs iron
    EXPECT_TRUE(items::canHarvest(m.c, m.soil, hand));
    EXPECT_TRUE(items::isRightTool(m.c, m.ore, m.pick()));
    EXPECT_EQ(items::toolOf(m.c, {*m.c.items.find("stick"), 1, 0}), nullptr);
}

TEST(MiningTools, WearUsesUpTheTool) {
    Mini m;
    items::ItemStack p = m.pick();
    EXPECT_FLOAT_EQ(items::durabilityLeft(m.c, p), 1.0f);
    for (int i = 0; i < 9; ++i)
        EXPECT_FALSE(items::addWear(m.c, p));
    EXPECT_NEAR(items::durabilityLeft(m.c, p), 0.1f, 1e-5f);
    EXPECT_TRUE(items::addWear(m.c, p));
    items::ItemStack stick{*m.c.items.find("stick"), 5, 0};
    EXPECT_FALSE(items::addWear(m.c, stick)); // no durability: never wears
    EXPECT_EQ(stick.wear, 0);
}

TEST(MiningTools, BlocksNeedingAToolCountOnlyOnceTheToolIsObtainable) {
    // Rock needs a wooden pickaxe and nothing makes one: rock is unobtainable.
    Mini without;
    const auto missing = items::unobtainableBlocks(without.c, without.r);
    EXPECT_NE(std::find(missing.begin(), missing.end(), without.rock), missing.end());
    EXPECT_NE(std::find(missing.begin(), missing.end(), without.ore), missing.end());
    // A craftable stone-tier pick unlocks rock but not the iron-tier ore.
    Mini with("[recipe rock_pick]\nin = 3 stick\nout = rock_pick\n");
    const auto still = items::unobtainableBlocks(with.c, with.r);
    EXPECT_EQ(std::find(still.begin(), still.end(), with.rock), still.end());
    EXPECT_NE(std::find(still.begin(), still.end(), with.ore), still.end());
}

TEST(MiningTools, WearSurvivesTheWireAndTheSave) {
    net::InventorySnapshot inv;
    inv.player = 3;
    inv.slots = {{7, 1, 0, 42}, {2, 9, 0, 0}};
    net::ServerUpdate update;
    update.inventories = {inv};
    auto decoded = net::decodeMessage(net::encodeMessage(update));
    ASSERT_TRUE(decoded);
    const auto& u = std::get<net::ServerUpdate>(*decoded);
    ASSERT_EQ(u.inventories.size(), 1u);
    EXPECT_EQ(u.inventories[0].slots[0].wear, 42);

    net::ClientCommands cmds;
    net::PlayerCommand c;
    c.attack = true;
    cmds.commands = {c};
    auto dc = net::decodeMessage(net::encodeMessage(cmds));
    ASSERT_TRUE(dc);
    EXPECT_TRUE(std::get<net::ClientCommands>(*dc).commands[0].attack);

    Mini m;
    items::SavedPlayer sp;
    sp.name = "Dante";
    sp.inventory.setSlot(2, {m.pick().item, 1, 0, 7});
    const std::string text = items::encodeSavedPlayers(std::span(&sp, 1), m.c.items);
    const auto back = items::decodeSavedPlayers(text, m.c.items);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].inventory.slot(2).wear, 7);
    EXPECT_EQ(back[0].inventory.slot(2).item, m.pick().item);
}

// ---- Held items -------------------------------------------------------------

TEST(HeldItem, SpritesAreSixteenBySixteenWithAHandle) {
    Mini m;
    for (items::ToolType t : {items::ToolType::Pickaxe, items::ToolType::Shovel, items::ToolType::Axe,
                              items::ToolType::Hoe, items::ToolType::Shears}) {
        items::ItemDesc d;
        d.name = "iron_thing";
        d.kind = items::ItemKind::Tool;
        d.tool.type = t;
        const client::HeldSprite s = client::heldItemSprite(d);
        ASSERT_NE(s.pattern, nullptr);
        u32 filled = 0;
        for (std::string_view row : *s.pattern) {
            ASSERT_EQ(row.size(), client::kSpriteSize);
            for (char ch : row) {
                EXPECT_NE(std::string_view(".hmdlsr").find(ch), std::string_view::npos) << ch;
                filled += ch != '.';
            }
        }
        EXPECT_GT(filled, 12u);
    }
    items::ItemDesc sword;
    sword.name = "garnet_sword";
    sword.kind = items::ItemKind::Weapon;
    EXPECT_NE(client::heldItemSprite(sword).pattern, nullptr);
    items::ItemDesc wooden;
    wooden.name = "wooden_axe";
    items::ItemDesc gold;
    gold.name = "golden_axe";
    EXPECT_NE(client::heldItemSprite(wooden).material, client::heldItemSprite(gold).material);
}

TEST(HeldItem, ToolsAreExtrudedSpritesAndBlocksAreCubes) {
    Mini m;
    std::vector<render::WorldQuad> out;
    client::HeldThing tool;
    tool.item = m.pick().item;
    client::appendHeldItem(out, &m.c, m.r, tool, mat4(1.0f), 0.5f, 0x2u);
    EXPECT_GT(out.size(), 40u); // front, back and edges
    for (const render::WorldQuad& q : out) {
        EXPECT_EQ(q.viewMask, 0x2u);
        EXPECT_EQ(q.texture, render::UiTexture::Solid);
        for (const vec3& p : q.pos) // within the item's size around the grip
            EXPECT_LT(glm::length(p), 0.6f);
    }
    out.clear();
    client::HeldThing block;
    block.block = m.rock;
    client::appendHeldItem(out, &m.c, m.r, block, mat4(1.0f), 0.5f, ~0u);
    ASSERT_EQ(out.size(), 6u);
    for (const render::WorldQuad& q : out)
        EXPECT_EQ(q.texture, render::UiTexture::Block);
    out.clear();
    client::appendHeldItem(out, &m.c, m.r, {}, mat4(1.0f), 0.5f, ~0u);
    EXPECT_TRUE(out.empty());
}

TEST(HeldItem, SwingsFollowTheReplicatedCounter) {
    EXPECT_FLOAT_EQ(client::swingCurve(-1.0f), 0.0f);
    EXPECT_FLOAT_EQ(client::swingCurve(0.0f), 0.0f);
    EXPECT_NEAR(client::swingCurve(0.35f), 1.0f, 1e-4f);
    EXPECT_NEAR(client::swingCurve(0.999f), 0.0f, 1e-3f);
    client::SwingTracker t;
    t.observe(5, 3); // first sight: no swing
    EXPECT_LT(t.progress(5), 0.0f);
    t.observe(5, 3);
    EXPECT_LT(t.progress(5), 0.0f);
    t.observe(5, 4 | net::kAnimDrawingBow); // counter changed (the bow bit is not a swing)
    EXPECT_GE(t.progress(5), 0.0f);
    t.update(client::kSwingSeconds * 0.5f);
    EXPECT_NEAR(t.progress(5), 0.5f, 1e-4f);
    t.update(client::kSwingSeconds);
    EXPECT_LT(t.progress(5), 0.0f);
    t.start(1);
    EXPECT_GE(t.progress(1), 0.0f);
}

TEST(HeldItem, FirstPersonItemIsInFrontAndToTheRight) {
    const vec3 eye(10.0f, 70.0f, -4.0f);
    for (f32 yaw : {0.0f, 1.0f, -2.5f}) {
        const mat4 m = client::firstPersonHeldTransform(eye, yaw, 0.2f, -1.0f, 0.0f, 0.0f, false);
        const vec3 grip = vec3(m * vec4(0.0f, 0.0f, 0.0f, 1.0f)) - eye;
        const vec3 fwd(-std::sin(yaw) * std::cos(0.2f), std::sin(0.2f), -std::cos(yaw) * std::cos(0.2f));
        const vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
        EXPECT_GT(glm::dot(grip, fwd), 0.3f);
        EXPECT_GT(glm::dot(grip, right), 0.15f);
        EXPECT_LT(glm::length(grip), 0.8f);
        // Mid swing the item has moved.
        const mat4 s = client::firstPersonHeldTransform(eye, yaw, 0.2f, 0.35f, 0.0f, 0.0f, false);
        EXPECT_GT(glm::length(vec3(s * vec4(0, 0.3f, 0, 1)) - vec3(m * vec4(0, 0.3f, 0, 1))), 0.1f);
    }
    // Third person: in the avatar's right hand, beside the body.
    const mat4 h = client::thirdPersonHeldTransform(vec3(0.0f), 0.0f, 1.8f, -1.0f, false);
    const vec3 hand = vec3(h * vec4(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_GT(hand.x, 0.3f);
    EXPECT_NEAR(hand.y, 0.5f, 0.2f); // the avatar's hands hang low (my_dude.glb)
}
