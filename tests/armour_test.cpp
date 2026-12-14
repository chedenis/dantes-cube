// Armour (docs/armour.md): the damage rules, worn armour slots, the content
// sets and recipes, damage reduction and wear in the sim, saving, drawing on
// the avatar, and the inventory screen's armour column (mouse and pad).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "armor_view.hpp"
#include "blocks.hpp"
#include "combat_hud.hpp"
#include "dc/items/armor.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/player_save.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "render_internal.hpp"

#include <filesystem>

using namespace dc;
using items::ArmorSlot;
using items::ArmorTotals;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    const items::ItemDesc& info(const char* name) const { return content->items.info(item(name)); }
};

constexpr const char* kSets[4][4] = {
    {"leather_cap", "leather_tunic", "leather_trousers", "leather_boots"},
    {"iron_helmet", "iron_chestplate", "iron_leggings", "iron_boots"},
    {"garnet_helmet", "garnet_chestplate", "garnet_leggings", "garnet_boots"},
    {"hellfire_helmet", "hellfire_chestplate", "hellfire_leggings", "hellfire_boots"},
};
constexpr const char* kMaterials[4] = {"leather", "iron_ingot", "garnet", "hellfire_shard"};

items::Inventory wearing(const Game& g, u32 set) {
    items::Inventory inv;
    for (u32 k = 0; k < 4; ++k)
        inv.setSlot(items::kFirstArmorSlot + k, {g.item(kSets[set][k]), 1, 0});
    return inv;
}

} // namespace

// ---- Rules ------------------------------------------------------------------

TEST(ArmourRules, MinecraftDefenseFormula) {
    // No armour: nothing changes.
    EXPECT_FLOAT_EQ(items::armorReducedDamage(6.0f, {}), 6.0f);
    // Full iron (15 points): a 4-damage hit keeps 15 - 16/8 = 13 points -> x0.48.
    EXPECT_NEAR(items::armorReducedDamage(4.0f, {15, 0, 0.0f, 4}), 4.0f * (1.0f - 13.0f / 25.0f), 1e-5f);
    // A huge hit melts the defense down to defense / 5, never below.
    EXPECT_NEAR(items::armorReducedDamage(100.0f, {15, 0, 0.0f, 4}), 100.0f * (1.0f - 3.0f / 25.0f), 1e-3f);
    // Toughness keeps more of it against big hits.
    EXPECT_LT(items::armorReducedDamage(12.0f, {20, 12, 0.0f, 4}), items::armorReducedDamage(12.0f, {20, 0, 0.0f, 4}));
    // Points are capped at 20: at most 80% off.
    EXPECT_NEAR(items::armorReducedDamage(1.0f, {40, 0, 0.0f, 4}), 0.2f, 1e-5f);
}

TEST(ArmourRules, FireProtectionAndWear) {
    EXPECT_FLOAT_EQ(items::fireReducedDamage(10.0f, {}), 10.0f);
    EXPECT_NEAR(items::fireReducedDamage(10.0f, {0, 0, 0.4f, 2}), 6.0f, 1e-5f);
    EXPECT_NEAR(items::fireReducedDamage(10.0f, {0, 0, 5.0f, 4}), 10.0f * (1.0f - items::kMaxFireProtection), 1e-5f);
    EXPECT_EQ(items::armorWearForHit(1.0f), 1);
    EXPECT_EQ(items::armorWearForHit(9.0f), 2);
}

// ---- Worn slots ---------------------------------------------------------------

