// On-screen inventory (game/client/inventory_ui.cpp): navigation and requests
// through a fake InventoryAccess, the quads it builds, and (with a Vulkan
// device) what the renderer makes of them.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>

#include "blocks.hpp"
#include "dc/items/inventory.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "item_quads.hpp"
#include "render_internal.hpp"

using namespace dc;
using platform::Action;

namespace {

struct FakeAccess final : game::InventoryAccess {
    net::InventorySnapshot inv;
    u32 selected = 0;
    const items::ItemRegistry* apply = nullptr; // set: moves and drops change `inv` like the server would
    struct Call {
        char op;
        u32 a, b, c = 0;
    };
    std::vector<Call> calls;
    std::optional<net::ContainerSnapshot> box; // the open container (chest and trader tests)
    const net::InventorySnapshot* inventory(u32) const override { return &inv; }
    u32 selectedSlot(u32) const override { return selected; }
    const net::ContainerSnapshot* container(u32) const override { return box ? &*box : nullptr; }
    void requestCloseContainer(u32) override {
        calls.push_back({'x', 0, 0});
        box.reset();
    }
    void requestCraft(u32, items::RecipeId r, u8 times) override { calls.push_back({'c', r, times}); }
    void requestMoveSlot(u32, u8 from, u8 to, u8 count) override {
        calls.push_back({'m', from, to, count});
        change([&](items::Inventory& i) { count == 0 ? i.move(*apply, from, to) : i.moveCount(*apply, from, to, count); });
    }
    void requestDrop(u32, u8 slot, u8 count) override {
        calls.push_back({'d', slot, count});
        change([&](items::Inventory& i) {
            items::ItemStack s = i.slot(slot);
            s.count = static_cast<u16>(s.count - std::min<u16>(s.count, count));
            i.setSlot(slot, s.count ? s : items::ItemStack{});
        });
    }
    void requestTrade(u32, u16 offer, u8 times) override { calls.push_back({'t', offer, times}); }
    bool workbenchNear = true;
    bool stationNear(u32, world::BlockId) const override { return workbenchNear; }
    std::optional<world::BlockId> stationUse; // the next takeStationUse
    std::optional<world::BlockId> takeStationUse(u32) override {
        std::optional<world::BlockId> b = stationUse;
        stationUse.reset();
        return b;
    }
    template <class F> void change(F&& f) {
        if (!apply)
            return;
        items::Inventory i;
        for (u32 k = 0; k < items::kTotalSlots; ++k)
            i.setSlot(k, {inv.slots[k].item, inv.slots[k].count, inv.slots[k].instance});
        f(i);
        for (u32 k = 0; k < items::kTotalSlots; ++k)
            inv.slots[k] = {i.slot(k).item, i.slot(k).count, i.slot(k).instance};
    }
};

struct Fixture {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    FakeAccess access;
    game::InventoryUi ui{access, *content, r, 1};

    Fixture() { access.inv.slots.resize(items::kTotalSlots); }
    items::ItemId item(const char* n) const { return content->items.find(n).value_or(items::kNoItem); }
    world::BlockId workbench() const { return content->items.info(item("workbench")).block; }
    void put(u32 slot, const char* n, u16 count) { access.inv.slots[slot] = {item(n), count, 0}; }

    platform::InputSnapshot press(Action a) {
        platform::InputSnapshot in;
        in.connected = true;
        in.device = platform::DeviceKind::KeyboardMouse;
        in.pressed[static_cast<usize>(a)] = true;
        in.down[static_cast<usize>(a)] = true;
        return in;
    }
    platform::InputSnapshot pad(Action a) {
        platform::InputSnapshot in = press(a);
        in.device = platform::DeviceKind::Gamepad;
        return in;
    }
    platform::InputSnapshot step(vec2 move) {
        platform::InputSnapshot in;
        in.connected = true;
        in.move = move;
        return in;
    }
    void send(platform::InputSnapshot in, f32 dt = 0.016f) { ui.handleInput(0, in, dt); }
    // Mouse: the pointer at `at`, optionally pressing an action that frame.
    platform::InputSnapshot pointer(vec2 at, Action a = Action::Count, bool shift = false) {
        platform::InputSnapshot in;
        in.connected = true;
        in.device = platform::DeviceKind::KeyboardMouse;
        in.hasCursor = true;
        in.cursor = at;
        if (a != Action::Count) {
            in.pressed[static_cast<usize>(a)] = true;
            in.down[static_cast<usize>(a)] = true;
        }
        if (shift)
            in.down[static_cast<usize>(Action::Crouch)] = true;
        return in;
    }
    void click(u32 slot, Action a = Action::Break, bool shift = false) {
        send(pointer(ui.slotCentre(0, slot), a, shift));
    }
    std::vector<render::UiQuad> frame() {
        std::vector<render::UiQuad> q;
        ui.build({1600, 900}, 0.016f, q);
        return q;
    }
    FakeAccess::Call last() const { return access.calls.empty() ? FakeAccess::Call{} : access.calls.back(); }
    void tap(vec2 move) {
        send(step(move));
        send(step(vec2(0.0f)));
    }
};

} // namespace

// ---- Recipe book ---------------------------------------------------------------

namespace {
const game::RecipeEntry* findEntry(const std::vector<game::RecipeEntry>& book, items::ItemId item) {
    for (const game::RecipeEntry& e : book)
        if (e.output == item)
            return &e;
    return nullptr;
}
usize indexOf(const std::vector<game::RecipeEntry>& book, items::ItemId item) {
    for (usize i = 0; i < book.size(); ++i)
        if (book[i].output == item)
            return i;
    return book.size();
}
} // namespace

TEST(InventoryUi, ItemIconsShowTheBlockShape) {
    Fixture f;
    auto icon = [&](const char* name) {
        std::vector<render::UiQuad> q;
        game::appendItemIcon(q, *f.content, f.r, f.item(name), vec2(100.0f), 64.0f);
        return q;
    };
    auto topY = [](const std::vector<render::UiQuad>& q) {
        f32 y = 1e9f;
        for (const render::UiQuad& u : q)
            for (const vec2& p : u.pos)
                y = std::min(y, p.y);
        return y;
    };
    auto layerName = [&](const render::UiQuad& q) { return std::string(f.r.textureNames()[q.layer]); };
    // A full block: three faces.
    const auto planks = icon("oak_planks");
    ASSERT_EQ(planks.size(), 3u);
    // Stairs: a slab and a step (two boxes); slabs and carpets sit lower than a cube.
    if (f.item("oak_stairs") != items::kNoItem) {
        EXPECT_EQ(icon("oak_stairs").size(), 6u);
        EXPECT_FLOAT_EQ(topY(icon("oak_stairs")), topY(planks));
        EXPECT_GT(topY(icon("oak_slab")), topY(planks));
    }
    if (f.item("carpet_red") != items::kNoItem) {
        EXPECT_GT(topY(icon("carpet_red")), topY(icon("bed_red")));
        EXPECT_GT(topY(icon("bed_red")), topY(icon("cloth_red")));
    }
    if (f.item("oak_fence") != items::kNoItem) {
        EXPECT_EQ(icon("oak_fence").size(), 12u) << "two posts and two rails";
    }
    // Pictures that fall apart on a cube show flat: one quad.
    for (const char* flat : {"torch", "lantern", "bell", "ladder", "painting_meadow", "fern"}) {
        if (f.item(flat) != items::kNoItem) {
            EXPECT_EQ(icon(flat).size(), 1u) << flat;
        }
    }
    // Fern is greyscale in the texture set: its icon is tinted green.
    if (f.item("fern") != items::kNoItem) {
        const u32 c = icon("fern")[0].color;
        EXPECT_GT((c >> 8) & 255u, c & 255u) << "green over red";
    }
    // The furnace shows its glowing mouth, not plain cobblestone.
    const auto furnace = icon("furnace");
    ASSERT_EQ(furnace.size(), 3u);
    EXPECT_EQ(layerName(furnace[1]), "furnace_side");
    EXPECT_EQ(layerName(furnace[2]), "furnace_side");
}

