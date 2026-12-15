// Furnaces: fuel values and smelting recipes in the game's content file, the
// furnace rules (dc/items/furnace.hpp), the server ticking a placed furnace
// that players open and fill, saving, the wire format and the furnace screen.

#include <gtest/gtest.h>

#include <filesystem>

#include "blocks.hpp"
#include "dc/items/furnace.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "render_internal.hpp"

using namespace dc;
using platform::Action;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;
constexpr f32 kSmelt = 10.0f;

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
    const items::Recipe& recipe(const char* name) const { return content->recipes.get(content->recipes.find(name)); }
};

// Runs a furnace for `seconds` at the sim's tick rate.
void run(const Game& g, items::FurnaceState& f, f32 seconds) {
    const int ticks = static_cast<int>(seconds * 30.0f + 0.5f);
    for (int i = 0; i < ticks; ++i)
        items::stepFurnace(*g.content, f, kDt, kSmelt);
}

} // namespace

TEST(FurnaceContent, FuelValuesFollowMinecraft) {
    Game g;
    const items::Content& c = *g.content;
    EXPECT_EQ(c.fuelSmelts(g.item("coal")), 8.0f);
    EXPECT_EQ(c.fuelSmelts(g.item("charcoal")), 8.0f);
    for (const char* wood : {"oak", "pine", "blackwood", "birch", "jungle", "acacia", "dark_oak", "cherry"}) {
        EXPECT_EQ(c.fuelSmelts(g.item((std::string(wood) + "_log").c_str())), 1.5f) << wood;
        EXPECT_EQ(c.fuelSmelts(g.item((std::string(wood) + "_planks").c_str())), 1.5f) << wood;
        // Every log burns down to charcoal.
        const items::Recipe& r = g.recipe(("charcoal_from_" + std::string(wood) + "_log").c_str());
        EXPECT_TRUE(r.smelting);
        EXPECT_EQ(r.output, g.stack("charcoal", 1));
    }
    EXPECT_EQ(c.fuelSmelts(g.item("stick")), 0.5f);
    EXPECT_EQ(c.fuelSmelts(g.item("iron_ore")), 0.0f);
    EXPECT_EQ(c.fuelSmelts(g.item("cobblestone")), 0.0f);
    EXPECT_EQ(c.furnaceBlock, g.b.crafting.furnace);
    EXPECT_TRUE(c.isFurnace(g.b.crafting.furnace));
    EXPECT_FALSE(c.isFurnace(g.b.crafting.workbench));
}

TEST(FurnaceContent, SmeltingTakesOneInputAndNoCoal) {
    Game g;
    u32 smelting = 0;
    for (const items::Recipe& r : g.content->recipes.all()) {
        EXPECT_EQ(r.smelting, r.station == "furnace") << r.name;
        if (!r.smelting)
            continue;
        ++smelting;
        ASSERT_EQ(r.inputs.size(), 1u) << r.name;
        EXPECT_NE(r.inputs[0].item, g.item("coal")) << r.name << " still lists coal: fuel goes in the fuel slot";
    }
    EXPECT_GE(smelting, 16u);
    EXPECT_EQ(g.recipe("iron_ingot").inputs[0], g.stack("iron_ore", 1));
    EXPECT_EQ(items::smeltingRecipeFor(*g.content, g.stack("iron_ore", 1)), g.content->recipes.find("iron_ingot"));
    EXPECT_EQ(items::smeltingRecipeFor(*g.content, g.stack("stick", 5)), items::kNoRecipe);
    // Torches from charcoal as from coal.
    EXPECT_EQ(g.recipe("torch_from_charcoal").output, g.stack("torch", 4));
    EXPECT_EQ(g.recipe("torch_from_charcoal").inputs.size(), 2u);
}

TEST(FurnaceContent, SmeltingRecipesWithTwoInputsAreErrors) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content c;
    const items::ContentLoadResult res = items::loadContent(
        "[item coal]\n[recipe bad]\nin = cobblestone, coal\nout = stone\nstation = furnace\n"
        "[fuel]\ncoal = 8\ntag:nothing = 2\n",
        r, c);
    EXPECT_FALSE(res.ok());
    EXPECT_EQ(c.recipes.find("bad"), items::kNoRecipe);
    EXPECT_EQ(c.fuelSmelts(*c.items.find("coal")), 8.0f);
    EXPECT_FALSE(res.warnings.empty()); // no item has tag 'nothing'
}

