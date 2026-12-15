// Station screens (enchanting table, anvil, grindstone, smithing table) and
// the experience bar, driven through a fake InventoryAccess.
#include <gtest/gtest.h>

#include <filesystem>

#include "blocks.hpp"
#include "combat_hud.hpp"
#include "dc/items/enchant.hpp"
#include "dc/net/protocol.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "render_internal.hpp"

using namespace dc;
using platform::Action;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

struct FakeAccess final : game::InventoryAccess {
    net::InventorySnapshot inv;
    std::optional<net::ContainerSnapshot> box;
    struct Call {
        char op;
        u32 a, b, c = 0;
    };
    std::vector<Call> calls;
    const net::InventorySnapshot* inventory(u32) const override { return &inv; }
    u32 selectedSlot(u32) const override { return 0; }
    void requestCraft(u32, items::RecipeId r, u8 times) override { calls.push_back({'c', r, times}); }
    void requestMoveSlot(u32, u8 from, u8 to, u8 count) override { calls.push_back({'m', from, to, count}); }
    void requestDrop(u32, u8 slot, u8 count) override { calls.push_back({'d', slot, count}); }
    const net::ContainerSnapshot* container(u32) const override { return box ? &*box : nullptr; }
    void requestCloseContainer(u32) override {
        calls.push_back({'x', 0, 0});
        box.reset();
    }
    void requestEnchant(u32, u8 offer) override { calls.push_back({'e', offer, 0}); }
};

struct Screen {
    Game g;
    FakeAccess access;
    game::InventoryUi ui{access, *g.content, g.r, 1};

    explicit Screen(net::ContainerKind kind) {
        access.inv.slots.resize(items::kInventorySlots);
        net::ContainerSnapshot c;
        c.kind = kind;
        c.slots.resize(kind == net::ContainerKind::EnchantingTable ? items::kEnchantTableSlots : items::kStationSlots);
        access.box = c;
    }
    void put(u32 slot, const char* n, u16 count) { access.inv.slots[slot] = {g.item(n), count, 0, 0}; }
    platform::InputSnapshot input(platform::DeviceKind device) {
        platform::InputSnapshot in;
        in.connected = true;
        in.device = device;
        return in;
    }
    void send(platform::InputSnapshot in) { ui.handleInput(0, in, 0.016f); }
    void press(Action a, platform::DeviceKind device = platform::DeviceKind::Gamepad) {
        platform::InputSnapshot in = input(device);
        in.pressed[static_cast<usize>(a)] = true;
        in.down[static_cast<usize>(a)] = true;
        send(in);
    }
    void clickAt(vec2 at, bool shift = false) {
        platform::InputSnapshot in = input(platform::DeviceKind::KeyboardMouse);
        in.hasCursor = true;
        in.cursor = at;
        in.pressed[static_cast<usize>(Action::Break)] = true;
        in.down[static_cast<usize>(Action::Break)] = true;
        if (shift)
            in.down[static_cast<usize>(Action::Crouch)] = true;
        send(in);
    }
    void click(u32 slot, bool shift = false) { clickAt(ui.slotCentre(0, slot), shift); }
    void tap(vec2 move) {
        platform::InputSnapshot in = input(platform::DeviceKind::Gamepad);
        in.move = move;
        send(in);
        send(input(platform::DeviceKind::Gamepad));
    }
    std::vector<render::UiQuad> frame(uvec2 fb = {1600, 900}) {
        std::vector<render::UiQuad> q;
        ui.build(fb, 0.016f, q);
        return q;
    }
};

constexpr u32 kBase = net::kContainerSlotBase;

} // namespace

