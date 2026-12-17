// Circuits (dc/world/circuits.hpp, docs/circuits.md): the block layout, the
// logic rules, shapes, and in the sim: wires carrying plain on/off power,
// the logic block's three modes, lamps, doors, buttons, plates, pistons and hoppers.

#include "blocks.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/shapes.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <set>
#include <span>

using namespace dc;
using world::CircuitKind;
using world::LogicOp;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    world::CircuitTable t{r};
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
};

// A flat, empty world; without content any block may be placed (and used) freely.
struct CircuitWorld {
    Game g;
    std::shared_ptr<const items::Content> content;
    sim::Sim sim;
    net::PlayerId p;
    i32 y;
    u32 seq = 0;
    f32 yaw = 0.0f; // looking North (-Z)
    f32 pitch = 0.0f;

    explicit CircuitWorld(bool withContent = false)
        : content(withContent ? game::loadGameContent(g.r, DC_CONTENT_FILE) : nullptr), sim(g.r, [&] {
              sim::SimConfig c;
              c.checkBreakTime = false;
              c.viewRadiusChunks = 2;
              c.spawnCreatures = false;
              c.generator.surfaceAmplitude = 0;
              c.generator.caveDensity = 0.0f;
              c.content = content;
              c.dayLengthSeconds = 0.0f;
              return c;
          }()),
          p(sim.addPlayer("Dante")), y(sim.generator().surfaceHeight(0, 0)) {
        run(20);
    }

    net::ContainerSnapshot container; // the last open container the sim sent
    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        c.move.yaw = yaw;
        c.move.pitch = pitch;
        c.pitch = pitch;
        sim::TickResult r = sim.tick(std::span(&c, 1));
        for (const net::ContainerSnapshot& s : r.containers)
            container = s;
        return r;
    }
    u8 slotOf(items::ItemId item) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (sim.player(p)->inventory.slot(i).item == item)
                return i;
        return 255;
    }
    static net::InventoryRequest open(ivec3 v) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenContainer;
        r.container = v;
        return r;
    }
    static net::InventoryRequest move(u32 from, u32 to) {
        return {net::InventoryOp::MoveSlot, 0, 1, static_cast<u8>(from), static_cast<u8>(to)};
    }
    // How many of `item` the storage block at `v` holds (opens it).
    u32 count(ivec3 v, items::ItemId item) {
        send({}, open(v));
        send();
        u32 n = 0;
        for (const net::SlotState& st : container.slots)
            if (st.item == item)
                n += st.count;
        return n;
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i)
            send();
    }
    // Places `family` into the air cell `at`, clicking the block below it.
    world::BlockId place(world::BlockId family, ivec3 at) {
        send({net::EditKind::Place, at - ivec3(0, 1, 0), {0, 1, 0}, family});
        return this->at(at);
    }
    void use(ivec3 v) { send({net::EditKind::Place, v, {0, 1, 0}, world::kAir}); }
    void dig(ivec3 v) { send({net::EditKind::Break, v, {0, 1, 0}, world::kAir}); }
    world::BlockId at(ivec3 v) const { return sim.world().getBlock(v); }
    const world::CircuitPart& part(ivec3 v) const { return g.t.part(at(v)); }
    bool on(ivec3 v) const { return part(v).on; }
};

} // namespace

TEST(Circuits, BlocksAreRegisteredLastInFamilies) {
    Game g;
    const world::CircuitBlocks& c = g.b.circuits;
    ASSERT_TRUE(g.t.valid());
    EXPECT_EQ(g.t.blocks().wire, c.wire);
    EXPECT_EQ(c.hopper + 4u, g.r.size() - 1) << "circuit blocks are the newest ids";
    for (world::BlockId f : {c.wire, c.lever, c.button, c.pressurePlate, c.powerBlock, c.logic, c.lamp, c.piston,
                             c.stickyPiston, c.hopper})
        EXPECT_EQ(g.r.info(f).family, f);
    // Every on/off, facing and extended state breaks into its family's item.
    EXPECT_EQ(g.r.info(g.block("wire_on")).family, c.wire);
    EXPECT_EQ(g.r.info(g.block("lever_on_west")).family, c.lever);
    EXPECT_EQ(g.r.info(g.block("logic_block_not_on_south")).family, c.logic);
    EXPECT_EQ(g.r.info(g.block("piston_extended_up")).family, c.piston);
    EXPECT_EQ(g.r.info(g.block("hopper_east")).family, c.hopper);
    EXPECT_EQ(g.r.info(g.block("lamp_on")).lightEmission, 15);
    EXPECT_EQ(g.r.info(c.lamp).lightEmission, 0);
    // The logic block's three modes are three shapes.
    EXPECT_EQ(g.r.shape(c.logic), world::BlockShape::LogicAnd);
    EXPECT_EQ(g.r.shape(g.block("logic_block_or")), world::BlockShape::LogicOr);
    EXPECT_EQ(g.r.shape(g.block("logic_block_not")), world::BlockShape::LogicNot);
    EXPECT_FALSE(g.r.isSolid(c.wire));
    EXPECT_TRUE(g.r.isSolid(c.logic));
}

