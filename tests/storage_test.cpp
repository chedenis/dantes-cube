// Storage and furniture (workstream E): chests and barrels on the generic
// container protocol (single and double chests, spilling, saving), beds as
// spawn points, buckets that scoop and pour water and lava, carpets and
// paintings, and the content file's [storage], [beds] and [buckets] sections.
#include <gtest/gtest.h>

#include <filesystem>

#include "blocks.hpp"
#include "chests.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/shapes.hpp"
#include "item_content.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
};

struct StorageSim {
    Game g;
    std::filesystem::path dir;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = net::kInvalidPlayer;
    u32 seq = 0;
    ivec3 at{0}; // a free voxel on the ground two metres east of the player

    explicit StorageSim(std::filesystem::path saveDir = {}) : dir(std::move(saveDir)) { start(); }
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
        seq = 0;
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
    // Places `name` on the ground at `v` (the voxel below must be solid).
    bool place(const char* name, ivec3 v) {
        sim->give(p, g.stack(name, 1));
        send();
        return send({net::EditKind::Place, v - ivec3(0, 1, 0), {0, 1, 0}, g.block(name)}, {}, slotOf(name)).edits.size() == 1;
    }
    sim::TickResult use(ivec3 target, ivec3 normal, u8 slot) {
        return send({net::EditKind::Place, target, normal, world::kAir}, {}, slot);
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
    world::BlockId blockAt(ivec3 v) const { return sim->world().getBlock(v); }
};

} // namespace

TEST(StorageContent, SectionsNameTheBlocksAndBuckets) {
    Game g;
    const items::Content& c = *g.content;
    EXPECT_TRUE(c.isChest(g.b.storage.chest));
    EXPECT_TRUE(c.isStorage(g.b.storage.chest));
    EXPECT_TRUE(c.isStorage(g.b.town.barrel));
    EXPECT_FALSE(c.isChest(g.b.town.barrel)); // barrels never double up
    EXPECT_FALSE(c.isStorage(g.b.crafting.furnace));
    ASSERT_EQ(g.b.storage.beds.size(), 3u);
    for (world::BlockId bed : g.b.storage.beds)
        EXPECT_TRUE(c.isBed(bed));
    EXPECT_EQ(c.emptyBucket, g.item("copper_bucket"));
    EXPECT_EQ(c.waterBucket, g.item("water_bucket"));
    EXPECT_EQ(c.lavaBucket, g.item("lava_bucket"));
    EXPECT_EQ(c.items.maxStack(c.waterBucket), 1u);
    // Every new block can be crafted (the EveryBlockIsObtainable test covers the rest).
    for (const char* r : {"chest", "bed_red", "carpet_blue", "painting_sea"})
        EXPECT_LT(c.recipes.find(r), c.recipes.size()) << r;
}

TEST(StorageContent, UnknownKeysAreErrors) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content c;
    const items::ContentLoadResult res =
        items::loadContent("[storage]\nboxes = chest\n[buckets]\nmilk = copper_bucket\n[beds]\nblocks = bed_red\n", r, c);
    EXPECT_EQ(res.errors.size(), 2u);
    EXPECT_EQ(c.beds.size(), 1u);
}

TEST(StorageBlocks, ShapesAndFamilies) {
    Game g;
    const world::BlockInfo& chest = g.r.info(g.b.storage.chest);
    EXPECT_TRUE(chest.solid);
    EXPECT_TRUE(chest.opaque);
    for (world::BlockId bed : g.b.storage.beds) {
        EXPECT_EQ(g.r.info(bed).shape, world::BlockShape::Slab);
        EXPECT_TRUE(g.r.info(bed).solid);
    }
    for (world::BlockId carpet : g.b.storage.carpets) {
        const world::ShapeBoxes boxes = world::shapeBoxes(g.r.info(carpet));
        ASSERT_EQ(boxes.count, 1u);
        EXPECT_FLOAT_EQ(boxes.boxes[0].max.y, 0.125f);
    }
    ASSERT_EQ(g.b.storage.paintings.size(), 4u);
    for (world::BlockId painting : g.b.storage.paintings) {
        EXPECT_FALSE(g.r.info(painting).climbable);
        // Hung out of the clicked wall like a ladder.
        const world::BlockId east = world::placementVariant(g.r, painting, 0.0f, ivec3(1, 0, 0));
        EXPECT_EQ(g.r.info(east).facing, world::Facing::East);
        EXPECT_EQ(g.content->familyOf(east), painting);
    }
}