TEST(ArmourSlots, OnlyTheMatchingPieceGoesIn) {
    Game g;
    const items::ItemRegistry& reg = g.content->items;
    items::Inventory inv;
    inv.setSlot(0, {g.item("iron_helmet"), 1, 0});
    inv.setSlot(1, {g.item("iron_boots"), 1, 0});
    inv.setSlot(2, {g.item("stick"), 5, 0});
    const u32 head = items::armorSlot(ArmorSlot::Head), feet = items::armorSlot(ArmorSlot::Feet);
    EXPECT_FALSE(inv.move(reg, 1, head)); // boots on the head
    EXPECT_FALSE(inv.move(reg, 2, head)); // sticks
    EXPECT_FALSE(inv.moveCount(reg, 2, feet, 1));
    EXPECT_TRUE(inv.move(reg, 0, head));
    EXPECT_EQ(inv.slot(head).item, g.item("iron_helmet"));
    EXPECT_TRUE(inv.slot(0).empty());
    // Swapping a worn helmet with sticks would put sticks on the head.
    EXPECT_FALSE(inv.move(reg, 2, head));
    EXPECT_FALSE(inv.move(reg, head, 2));
    // Taking it off into an empty slot is fine.
    EXPECT_TRUE(inv.move(reg, head, 5));
    EXPECT_TRUE(inv.slot(head).empty());
}

TEST(ArmourSlots, EquipSwapsAndStorageIgnoresWornGear) {
    Game g;
    const items::ItemRegistry& reg = g.content->items;
    items::Inventory inv;
    inv.setSlot(3, {g.item("leather_tunic"), 1, 0});
    EXPECT_TRUE(inv.equip(reg, 3));
    EXPECT_EQ(inv.armor()[1].item, g.item("leather_tunic"));
    inv.setSlot(3, {g.item("iron_chestplate"), 1, 0});
    EXPECT_TRUE(inv.equip(reg, 3)); // swaps: the tunic comes back to slot 3
    EXPECT_EQ(inv.armor()[1].item, g.item("iron_chestplate"));
    EXPECT_EQ(inv.slot(3).item, g.item("leather_tunic"));
    inv.setSlot(4, {g.item("stick"), 1, 0});
    EXPECT_FALSE(inv.equip(reg, 4));
    // Worn gear is not counted, removed or used up by crafting.
    EXPECT_EQ(inv.count(g.item("iron_chestplate")), 0u);
    EXPECT_FALSE(inv.remove(g.item("iron_chestplate"), 1));
}

// ---- Content --------------------------------------------------------------------

TEST(ArmourContent, FourSetsWithMinecraftLikeStats) {
    Game g;
    const u32 totals[4] = {7, 15, 20, 20};
    for (u32 s = 0; s < 4; ++s) {
        u32 def = 0;
        for (u32 k = 0; k < 4; ++k) {
            const items::ItemDesc& d = g.info(kSets[s][k]);
            ASSERT_TRUE(d.isArmor()) << kSets[s][k];
            EXPECT_EQ(d.kind, items::ItemKind::Armor);
            EXPECT_EQ(static_cast<u32>(d.armor.slot), k + 1) << kSets[s][k];
            EXPECT_EQ(d.maxStack, 1);
            EXPECT_GT(d.durability, 0);
            def += d.armor.defense;
        }
        EXPECT_EQ(def, totals[s]) << kMaterials[s];
        EXPECT_EQ(items::wornArmor(g.content->items, wearing(g, s)).defense, totals[s]);
    }
    // Better sets last longer; only hellfire resists fire.
    EXPECT_LT(g.info("leather_tunic").durability, g.info("iron_chestplate").durability);
    EXPECT_LT(g.info("iron_chestplate").durability, g.info("garnet_chestplate").durability);
    EXPECT_LT(g.info("garnet_chestplate").durability, g.info("hellfire_chestplate").durability);
    EXPECT_GT(items::wornArmor(g.content->items, wearing(g, 3)).fireProtection, 0.5f);
    EXPECT_EQ(items::wornArmor(g.content->items, wearing(g, 2)).fireProtection, 0.0f);
}