TEST(InventoryUi, OpensClosesAndSwallowsInput) {
    Fixture f;
    f.access.selected = 4;
    platform::InputSnapshot in = f.press(Action::Inventory);
    f.ui.handleInput(0, in, 0.016f);
    ASSERT_TRUE(f.ui.isOpen(0));
    EXPECT_FALSE(in.wasPressed(Action::Inventory)) << "the open press is consumed";
    EXPECT_EQ(f.ui.cursor(0).slot, 4u) << "starts on the selected hotbar slot";
    // While open, movement and clicks never reach the world.
    platform::InputSnapshot walk = f.step({0.0f, 1.0f});
    walk.look = vec2(0.3f);
    walk.pressed[static_cast<usize>(Action::Break)] = true;
    f.ui.handleInput(0, walk, 0.016f);
    EXPECT_EQ(walk.move, vec2(0.0f));
    EXPECT_EQ(walk.look, vec2(0.0f));
    EXPECT_FALSE(walk.pressed.any());
    f.send(f.press(Action::Inventory));
    EXPECT_FALSE(f.ui.isOpen(0));
    // Closed: input passes through untouched.
    platform::InputSnapshot pass = f.step({0.0f, 1.0f});
    f.ui.handleInput(0, pass, 0.016f);
    EXPECT_EQ(pass.move, vec2(0.0f, 1.0f));
}

TEST(InventoryUi, NavigatesSlotsAndRecipesWithRepeat) {
    Fixture f;
    f.send(f.press(Action::Inventory));
    // Hotbar slot 0; up goes to the bottom backpack row (slot 27), wrapping from the top.
    f.tap({0.0f, 1.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, 27u);
    f.tap({1.0f, 0.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, 28u);
    // Holding right repeats after a delay, stops at the last column, then enters the recipes.
    f.send(f.step({1.0f, 0.0f}), 0.016f); // 29
    for (int i = 0; i < 20; ++i)
        f.send(f.step({1.0f, 0.0f}), 0.1f);
    EXPECT_TRUE(f.ui.cursor(0).inRecipes);
    f.send(f.step({0.0f, 0.0f}));
    // The held stick kept going along the book's first row (8 tiles a row).
    auto at = [&] {
        const auto& book = f.ui.recipeBook(0);
        for (u32 i = 0; i < book.size(); ++i)
            if (book[i].recipe == f.ui.cursor(0).recipe)
                return i;
        return ~0u;
    };
    const u32 start = at();
    ASSERT_LT(start, 8u);
    f.tap({0.0f, -1.0f}); // down a row
    EXPECT_EQ(at(), start + 8);
    f.tap({0.0f, 1.0f});
    for (u32 i = 0; i < start; ++i)
        f.tap({-1.0f, 0.0f});
    EXPECT_EQ(at(), 0u);
    EXPECT_TRUE(f.ui.cursor(0).inRecipes);
    f.tap({-1.0f, 0.0f}); // left from the first column
    EXPECT_FALSE(f.ui.cursor(0).inRecipes);
    EXPECT_EQ(f.ui.cursor(0).slot, 35u);
}

TEST(InventoryUi, ControllerTakesSplitsMovesAndThrows) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(0, "oak_log", 10);
    f.send(f.pad(Action::Inventory)); // Y opens
    ASSERT_TRUE(f.ui.isOpen(0));
    // A takes the whole stack, A on an empty slot puts it all there.
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 0);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 10u);
    f.tap({1.0f, 0.0f});
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.access.inv.slots[1].count, 10);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    // X takes half; X puts down one at a time; B puts the rest back.
    f.send(f.pad(Action::PickBlock));
    EXPECT_EQ(f.ui.cursor(0).heldCount, 5u);
    f.tap({1.0f, 0.0f});
    f.send(f.pad(Action::PickBlock));
    f.send(f.pad(Action::PickBlock));
    EXPECT_EQ(f.access.inv.slots[2].count, 2);
    f.send(f.pad(Action::Crouch));
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    EXPECT_TRUE(f.ui.isOpen(0)) << "B with a stack in hand only puts it back";
    // Y on a hotbar slot sends it to the backpack.
    f.send(f.pad(Action::Inventory));
    EXPECT_EQ(f.access.inv.slots[2].count, 0);
    EXPECT_EQ(f.access.inv.slots[9].count, 2);
    // Triggers throw from the slot under the frame: LT one, RT the stack.
    f.tap({-1.0f, 0.0f}); // slot 1: 8 logs
    f.send(f.pad(Action::Break));
    EXPECT_EQ(f.access.inv.slots[1].count, 7);
    f.send(f.pad(Action::Place));
    EXPECT_EQ(f.access.inv.slots[1].count, 0);
    // RB jumps to the crafting list: A crafts one, Y as many as possible; LB back.
    f.send(f.pad(Action::NextItem));
    EXPECT_TRUE(f.ui.cursor(0).inRecipes);
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.last().op, 'c');
    EXPECT_EQ(f.last().b, 1u);
    f.send(f.pad(Action::Inventory));
    EXPECT_EQ(f.last().b, 64u);
    f.send(f.pad(Action::PrevItem));
    EXPECT_FALSE(f.ui.cursor(0).inRecipes);
    // B with empty hands closes.
    f.send(f.pad(Action::Crouch));
    EXPECT_FALSE(f.ui.isOpen(0));
}