TEST(Chests, PairsAreMutualAndAThirdChestStaysSingle) {
    std::vector<ivec3> chests = {{0, 0, 0}, {1, 0, 0}};
    auto isChest = [&](ivec3 v) { return std::find(chests.begin(), chests.end(), v) != chests.end(); };
    EXPECT_EQ(sim::chestPartner({0, 0, 0}, isChest), ivec3(1, 0, 0));
    EXPECT_EQ(sim::chestPartner({1, 0, 0}, isChest), ivec3(0, 0, 0));
    chests.push_back({2, 0, 0});
    EXPECT_EQ(sim::chestPartner({0, 0, 0}, isChest), ivec3(1, 0, 0));
    EXPECT_EQ(sim::chestPartner({1, 0, 0}, isChest), ivec3(0, 0, 0));
    EXPECT_EQ(sim::chestPartner({2, 0, 0}, isChest), std::nullopt);
    EXPECT_EQ(sim::chestPartner({5, 0, 5}, isChest), std::nullopt);
}

TEST(Chests, SaveRoundTrip) {
    Game g;
    sim::SavedChest c;
    c.voxel = {3, -7, 12};
    c.slots[0] = g.stack("oak_planks", 12);
    c.slots[26] = {g.item("iron_sword"), 1, 9, 30};
    const std::string text = sim::encodeChests(std::span(&c, 1), g.content->items);
    std::vector<std::string> warnings;
    const auto back = sim::decodeChests(text + "chest 1 2\nslot 0 no_such_item 3\n", g.content->items, &warnings);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].voxel, c.voxel);
    EXPECT_EQ(back[0].slots, c.slots);
    EXPECT_EQ(warnings.size(), 2u); // the bad chest line, and its slot line outside a chest
}

TEST(ChestSim, PlayersOpenFillAndEmptyAChest) {
    StorageSim s;
    ASSERT_TRUE(s.place("chest", s.at));
    s.sim->give(s.p, s.g.stack("cobblestone", 40));
    sim::TickResult r = s.send({}, StorageSim::open(s.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::Chest);
    EXPECT_EQ(r.containers[0].slots.size(), sim::kChestSlots);
    // Anything goes into any slot.
    r = s.send({}, StorageSim::move(s.slotOf("cobblestone"), net::kContainerSlotBase + 26));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].slots[26].count, 40u);
    EXPECT_EQ(s.inv().count(s.g.item("cobblestone")), 0u);
    // And back out.
    s.send({}, StorageSim::move(net::kContainerSlotBase + 26, 12));
    EXPECT_EQ(s.inv().slot(12), s.g.stack("cobblestone", 40));
}

TEST(ChestSim, TwoChestsOpenAsOneDoubleChest) {
    StorageSim s;
    ASSERT_TRUE(s.place("chest", s.at));
    ASSERT_TRUE(s.place("chest", s.at + ivec3(0, 0, 1)));
    s.sim->give(s.p, s.g.stack("torch", 5));
    // Opened from the far half: the near (lower z) half's slots still come first.
    sim::TickResult r = s.send({}, StorageSim::open(s.at + ivec3(0, 0, 1)));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].slots.size(), 2 * sim::kChestSlots);
    s.send({}, StorageSim::move(s.slotOf("torch"), net::kContainerSlotBase + 30)); // second half, slot 3
    // Breaking the far chest spills only its half: the torches.
    s.send({}, {net::InventoryOp::CloseContainer, 0, 1, 0, 0});
    r = s.send({net::EditKind::Break, s.at + ivec3(0, 0, 1), {0, 1, 0}, world::kAir});
    ASSERT_EQ(r.edits.size(), 1u);
    bool torches = false;
    for (const sim::Sim::DroppedItem& d : s.sim->droppedItems())
        torches = torches || d.stack == s.g.stack("torch", 5);
    EXPECT_TRUE(torches);
    // The one left is a single chest again.
    r = s.send({}, StorageSim::open(s.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].slots.size(), sim::kChestSlots);
}