TEST(Circuits, TableFindsEveryPartAndSwitchesItOn) {
    Game g;
    for (usize i = 0; i < g.r.size(); ++i) {
        const auto id = static_cast<world::BlockId>(i);
        const world::CircuitPart& p = g.t.part(id);
        if (p.kind == CircuitKind::None || p.kind == CircuitKind::Door)
            continue;
        EXPECT_EQ(g.t.find(p), id) << g.r.info(id).name;
        EXPECT_EQ(g.t.withOn(g.t.withOn(id, !p.on), p.on), id) << g.r.info(id).name;
    }
    EXPECT_EQ(g.t.kind(g.block("oak_door_open_top")), CircuitKind::Door);
    EXPECT_EQ(g.t.kind(g.block("stone")), CircuitKind::None);
    const world::CircuitPart& e = g.t.part(g.block("sticky_piston_extended_down"));
    EXPECT_EQ(e.kind, CircuitKind::Piston);
    EXPECT_TRUE(e.on && e.sticky);
    EXPECT_EQ(e.pitch, -1);
}

TEST(Circuits, LogicRulesArePlainOnOff) {
    // AND: every connected input on (at least one connected).
    EXPECT_FALSE(world::logicOutput(LogicOp::And, 0, 0));
    EXPECT_TRUE(world::logicOutput(LogicOp::And, 1, 1));
    EXPECT_FALSE(world::logicOutput(LogicOp::And, 2, 1));
    EXPECT_TRUE(world::logicOutput(LogicOp::And, 3, 3));
    EXPECT_FALSE(world::logicOutput(LogicOp::Or, 3, 0));
    EXPECT_TRUE(world::logicOutput(LogicOp::Or, 3, 1));
    EXPECT_TRUE(world::logicOutput(LogicOp::Not, 0, 0));
    EXPECT_TRUE(world::logicOutput(LogicOp::Not, 1, 0));
    EXPECT_FALSE(world::logicOutput(LogicOp::Not, 1, 1));
    EXPECT_EQ(world::nextLogicOp(LogicOp::And), LogicOp::Or);
    EXPECT_EQ(world::nextLogicOp(LogicOp::Not), LogicOp::And);
    std::array<ivec3, 3> in{};
    ASSERT_EQ(world::logicInputSides(LogicOp::And, world::Facing::North, in), 3u);
    EXPECT_EQ(in[0], ivec3(0, 0, 1));  // back
    EXPECT_EQ(in[1], ivec3(-1, 0, 0)); // left (west)
    EXPECT_EQ(in[2], ivec3(1, 0, 0));  // right (east)
    ASSERT_EQ(world::logicInputSides(LogicOp::Not, world::Facing::East, in), 1u);
    EXPECT_EQ(in[0], ivec3(-1, 0, 0));
}