TEST(InventoryUi, SchemeFollowsTheLastDeviceUsed) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(0, "oak_log", 4);
    f.put(4, "stick", 2);
    f.send(f.press(Action::Inventory));
    f.frame();
    f.send(f.pointer(f.ui.slotCentre(0, 5)));
    EXPECT_EQ(f.ui.cursor(0).slot, 5u) << "the mouse points";
    // A pad button switches to the controller: A acts on the frame, not the pointer.
    platform::InputSnapshot a = f.pad(Action::Jump);
    a.hasCursor = true;
    a.cursor = f.ui.slotCentre(0, 5);
    f.tap({-1.0f, 0.0f});
    f.send(a);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 4) << "slot 4 is under the frame; the pointer had not moved";
    f.send(f.pad(Action::Crouch)); // put back
    // Moving the mouse takes over again.
    f.send(f.pointer(f.ui.slotCentre(0, 0)));
    f.send(f.pointer(f.ui.slotCentre(0, 0), Action::Break));
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 0);
    // E closes from the keyboard; on a pad Y is quick-move, not close.
    f.send(f.pointer(f.ui.slotCentre(0, 0), Action::Inventory));
    EXPECT_FALSE(f.ui.isOpen(0));
}

TEST(InventoryUi, MouseTakesSplitsAndPutsStacks) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(0, "oak_log", 10);
    f.send(f.press(Action::Inventory));
    f.frame();
    // Left click picks up the whole stack; the slot shows what is left (none).
    f.click(0);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 0);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 10u);
    EXPECT_TRUE(f.access.calls.empty()) << "picking up asks nothing of the server";
    f.click(5); // put it all down on an empty slot
    ASSERT_EQ(f.access.calls.size(), 1u);
    EXPECT_EQ(f.last().op, 'm');
    EXPECT_EQ(f.last().a, 0u);
    EXPECT_EQ(f.last().b, 5u);
    EXPECT_EQ(f.last().c, 10u);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    EXPECT_EQ(f.access.inv.slots[5].count, 10);
    // Right click picks up half; right clicks put down one at a time.
    f.click(5, Action::Place);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 5u);
    f.click(6, Action::Place);
    f.click(6, Action::Place);
    EXPECT_EQ(f.access.inv.slots[6].count, 2);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 3u);
    f.click(7); // left click puts the rest down
    EXPECT_EQ(f.access.inv.slots[7].count, 3);
    EXPECT_EQ(f.access.inv.slots[5].count, 5);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    // Clicking the slot it came from puts it back without a request.
    const usize n = f.access.calls.size();
    f.click(7);
    f.click(7);
    EXPECT_EQ(f.access.calls.size(), n);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
}

TEST(InventoryUi, MouseSwapsAndQuickMoves) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(1, "stick", 4);
    f.put(2, "cobblestone", 5);
    f.send(f.press(Action::Inventory));
    f.frame();
    // Whole stack onto a different item: swap; the pointer now carries that.
    f.click(1);
    f.click(2);
    EXPECT_EQ(f.last().op, 'm');
    EXPECT_EQ(f.last().c, 0u);
    EXPECT_EQ(f.access.inv.slots[2].item, f.item("stick"));
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 1);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 5u);
    f.click(1); // back down where it now lives
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    // Shift-click: hotbar -> backpack, topping up a matching stack first.
    f.put(12, "cobblestone", 63);
    f.click(1, Action::Break, true);
    EXPECT_EQ(f.access.inv.slots[12].count, 64);
    EXPECT_EQ(f.access.inv.slots[9].item, f.item("cobblestone")) << "the rest goes to the first free backpack slot";
    EXPECT_EQ(f.access.inv.slots[9].count, 4);
    EXPECT_EQ(f.access.inv.slots[1].count, 0);
    // ... and backpack -> hotbar.
    f.click(9, Action::Break, true);
    EXPECT_EQ(f.access.inv.slots[0].count, 4);
}

TEST(InventoryUi, MouseDropsCraftsAndKeepsTheGamepad) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(0, "oak_log", 10);
    f.access.selected = 0;
    // Closed: Q drops one of the selected item.
    f.send(f.press(Action::Drop));
    EXPECT_EQ(f.last().op, 'd');
    EXPECT_EQ(f.access.inv.slots[0].count, 9);
    f.send(f.press(Action::Inventory));
    f.frame();
    // Q over a slot drops one; with the pointer full it drops from that.
    f.send(f.pointer(f.ui.slotCentre(0, 0), Action::Drop));
    EXPECT_EQ(f.access.inv.slots[0].count, 8);
    f.click(0);
    f.send(f.pointer(f.ui.slotCentre(0, 3), Action::Drop));
    EXPECT_EQ(f.access.inv.slots[0].count, 7);
    EXPECT_EQ(f.ui.cursor(0).heldCount, 7u);
    // Clicking outside the panel throws: right click one, left click the rest.
    f.send(f.pointer({5.0f, 5.0f}, Action::Place));
    EXPECT_EQ(f.access.inv.slots[0].count, 6);
    f.send(f.pointer({5.0f, 5.0f}, Action::Break));
    EXPECT_EQ(f.last().op, 'd');
    EXPECT_EQ(f.last().b, 6u);
    EXPECT_EQ(f.access.inv.slots[0].count, 0);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, -1);
    // Recipes: click crafts one, shift-click as many as possible. Logs make
    // planks by hand, so planks are the first tile.
    f.put(0, "oak_log", 3);
    f.frame();
    const game::RecipeEntry first = f.ui.recipeBook(0)[0];
    EXPECT_EQ(first.output, f.item("oak_planks"));
    EXPECT_EQ(first.state, game::RecipeState::Ready);
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0), Action::Break));
    EXPECT_EQ(f.last().op, 'c');
    EXPECT_EQ(f.last().a, first.recipe);
    EXPECT_EQ(f.last().b, 1u);
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0), Action::Break, true));
    EXPECT_EQ(f.last().op, 'c');
    EXPECT_EQ(f.last().b, 64u);
    // A recipe short of inputs asks nothing of the server.
    const usize calls = f.access.calls.size();
    f.send(f.pointer(f.ui.recipeTileCentre(0, 30), Action::Break));
    EXPECT_EQ(f.access.calls.size(), calls);
    f.put(0, "", 0);
    // Hovering draws a name tag; a pad (no pointer) still navigates.
    f.put(4, "stick", 2);
    f.send(f.pointer(f.ui.slotCentre(0, 4)));
    const usize withTip = f.frame().size();
    f.send(f.pointer({5.0f, 5.0f}));
    EXPECT_GT(withTip, f.frame().size());
    f.tap({-1.0f, 0.0f});
    EXPECT_FALSE(f.ui.cursor(0).inRecipes);
}

TEST(InventoryUi, BuildsHudInsideEachViewport) {
    Fixture f;
    f.put(0, "oak_log", 12);
    f.put(1, "stick", 1);
    std::vector<render::UiQuad> quads;
    f.ui.build({1600, 900}, 0.016f, quads);
    ASSERT_FALSE(quads.empty());
    // HUD only: everything inside the window, the hotbar along the bottom.
    f32 minY = 1e9f;
    for (const render::UiQuad& q : quads)
        for (const vec2& p : q.pos) {
            EXPECT_GE(p.x, 0.0f);
            EXPECT_LE(p.x, 1600.0f);
            EXPECT_GE(p.y, 0.0f);
            EXPECT_LE(p.y, 900.0f);
            minY = std::min(minY, p.y);
        }
    EXPECT_GT(minY, 600.0f) << "closed: only the bottom of the screen has HUD";
    const usize hud = quads.size();
    // Open: the screen adds the panel, every slot and the recipe list.
    f.send(f.press(Action::Inventory));
    quads.clear();
    f.ui.build({1600, 900}, 0.016f, quads);
    EXPECT_GT(quads.size(), hud + 36);
    // Two players: each HUD stays in its own half (top/bottom).
    game::InventoryUi two{f.access, *f.content, f.r, 2};
    quads.clear();
    two.build({1600, 900}, 0.016f, quads);
    u32 top = 0, bottom = 0;
    for (const render::UiQuad& q : quads)
        (q.pos[0].y < 450.0f ? top : bottom)++;
    EXPECT_GT(top, 0u);
    EXPECT_EQ(top, bottom);
}