TEST(ChestSim, BarrelsAreStorageAndNeverDouble) {
    StorageSim s;
    ASSERT_TRUE(s.place("barrel", s.at));
    ASSERT_TRUE(s.place("barrel", s.at + ivec3(0, 0, 1)));
    const sim::TickResult r = s.send({}, StorageSim::open(s.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::Chest);
    EXPECT_EQ(r.containers[0].slots.size(), sim::kChestSlots);
}

TEST(ChestSim, ChestsAreSavedWithTheWorld) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_chest_save_test";
    std::filesystem::remove_all(dir);
    ivec3 at{0};
    {
        StorageSim s(dir);
        at = s.at;
        ASSERT_TRUE(s.place("chest", at));
        s.sim->give(s.p, s.g.stack("gold_ingot", 7));
        s.send({}, StorageSim::open(at));
        s.send({}, StorageSim::move(s.slotOf("gold_ingot"), net::kContainerSlotBase + 4));
        ASSERT_TRUE(s.sim->save());
    }
    StorageSim s(dir);
    const sim::TickResult r = s.send({}, StorageSim::open(at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].slots[4].item, s.g.item("gold_ingot"));
    EXPECT_EQ(r.containers[0].slots[4].count, 7u);
    std::filesystem::remove_all(dir);
}

TEST(BedSim, SleepingInABedMovesTheSpawnPoint) {
    StorageSim s;
    const ivec3 bed = s.at + ivec3(3, 0, 0);
    ASSERT_TRUE(s.place("bed_red", bed));
    s.sim->give(s.p, s.g.stack("cobblestone", 1));
    s.send();
    // In daylight a bed only sets the spawn point.
    s.use(bed, {0, 1, 0}, 0);
    EXPECT_TRUE(s.sim->player(s.p)->hasBed);
    EXPECT_FALSE(s.sim->player(s.p)->sleeping);
    // At night, using it with a block in hand lies down instead of placing the block.
    s.sim->setTimeOfDay(0.6f);
    sim::TickResult r = s.use(bed, {0, 1, 0}, s.slotOf("cobblestone"));
    EXPECT_TRUE(r.edits.empty());
    const sim::PlayerInfo* pl = s.sim->player(s.p);
    EXPECT_TRUE(pl->hasBed);
    EXPECT_EQ(pl->bed, bed);
    EXPECT_TRUE(pl->sleeping);
    EXPECT_EQ(s.inv().count(s.g.item("cobblestone")), 1u);

    // Dying brings the player back beside the bed.
    s.sim->damagePlayer(s.p, 100, creatures::DamageCause::Lava);
    const vec3 back = s.sim->player(s.p)->move.position;
    EXPECT_LT(glm::distance(vec2(back.x, back.z), vec2(static_cast<f32>(bed.x) + 0.5f, static_cast<f32>(bed.z) + 0.5f)), 1.5f);
    EXPECT_FALSE(s.sim->player(s.p)->sleeping);

    // Without the bed, back to the world spawn and the bed is forgotten.
    s.send({net::EditKind::Break, bed, {0, 1, 0}, world::kAir});
    s.sim->damagePlayer(s.p, 100, creatures::DamageCause::Lava);
    EXPECT_FALSE(s.sim->player(s.p)->hasBed);
}

TEST(BedSim, SleepingThroughTheNightBringsTheMorning) {
    StorageSim s;
    const ivec3 bed = s.at + ivec3(3, 0, 0);
    ASSERT_TRUE(s.place("bed_white", bed));
    s.sim->setTimeOfDay(0.7f);
    const u32 day = s.sim->dayNumber();
    s.use(bed, {0, 1, 0}, 0);
    ASSERT_TRUE(s.sim->player(s.p)->sleeping);
    for (int i = 0; i < 30 * 4; ++i)
        s.send();
    EXPECT_FALSE(s.sim->player(s.p)->sleeping);
    EXPECT_LT(s.sim->timeOfDay(), 0.1f); // just after sunrise
    EXPECT_EQ(s.sim->dayNumber(), day + 1);

    // Moving gets you up again, and the night goes on.
    s.sim->setTimeOfDay(0.7f);
    s.use(bed, {0, 1, 0}, 0);
    net::PlayerCommand c;
    c.player = s.p;
    c.sequence = ++s.seq;
    c.move.move = {0.0f, 1.0f};
    s.sim->tick(std::span(&c, 1));
    EXPECT_FALSE(s.sim->player(s.p)->sleeping);
    for (int i = 0; i < 30 * 4; ++i)
        s.send();
    EXPECT_GT(s.sim->timeOfDay(), 0.5f);
}