TEST(Circuits, ShapesShowTheModeAndWireLinks) {
    Game g;
    auto boxes = [&](const char* name, u8 links = 0) { return world::shapeBoxes(g.r.info(g.block(name)), links); };
    const u32 andBoxes = boxes("logic_block").count, orBoxes = boxes("logic_block_or").count,
              notBoxes = boxes("logic_block_not").count;
    EXPECT_NE(andBoxes, orBoxes);
    EXPECT_NE(orBoxes, notBoxes);
    EXPECT_NE(andBoxes, notBoxes);
    // A lone wire is a dot; joined both ways it is a cross; a step up adds a strip up the wall.
    EXPECT_EQ(boxes("wire").count, 1u);
    EXPECT_EQ(boxes("wire", world::kLinkPosX).count, 3u) << "one link runs straight across";
    EXPECT_EQ(boxes("wire", static_cast<u8>(world::kLinkPosX | world::kLinkNegZ)).count, 3u);
    EXPECT_EQ(boxes("wire", 15).count, 5u);
    EXPECT_EQ(boxes("wire", static_cast<u8>(u8{world::kLinkPosX} | u8{world::kWireUpPosX})).count, 4u);
    EXPECT_EQ(world::shapeBoxes(g.r.info(g.block("wire")), 15, true).count, 0u) << "walked through";
    // Wires join wires one step up or down, and other parts only side by side.
    EXPECT_TRUE(world::wireJoins(g.t, g.block("wire_on"), {1, 1, 0}));
    EXPECT_TRUE(world::wireJoins(g.t, g.block("lamp"), {1, 0, 0}));
    EXPECT_FALSE(world::wireJoins(g.t, g.block("lamp"), {1, -1, 0}));
    EXPECT_FALSE(world::wireJoins(g.t, g.block("stone"), {1, 0, 0}));
    // A logic block facing North: output at its -Z side, inputs at +Z, -X and +X.
    const world::BlockId andN = g.block("logic_block");
    EXPECT_TRUE(world::wireJoins(g.t, andN, {0, 0, 1}));  // wire north of the block, at its output
    EXPECT_TRUE(world::wireJoins(g.t, andN, {0, 0, -1})); // wire south of it, at its back
    EXPECT_TRUE(world::wireJoins(g.t, andN, {1, 0, 0}));
    EXPECT_FALSE(world::wireJoins(g.t, g.block("logic_block_not"), {1, 0, 0})) << "NOT has no side inputs";
    // Pistons point six ways: up puts the head box at the top.
    const world::ShapeBoxes head = world::shapeBoxes(g.r.info(g.block("piston_head")));
    EXPECT_FLOAT_EQ(head.boxes[0].max.y, 1.0f);
    EXPECT_FLOAT_EQ(head.boxes[0].min.y, 0.75f);
}

TEST(Circuits, PlacementFollowsTheView) {
    Game g;
    const world::CircuitBlocks& c = g.b.circuits;
    // Looking North: a logic block sends its output North, a lever throws North,
    // a piston faces back at the player (South).
    EXPECT_EQ(world::circuitPlacement(g.t, c.logic, 0.0f, 0.0f, {0, 1, 0}), c.logic);
    EXPECT_EQ(g.t.part(world::circuitPlacement(g.t, c.logic, -1.5708f, 0.0f, {0, 1, 0})).facing, world::Facing::East);
    EXPECT_EQ(world::circuitPlacement(g.t, c.piston, 0.0f, 0.0f, {0, 1, 0}), g.block("piston_south"));
    EXPECT_EQ(world::circuitPlacement(g.t, c.piston, 0.0f, -1.2f, {0, 1, 0}), g.block("piston"));
    EXPECT_EQ(world::circuitPlacement(g.t, c.piston, 0.0f, 1.2f, {0, 1, 0}), g.block("piston_down"));
    // Hoppers: on top of a block the spout points down, on a side it points into the block.
    EXPECT_EQ(world::circuitPlacement(g.t, c.hopper, 0.0f, 0.0f, {0, 1, 0}), c.hopper);
    EXPECT_EQ(world::circuitPlacement(g.t, c.hopper, 0.0f, 0.0f, {1, 0, 0}), g.block("hopper_west"));
    EXPECT_EQ(world::circuitPlacement(g.t, g.block("stone"), 0.0f, 0.0f, {0, 1, 0}), g.block("stone"));
}

TEST(Circuits, LeverPowersAWireAndItsLamp) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const ivec3 lever{-2, y, -3}, lamp{3, y, -3};
    w.place(c.lever, lever);
    for (i32 x = -1; x <= 2; ++x)
        ASSERT_EQ(w.g.t.kind(w.place(c.wire, {x, y, -3})), CircuitKind::Wire);
    w.place(c.lamp, lamp);
    w.run(5);
    EXPECT_FALSE(w.on(lamp));
    EXPECT_FALSE(w.on({0, y, -3}));
    w.use(lever);
    w.run(3);
    EXPECT_TRUE(w.on(lever));
    EXPECT_TRUE(w.on({0, y, -3})) << "the whole wire carries power";
    EXPECT_TRUE(w.on({2, y, -3}));
    EXPECT_EQ(w.at(lamp), w.g.block("lamp_on"));
    w.use(lever);
    w.run(3);
    EXPECT_FALSE(w.on({0, y, -3}));
    EXPECT_EQ(w.at(lamp), c.lamp);
    // Wire needs a floor: it can't hang in the air, and it breaks when its floor goes.
    EXPECT_EQ(w.place(c.wire, {0, y + 2, -3}), world::kAir);
    w.dig({1, y - 1, -3});
    w.run(3);
    EXPECT_EQ(w.at({1, y, -3}), world::kAir);
}