TEST(ArmourContent, RecipesCostFiveEightSevenFour) {
    Game g;
    const u16 costs[4] = {5, 8, 7, 4};
    for (u32 s = 0; s < 4; ++s)
        for (u32 k = 0; k < 4; ++k) {
            const auto made = g.content->recipes.producing(g.item(kSets[s][k]));
            ASSERT_EQ(made.size(), 1u) << kSets[s][k];
            const items::Recipe& r = g.content->recipes.get(made[0]);
            if (s == 3) {
                // Hellfire: a smithing upgrade of the garnet piece (docs/enchanting.md).
                EXPECT_TRUE(r.smithing) << kSets[s][k];
                ASSERT_EQ(r.inputs.size(), 2u);
                EXPECT_EQ(r.inputs[0].item, g.item(kSets[2][k]));
                EXPECT_EQ(r.inputs[1].item, g.item(kMaterials[s]));
                continue;
            }
            ASSERT_EQ(r.inputs.size(), 1u);
            EXPECT_EQ(r.inputs[0].item, g.item(kMaterials[s])) << kSets[s][k];
            EXPECT_EQ(r.inputs[0].count, costs[k]) << kSets[s][k];
            EXPECT_EQ(r.station, "workbench");
        }
}

TEST(ArmourContent, LeatherComesFromFawnsAndRabbits) {
    Game g;
    const items::LootTable* fawn = g.content->lootFor("fawn");
    const items::LootTable* rabbit = g.content->lootFor("rabbit");
    ASSERT_TRUE(fawn && rabbit);
    auto drops = [&](const items::LootTable* t, const char* name) {
        return std::any_of(t->drops.begin(), t->drops.end(),
                           [&](const items::LootDrop& d) { return d.item == g.item(name); });
    };
    EXPECT_TRUE(drops(fawn, "leather"));
    EXPECT_TRUE(drops(rabbit, "rabbit_hide"));
    const auto fromHide = g.content->recipes.producing(g.item("leather"));
    ASSERT_EQ(fromHide.size(), 1u);
    EXPECT_EQ(g.content->recipes.get(fromHide[0]).inputs[0].item, g.item("rabbit_hide"));
}

TEST(ArmourContent, LoaderRejectsBadArmourKeys) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content c;
    EXPECT_FALSE(items::loadContent("[item hat]\nkind = armor\narmor = hat\n", r, c).ok());
    items::Content c2;
    EXPECT_FALSE(items::loadContent("[item hat]\nkind = armor\narmor = head\ndefense = 999\n", r, c2).ok());
    items::Content c3;
    EXPECT_FALSE(items::loadContent("[item hat]\nkind = armor\narmor = head\nfire_protection = 2\n", r, c3).ok());
    items::Content ok;
    ASSERT_TRUE(items::loadContent("[item hat]\nkind = armor\narmor = head\ndefense = 2\ntoughness = 1\n", r, ok).ok());
    const items::ItemDesc& hat = ok.items.info(ok.items.find("hat").value());
    EXPECT_EQ(hat.armor.slot, ArmorSlot::Head);
    EXPECT_EQ(hat.armor.defense, 2);
    EXPECT_EQ(hat.armor.toughness, 1);
}

TEST(ArmourContent, ArmourChangesTheContentHash) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content a, b;
    ASSERT_TRUE(items::loadContent("[item hat]\nkind = armor\narmor = head\ndefense = 2\n", r, a).ok());
    ASSERT_TRUE(items::loadContent("[item hat]\nkind = armor\narmor = head\ndefense = 3\n", r, b).ok());
    EXPECT_NE(a.hash, b.hash);
}

// ---- Sim --------------------------------------------------------------------------

namespace {

struct Arena {
    Game g;
    sim::Sim sim{g.r, [this] {
                     sim::SimConfig c;
                     c.viewRadiusChunks = 2;
                     c.generator.surfaceAmplitude = 0;
                     c.generator.caveDensity = 0.0f;
                     c.content = g.content;
                     c.spawnCreatures = false;
                     return c;
                 }()};
    net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;