// With a Vulkan device: draw the HUD and the open screen over the real block
// textures and check pixels land where the layout says. Writes the frames as
// PNGs to the temp folder for a look.
TEST(InventoryUi, RendersOnTheGpu) {
    Fixture f;
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    ASSERT_TRUE(r->loadBlockTextures(game::textureLayerNames(f.r, f.content.get()), DC_BLOCK_TEXTURE_DIR));
    for (const auto& [slot, name, count] : std::vector<std::tuple<u32, const char*, u16>>{
             {0, "oak_log", 12}, {1, "cobblestone", 64}, {2, "stick", 4}, {3, "grass", 1}, {4, "oak_planks", 7},
             {9, "coal", 3}, {20, "iron_ore", 2}, {30, "workbench", 1},
             {10, "iron_ingot", 5}, {11, "gold_ingot", 2}, {12, "garnet", 1}, {13, "hellfire_shard", 3},
             {14, "plant_fiber", 9}})
        if (f.item(name) != items::kNoItem)
            f.put(slot, name, count);
    render::View v;
    v.drawCrosshair = false;
    const auto dir = std::filesystem::temp_directory_path() / "dc_inventory_ui";
    std::filesystem::create_directories(dir);
    auto shot = [&](const char* name) {
        std::vector<render::UiQuad> quads;
        f.ui.build({d.width, d.height}, 0.016f, quads);
        r->setUiQuads(quads);
        r->render(std::span(&v, 1));
        std::vector<u8> px;
        uvec2 size;
        EXPECT_TRUE(r->readback(px, size));
        render::writePng(dir / name, size.x, size.y, px);
        return px;
    };
    const std::vector<u8> hud = shot("hud.png");
    auto at = [&](const std::vector<u8>& px, u32 x, u32 y) {
        const u8* p = &px[(static_cast<usize>(y) * d.width + x) * 4];
        return glm::u8vec4(p[0], p[1], p[2], p[3]);
    };
    const glm::u8vec4 clear = at(hud, 2, 2);
    // u = 3: hotbar slots are 60 px, bottom 12 px margin; slot 0's centre.
    const u32 slot = 60, barW = 9 * slot + 8 * 6;
    const u32 x0 = (1280 - barW) / 2, y0 = 720 - slot - 12;
    EXPECT_NE(at(hud, x0 + slot / 2, y0 + slot / 2), clear);
    EXPECT_EQ(at(hud, 640, 300), clear) << "nothing mid-screen while closed";
    { // slot 2 holds sticks: the painted icon, not the old amber placeholder tile
        const glm::u8vec4 c = at(hud, x0 + 2 * (slot + 6) + slot / 2, y0 + slot / 2);
        EXPECT_FALSE(c.r == 200 && c.g == 138 && c.b == 58);
    }
    f.send(f.press(Action::Inventory));
    const std::vector<u8> open = shot("inventory.png");
    EXPECT_NE(at(open, 640, 300), clear) << "the open screen covers the middle";
    // Mouse: half the logs on the pointer over an empty slot, then a name tag.
    f.send(f.pointer(f.ui.slotCentre(0, 0), Action::Place));
    f.send(f.pointer(f.ui.slotCentre(0, 14) + vec2(6.0f, 4.0f)));
    shot("inventory_mouse.png");
    f.send(f.pointer(f.ui.slotCentre(0, 0), Action::Break)); // put them back
    f.send(f.pointer(f.ui.slotCentre(0, 1) + vec2(6.0f, 4.0f)));
    shot("inventory_tooltip.png");
    // Controller: the frame on a slot, half the cobblestone in hand, moved one right.
    f.tap({1.0f, 0.0f});
    f.send(f.pad(Action::PickBlock));
    f.tap({1.0f, 0.0f});
    f.tap({0.0f, 1.0f});
    shot("inventory_controller.png");
    f.send(f.pad(Action::Crouch)); // put the half stack back
    // Recipe book: hovering a ready recipe, one that needs a workbench nearby,
    // one short of inputs (tools tab), a search, and the pad's frame in the book.
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0)));
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0) + vec2(1.0f)));
    shot("book_hand.png"); // E: by hand only
    // Right click a workbench: its recipes too.
    f.send(f.press(Action::Pause));
    f.access.stationUse = f.workbench();
    f.send(f.pointer(f.ui.slotCentre(0, 0)));
    f.frame();
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0)));
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0) + vec2(1.0f)));
    shot("book_ready.png");
    f.access.workbenchNear = false;
    f.frame();
    const usize chest = indexOf(f.ui.recipeBook(0), f.item("chest"));
    if (chest < 32) {
        f.send(f.pointer(f.ui.recipeTileCentre(0, static_cast<u32>(chest))));
        shot("book_station.png");
    }
    f.send(f.pointer(f.ui.recipeTabCentre(0, game::RecipeTab::Gear), Action::Break));
    f.frame();
    const usize pick = indexOf(f.ui.recipeBook(0), f.item("iron_pickaxe"));
    if (pick < 32) {
        f.send(f.pointer(f.ui.recipeTileCentre(0, static_cast<u32>(pick))));
        shot("book_missing.png");
    }
    f.send(f.pointer(f.ui.searchBoxCentre(0), Action::Break));
    platform::InputSnapshot typing = f.pointer(f.ui.searchBoxCentre(0));
    f.ui.handleInput(0, typing, 0.016f, "plank");
    f.send(f.pointer(f.ui.recipeTileCentre(0, 0)));
    shot("book_search.png");
    f.send(f.pointer(f.ui.searchBoxCentre(0), Action::Place)); // right click clears
    f.send(f.press(Action::Pause));
    f.send(f.press(Action::Pause));
    f.access.workbenchNear = true;
    f.access.stationUse = f.workbench();
    f.send(f.step(vec2(0.0f)));
    f.send(f.pad(Action::Place)); // RT: next tab
    f.tap({1.0f, 0.0f});
    shot("book_controller.png");
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

