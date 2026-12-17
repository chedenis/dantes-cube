// Doors (dc/world/doors.hpp, docs/doors.md): the sixteen-id layout, the oak
// door's recipe, and in the sim: placing sets both halves, right-click opens
// and closes both, breaking either half removes the door and gives it back.

#include "blocks.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/doors.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/shapes.hpp"
#include "item_content.hpp"

#include <gtest/gtest.h>

#include <span>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

struct DoorSim {
    Game g;
    sim::Sim sim{g.r, [this] {
                     sim::SimConfig c;
                     c.checkBreakTime = false;
                     c.viewRadiusChunks = 2;
                     c.spawnCreatures = false;
                     c.generator.surfaceAmplitude = 0;
                     c.generator.caveDensity = 0.0f;
                     c.content = g.content;
                     return c;
                 }()};
    net::PlayerId p = sim.addPlayer("Dante");
    i32 y = sim.generator().surfaceHeight(0, 0);
    u32 seq = 0;
    f32 yaw = 0.0f; // looking North (-Z)

    sim::TickResult send(net::EditRequest edit = {}, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.selectedSlot = slot;
        c.move.yaw = yaw;
        return sim.tick(std::span(&c, 1));
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i)
            send();
    }
    world::BlockId at(ivec3 v) const { return sim.world().getBlock(v); }
};

} // namespace

TEST(Doors, AddDoorFamilyLaysOutSixteenParts) {
    world::BlockRegistry r;
    const world::BlockId door = world::addDoorFamily(r, "test_door", "door_bottom", "door_top", 4.5f);
    ASSERT_NE(door, world::kInvalidBlock);
    EXPECT_EQ(world::addDoorFamily(r, "test_door", "a", "b", 1.0f), world::kInvalidBlock) << "name taken";
    const world::DoorTable doors(r);
    ASSERT_EQ(doors.kinds().size(), 1u);
    EXPECT_EQ(doors.kinds()[0], door);
    static constexpr const char* kNames[16] = {
        "test_door", "test_door_east", "test_door_south", "test_door_west",
        "test_door_top", "test_door_top_east", "test_door_top_south", "test_door_top_west",
        "test_door_open", "test_door_open_east", "test_door_open_south", "test_door_open_west",
        "test_door_open_top", "test_door_open_top_east", "test_door_open_top_south", "test_door_open_top_west"};
    for (u32 i = 0; i < 16; ++i) {
        const world::BlockId id = static_cast<world::BlockId>(door + i);
        const world::BlockInfo& info = r.info(id);
        EXPECT_EQ(info.name, kNames[i]);
        EXPECT_EQ(info.family, door) << "every part breaks into the door item";
        EXPECT_EQ(info.shape, world::BlockShape::Ladder);
        EXPECT_FALSE(info.climbable);
        EXPECT_FALSE(info.opaque);
        EXPECT_FLOAT_EQ(info.hardness, 4.5f);
        const bool top = (i / 4) % 2 != 0, open = i >= 8;
        const auto closed = static_cast<world::Facing>(i % 4);
        EXPECT_EQ(info.solid, !open);
        EXPECT_EQ(info.top, top);
        // Open, the panel turns a quarter: closed North (panel on +Z) -> panel on -X.
        EXPECT_EQ(info.facing, open ? static_cast<world::Facing>((i % 4 + 1) % 4) : closed);
        const std::optional<world::DoorPart> part = doors.part(id);
        ASSERT_TRUE(part.has_value());
        EXPECT_EQ(part->door, door);
        EXPECT_EQ(part->facing, closed);
        EXPECT_EQ(part->top, top);
        EXPECT_EQ(part->open, open);
        EXPECT_EQ(doors.variant(door, closed, top, open), id);
        EXPECT_EQ(doors.toggled(doors.toggled(id)), id);
        EXPECT_EQ(doors.part(doors.toggled(id))->open, !open);
        EXPECT_EQ(doors.partner(doors.partner(id)), id);
        EXPECT_EQ(doors.part(doors.partner(id))->top, !top);
        EXPECT_EQ(doors.partnerDy(id), top ? -1 : 1);
    }
    EXPECT_FALSE(doors.isDoor(world::kAir));
    EXPECT_FALSE(doors.isDoor(static_cast<world::BlockId>(door + 16)));
    EXPECT_EQ(doors.toggled(world::kAir), world::kInvalidBlock);
    EXPECT_EQ(doors.partnerDy(world::kAir), 0);
    // The closed panel is the thin slab of a ladder on the +Z side for North.
    const world::ShapeBoxes closedBox = world::shapeBoxes(r.info(door), 0, true);
    ASSERT_EQ(closedBox.count, 1u);
    EXPECT_FLOAT_EQ(closedBox.boxes[0].min.z, 7.0f / 8.0f);
}