TEST(BedSim, TheBedIsSavedWithThePlayer) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_bed_save_test";
    std::filesystem::remove_all(dir);
    ivec3 bed{0};
    {
        StorageSim s(dir);
        bed = s.at;
        ASSERT_TRUE(s.place("bed_blue", bed));
        s.use(bed, {0, 1, 0}, 0);
        ASSERT_TRUE(s.sim->save());
    }
    StorageSim s(dir);
    EXPECT_TRUE(s.sim->player(s.p)->hasBed);
    EXPECT_EQ(s.sim->player(s.p)->bed, bed);
    std::filesystem::remove_all(dir);
}

TEST(BucketSim, PourAndScoopWaterAndLava) {
    StorageSim s;
    const world::FluidBlocks fluids = world::findFluidBlocks(s.g.r);
    const ivec3 ground = s.at + ivec3(2, -1, 0);
    s.sim->give(s.p, s.g.stack("water_bucket", 1));
    s.send();
    // Pour on the ground: a water source appears and the bucket is empty.
    sim::TickResult r = s.use(ground, {0, 1, 0}, s.slotOf("water_bucket"));
    ASSERT_FALSE(r.edits.empty());
    EXPECT_EQ(s.blockAt(ground + ivec3(0, 1, 0)), fluids.water.source);
    EXPECT_EQ(s.inv().count(s.g.item("water_bucket")), 0u);
    EXPECT_EQ(s.inv().count(s.g.item("copper_bucket")), 1u);
    // Scoop it back up.
    r = s.use(ground + ivec3(0, 1, 0), {0, 1, 0}, s.slotOf("copper_bucket"));
    ASSERT_FALSE(r.edits.empty());
    EXPECT_EQ(s.blockAt(ground + ivec3(0, 1, 0)), world::kAir);
    EXPECT_EQ(s.inv().count(s.g.item("water_bucket")), 1u);

    // Lava the same way; a stack of empties keeps the rest and adds a full one.
    s.sim->give(s.p, s.g.stack("lava_bucket", 1));
    s.send();
    s.use(ground + ivec3(1, 0, 0), {0, 1, 0}, s.slotOf("lava_bucket"));
    EXPECT_EQ(s.blockAt(ground + ivec3(1, 1, 0)), fluids.lava.source);
    s.sim->give(s.p, s.g.stack("copper_bucket", 2)); // 3 empties in one stack now
    s.send();
    s.use(ground + ivec3(1, 1, 0), {0, 1, 0}, s.slotOf("copper_bucket"));
    EXPECT_EQ(s.blockAt(ground + ivec3(1, 1, 0)), world::kAir);
    EXPECT_EQ(s.inv().count(s.g.item("lava_bucket")), 1u);
    EXPECT_EQ(s.inv().count(s.g.item("copper_bucket")), 2u);

    // An empty bucket on solid ground does nothing.
    r = s.use(ground, {0, 1, 0}, s.slotOf("copper_bucket"));
    EXPECT_TRUE(r.edits.empty() || r.edits[0].voxel != ground);
    EXPECT_EQ(s.inv().count(s.g.item("copper_bucket")), 2u);
}

TEST(Protocol, ChestContainersOnTheWire) {
    net::ServerUpdate u;
    net::ContainerSnapshot c;
    c.player = 2;
    c.kind = net::ContainerKind::Chest;
    c.voxel = {1, 2, 3};
    c.slots.resize(54);
    c.slots[53] = {7, 3, 0, 0};
    u.containers = {c};
    const auto back = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(back);
    ASSERT_EQ(std::get<net::ServerUpdate>(*back).containers.size(), 1u);
    EXPECT_EQ(std::get<net::ServerUpdate>(*back).containers[0], c);
}