    Arena() {
        for (int i = 0; i < 30; ++i)
            send({});
    }
    sim::TickResult send(net::InventoryRequest req) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.inventory = req;
        return sim.tick(std::span(&c, 1));
    }
    const sim::PlayerInfo& me() const { return *sim.player(p); }
    // Gives and puts on a whole set.
    void wear(u32 set) {
        for (u32 k = 0; k < 4; ++k) {
            sim.give(p, {g.item(kSets[set][k]), 1, 0});
            u32 from = 0;
            while (me().inventory.slot(from).item != g.item(kSets[set][k]))
                ++from;
            send({net::InventoryOp::MoveSlot, 0, 1, static_cast<u8>(from), static_cast<u8>(items::kFirstArmorSlot + k)});
        }
    }
    u32 hurt(u16 amount, creatures::DamageCause cause, u32 times = 1) {
        u32 lost = 0;
        for (u32 i = 0; i < times; ++i) {
            const u16 before = me().health;
            sim.damagePlayer(p, amount, cause);
            lost += before - me().health;
            const_cast<sim::PlayerInfo&>(me()).health = me().maxHealth; // keep them alive
        }
        return lost;
    }
};

} // namespace

TEST(ArmourSim, WornSetCutsHitsAndWears) {
    Arena bare;
    Arena iron;
    iron.wear(1);
    ASSERT_EQ(items::wornArmor(iron.g.content->items, iron.me().inventory).defense, 15u);
    const u32 bareLoss = bare.hurt(4, creatures::DamageCause::Melee, 10);
    const u32 ironLoss = iron.hurt(4, creatures::DamageCause::Melee, 10);
    EXPECT_EQ(bareLoss, 40u);
    // 4 * 0.48 = 1.92 per hit, the fractions carried: 19 over 10 hits.
    EXPECT_EQ(ironLoss, 19u);
    for (u32 k = 0; k < 4; ++k)
        EXPECT_EQ(iron.me().inventory.armor()[k].wear, 10) << k;
    // Falls go straight through armour and do not wear it.
    EXPECT_EQ(iron.hurt(3, creatures::DamageCause::Fall), 3u);
    EXPECT_EQ(iron.me().inventory.armor()[0].wear, 10);
}

TEST(ArmourSim, WornOutPiecesBreak) {
    Arena a;
    a.wear(0);
    const u16 capLife = a.g.info("leather_cap").durability;
    a.hurt(1, creatures::DamageCause::Projectile, capLife);
    EXPECT_TRUE(a.me().inventory.armor()[0].empty()); // the cap wore out first
    EXPECT_FALSE(a.me().inventory.armor()[1].empty());
}

TEST(ArmourSim, HellfireResistsLava) {
    Arena bare;
    Arena hell;
    hell.wear(3);
    EXPECT_EQ(bare.hurt(10, creatures::DamageCause::Lava), 10u);
    EXPECT_EQ(hell.hurt(10, creatures::DamageCause::Lava), 2u); // 80% off for the full set
    Arena garnet;
    garnet.wear(2);
    EXPECT_EQ(garnet.hurt(10, creatures::DamageCause::Lava), 10u);
}

TEST(ArmourSim, PlayerEntitiesShowWornArmour) {
    Arena a;
    a.wear(2);
    const sim::TickResult r = a.send({});
    const auto it = std::find_if(r.entities.begin(), r.entities.end(),
                                 [&](const net::EntityState& e) { return e.kind == net::EntityKind::Player; });
    ASSERT_NE(it, r.entities.end());
    for (u32 k = 0; k < 4; ++k)
        EXPECT_EQ(it->armor[k], a.g.item(kSets[2][k]));
}

TEST(ArmourSave, WornArmourIsSavedAndBadPiecesAreSkipped) {
    Game g;
    items::SavedPlayer p;
    p.name = "Dante";
    p.inventory = wearing(g, 1);
    items::ItemStack worn = p.inventory.slot(items::kFirstArmorSlot);
    worn.wear = 7;
    p.inventory.setSlot(items::kFirstArmorSlot, worn);
    const std::string text = items::encodeSavedPlayers(std::span(&p, 1), g.content->items);
    const auto back = items::decodeSavedPlayers(text, g.content->items);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].inventory, p.inventory);

    std::vector<std::string> warnings;
    const auto bad = items::decodeSavedPlayers("dcplayers 1\nplayer X\nslot 36 iron_boots 1\nend\n",
                                               g.content->items, &warnings);
    ASSERT_EQ(bad.size(), 1u);
    EXPECT_TRUE(bad[0].inventory.slot(36).empty());
    EXPECT_FALSE(warnings.empty());
}