TEST(Furnace, OneCoalSmeltsEightItems) {
    Game g;
    items::FurnaceState f;
    f.slots[items::kFurnaceInput] = g.stack("iron_ore", 10);
    f.slots[items::kFurnaceFuel] = g.stack("coal", 1);
    run(g, f, 1.0f);
    EXPECT_TRUE(f.burning());
    EXPECT_TRUE(f.slots[items::kFurnaceFuel].empty()); // taken when lit
    run(g, f, 79.0f);
    EXPECT_EQ(f.slots[items::kFurnaceOutput], g.stack("iron_ingot", 8));
    EXPECT_EQ(f.slots[items::kFurnaceInput], g.stack("iron_ore", 2));
    EXPECT_FALSE(f.burning());
    run(g, f, 30.0f); // no fuel: nothing more
    EXPECT_EQ(f.slots[items::kFurnaceOutput].count, 8u);
}

TEST(Furnace, LogsAndSticksBurnShorter) {
    Game g;
    items::FurnaceState f;
    f.slots[items::kFurnaceInput] = g.stack("sand", 5);
    f.slots[items::kFurnaceFuel] = g.stack("oak_planks", 1);
    run(g, f, 20.0f);
    EXPECT_EQ(f.slots[items::kFurnaceOutput], g.stack("glass", 1)); // 1.5 smelts: one glass and half of the next
    EXPECT_FALSE(f.burning());
    f.slots[items::kFurnaceFuel] = g.stack("stick", 2);
    run(g, f, 10.0f); // two sticks: one more smelt
    EXPECT_EQ(f.slots[items::kFurnaceOutput], g.stack("glass", 2));
}

TEST(Furnace, FuelWaitsForSomethingToCook) {
    Game g;
    items::FurnaceState f;
    f.slots[items::kFurnaceFuel] = g.stack("coal", 3);
    run(g, f, 5.0f); // empty input: not lit
    EXPECT_FALSE(f.burning());
    EXPECT_EQ(f.slots[items::kFurnaceFuel].count, 3u);
    f.slots[items::kFurnaceInput] = g.stack("cobblestone", 1);
    run(g, f, 10.0f);
    EXPECT_EQ(f.slots[items::kFurnaceOutput], g.stack("stone", 1));
    EXPECT_EQ(f.slots[items::kFurnaceFuel].count, 2u);
    EXPECT_TRUE(f.burning()); // the started coal burns on with nothing in it
    // A full output stops the furnace without lighting more fuel.
    f = {};
    f.slots[items::kFurnaceInput] = g.stack("iron_ore", 1);
    f.slots[items::kFurnaceFuel] = g.stack("coal", 1);
    f.slots[items::kFurnaceOutput] = g.stack("gold_ingot", 1); // something else
    run(g, f, 12.0f);
    EXPECT_FALSE(f.burning());
    EXPECT_EQ(f.slots[items::kFurnaceFuel].count, 1u);
    // Logs smelt into charcoal, which then fuels the furnace.
    f = {};
    f.slots[items::kFurnaceInput] = g.stack("birch_log", 3);
    f.slots[items::kFurnaceFuel] = g.stack("birch_log", 2);
    run(g, f, 30.0f);
    EXPECT_EQ(f.slots[items::kFurnaceOutput], g.stack("charcoal", 3));
}

TEST(Furnace, SlotsAcceptOnlyWhatFits) {
    Game g;
    const items::Content& c = *g.content;
    EXPECT_TRUE(items::furnaceAccepts(c, items::kFurnaceInput, g.stack("dirt", 1)));
    EXPECT_TRUE(items::furnaceAccepts(c, items::kFurnaceFuel, g.stack("coal", 1)));
    EXPECT_TRUE(items::furnaceAccepts(c, items::kFurnaceFuel, g.stack("oak_log", 1)));
    EXPECT_FALSE(items::furnaceAccepts(c, items::kFurnaceFuel, g.stack("iron_ore", 1)));
    EXPECT_FALSE(items::furnaceAccepts(c, items::kFurnaceOutput, g.stack("coal", 1)));
    EXPECT_TRUE(items::furnaceAccepts(c, items::kFurnaceOutput, {}));
}