TEST(EnchantingScreen, ShiftClickSortsItemsAndOffersEnchant) {
    Screen s(net::ContainerKind::EnchantingTable);
    s.frame();
    s.send(s.input(platform::DeviceKind::KeyboardMouse));
    ASSERT_TRUE(s.ui.furnaceOpen(0));
    EXPECT_EQ(s.ui.paneKind(0), net::ContainerKind::EnchantingTable);
    s.put(10, "iron_pickaxe", 1);
    s.put(11, "azurite", 12);
    s.click(11, true);
    EXPECT_EQ(s.access.calls.back().b, kBase + items::kEnchantFuelSlot);
    s.click(10, true);
    EXPECT_EQ(s.access.calls.back().b, kBase + items::kEnchantItemSlot);
    EXPECT_EQ(s.access.calls.back().c, 1u); // one item onto the table
    // With offers up, clicking the second one asks for it.
    s.access.box->slots[0] = {s.g.item("iron_pickaxe"), 1, 0, 0};
    s.access.box->slots[1] = {s.g.item("azurite"), 12, 0, 0};
    s.access.box->enchantOffers[1] = {9, static_cast<u8>(items::EnchantId::Swift), 2};
    s.frame();
    s.clickAt(s.ui.offerCentre(0, 1));
    EXPECT_EQ(s.access.calls.back().op, 'e');
    EXPECT_EQ(s.access.calls.back().a, 1u);
    // Coal cannot go in the azurite slot.
    s.put(12, "coal", 3);
    s.click(12);
    const usize n = s.access.calls.size();
    s.click(kBase + items::kEnchantFuelSlot);
    EXPECT_EQ(s.access.calls.size(), n);
}

TEST(EnchantingScreen, ControllerReachesTheOffers) {
    Screen s(net::ContainerKind::EnchantingTable);
    s.frame();
    s.send(s.input(platform::DeviceKind::Gamepad));
    s.press(Action::NextItem); // RB: the table pane, on the item slot
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kEnchantItemSlot);
    s.tap({0.0f, -1.0f}); // down: azurite
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kEnchantFuelSlot);
    s.tap({1.0f, 0.0f}); // right: the first offer
    s.tap({0.0f, -1.0f});
    s.tap({0.0f, -1.0f}); // down twice: the third offer
    s.press(Action::Jump);
    EXPECT_EQ(s.access.calls.back().op, 'e');
    EXPECT_EQ(s.access.calls.back().a, 2u);
    s.tap({-1.0f, 0.0f});
    s.tap({-1.0f, 0.0f}); // back to the grid
    EXPECT_FALSE(s.ui.cursor(0).inRecipes);
}

TEST(StationScreen, AnvilTakesTwoInputsAndGivesTheOutput) {
    Screen s(net::ContainerKind::Anvil);
    s.frame();
    s.send(s.input(platform::DeviceKind::KeyboardMouse));
    EXPECT_EQ(s.ui.paneKind(0), net::ContainerKind::Anvil);
    s.put(10, "iron_sword", 1);
    s.put(11, "iron_ingot", 4);
    s.click(10, true);
    EXPECT_EQ(s.access.calls.back().b, kBase + items::kStationLeft);
    s.access.box->slots[0] = {s.g.item("iron_sword"), 1, 0, 300};
    s.click(11, true);
    EXPECT_EQ(s.access.calls.back().b, kBase + items::kStationRight);
    // Nothing goes into the output; the output goes back to the inventory.
    s.click(11); // pick up the ingots
    const usize n = s.access.calls.size();
    s.click(kBase + items::kStationOutput);
    EXPECT_EQ(s.access.calls.size(), n);
    s.click(11); // put them back
    s.access.box->slots[2] = {s.g.item("iron_sword"), 1, 0, 0};
    s.access.box->levelCost = 3;
    EXPECT_FALSE(s.frame().empty());
    s.click(kBase + items::kStationOutput, true);
    EXPECT_EQ(s.access.calls.back().a, kBase + items::kStationOutput);
    EXPECT_LT(s.access.calls.back().b, items::kInventorySlots);
}