// Every item that is not a block has an icon layer after the registry's, the
// HUD and the world pickups agree on it, and the texture set has the art.
TEST(InventoryUi, ItemIconsAreTextureLayers) {
    Fixture f;
    const std::vector<std::string> names = game::textureLayerNames(f.r, f.content.get());
    EXPECT_EQ(names, client::itemTextureNames(f.r, f.content.get()));
    EXPECT_EQ(game::textureLayerNames(f.r, nullptr).size(), f.r.textureNames().size());
    u32 icons = 0;
    for (usize id = 1; id < f.content->items.size(); ++id) {
        const auto item = static_cast<items::ItemId>(id);
        const items::ItemDesc& d = f.content->items.info(item);
        const i32 layer = game::itemIconLayer(f.r, *f.content, item);
        EXPECT_EQ(layer, client::itemTextureLayer(f.r, *f.content, item)) << d.name;
        // Block items look like their block; items that plant a block of
        // another name (wheat seeds, carrots) keep their own icon.
        if (d.block != world::kInvalidBlock && f.r.info(d.block).name == d.name) {
            EXPECT_EQ(layer, -1) << d.name;
            continue;
        }
        ASSERT_GE(layer, 0) << d.name;
        ASSERT_LT(static_cast<usize>(layer), names.size());
        EXPECT_EQ(names[static_cast<usize>(layer)], d.name);
        EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(DC_BLOCK_TEXTURE_DIR) / (d.name + ".png")))
            << "no icon art for " << d.name;
        ++icons;
    }
    for (const char* name : {"stick", "coal", "iron_ingot", "gold_ingot", "garnet", "hellfire_shard", "plant_fiber"})
        EXPECT_NE(std::find(names.begin(), names.end(), name), names.end()) << name;
    EXPECT_GE(icons, 7u);
}

TEST(InventoryUi, GroundPickupsAreCubesAndFlatPlants) {
    Fixture f;
    // A block drops as a little cube: six faces with the block's own textures.
    std::vector<render::WorldQuad> cube;
    client::appendItemPickup(cube, *f.content, f.r, f.item("dirt"), 1, vec3(0.5f, 1.0f, 0.5f), 0.0f);
    ASSERT_EQ(cube.size(), 6u);
    EXPECT_EQ(cube[0].texture, render::UiTexture::Block);
    // A flower lies there as a flat picture of itself (two crossed, two-sided quads).
    const items::ItemId flower = f.item("flower_red");
    ASSERT_NE(flower, items::kNoItem);
    const world::BlockId block = f.content->items.info(flower).block;
    ASSERT_EQ(f.r.shape(block), world::BlockShape::Cross);
    std::vector<render::WorldQuad> sprite;
    client::appendItemPickup(sprite, *f.content, f.r, flower, 1, vec3(0.5f, 1.0f, 0.5f), 0.0f);
    ASSERT_EQ(sprite.size(), 4u);
    for (const render::WorldQuad& q : sprite) {
        EXPECT_EQ(q.texture, render::UiTexture::Block);
        EXPECT_EQ(q.layer, f.r.texture(block, world::Face::PosZ));
    }
    // A stack looks like a small pile.
    std::vector<render::WorldQuad> pile;
    client::appendItemPickup(pile, *f.content, f.r, f.item("dirt"), 20, vec3(0.5f, 1.0f, 0.5f), 0.0f);
    EXPECT_EQ(pile.size(), 18u);
}

// A trader the server opened (right click on a townsperson): the offers
// replace the recipe list, clicks buy, closing ends the trade.
TEST(InventoryUi, TradeScreenBuysOffers) {
    Fixture f;
    f.put(0, "jade", 5);
    f.put(1, "wheat", 3);
    net::ContainerSnapshot t;
    t.kind = net::ContainerKind::Trader;
    t.entity = 7;
    t.profession = 0;
    t.offers.push_back({{f.item("wheat"), 20, 0, 0}, {}, {f.item("jade"), 1, 0, 0}, 0, 12});
    t.offers.push_back({{f.item("jade"), 1, 0, 0}, {}, {f.item("apple"), 4, 0, 0}, 16, 16}); // sold out
    t.offers.push_back({{f.item("jade"), 3, 0, 0}, {f.item("stick"), 1, 0, 0}, {f.item("iron_hoe"), 1, 0, 0}, 0, 3});
    f.access.box = t;
    f.frame();
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.traderOpen(0));
    EXPECT_FALSE(f.ui.furnaceOpen(0));
    EXPECT_TRUE(f.ui.cursor(0).inRecipes) << "starts on the offers";
    const auto quads = f.frame();
    EXPECT_FALSE(quads.empty());
    // Pad: A buys the first offer once, down + Y buys the second "all".
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.last().op, 't');
    EXPECT_EQ(f.last().a, 0u);
    EXPECT_EQ(f.last().b, 1u);
    f.tap({0.0f, -1.0f});
    EXPECT_EQ(f.ui.cursor(0).recipe, 1u);
    f.send(f.pad(Action::Inventory));
    EXPECT_EQ(f.last().op, 't');
    EXPECT_EQ(f.last().a, 1u);
    EXPECT_EQ(f.last().b, 64u);
    f.frame();
    // Mouse: shift-click on the third row buys as many as it can.
    f.send(f.pointer(f.ui.recipeRowCentre(0, 2), Action::Break, true));
    EXPECT_EQ(f.last().op, 't');
    EXPECT_EQ(f.last().a, 2u);
    EXPECT_EQ(f.last().b, 64u);
    for (const auto& c : f.access.calls)
        EXPECT_NE(c.op, 'c') << "never crafts on the trade screen";
    // E closes the screen and the trade.
    f.send(f.press(Action::Inventory));
    EXPECT_FALSE(f.ui.isOpen(0));
    EXPECT_EQ(f.last().op, 'x');
}

TEST(InventoryUi, TradeScreenClosesWhenTheServerEndsTheTrade) {
    Fixture f;
    net::ContainerSnapshot t;
    t.kind = net::ContainerKind::Trader;
    t.offers.push_back({{f.item("wheat"), 20, 0, 0}, {}, {f.item("jade"), 1, 0, 0}, 0, 12});
    f.access.box = t;
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.traderOpen(0));
    f.access.box.reset(); // walked away, or the townsperson went to bed
    f.send(f.step(vec2(0.0f)));
    EXPECT_FALSE(f.ui.isOpen(0));
}

// With a Vulkan device: a smith's trade screen, written to the temp folder
// (dc_inventory_ui/trade.png) for a look.
TEST(InventoryUi, TradeScreenRendersOnTheGpu) {
    Fixture f;
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    ASSERT_TRUE(r->loadBlockTextures(game::textureLayerNames(f.r, f.content.get()), DC_BLOCK_TEXTURE_DIR));
    f.put(0, "jade", 9);
    f.put(1, "coal", 30);
    f.put(2, "iron_ingot", 4);
    net::ContainerSnapshot t;
    t.kind = net::ContainerKind::Trader;
    for (u16 i = 0; i < f.content->professions.size(); ++i)
        if (f.content->professions[i].name == "smith")
            t.profession = i;
    ASSERT_LT(t.profession, f.content->professions.size());
    for (const items::TradeOffer& o : f.content->professions[t.profession].offers)
        t.offers.push_back({{o.cost.item, o.cost.count, 0, 0}, {o.cost2.item, o.cost2.count, 0, 0},
                            {o.result.item, o.result.count, 0, 0}, 0, o.maxUses});
    ASSERT_FALSE(t.offers.empty());
    t.offers.back().uses = t.offers.back().maxUses; // one sold out
    f.access.box = t;
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.traderOpen(0));
    render::View v;
    v.drawCrosshair = false;
    const auto dir = std::filesystem::temp_directory_path() / "dc_inventory_ui";
    std::filesystem::create_directories(dir);
    std::vector<render::UiQuad> quads;
    f.ui.build({d.width, d.height}, 0.016f, quads);
    r->setUiQuads(quads);
    r->render(std::span(&v, 1));
    std::vector<u8> px;
    uvec2 size;
    ASSERT_TRUE(r->readback(px, size));
    render::writePng(dir / "trade.png", size.x, size.y, px);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