TEST(Furnace, SaveRoundTrip) {
    Game g;
    std::vector<items::SavedFurnace> in(2);
    in[0].voxel = {12, -31, 4};
    in[0].state.slots = {g.stack("iron_ore", 5), g.stack("coal", 3), g.stack("iron_ingot", 2)};
    in[0].state.burnLeft = 6.5f;
    in[0].state.burnTotal = 80.0f;
    in[0].state.cookSeconds = 3.25f;
    in[1].voxel = {-1, 2, -3};
    in[1].state.slots[items::kFurnaceOutput] = g.stack("glass", 9);
    const std::string text = items::encodeFurnaces(in, g.content->items);
    std::vector<std::string> warnings;
    const std::vector<items::SavedFurnace> out = items::decodeFurnaces(text + "slot 0 dirt 1\nfurnace x\n",
                                                                        g.content->items, &warnings);
    ASSERT_EQ(out.size(), 2u);
    for (usize i = 0; i < 2; ++i) {
        EXPECT_EQ(out[i].voxel, in[i].voxel);
        EXPECT_EQ(out[i].state, in[i].state);
    }
    EXPECT_EQ(warnings.size(), 2u);
}

TEST(Furnace, ContainersOnTheWire) {
    net::ServerUpdate u;
    u.tick = 7;
    net::ContainerSnapshot c;
    c.player = 3;
    c.kind = net::ContainerKind::Furnace;
    c.voxel = {1, -2, 3};
    c.slots = {{4, 5, 0, 0}, {}, {6, 7, 0, 0}};
    c.burn = 200;
    c.cook = 17;
    u.containers = {c, net::ContainerSnapshot{3, net::ContainerKind::None, {}, {}, 0, 0, net::kInvalidEntity, 0, {}}};
    const auto bytes = net::encodeMessage(u);
    const auto back = net::decodeMessage(bytes);
    ASSERT_TRUE(back);
    EXPECT_EQ(std::get<net::ServerUpdate>(*back).containers, u.containers);

    net::ClientCommands cmds;
    net::PlayerCommand pc;
    pc.player = 1;
    pc.inventory.op = net::InventoryOp::OpenContainer;
    pc.inventory.container = {-5, 6, -7};
    cmds.commands = {pc};
    const auto b2 = net::decodeMessage(net::encodeMessage(cmds));
    ASSERT_TRUE(b2);
    const net::PlayerCommand& got = std::get<net::ClientCommands>(*b2).commands.at(0);
    EXPECT_EQ(got.inventory.op, net::InventoryOp::OpenContainer);
    EXPECT_EQ(got.inventory.container, ivec3(-5, 6, -7));
}

namespace {

// Flat world with the game's content and one player next to a furnace.
struct FurnaceSim {
    Game g;
    std::filesystem::path dir;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    u32 seq = 0;
    ivec3 at{0};

    explicit FurnaceSim(std::filesystem::path saveDir = {}) : dir(std::move(saveDir)) { start(); }
    void start() {
        sim::SimConfig c;
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.spawnCreatures = false;
        c.content = g.content;
        c.saveDir = dir;
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
        for (int i = 0; i < 20; ++i)
            send();
        const vec3 pos = sim->player(p)->move.position;
        at = ivec3(static_cast<i32>(std::floor(pos.x)) + 2, static_cast<i32>(std::floor(pos.y)),
                   static_cast<i32>(std::floor(pos.z)));
    }
    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        return sim->tick(std::span(&c, 1));
    }
    const items::Inventory& inv() const { return sim->player(p)->inventory; }
    u8 slotOf(const char* name) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (inv().slot(i).item == g.item(name))
                return i;
        return 255;
    }
    void placeFurnace() {
        sim->give(p, g.stack("furnace", 1));
        send();
        ASSERT_EQ(send({net::EditKind::Place, at - ivec3(0, 1, 0), {0, 1, 0}, g.b.crafting.furnace}, {}, slotOf("furnace"))
                      .edits.size(),
                  1u);
    }
    static net::InventoryRequest open(ivec3 v) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenContainer;
        r.container = v;
        return r;
    }
    static net::InventoryRequest move(u32 from, u32 to, u8 count = 0) {
        return {count ? net::InventoryOp::MoveCount : net::InventoryOp::MoveSlot, 0, count ? count : u8{1},
                static_cast<u8>(from), static_cast<u8>(to)};
    }
    static constexpr u32 kIn = net::kContainerSlotBase + items::kFurnaceInput;
    static constexpr u32 kFuel = net::kContainerSlotBase + items::kFurnaceFuel;
    static constexpr u32 kOut = net::kContainerSlotBase + items::kFurnaceOutput;
};

} // namespace