TEST(StationScreen, ControllerWalksTheRow) {
    Screen s(net::ContainerKind::SmithingTable);
    s.frame();
    s.send(s.input(platform::DeviceKind::Gamepad));
    s.press(Action::NextItem);
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kStationLeft);
    s.tap({1.0f, 0.0f});
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kStationRight);
    s.tap({1.0f, 0.0f});
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kStationOutput);
    s.tap({1.0f, 0.0f}); // stays on the output
    EXPECT_EQ(s.ui.cursor(0).slot, kBase + items::kStationOutput);
    s.access.box.reset(); // walked away: the server closed it
    s.send(s.input(platform::DeviceKind::Gamepad));
    EXPECT_FALSE(s.ui.isOpen(0));
}

// With a Vulkan device: the enchanting table and anvil screens, written to
// the temp folder (dc_enchanting_ui/) for a look.
TEST(EnchantingScreen, RendersOnTheGpu) {
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    const auto dir = std::filesystem::temp_directory_path() / "dc_enchanting_ui";
    std::filesystem::create_directories(dir);
    for (net::ContainerKind kind : {net::ContainerKind::EnchantingTable, net::ContainerKind::Anvil}) {
        Screen s(kind);
        if (kind == net::ContainerKind::EnchantingTable) {
            ASSERT_TRUE(r->loadBlockTextures(game::textureLayerNames(s.g.r, s.g.content.get()), DC_BLOCK_TEXTURE_DIR));
        }
        s.put(0, "garnet_sword", 1);
        s.put(1, "iron_pickaxe", 1);
        s.put(2, "book", 5);
        s.put(9, "azurite", 20);
        s.put(10, "iron_ingot", 9);
        net::SlotState glint{s.g.item("enchanted_book"), 1, 0, 0};
        glint.enchants = {static_cast<u8>(items::EnchantId::Sturdy), 3, 0, 0, 0, 0, 0, 0};
        s.access.inv.slots[3] = glint;
        if (kind == net::ContainerKind::EnchantingTable) {
            s.access.box->slots = {{s.g.item("garnet_pickaxe"), 1, 0, 0}, {s.g.item("azurite"), 3, 0, 0}};
            s.access.box->enchantOffers[0] = {5, static_cast<u8>(items::EnchantId::Swift), 1};
            s.access.box->enchantOffers[1] = {17, static_cast<u8>(items::EnchantId::Bounty), 2};
            s.access.box->enchantOffers[2] = {30, static_cast<u8>(items::EnchantId::Swift), 4};
        } else {
            net::SlotState sword{s.g.item("garnet_sword"), 1, 0, 0};
            sword.enchants = {static_cast<u8>(items::EnchantId::Keen), 4, 0, 0, 0, 0, 0, 0};
            s.access.box->slots = {{s.g.item("garnet_sword"), 1, 0, 800}, glint, sword};
            s.access.box->levelCost = 7;
        }
        s.frame({d.width, d.height});
        s.send(s.input(platform::DeviceKind::Gamepad));
        s.press(Action::NextItem);
        render::View v;
        v.drawCrosshair = false;
        std::vector<render::UiQuad> quads;
        s.ui.build({d.width, d.height}, 0.016f, quads);
        r->setUiQuads(quads);
        r->render(std::span(&v, 1));
        std::vector<u8> px;
        uvec2 size;
        ASSERT_TRUE(r->readback(px, size));
        render::writePng(dir / (kind == net::ContainerKind::Anvil ? "anvil.png" : "enchanting_table.png"), size.x,
                         size.y, px);
    }
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(ExperienceHud, BarAndLevelShowOnceThereIsExperience) {
    client::PlayerStatus st;
    st.health = st.maxHealth = 20;
    st.food = 20;
    const bool hidden[1] = {false};
    game::CombatHud hud;
    std::vector<render::UiQuad> none, some, levels;
    hud.build({1600, 900}, 0.016f, std::span(&st, 1), hidden, none);
    st.xpBar = 128;
    hud.build({1600, 900}, 0.016f, std::span(&st, 1), hidden, some);
    EXPECT_GT(some.size(), none.size()); // the bar
    st.xpLevel = 30;
    hud.build({1600, 900}, 0.016f, std::span(&st, 1), hidden, levels);
    EXPECT_GE(levels.size(), some.size() + 2u); // and "30" beside it (with shadows)
}