// ---- Chest screen -----------------------------------------------------------

namespace {

net::ContainerSnapshot chestSnapshot(u32 slots) {
    net::ContainerSnapshot c;
    c.kind = net::ContainerKind::Chest;
    c.voxel = {3, 4, 5};
    c.slots.resize(slots);
    return c;
}

bool insidePanel(const std::vector<render::UiQuad>& quads, vec2 p) {
    // The panel is the first quad that is not the full-screen dim behind it.
    for (const render::UiQuad& q : quads)
        if (q.pos[0].x > 0.0f && q.pos[2].x - q.pos[0].x > 300.0f && p.x >= q.pos[0].x && p.y >= q.pos[0].y &&
            p.x <= q.pos[2].x && p.y <= q.pos[2].y)
            return true;
    return false;
}

} // namespace

TEST(ChestScreen, OpensWhenTheServerOpensAChestAndClosesIt) {
    for (u32 slots : {27u, 54u}) {
        Fixture f;
        f.access.box = chestSnapshot(slots);
        f.frame();
        f.send(f.step(vec2(0.0f)));
        ASSERT_TRUE(f.ui.isOpen(0));
        EXPECT_FALSE(f.ui.furnaceOpen(0));
        EXPECT_EQ(f.ui.chestRows(0), slots / 9);
        const std::vector<render::UiQuad> q = f.frame();
        // Every chest slot is drawn inside the panel, above the inventory grid.
        for (u32 i = 0; i < slots; ++i) {
            const vec2 c = f.ui.slotCentre(0, net::kContainerSlotBase + i);
            EXPECT_TRUE(insidePanel(q, c)) << "slot " << i;
            EXPECT_LT(c.y, f.ui.slotCentre(0, 9).y) << "above the backpack";
        }
        EXPECT_EQ(f.ui.slotCentre(0, net::kContainerSlotBase + slots), vec2(-1.0f));
        // Slots don't overlap: neighbours are a slot apart.
        EXPECT_GT(f.ui.slotCentre(0, net::kContainerSlotBase + 1).x, f.ui.slotCentre(0, net::kContainerSlotBase).x);
        EXPECT_GT(f.ui.slotCentre(0, net::kContainerSlotBase + 9).y, f.ui.slotCentre(0, net::kContainerSlotBase).y);
        EXPECT_TRUE(insidePanel(q, f.ui.slotCentre(0, 0))) << "the hotbar still fits";
        // E closes the screen and the chest.
        f.send(f.press(Action::Inventory));
        EXPECT_FALSE(f.ui.isOpen(0));
        EXPECT_EQ(f.last().op, 'x');
        EXPECT_EQ(f.ui.chestRows(0), 0u);
    }
}

TEST(ChestScreen, ClosesWhenTheServerDoes) {
    Fixture f;
    f.access.box = chestSnapshot(27);
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.isOpen(0));
    f.access.box.reset(); // broken, or walked away
    f.send(f.step(vec2(0.0f)));
    EXPECT_FALSE(f.ui.isOpen(0));
    // A partner chest placed beside an open chest makes it a large one.
    f.access.box = chestSnapshot(27);
    f.send(f.step(vec2(0.0f)));
    ASSERT_EQ(f.ui.chestRows(0), 3u);
    f.access.box = chestSnapshot(54);
    f.send(f.step(vec2(0.0f)));
    EXPECT_EQ(f.ui.chestRows(0), 6u);
}

TEST(ChestScreen, MouseMovesStacksInAndOut) {
    Fixture f;
    f.access.box = chestSnapshot(27);
    f.put(0, "oak_log", 10);
    f.frame();
    f.send(f.pointer(vec2(5.0f)));
    ASSERT_EQ(f.ui.chestRows(0), 3u);
    f.frame();
    // Pick up the logs and put them into chest slot 4: anything fits a chest.
    f.click(0);
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 0);
    f.click(net::kContainerSlotBase + 4);
    ASSERT_FALSE(f.access.calls.empty());
    EXPECT_EQ(f.last().op, 'm');
    EXPECT_EQ(f.last().a, 0u);
    EXPECT_EQ(f.last().b, net::kContainerSlotBase + 4);
    EXPECT_EQ(f.last().c, 10u);
    // Hovering a chest slot puts the cursor there.
    f.send(f.pointer(f.ui.slotCentre(0, net::kContainerSlotBase + 13)));
    EXPECT_EQ(f.ui.cursor(0).slot, net::kContainerSlotBase + 13);
    // Shift-click from the inventory: tops up a matching chest stack first, then the first empty slot.
    f.access.calls.clear();
    f.put(2, "cobblestone", 10);
    f.access.box->slots[5] = {f.item("cobblestone"), 60, 0, 0};
    f.access.box->slots[0] = {f.item("stick"), 3, 0, 0};
    f.click(2, Action::Break, true);
    ASSERT_EQ(f.access.calls.size(), 2u);
    EXPECT_EQ(f.access.calls[0].b, net::kContainerSlotBase + 5);
    EXPECT_EQ(f.access.calls[0].c, 4u);
    EXPECT_EQ(f.access.calls[1].b, net::kContainerSlotBase + 1);
    EXPECT_EQ(f.access.calls[1].c, 0u);
    // Shift-click from the chest: into the inventory.
    f.click(net::kContainerSlotBase + 0, Action::Break, true);
    EXPECT_EQ(f.last().a, net::kContainerSlotBase + 0);
    EXPECT_LT(f.last().b, items::kInventorySlots);
    // Q over a chest slot drops from it.
    f.send(f.pointer(f.ui.slotCentre(0, net::kContainerSlotBase + 5), Action::Drop));
    EXPECT_EQ(f.last().op, 'd');
    EXPECT_EQ(f.last().a, net::kContainerSlotBase + 5);
}