TEST(FurnaceSim, PlayersOpenFillAndEmptyAFurnace) {
    FurnaceSim s;
    s.placeFurnace();
    // The smelting recipes cannot be crafted from the inventory any more.
    s.sim->give(s.p, s.g.stack("iron_ore", 3));
    s.sim->give(s.p, s.g.stack("coal", 2));
    s.send({}, {net::InventoryOp::Craft, s.g.content->recipes.find("iron_ingot"), 1, 0, 0});
    EXPECT_EQ(s.inv().count(s.g.item("iron_ingot")), 0u);

    // Nothing to open where there is no furnace.
    sim::TickResult r = s.send({}, FurnaceSim::open(s.at + ivec3(1, 0, 0)));
    EXPECT_TRUE(r.containers.empty());
    EXPECT_FALSE(s.sim->player(s.p)->containerOpen);

    r = s.send({}, FurnaceSim::open(s.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::Furnace);
    EXPECT_EQ(r.containers[0].voxel, s.at);
    EXPECT_EQ(r.containers[0].slots.size(), 3u);
    EXPECT_TRUE(s.send().containers.empty()); // unchanged: not sent again

    // Ore into the fuel slot is refused; into the input it goes.
    s.send({}, FurnaceSim::move(s.slotOf("iron_ore"), FurnaceSim::kFuel));
    EXPECT_EQ(s.inv().count(s.g.item("iron_ore")), 3u);
    s.send({}, FurnaceSim::move(s.slotOf("iron_ore"), FurnaceSim::kIn));
    s.send({}, FurnaceSim::move(s.slotOf("coal"), FurnaceSim::kFuel, 1));
    EXPECT_EQ(s.inv().count(s.g.item("iron_ore")), 0u);
    EXPECT_EQ(s.inv().count(s.g.item("coal")), 1u);
    const items::FurnaceState* f = s.sim->furnace(s.at);
    ASSERT_NE(f, nullptr);
    EXPECT_EQ(f->slots[items::kFurnaceInput], s.g.stack("iron_ore", 3));

    // It burns on the server: gauges go out to the player who has it open.
    r = s.send();
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_GT(r.containers[0].burn, 250);
    for (int i = 0; i < 30 * 31; ++i)
        s.send();
    EXPECT_EQ(f->slots[items::kFurnaceOutput], s.g.stack("iron_ingot", 3));
    EXPECT_TRUE(f->slots[items::kFurnaceInput].empty());

    // Take the ingots; nothing can be put back into the output.
    s.send({}, FurnaceSim::move(FurnaceSim::kOut, 20));
    EXPECT_EQ(s.inv().slot(20), s.g.stack("iron_ingot", 3));
    s.send({}, FurnaceSim::move(20, FurnaceSim::kOut));
    EXPECT_EQ(s.inv().slot(20), s.g.stack("iron_ingot", 3));

    // Closing sends a closed snapshot once.
    r = s.send({}, {net::InventoryOp::CloseContainer, 0, 1, 0, 0});
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::None);
    // Container slots mean nothing while it is closed.
    s.send({}, FurnaceSim::move(s.slotOf("coal"), FurnaceSim::kFuel));
    EXPECT_EQ(s.inv().count(s.g.item("coal")), 1u);
}

TEST(FurnaceSim, BreakingAFurnaceSpillsItsSlots) {
    FurnaceSim s;
    s.placeFurnace();
    s.sim->give(s.p, s.g.stack("sand", 4));
    s.send({}, FurnaceSim::open(s.at));
    s.send({}, FurnaceSim::move(s.slotOf("sand"), FurnaceSim::kIn));
    ASSERT_NE(s.sim->furnace(s.at), nullptr);
    s.sim->give(s.p, {s.g.item("wooden_pickaxe"), 1, 0, 0}); // furnaces drop only for a pickaxe
    s.send();
    const sim::TickResult r = s.send({net::EditKind::Break, s.at, {0, 1, 0}, world::kAir}, {}, s.slotOf("wooden_pickaxe"));
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(s.sim->furnace(s.at), nullptr);
    u32 sand = 0, furnaces = 0;
    for (const sim::Sim::DroppedItem& d : s.sim->droppedItems()) {
        sand += d.stack.item == s.g.item("sand") ? d.stack.count : 0u;
        furnaces += d.stack.item == s.g.item("furnace") ? d.stack.count : 0u;
    }
    EXPECT_EQ(sand, 4u);
    EXPECT_EQ(furnaces, 1u);
    // The player's screen closes with it.
    EXPECT_FALSE(s.sim->player(s.p)->containerOpen);
}