TEST(Circuits, WiresStepUpAndDownBlocks) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const world::BlockId stone = w.g.block("stone");
    w.place(stone, {1, y, -3});
    w.place(c.lever, {-1, y, -3});
    w.place(c.wire, {0, y, -3});
    w.place(c.wire, {1, y + 1, -3}); // on top of the stone
    w.place(c.wire, {2, y, -3});     // and down the other side
    w.place(c.lamp, {3, y, -3});
    w.use({-1, y, -3});
    w.run(3);
    EXPECT_TRUE(w.on({1, y + 1, -3}));
    EXPECT_TRUE(w.on({2, y, -3}));
    EXPECT_TRUE(w.on({3, y, -3}));
}

TEST(Circuits, LogicBlockModes) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const ivec3 logic{0, y, -3}, left{-1, y, -3}, right{1, y, -3}, lamp{0, y, -4};
    ASSERT_EQ(w.place(c.logic, logic), c.logic); // AND, output North
    w.place(c.lever, left);
    w.place(c.lever, right);
    w.place(c.lamp, lamp);
    auto settle = [&] { w.run(8); };
    auto set = [&](ivec3 lever, bool on) {
        if (w.on(lever) != on)
            w.use(lever);
    };
    struct Row {
        bool a, b, andOut, orOut;
    };
    for (const Row& r : {Row{false, false, false, false}, Row{true, false, false, true}, Row{false, true, false, true},
                         Row{true, true, true, true}}) {
        set(left, r.a);
        set(right, r.b);
        settle();
        EXPECT_EQ(w.on(logic), r.andOut) << "AND " << r.a << r.b;
        EXPECT_EQ(w.on(lamp), r.andOut) << "the lamp in front follows the output";
    }
    w.use(logic); // -> OR
    EXPECT_EQ(w.g.r.shape(w.at(logic)), world::BlockShape::LogicOr);
    for (const Row& r : {Row{false, false, false, false}, Row{true, false, false, true}, Row{false, true, false, true}}) {
        set(left, r.a);
        set(right, r.b);
        settle();
        EXPECT_EQ(w.on(logic), r.orOut) << "OR " << r.a << r.b;
    }
    w.use(logic); // -> NOT: reads only the back, which has nothing: on
    EXPECT_EQ(w.g.r.shape(w.at(logic)), world::BlockShape::LogicNot);
    set(left, true);
    settle();
    EXPECT_TRUE(w.on(logic)) << "NOT ignores its sides";
    const ivec3 back{0, y, -2};
    w.place(c.lever, back);
    w.use(back);
    settle();
    EXPECT_FALSE(w.on(logic));
    EXPECT_FALSE(w.on(lamp));
    w.use(logic); // -> AND again
    EXPECT_EQ(w.at(logic), c.logic);
}

TEST(Circuits, ANotFeedingItselfBlinks) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    // NOT facing North at (0,-3); its output wire runs round to its back.
    w.place(c.logic, {0, y, -3});
    w.use({0, y, -3});
    w.use({0, y, -3});
    ASSERT_EQ(w.g.t.part(w.at({0, y, -3})).op, LogicOp::Not);
    for (ivec3 v : {ivec3(0, y, -4), ivec3(1, y, -4), ivec3(1, y, -3), ivec3(1, y, -2), ivec3(0, y, -2)})
        w.place(c.wire, v);
    std::set<bool> seen;
    u32 flips = 0;
    bool last = w.on({0, y, -3});
    for (int i = 0; i < 60; ++i) {
        w.send();
        const bool now = w.on({0, y, -3});
        flips += now != last ? 1u : 0u;
        last = now;
        seen.insert(now);
    }
    EXPECT_EQ(seen.size(), 2u);
    EXPECT_GE(flips, 6u) << "a clock, not a lock-up";
}