// ---- Drawing on the avatar -------------------------------------------------------

TEST(ArmourView, PiecesFitAroundTheAvatarAndFollowItsPose) {
    Game g;
    for (u32 s = 1; s <= 4; ++s) {
        const auto boxes = client::armorBoxes(static_cast<ArmorSlot>(s));
        ASSERT_FALSE(boxes.empty());
        for (const client::ArmorBox& b : boxes) {
            EXPECT_TRUE(glm::all(glm::lessThan(b.min, b.max)));
            EXPECT_GE(b.min.y, -0.01f);
            EXPECT_LE(b.max.y, 0.95f); // under the topknot
            EXPECT_LE(std::max(std::abs(b.min.x), std::abs(b.max.x)), 0.36f);
        }
    }
    render::ModelInstance pose;
    pose.position = vec3(10.0f, 5.0f, -3.0f);
    std::array<u16, 4> worn{};
    std::vector<render::WorldQuad> quads;
    EXPECT_EQ(client::appendWornArmor(quads, *g.content, worn, pose, 1.8f, ~0u), 0u);
    for (u32 k = 0; k < 4; ++k)
        worn[k] = g.item(kSets[1][k]);
    const usize n = client::appendWornArmor(quads, *g.content, worn, pose, 1.8f, 0b10u);
    EXPECT_GT(n, 40u);
    EXPECT_LT(n, 200u);
    for (const render::WorldQuad& q : quads) {
        EXPECT_EQ(q.viewMask, 0b10u);
        for (const vec3& c : q.pos) {
            EXPECT_NEAR(c.x, 10.0f, 0.7f);
            EXPECT_GE(c.y, 5.0f - 0.05f);
            EXPECT_LE(c.y, 5.0f + 1.8f);
        }
    }
    // Hidden in every view (own body in first person): nothing to draw.
    EXPECT_EQ(client::appendWornArmor(quads, *g.content, worn, pose, 1.8f, 0u), 0u);
}

TEST(ArmourView, BootsStepWithTheFeet) {
    Game g;
    std::array<u16, 4> worn{0, 0, 0, g.item("iron_boots")};
    render::ModelInstance still, walking;
    walking.stepHeight = 0.1f;
    walking.walkPhase = 1.57f;
    std::vector<render::WorldQuad> a, b;
    client::appendWornArmor(a, *g.content, worn, still, 1.8f, ~0u);
    client::appendWornArmor(b, *g.content, worn, walking, 1.8f, ~0u);
    ASSERT_EQ(a.size(), b.size());
    f32 moved = 0.0f;
    for (usize i = 0; i < a.size(); ++i)
        moved = std::max(moved, glm::distance(a[i].pos[0], b[i].pos[0]));
    EXPECT_GT(moved, 0.05f);
}

TEST(ArmourView, ArmourColoursFollowTheMaterial) {
    Game g;
    EXPECT_NE(client::armorColor(g.info("iron_helmet")), client::armorColor(g.info("garnet_helmet")));
    EXPECT_NE(client::armorColor(g.info("leather_cap")), client::armorColor(g.info("hellfire_helmet")));
}

// ---- Inventory screen and HUD -----------------------------------------------------