TEST(FurnaceSim, FurnacesAreSavedWithTheWorld) {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("dc_furnace_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
    std::filesystem::remove_all(dir);
    ivec3 at;
    {
        FurnaceSim s(dir);
        s.placeFurnace();
        at = s.at;
        s.sim->give(s.p, s.g.stack("cobblestone", 20));
        s.sim->give(s.p, s.g.stack("coal", 5));
        s.send({}, FurnaceSim::open(s.at));
        s.send({}, FurnaceSim::move(s.slotOf("cobblestone"), FurnaceSim::kIn));
        s.send({}, FurnaceSim::move(s.slotOf("coal"), FurnaceSim::kFuel));
        for (int i = 0; i < 30 * 11; ++i)
            s.send();
        ASSERT_TRUE(s.sim->save());
    }
    FurnaceSim s(dir);
    const items::FurnaceState* f = s.sim->furnace(at);
    ASSERT_NE(f, nullptr);
    EXPECT_EQ(f->slots[items::kFurnaceOutput], s.g.stack("stone", 1));
    EXPECT_EQ(f->slots[items::kFurnaceInput], s.g.stack("cobblestone", 19));
    EXPECT_EQ(f->slots[items::kFurnaceFuel], s.g.stack("coal", 4));
    EXPECT_TRUE(f->burning());
    std::filesystem::remove_all(dir);
}

// ---- Furnace screen -------------------------------------------------------------

namespace {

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
};

struct Screen {
    Game g;
    FakeAccess access;
    game::InventoryUi ui{access, *g.content, g.r, 1};

    Screen() {
        access.inv.slots.resize(items::kInventorySlots);
        net::ContainerSnapshot c;
        c.kind = net::ContainerKind::Furnace;
        c.slots.resize(items::kFurnaceSlots);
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
    void click(u32 slot, bool shift = false) {
        platform::InputSnapshot in = input(platform::DeviceKind::KeyboardMouse);
        in.hasCursor = true;
        in.cursor = ui.slotCentre(0, slot);
        in.pressed[static_cast<usize>(Action::Break)] = true;
        in.down[static_cast<usize>(Action::Break)] = true;
        if (shift)
            in.down[static_cast<usize>(Action::Crouch)] = true;
        send(in);
    }
    void tap(vec2 move) {
        platform::InputSnapshot in = input(platform::DeviceKind::Gamepad);
        in.move = move;
        send(in);
        send(input(platform::DeviceKind::Gamepad));
    }
    std::vector<render::UiQuad> frame() {
        std::vector<render::UiQuad> q;
        ui.build({1600, 900}, 0.016f, q);
        return q;
    }
};

} // namespace

TEST(FurnaceScreen, OpensWhenTheServerOpensAFurnace) {
    Screen s;
    s.frame();
    s.send(s.input(platform::DeviceKind::KeyboardMouse));
    EXPECT_TRUE(s.ui.furnaceOpen(0));
    EXPECT_FALSE(s.frame().empty());
    // Shift-click: ore to the input, coal to the fuel slot.
    s.put(10, "iron_ore", 5);
    s.put(11, "coal", 3);
    s.put(12, "dirt", 3);
    s.click(10, true);
    ASSERT_FALSE(s.access.calls.empty());
    EXPECT_EQ(s.access.calls.back().op, 'm');
    EXPECT_EQ(s.access.calls.back().a, 10u);
    EXPECT_EQ(s.access.calls.back().b, net::kContainerSlotBase + items::kFurnaceInput);
    s.click(11, true);
    EXPECT_EQ(s.access.calls.back().b, net::kContainerSlotBase + items::kFurnaceFuel);
    const usize before = s.access.calls.size();
    s.click(12, true); // dirt neither smelts nor burns
    EXPECT_EQ(s.access.calls.size(), before);
    // The output, shift-clicked, goes back into the inventory.
    s.access.box->slots[items::kFurnaceOutput] = {s.g.item("iron_ingot"), 2, 0, 0};
    s.click(net::kContainerSlotBase + items::kFurnaceOutput, true);
    EXPECT_EQ(s.access.calls.back().a, net::kContainerSlotBase + items::kFurnaceOutput);
    EXPECT_LT(s.access.calls.back().b, items::kInventorySlots);
    // Picking up coal and clicking the output slot puts nothing there.
    s.click(11);
    const usize n = s.access.calls.size();
    s.click(net::kContainerSlotBase + items::kFurnaceOutput);
    EXPECT_EQ(s.access.calls.size(), n);
    // E closes the screen and the furnace.
    s.press(Action::Inventory, platform::DeviceKind::KeyboardMouse);
    EXPECT_FALSE(s.ui.isOpen(0));
    EXPECT_EQ(s.access.calls.back().op, 'x');
}

TEST(FurnaceScreen, ControllerReachesTheFurnaceSlots) {
    Screen s;
    s.frame();
    s.send(s.input(platform::DeviceKind::Gamepad));
    ASSERT_TRUE(s.ui.furnaceOpen(0));
    s.put(0, "coal", 4);
    s.press(Action::Jump); // A: take the coal (screen starts on hotbar slot 0)
    EXPECT_EQ(s.ui.cursor(0).heldSlot, 0);
    s.press(Action::NextItem); // RB: the furnace pane, on the input
    EXPECT_TRUE(s.ui.cursor(0).inRecipes);
    EXPECT_EQ(s.ui.cursor(0).slot, net::kContainerSlotBase + items::kFurnaceInput);
    s.tap({0.0f, -1.0f}); // down: the fuel slot
    EXPECT_EQ(s.ui.cursor(0).slot, net::kContainerSlotBase + items::kFurnaceFuel);
    s.press(Action::Jump); // A: put it down
    EXPECT_EQ(s.access.calls.back().op, 'm');
    EXPECT_EQ(s.access.calls.back().a, 0u);
    EXPECT_EQ(s.access.calls.back().b, net::kContainerSlotBase + items::kFurnaceFuel);
    s.tap({1.0f, 0.0f}); // right: the output
    EXPECT_EQ(s.ui.cursor(0).slot, net::kContainerSlotBase + items::kFurnaceOutput);
    s.tap({-1.0f, 0.0f});
    s.tap({-1.0f, 0.0f}); // back to the inventory grid
    EXPECT_FALSE(s.ui.cursor(0).inRecipes);
    // The server closing it (furnace broken) closes the screen.
    s.access.box.reset();
    s.send(s.input(platform::DeviceKind::Gamepad));
    EXPECT_FALSE(s.ui.isOpen(0));
}

// With a Vulkan device: the furnace screen mid-smelt, written to the temp
// folder (dc_furnace_ui/) for a look.
TEST(FurnaceScreen, RendersOnTheGpu) {
    Screen s;
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    ASSERT_TRUE(r->loadBlockTextures(game::textureLayerNames(s.g.r, s.g.content.get()), DC_BLOCK_TEXTURE_DIR));
    s.put(0, "oak_log", 12);
    s.put(1, "cobblestone", 40);
    s.put(2, "charcoal", 5);
    s.put(3, "stick", 6);
    s.put(9, "coal", 7);
    s.put(10, "iron_ore", 9);
    s.put(11, "sand", 16);
    s.access.box->slots = {{s.g.item("iron_ore"), 6, 0, 0}, {s.g.item("coal"), 3, 0, 0}, {s.g.item("iron_ingot"), 2, 0, 0}};
    s.access.box->burn = 150;
    s.access.box->cook = 110;
    s.frame();
    s.send(s.input(platform::DeviceKind::Gamepad));
    s.press(Action::NextItem); // the frame on the furnace input
    render::View v;
    v.drawCrosshair = false;
    const auto dir = std::filesystem::temp_directory_path() / "dc_furnace_ui";
    std::filesystem::create_directories(dir);
    std::vector<render::UiQuad> quads;
    s.ui.build({d.width, d.height}, 0.016f, quads);
    r->setUiQuads(quads);
    r->render(std::span(&v, 1));
    std::vector<u8> px;
    uvec2 size;
    ASSERT_TRUE(r->readback(px, size));
    render::writePng(dir / "furnace.png", size.x, size.y, px);
    // The ingot icon in the output slot (the last build was at 1280x720).
    const vec2 c = s.ui.slotCentre(0, net::kContainerSlotBase + items::kFurnaceOutput);
    const u8* at = &px[(static_cast<usize>(c.y) * d.width + static_cast<usize>(c.x)) * 4];
    EXPECT_GT(static_cast<u32>(at[0]) + at[1] + at[2], 120u) << "iron ingot icon";
    EXPECT_EQ(r->validationMessageCount(), 0u);
}