TEST(Circuits, ButtonsSpringBackAndPlatesFollowFeet) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    w.place(c.button, {0, y, -3});
    w.place(c.lamp, {1, y, -3});
    w.use({0, y, -3});
    w.run(2);
    EXPECT_TRUE(w.on({1, y, -3}));
    w.run(35);
    EXPECT_FALSE(w.on({0, y, -3})) << "a button is on for one second";
    EXPECT_FALSE(w.on({1, y, -3}));
    // A plate under the player's feet: on while they stand there.
    const ivec3 feet = world::voxelAt(w.sim.player(w.p)->move.position);
    const ivec3 plate = feet + ivec3(0, 0, 0);
    w.place(c.lamp, plate + ivec3(1, 0, 0));
    w.place(c.pressurePlate, plate);
    w.run(3);
    if (w.at(plate) != world::kAir) { // placing where the player stands may be refused for solid blocks only
        EXPECT_TRUE(w.on(plate));
        EXPECT_TRUE(w.on(plate + ivec3(1, 0, 0)));
    }
}

TEST(Circuits, PowerOpensAndClosesDoors) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const ivec3 door{0, y, -3};
    w.send({net::EditKind::Place, door - ivec3(0, 1, 0), {0, 1, 0}, w.g.b.doors.oak});
    ASSERT_EQ(w.g.t.kind(w.at(door)), CircuitKind::Door);
    w.place(c.lever, {1, y, -3});
    w.use({1, y, -3});
    w.run(3);
    EXPECT_TRUE(w.on(door));
    EXPECT_TRUE(w.on(door + ivec3(0, 1, 0)));
    w.use({1, y, -3});
    w.run(3);
    EXPECT_FALSE(w.on(door));
}

TEST(Circuits, PistonsPushAndStickyPistonsPull) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const world::BlockId stone = w.g.block("stone"), cobble = w.g.block("cobblestone");
    w.yaw = 1.5708f; // looking West: a piston faces back East
    const ivec3 piston{-2, y, -3};
    ASSERT_EQ(w.place(c.stickyPiston, piston), w.g.block("sticky_piston_east"));
    w.place(stone, {-1, y, -3});
    w.place(cobble, {0, y, -3});
    w.place(c.lever, {-2, y, -2});
    w.use({-2, y, -2});
    w.run(3);
    EXPECT_EQ(w.at(piston), w.g.block("sticky_piston_extended_east"));
    EXPECT_EQ(w.at({-1, y, -3}), w.g.block("sticky_piston_head_east"));
    EXPECT_EQ(w.at({0, y, -3}), stone);
    EXPECT_EQ(w.at({1, y, -3}), cobble);
    w.use({-2, y, -2});
    w.run(3);
    EXPECT_EQ(w.at(piston), w.g.block("sticky_piston_east"));
    EXPECT_EQ(w.at({-1, y, -3}), stone) << "a sticky piston pulls the block back";
    EXPECT_EQ(w.at({0, y, -3}), world::kAir);
    EXPECT_EQ(w.at({1, y, -3}), cobble);
}

TEST(Circuits, PistonsStopAtTheLimitAndPushPlayersUp) {
    CircuitWorld w;
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const world::BlockId stone = w.g.block("stone");
    const vec3 home = w.sim.player(w.p)->move.position;
    w.yaw = 1.5708f;
    const ivec3 piston{-4, y, -3};
    w.place(c.piston, piston);
    for (i32 x = -3; x <= -3 + static_cast<i32>(world::kPistonPushLimit); ++x) { // 13 blocks: too many
        w.sim.teleport(w.p, vec3(static_cast<f32>(x) + 0.5f, static_cast<f32>(y), 0.5f));
        w.place(stone, {x, y, -3});
    }
    w.sim.teleport(w.p, home);
    w.run(2);
    w.place(c.powerBlock, {-4, y, -2});
    w.run(3);
    EXPECT_EQ(w.at(piston), w.g.block("piston_east")) << "more than 12 blocks: it can't move";
    w.dig({9, y, -3}); // 12 is fine
    w.run(3);
    w.sim.teleport(w.p, vec3(9.5f, static_cast<f32>(y), 0.5f));
    w.dig({9, y, -3});
    w.sim.teleport(w.p, home);
    w.dig({-4, y, -2});
    w.place(c.powerBlock, {-4, y, -2});
    w.run(3);
    EXPECT_EQ(w.at(piston), w.g.block("piston_extended_east"));
    // An upward piston under a player lifts them a block.
    w.yaw = 0.0f;
    w.pitch = -1.2f; // looking down
    const ivec3 under{2, y - 1, -2};
    w.dig(under);
    w.send({net::EditKind::Place, under - ivec3(0, 1, 0), {0, 1, 0}, c.piston});
    ASSERT_EQ(w.at(under), c.piston) << "a piston placed looking down points up";
    w.sim.teleport(w.p, vec3(2.5f, static_cast<f32>(y), -1.5f));
    w.run(5);
    const f32 before = w.sim.player(w.p)->move.position.y;
    w.dig(under + ivec3(1, 0, 0));
    w.place(c.powerBlock, under + ivec3(1, 0, 0));
    w.run(2);
    EXPECT_EQ(w.at(under + ivec3(0, 1, 0)), w.g.block("piston_head"));
    EXPECT_GE(w.sim.player(w.p)->move.position.y, before + 0.9f);
}