TEST(Doors, LaddersAndOtherBlocksAreNotDoors) {
    Game g;
    const world::DoorTable doors(g.r);
    ASSERT_EQ(doors.kinds().size(), 1u) << "the oak door";
    EXPECT_EQ(doors.kinds()[0], g.b.doors.oak);
    EXPECT_FALSE(doors.isDoor(g.block("ladder")));
    EXPECT_FALSE(doors.isDoor(g.block("stone")));
    EXPECT_TRUE(doors.isDoor(g.block("oak_door_open_top_west")));
}

TEST(Doors, OakDoorIsCraftedFromPlanksAndRegisteredLast) {
    Game g;
    ASSERT_NE(g.b.doors.oak, world::kInvalidBlock);
    EXPECT_EQ(static_cast<usize>(g.b.doors.oak) + 16, g.b.circuits.wire) << "newer blocks go after it";
    const items::ItemId door = g.item("oak_door");
    ASSERT_NE(door, items::kNoItem);
    EXPECT_EQ(g.content->items.info(door).block, g.b.doors.oak);
    bool crafted = false;
    for (const items::Recipe& rec : g.content->recipes.all())
        if (rec.output.item == door) {
            crafted = true;
            ASSERT_EQ(rec.inputs.size(), 1u);
            EXPECT_EQ(rec.inputs[0].item, g.item("oak_planks"));
            EXPECT_EQ(rec.inputs[0].count, 6u);
            EXPECT_EQ(rec.output.count, 3u);
        }
    EXPECT_TRUE(crafted);
    // Any part breaks into the door, quicker with an axe.
    EXPECT_EQ(g.content->dropFor(g.block("oak_door_open_top_south")).item, door);
}

TEST(Doors, PlaceUseAndBreakTakeBothHalves) {
    DoorSim s;
    s.run(20);
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("oak_door"), 2, 0}), 0u);
    const ivec3 ground{0, s.y, -3}, bottom = ground + ivec3(0, 1, 0), top = bottom + ivec3(0, 1, 0);
    ASSERT_TRUE(s.g.r.isSolid(s.at(ground)));
    ASSERT_EQ(s.at(bottom), world::kAir);
    // Placed on top of the ground (looking North): both halves, closed, facing the player.
    const sim::TickResult placed = s.send({net::EditKind::Place, ground, {0, 1, 0}, s.g.b.doors.oak});
    ASSERT_EQ(placed.edits.size(), 2u);
    EXPECT_EQ(s.at(bottom), s.g.block("oak_door_south"));
    EXPECT_EQ(s.at(top), s.g.block("oak_door_top_south"));
    EXPECT_TRUE(s.g.r.isSolid(s.at(bottom)));
    // Right-click (a use: no block) on the top half opens both.
    const sim::TickResult opened = s.send({net::EditKind::Place, top, {0, 0, 1}, world::kAir});
    ASSERT_EQ(opened.edits.size(), 2u);
    EXPECT_EQ(s.at(bottom), s.g.block("oak_door_open_south"));
    EXPECT_EQ(s.at(top), s.g.block("oak_door_open_top_south"));
    EXPECT_FALSE(s.g.r.isSolid(s.at(bottom))) << "an open door lets you through";
    // ...and on the bottom half closes both, even with a block in hand.
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("cobblestone"), 1, 0}), 0u);
    ASSERT_EQ(s.send({net::EditKind::Place, bottom, {0, 0, 1}, world::kAir}).edits.size(), 2u);
    EXPECT_EQ(s.at(bottom), s.g.block("oak_door_south"));
    EXPECT_EQ(s.at(top), s.g.block("oak_door_top_south"));
    // Breaking the top half removes the bottom too and drops one door.
    const usize droppedBefore = s.sim.droppedItems().size();
    ASSERT_EQ(s.send({net::EditKind::Break, top, {0, 0, 1}, world::kAir}).edits.size(), 2u);
    EXPECT_EQ(s.at(bottom), world::kAir);
    EXPECT_EQ(s.at(top), world::kAir);
    ASSERT_EQ(s.sim.droppedItems().size(), droppedBefore + 1);
    EXPECT_EQ(s.sim.droppedItems().back().stack.item, s.g.item("oak_door"));
    EXPECT_EQ(s.sim.droppedItems().back().stack.count, 1u);
}