TEST(ChestScreen, ControllerReachesTheChestAndBack) {
    Fixture f;
    f.access.box = chestSnapshot(54);
    f.put(9, "coal", 4);
    platform::InputSnapshot idle = f.step(vec2(0.0f));
    idle.device = platform::DeviceKind::Gamepad;
    f.send(idle);
    ASSERT_EQ(f.ui.chestRows(0), 6u);
    // Starts on hotbar slot 0; up three rows reaches the top backpack row, one more enters the chest.
    f.tap({0.0f, 1.0f});
    f.tap({0.0f, 1.0f});
    f.tap({0.0f, 1.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, 9u);
    f.send(f.pad(Action::Jump)); // A: take the coal
    EXPECT_EQ(f.ui.cursor(0).heldSlot, 9);
    f.tap({0.0f, 1.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, net::kContainerSlotBase + 45) << "bottom row of the large chest";
    f.tap({1.0f, 0.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, net::kContainerSlotBase + 46);
    f.send(f.pad(Action::Jump)); // A: put it down
    EXPECT_EQ(f.last().op, 'm');
    EXPECT_EQ(f.last().a, 9u);
    EXPECT_EQ(f.last().b, net::kContainerSlotBase + 46);
    // Y on a chest slot quick-moves it to the inventory.
    f.access.box->slots[46] = {f.item("coal"), 4, 0, 0};
    f.send(f.pad(Action::Inventory));
    EXPECT_EQ(f.last().a, net::kContainerSlotBase + 46);
    EXPECT_LT(f.last().b, items::kInventorySlots);
    // Down from the bottom chest row comes back to the backpack; LB / RB jump between them.
    f.tap({0.0f, -1.0f});
    EXPECT_EQ(f.ui.cursor(0).slot, 10u);
    f.send(f.pad(Action::NextItem));
    EXPECT_GE(f.ui.cursor(0).slot, net::kContainerSlotBase);
    f.send(f.pad(Action::PrevItem));
    EXPECT_LT(f.ui.cursor(0).slot, items::kInventorySlots);
    // B closes the screen and the chest.
    f.send(f.pad(Action::Crouch));
    EXPECT_FALSE(f.ui.isOpen(0));
    EXPECT_EQ(f.last().op, 'x');
}


TEST(RecipeBook, GroupsSortsAndSaysWhatIsMissing) {
    Fixture f;
    items::Inventory inv;
    const auto stationNear = [](world::BlockId) { return false; };
    inv.add(f.content->items, {f.item("oak_planks"), 8, 0});
    inv.add(f.content->items, {f.item("stick"), 1, 0});
    game::RecipeBookQuery atBench;
    atBench.station = f.workbench();
    // By hand: only hand recipes (sticks, the workbench), never the chest or the furnace's.
    const std::vector<game::RecipeEntry> hand = game::buildRecipeBook(*f.content, inv, {}, stationNear);
    EXPECT_NE(findEntry(hand, f.item("stick")), nullptr);
    EXPECT_NE(findEntry(hand, f.item("workbench")), nullptr);
    EXPECT_EQ(findEntry(hand, f.item("chest")), nullptr);
    EXPECT_EQ(findEntry(hand, f.item("iron_ingot")), nullptr);
    for (const game::RecipeEntry& e : hand)
        EXPECT_EQ(f.content->recipes.get(e.recipe).stationBlock, world::kInvalidBlock);
    // At a workbench: its recipes and the hand ones.
    const std::vector<game::RecipeEntry> all = game::buildRecipeBook(*f.content, inv, atBench, stationNear);
    EXPECT_EQ(findEntry(all, f.item("iron_ingot")), nullptr) << "smelting stays in the furnace";
    // One entry per output: sticks come from any planks.
    EXPECT_EQ(std::count_if(all.begin(), all.end(), [&](const auto& e) { return e.output == f.item("stick"); }), 1);
    const game::RecipeEntry* stick = findEntry(all, f.item("stick"));
    ASSERT_NE(stick, nullptr);
    EXPECT_GT(stick->variants, 1u);
    EXPECT_EQ(stick->state, game::RecipeState::Ready) << "the oak variant is the one shown";
    EXPECT_EQ(f.content->recipes.get(stick->recipe).inputs[0].item, f.item("oak_planks"));
    EXPECT_EQ(stick->times, 4u) << "2 planks a craft";
    // A workbench is made by hand; a chest needs the workbench in reach.
    const game::RecipeEntry* bench = findEntry(all, f.item("workbench"));
    ASSERT_NE(bench, nullptr);
    EXPECT_EQ(bench->state, game::RecipeState::Ready);
    const game::RecipeEntry* chest = findEntry(all, f.item("chest"));
    ASSERT_NE(chest, nullptr);
    EXPECT_EQ(chest->state, game::RecipeState::NeedsStation);
    // Ready first, then station-only, then missing (closest first).
    for (usize i = 1; i < all.size(); ++i) {
        EXPECT_LE(static_cast<u32>(all[i - 1].state), static_cast<u32>(all[i].state)) << i;
        if (all[i - 1].state == game::RecipeState::Missing && all[i].state == game::RecipeState::Missing) {
            EXPECT_GE(all[i - 1].progress, all[i].progress) << i;
        }
    }
    // With the workbench beside the player the chest is ready too.
    const auto near = game::buildRecipeBook(*f.content, inv, atBench, [](world::BlockId) { return true; });
    EXPECT_EQ(findEntry(near, f.item("chest"))->state, game::RecipeState::Ready);
    // The craftable filter keeps ready and station-only entries.
    game::RecipeBookQuery q = atBench;
    q.craftableOnly = true;
    const auto can = game::buildRecipeBook(*f.content, inv, q, stationNear);
    EXPECT_FALSE(can.empty());
    for (const game::RecipeEntry& e : can)
        EXPECT_TRUE(e.state == game::RecipeState::Ready || e.state == game::RecipeState::NeedsStation);
    EXPECT_NE(findEntry(can, f.item("chest")), nullptr);
    EXPECT_EQ(findEntry(can, f.item("iron_pickaxe")), nullptr);
}

TEST(RecipeBook, TabsAndSearch) {
    Fixture f;
    const items::Inventory inv;
    const auto none = [](world::BlockId) { return false; };
    auto tab = [&](game::RecipeTab t) {
        game::RecipeBookQuery q;
        q.tab = t;
        q.station = f.workbench();
        return game::buildRecipeBook(*f.content, inv, q, none);
    };
    const auto gear = tab(game::RecipeTab::Gear), food = tab(game::RecipeTab::Food);
    const auto building = tab(game::RecipeTab::Building);
    EXPECT_NE(findEntry(gear, f.item("iron_pickaxe")), nullptr);
    EXPECT_NE(findEntry(gear, f.item("iron_sword")), nullptr);
    EXPECT_EQ(findEntry(gear, f.item("oak_planks")), nullptr);
    EXPECT_NE(findEntry(food, f.item("bread")), nullptr);
    EXPECT_NE(findEntry(building, f.item("stone_bricks")), nullptr);
    EXPECT_NE(findEntry(tab(game::RecipeTab::Materials), f.item("stick")), nullptr);
    // Every recipe output shows up in some tab, and All has them all.
    usize sum = 0;
    for (u32 t = 1; t < game::kRecipeTabs; ++t)
        sum += tab(static_cast<game::RecipeTab>(t)).size();
    EXPECT_GE(sum, tab(game::RecipeTab::All).size());
    // Search: case-insensitive, any tab.
    game::RecipeBookQuery q;
    q.tab = game::RecipeTab::Food;
    q.station = f.workbench();
    q.search = "PICK";
    const auto picks = game::buildRecipeBook(*f.content, inv, q, none);
    EXPECT_NE(findEntry(picks, f.item("iron_pickaxe")), nullptr);
    for (const game::RecipeEntry& e : picks)
        EXPECT_TRUE(game::matchesSearch(f.content->items.info(e.output).displayName, "pick"));
    EXPECT_TRUE(game::matchesSearch("Iron pickaxe", "  axe "));
    EXPECT_FALSE(game::matchesSearch("Iron pickaxe", "sword"));
}

TEST(InventoryUi, RecipeBookWithTheMouse) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.put(0, "oak_planks", 4);
    // Using a workbench opens the screen on its recipes, titled with it.
    f.access.stationUse = f.workbench();
    f.send(f.pointer({5.0f, 5.0f}));
    ASSERT_TRUE(f.ui.isOpen(0));
    EXPECT_EQ(f.ui.station(0), f.workbench());
    f.frame();
    // Tabs: clicking one shows only its recipes.
    f.send(f.pointer(f.ui.recipeTabCentre(0, game::RecipeTab::Gear), Action::Break));
    EXPECT_EQ(f.ui.recipeTab(0), game::RecipeTab::Gear);
    EXPECT_EQ(findEntry(f.ui.recipeBook(0), f.item("oak_planks")), nullptr);
    EXPECT_NE(findEntry(f.ui.recipeBook(0), f.item("wooden_pickaxe")), nullptr);
    // The filter keeps what can be made now.
    f.send(f.pointer(f.ui.recipeTabCentre(0, game::RecipeTab::All), Action::Break));
    f.frame();
    f.send(f.pointer(f.ui.craftableToggleCentre(0), Action::Break));
    EXPECT_TRUE(f.ui.craftableOnly(0));
    EXPECT_NE(findEntry(f.ui.recipeBook(0), f.item("stick")), nullptr);
    EXPECT_EQ(findEntry(f.ui.recipeBook(0), f.item("iron_pickaxe")), nullptr);
    f.send(f.pointer(f.ui.craftableToggleCentre(0), Action::Break));
    EXPECT_FALSE(f.ui.craftableOnly(0));
    // Search: click the box and type. E and Q are letters while typing.
    f.send(f.pointer(f.ui.searchBoxCentre(0), Action::Break));
    EXPECT_TRUE(f.ui.searching(0));
    EXPECT_TRUE(f.ui.keyboardTyping());
    platform::InputSnapshot e = f.pointer(f.ui.searchBoxCentre(0), Action::Inventory);
    e.pressed[static_cast<usize>(Action::Drop)] = true;
    f.ui.handleInput(0, e, 0.016f, "Ladqe\b\b");
    EXPECT_TRUE(f.ui.isOpen(0)) << "E typed, not closing";
    EXPECT_EQ(f.access.inv.slots[0].count, 4) << "Q typed, not dropping";
    EXPECT_EQ(f.ui.searchText(0), "Lad");
    ASSERT_FALSE(f.ui.recipeBook(0).empty());
    for (const game::RecipeEntry& en : f.ui.recipeBook(0))
        EXPECT_TRUE(game::matchesSearch(f.content->items.info(en.output).displayName, "lad"));
    // Esc stops typing but keeps the screen open; the next Esc closes.
    f.send(f.press(Action::Pause));
    EXPECT_FALSE(f.ui.searching(0));
    EXPECT_TRUE(f.ui.isOpen(0));
    EXPECT_EQ(f.ui.searchText(0), "Lad");
    // A tab click clears the search.
    f.frame();
    f.send(f.pointer(f.ui.recipeTabCentre(0, game::RecipeTab::Building), Action::Break));
    EXPECT_TRUE(f.ui.searchText(0).empty());
    f.send(f.press(Action::Pause));
    EXPECT_FALSE(f.ui.isOpen(0));
}

TEST(InventoryUi, RecipeBookWithTheController) {
    Fixture f;
    f.access.apply = &f.content->items;
    f.access.workbenchNear = false;
    f.put(0, "oak_planks", 8);
    // E / Y: by hand only.
    f.send(f.pad(Action::Inventory));
    EXPECT_EQ(f.ui.station(0), world::kInvalidBlock);
    EXPECT_EQ(findEntry(f.ui.recipeBook(0), f.item("chest")), nullptr);
    f.send(f.pad(Action::Crouch)); // B closes
    ASSERT_FALSE(f.ui.isOpen(0));
    // LT on a workbench: its recipes, starting in the book.
    f.access.stationUse = f.workbench();
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.isOpen(0));
    f.send(f.step(vec2(0.0f)));
    ASSERT_TRUE(f.ui.cursor(0).inRecipes);
    // The first tile is ready; A crafts it.
    const std::vector<game::RecipeEntry> book = f.ui.recipeBook(0);
    ASSERT_EQ(book[0].state, game::RecipeState::Ready);
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.last().op, 'c');
    EXPECT_EQ(f.last().a, book[0].recipe);
    // Station-only and missing entries are not asked for.
    const usize chest = indexOf(book, f.item("chest"));
    ASSERT_LT(chest, book.size());
    EXPECT_EQ(book[chest].state, game::RecipeState::NeedsStation);
    for (usize i = 0; i < chest % 8; ++i)
        f.tap({1.0f, 0.0f});
    for (usize i = 0; i < chest / 8; ++i)
        f.tap({0.0f, -1.0f});
    ASSERT_EQ(f.ui.cursor(0).recipe, book[chest].recipe);
    const usize calls = f.access.calls.size();
    f.send(f.pad(Action::Jump));
    EXPECT_EQ(f.access.calls.size(), calls);
    // X: craftable only. LT / RT: tabs, wrapping.
    f.send(f.pad(Action::PickBlock));
    EXPECT_TRUE(f.ui.craftableOnly(0));
    EXPECT_EQ(f.ui.cursor(0).recipe, book[chest].recipe) << "the chosen recipe stays chosen";
    f.send(f.pad(Action::Place));
    EXPECT_EQ(f.ui.recipeTab(0), game::RecipeTab::Building);
    f.send(f.pad(Action::Break));
    f.send(f.pad(Action::Break));
    EXPECT_EQ(f.ui.recipeTab(0), game::RecipeTab::Materials);
    EXPECT_EQ(f.access.inv.slots[0].count, 8) << "the triggers switch tabs in the book, never throw";
    // The book draws (tabs, tiles, details) without trouble at any size.
    for (uvec2 fb : {uvec2(1600, 900), uvec2(640, 360), uvec2(3840, 2160)}) {
        std::vector<render::UiQuad> q;
        f.ui.build(fb, 0.016f, q);
        EXPECT_GT(q.size(), 100u);
    }
}