namespace {

struct Access final : game::InventoryAccess {
    net::InventorySnapshot inv;
    const items::ItemRegistry* reg = nullptr;
    std::vector<std::array<u32, 3>> moves;
    const net::InventorySnapshot* inventory(u32) const override { return &inv; }
    u32 selectedSlot(u32) const override { return 0; }
    void requestCraft(u32, items::RecipeId, u8) override {}
    void requestMoveSlot(u32, u8 from, u8 to, u8 count) override {
        moves.push_back({from, to, count});
        items::Inventory i;
        for (u32 k = 0; k < items::kTotalSlots; ++k)
            i.setSlot(k, {inv.slots[k].item, inv.slots[k].count, inv.slots[k].instance});
        count == 0 ? i.move(*reg, from, to) : i.moveCount(*reg, from, to, count);
        for (u32 k = 0; k < items::kTotalSlots; ++k)
            inv.slots[k] = {i.slot(k).item, i.slot(k).count, i.slot(k).instance};
    }
    void requestDrop(u32, u8, u8) override {}
};

struct Screen {
    Game g;
    Access access;
    game::InventoryUi ui{access, *g.content, g.r, 1};
    Screen() {
        access.inv.slots.resize(items::kTotalSlots);
        access.reg = &g.content->items;
        open();
    }
    platform::InputSnapshot input(platform::DeviceKind dev) {
        platform::InputSnapshot in;
        in.connected = true;
        in.device = dev;
        return in;
    }
    void press(platform::Action a, platform::DeviceKind dev, bool shift = false) {
        platform::InputSnapshot in = input(dev);
        in.pressed[static_cast<usize>(a)] = in.down[static_cast<usize>(a)] = true;
        if (shift)
            in.down[static_cast<usize>(platform::Action::Crouch)] = true;
        ui.handleInput(0, in, 0.016f);
    }
    void open() {
        press(platform::Action::Inventory, platform::DeviceKind::Gamepad);
        frame();
    }
    void step(vec2 move) {
        platform::InputSnapshot in = input(platform::DeviceKind::Gamepad);
        in.move = move;
        ui.handleInput(0, in, 0.016f);
        in.move = vec2(0.0f);
        ui.handleInput(0, in, 0.016f);
    }
    void click(u32 slot, bool shift = false) {
        platform::InputSnapshot in = input(platform::DeviceKind::KeyboardMouse);
        in.hasCursor = true;
        in.cursor = ui.slotCentre(0, slot);
        in.pressed[static_cast<usize>(platform::Action::Break)] = in.down[static_cast<usize>(platform::Action::Break)] = true;
        if (shift)
            in.down[static_cast<usize>(platform::Action::Crouch)] = true;
        ui.handleInput(0, in, 0.016f);
        frame();
    }
    std::vector<render::UiQuad> frame() {
        std::vector<render::UiQuad> q;
        ui.build({1600, 900}, 0.016f, q);
        return q;
    }
    void put(u32 slot, const char* n) { access.inv.slots[slot] = {g.item(n), 1, 0}; }
};

} // namespace

TEST(ArmourUi, MouseDragsAPieceOntoItsSlotOnly) {
    Screen s;
    s.put(9, "iron_boots");
    s.click(9);                                     // pick up
    s.click(items::armorSlot(ArmorSlot::Head));     // wrong slot: refused, still held
    EXPECT_TRUE(s.access.moves.empty());
    EXPECT_EQ(s.ui.cursor(0).heldSlot, 9);
    s.click(items::armorSlot(ArmorSlot::Feet));
    ASSERT_EQ(s.access.moves.size(), 1u);
    EXPECT_EQ(s.access.inv.slots[items::armorSlot(ArmorSlot::Feet)].item, s.g.item("iron_boots"));
    // Shift-click takes it off into the backpack.
    s.click(items::armorSlot(ArmorSlot::Feet), true);
    EXPECT_EQ(s.access.inv.slots[items::armorSlot(ArmorSlot::Feet)].count, 0);
    EXPECT_EQ(s.access.inv.slots[9].item, s.g.item("iron_boots"));
    // Shift-click on a piece in the backpack puts it on.
    s.click(9, true);
    EXPECT_EQ(s.access.inv.slots[items::armorSlot(ArmorSlot::Feet)].item, s.g.item("iron_boots"));
}