TEST(Doors, NeedRoomAboveAndGroundBelow) {
    DoorSim s;
    s.run(20);
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("oak_door"), 4, 0}), 0u);
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("cobblestone"), 4, 0}), 0u); // slot 1
    const ivec3 ground{0, s.y, -3};
    // A cobblestone two up leaves no room for the top half.
    const world::BlockId cobble = s.g.content->items.info(s.g.item("cobblestone")).block;
    ASSERT_FALSE(s.send({net::EditKind::Place, ground + ivec3(1, 0, 0), {0, 1, 0}, cobble}, 1).edits.empty());
    ASSERT_FALSE(s.send({net::EditKind::Place, ground + ivec3(1, 1, 0), {0, 1, 0}, cobble}, 1).edits.empty());
    ASSERT_FALSE(s.send({net::EditKind::Place, ground + ivec3(1, 2, 0), {-1, 0, 0}, cobble}, 1).edits.empty());
    ASSERT_EQ(s.at(ground + ivec3(0, 2, 0)), cobble);
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {0, 1, 0}, s.g.b.doors.oak}).edits.empty());
    EXPECT_EQ(s.at(ground + ivec3(0, 1, 0)), world::kAir);
    // Hung off the side of a block (nothing solid below): refused.
    EXPECT_TRUE(s.send({net::EditKind::Place, ground + ivec3(1, 2, 0), {0, 0, -1}, s.g.b.doors.oak}).edits.empty());
    EXPECT_EQ(s.at(ground + ivec3(1, 2, -1)), world::kAir);
}

TEST(Doors, ADoorDoesNotCloseOnAPlayerInTheDoorway) {
    DoorSim s;
    s.run(20);
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("oak_door"), 1, 0}), 0u);
    const ivec3 ground{0, s.y, -3}, bottom = ground + ivec3(0, 1, 0);
    ASSERT_EQ(s.send({net::EditKind::Place, ground, {0, 1, 0}, s.g.b.doors.oak}).edits.size(), 2u);
    ASSERT_EQ(s.send({net::EditKind::Place, bottom, {0, 0, 1}, world::kAir}).edits.size(), 2u);
    ASSERT_FALSE(s.g.r.isSolid(s.at(bottom)));
    // Standing in the open doorway: it will not shut.
    s.sim.teleport(s.p, vec3(bottom) + vec3(0.5f, 0.0f, 0.5f));
    s.run(2);
    EXPECT_TRUE(s.send({net::EditKind::Place, bottom, {0, 0, 1}, world::kAir}).edits.empty());
    EXPECT_FALSE(s.g.r.isSolid(s.at(bottom)));
    // Stepped back out of it: it does.
    s.sim.teleport(s.p, vec3(0.5f, static_cast<f32>(s.y + 1), 0.5f));
    s.run(2);
    EXPECT_EQ(s.send({net::EditKind::Place, bottom, {0, 0, 1}, world::kAir}).edits.size(), 2u);
    EXPECT_TRUE(s.g.r.isSolid(s.at(bottom)));
}