TEST(Circuits, HoppersMoveItemsDownAndStopWhenPowered) {
    CircuitWorld w(true);
    const world::CircuitBlocks& c = w.g.b.circuits;
    const i32 y = w.y + 1;
    const world::BlockId chest = w.content->chests.empty() ? world::kInvalidBlock : w.content->chests[0];
    ASSERT_NE(chest, world::kInvalidBlock);
    const items::ItemId hopperItem = w.content->items.find("hopper").value();
    const items::ItemId chestItem = w.content->items.find("chest").value();
    const items::ItemId cobble = w.content->items.find("cobblestone").value();
    ASSERT_EQ(w.sim.give(w.p, {chestItem, 2, 0}), 0u); // slot 0
    ASSERT_EQ(w.sim.give(w.p, {hopperItem, 1, 0}), 0u); // slot 1
    // chest (bottom) <- hopper <- chest (top)
    const ivec3 bottom{0, y, -3}, hopper{0, y + 1, -3}, top{0, y + 2, -3};
    auto placeSlot = [&](items::ItemId item, world::BlockId b, ivec3 at) {
        w.send({net::EditKind::Place, at - ivec3(0, 1, 0), {0, 1, 0}, b}, {}, w.slotOf(item));
    };
    placeSlot(chestItem, chest, bottom);
    placeSlot(hopperItem, c.hopper, hopper);
    placeSlot(chestItem, chest, top);
    ASSERT_EQ(w.at(hopper), c.hopper);
    ASSERT_EQ(w.at(top), chest);
    // Put 5 cobblestone in the top chest.
    ASSERT_EQ(w.sim.give(w.p, {cobble, 5, 0}), 0u);
    w.send({}, CircuitWorld::open(top));
    w.send({}, CircuitWorld::move(w.slotOf(cobble), net::kContainerSlotBase));
    EXPECT_EQ(w.container.kind, net::ContainerKind::Chest);
    w.run(8 * 12);
    EXPECT_EQ(w.count(top, cobble), 0u);
    EXPECT_EQ(w.count(bottom, cobble), 5u) << "through the hopper into the chest below";
    // A hopper's screen shows its five slots.
    w.count(hopper, cobble);
    EXPECT_EQ(w.container.slots.size(), world::kHopperSlots);
    // Powered, a hopper holds still.
    w.send({}, CircuitWorld::open(bottom)); // something else open while the top chest fills
    const items::ItemId power = w.content->items.find("power_block").value();
    ASSERT_EQ(w.sim.give(w.p, {power, 2, 0}), 0u);
    placeSlot(power, c.powerBlock, hopper + ivec3(1, -1, 0));
    placeSlot(power, c.powerBlock, hopper + ivec3(1, 0, 0));
    ASSERT_EQ(w.at(hopper + ivec3(1, 0, 0)), c.powerBlock);
    ASSERT_EQ(w.sim.give(w.p, {cobble, 3, 0}), 0u);
    w.send({}, CircuitWorld::open(top));
    w.send({}, CircuitWorld::move(w.slotOf(cobble), net::kContainerSlotBase));
    w.run(8 * 6);
    EXPECT_EQ(w.count(top, cobble), 3u);
    EXPECT_EQ(w.count(bottom, cobble), 5u);
}