TEST(ArmourUi, PadReachesTheArmourColumnAndYEquips) {
    Screen s;
    s.put(0, "garnet_helmet");
    // Opened on the hotbar's first slot: Y (quick move) puts the helmet on.
    s.press(platform::Action::Inventory, platform::DeviceKind::Gamepad);
    EXPECT_EQ(s.access.inv.slots[items::armorSlot(ArmorSlot::Head)].item, s.g.item("garnet_helmet"));
    // Left from column 0 enters the armour column on the same row (hotbar row = feet).
    s.step(vec2(-1.0f, 0.0f));
    EXPECT_EQ(s.ui.cursor(0).slot, items::armorSlot(ArmorSlot::Feet));
    s.step(vec2(0.0f, 1.0f)); // up wraps by rows: feet -> legs
    EXPECT_EQ(s.ui.cursor(0).slot, items::armorSlot(ArmorSlot::Legs));
    s.step(vec2(0.0f, 1.0f));
    s.step(vec2(0.0f, 1.0f));
    EXPECT_EQ(s.ui.cursor(0).slot, items::armorSlot(ArmorSlot::Head));
    s.step(vec2(1.0f, 0.0f)); // back into the grid
    EXPECT_FALSE(items::isArmorSlot(s.ui.cursor(0).slot));
}

TEST(ArmourUi, ArmourSlotsAreDrawnBesideTheGrid) {
    Screen s;
    for (u32 k = 0; k < 4; ++k) {
        const vec2 a = s.ui.slotCentre(0, items::kFirstArmorSlot + k);
        EXPECT_LT(a.x, s.ui.slotCentre(0, 9).x) << k; // left of the backpack
        if (k > 0) {
            EXPECT_GT(a.y, s.ui.slotCentre(0, items::kFirstArmorSlot + k - 1).y);
        }
    }
}

TEST(ArmourHud, ShieldsOnlyWhileWearingArmour) {
    Game g;
    net::InventorySnapshot snap;
    snap.slots.resize(items::kTotalSlots);
    EXPECT_EQ(game::wornArmorPoints(*g.content, &snap), 0u);
    for (u32 k = 0; k < 4; ++k)
        snap.slots[items::kFirstArmorSlot + k] = {g.item(kSets[1][k]), 1, 0, 0};
    EXPECT_EQ(game::wornArmorPoints(*g.content, &snap), 15u);

    client::PlayerStatus st;
    st.health = st.maxHealth = 20;
    const bool hidden[1] = {false};
    game::CombatHud hud;
    std::vector<render::UiQuad> without, with;
    hud.build({1600, 900}, 0.016f, std::span(&st, 1), hidden, without);
    const u32 points[1] = {15};
    hud.build({1600, 900}, 0.016f, std::span(&st, 1), hidden, with, points);
    EXPECT_GT(with.size(), without.size() + 100u); // ten shields of pixels
}

// With a Vulkan device: the open screen with armour worn, written to
// <tmp>/dc_armour_ui/inventory.png for reviews.
TEST(ArmourUi, RendersTheArmourColumn) {
    Screen s;
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    ASSERT_TRUE(r->loadBlockTextures(game::textureLayerNames(s.g.r, s.g.content.get()), DC_BLOCK_TEXTURE_DIR));
    s.put(items::armorSlot(ArmorSlot::Head), "iron_helmet");
    s.put(items::armorSlot(ArmorSlot::Chest), "garnet_chestplate");
    s.put(items::armorSlot(ArmorSlot::Feet), "leather_boots");
    s.put(9, "hellfire_leggings");
    s.put(10, "leather_tunic");
    s.put(11, "iron_boots");
    s.access.inv.slots[12] = {s.g.item("leather"), 9, 0};
    s.access.inv.slots[13] = {s.g.item("rabbit_hide"), 3, 0};
    s.access.inv.slots[0] = {s.g.item("iron_ingot"), 24, 0};
    s.put(1, "iron_sword");
    s.step(vec2(-1.0f, 0.0f)); // pad frame on the boots, details show their stats
    std::vector<render::UiQuad> quads;
    s.ui.build({d.width, d.height}, 0.016f, quads);
    r->setUiQuads(quads);
    render::View v;
    v.drawCrosshair = false;
    r->render(std::span(&v, 1));
    std::vector<u8> px;
    uvec2 size;
    ASSERT_TRUE(r->readback(px, size));
    const auto dir = std::filesystem::temp_directory_path() / "dc_armour_ui";
    std::filesystem::create_directories(dir);
    EXPECT_TRUE(render::writePng(dir / "inventory.png", size.x, size.y, px));
}
