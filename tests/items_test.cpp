// dc::items: registry, inventory rules, the content file format and the
// "every block is obtainable" analysis.

#include "dc/items/content.hpp"
#include "dc/items/inventory.hpp"

#include <gtest/gtest.h>

using namespace dc;
using namespace dc::items;

namespace {

struct Blocks {
    world::BlockRegistry r;
    world::CoreBlocks core = world::registerCoreBlocks(r);
    world::BlockId log = r.add(world::BlockDesc::uniform("oak_log", "oak_log"));
    world::BlockId planks = r.add(world::BlockDesc::uniform("oak_planks", "oak_planks"));
    world::BlockId bench = r.add(world::BlockDesc::uniform("workbench", "oak_planks"));
};

constexpr const char* kSample = R"(
# A tiny content file.
[natural]
blocks = stone dirt grass sand hellrock oak_log

[unobtainable]
blocks = hellrock

[drop grass]
item = dirt

[recipe planks]
in = oak_log
out = 4 oak_planks

[recipe sticks]
in = 2 oak_planks
out = 4 stick       # defined below: recipes resolve after items

[recipe bench]
in = 4 oak_planks
out = workbench

[recipe fancy]
in = 3 stick, oak_planks, 2 stick
out = 2 stone
station = workbench

[item stick]
kind = material
max_stack = 16
tags = fuel wood
)";

} // namespace

TEST(ItemRegistry, BlockItemsAndDrops) {
    Blocks b;
    Content c;
    const ContentLoadResult res = loadContent(kSample, b.r, c);
    ASSERT_TRUE(res.ok()) << res.errors.front();
    EXPECT_TRUE(res.warnings.empty());

    const ItemId stone = c.items.itemForBlock(b.core.stone);
    ASSERT_NE(stone, kNoItem);
    EXPECT_EQ(c.items.info(stone).name, "stone");
    EXPECT_EQ(c.items.info(stone).kind, ItemKind::Block);
    EXPECT_EQ(c.items.itemForBlock(world::kAir), kNoItem);
    EXPECT_EQ(c.dropFor(b.core.stone), (ItemStack{stone, 1, 0}));
    EXPECT_EQ(c.dropFor(b.core.grass).item, c.items.itemForBlock(b.core.dirt));

    const ItemId stick = c.items.find("stick").value();
    EXPECT_EQ(c.items.info(stick).maxStack, 16);
    EXPECT_TRUE(c.items.info(stick).hasTag("fuel"));
    EXPECT_EQ(c.items.info(stick).displayName, "Stick");
    EXPECT_EQ(c.items.info(c.items.find("oak_planks").value()).displayName, "Oak planks");

    ASSERT_EQ(c.recipes.size(), 4u);
    const Recipe& fancy = c.recipes.get(c.recipes.find("fancy"));
    ASSERT_EQ(fancy.inputs.size(), 2u); // repeated inputs merge
    EXPECT_EQ(fancy.inputs[0], (ItemStack{stick, 5, 0}));
    EXPECT_EQ(fancy.stationBlock, b.bench);
    EXPECT_EQ(c.recipes.producing(stick).size(), 1u);
    EXPECT_NE(c.hash, 0u);
}

TEST(ContentFile, UnknownNamesSkipWithWarningsAndBadLinesFail) {
    Blocks b;
    Content c;
    ContentLoadResult res = loadContent(R"(
[recipe stairs]
in = 6 oak_planks
out = 4 oak_stairs
[natural]
blocks = stone marble
[drop marble]
item = stone
)", b.r, c);
    EXPECT_TRUE(res.ok());
    EXPECT_EQ(res.warnings.size(), 3u);
    EXPECT_EQ(c.recipes.size(), 0u);
    EXPECT_EQ(c.natural.size(), 1u);

    for (const char* bad : {"in = x", "[recipe]", "[item stick]\nkind = block", "[item s]\nmax_stack = 0",
                            "[recipe r]\nout = stone", "[recipe r]\nin = 0 stone\nout = stone", "[bogus]",
                            "[item s]\n[item s]", "[recipe r]\nin = stone\nout = dirt\nfuel = 3", "[natural"}) {
        Content x;
        EXPECT_FALSE(loadContent(bad, b.r, x).ok()) << bad;
    }
}

TEST(ContentFile, HashDependsOnRecipes) {
    Blocks b;
    Content a, c;
    loadContent("[recipe p]\nin = oak_log\nout = 4 oak_planks\n", b.r, a);
    loadContent("[recipe p]\nin = oak_log\nout = 5 oak_planks\n", b.r, c);
    EXPECT_NE(a.hash, c.hash);
    Content again;
    loadContent("# same\n[recipe p]\nin = oak_log\nout = 4 oak_planks\n", b.r, again);
    EXPECT_EQ(a.hash, again.hash);
}

TEST(ContentFile, FamilyFoldsVariantsIntoOneItem) {
    Blocks b;
    const world::BlockId east = b.r.add(world::BlockDesc::uniform("oak_planks_east", "oak_planks"));
    Content c;
    const BlockFamilyFn fam = [&](world::BlockId id) { return id == east ? b.planks : id; };
    ASSERT_TRUE(loadContent("", b.r, c, fam).ok());
    EXPECT_FALSE(c.items.find("oak_planks_east").has_value());
    EXPECT_EQ(c.dropFor(east).item, c.items.itemForBlock(b.planks));
}

TEST(Obtainable, FindsBlocksWithNoSource) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    // grass drops dirt and nothing makes grass; everything else has a path
    // (stone needs the bench, which needs planks, which need logs).
    const std::vector<world::BlockId> missing = unobtainableBlocks(c, b.r);
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_EQ(missing[0], b.core.grass);
}

TEST(Inventory, StacksFillHotbarFirstAndOverflow) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const ItemId stick = c.items.find("stick").value(); // max 16
    Inventory inv;
    EXPECT_EQ(inv.add(c.items, {stick, 20, 0}), 0u);
    EXPECT_EQ(inv.slot(0), (ItemStack{stick, 16, 0}));
    EXPECT_EQ(inv.slot(1), (ItemStack{stick, 4, 0}));
    EXPECT_EQ(inv.add(c.items, {stick, 5, 0}), 0u);
    EXPECT_EQ(inv.slot(1).count, 9); // topped up before a new slot
    EXPECT_EQ(inv.count(stick), 25u);
    EXPECT_EQ(inv.room(c.items, stick), 16u * kInventorySlots - 25u);
    EXPECT_EQ(inv.add(c.items, {stick, 1000, 0}), 1000u - (16u * kInventorySlots - 25u));
    EXPECT_EQ(inv.room(c.items, stick), 0u);

    EXPECT_FALSE(inv.remove(stick, 10000));
    EXPECT_TRUE(inv.remove(stick, 20));
    EXPECT_EQ(inv.slot(0).count, 16); // removed from the back
    EXPECT_EQ(inv.count(stick), 16u * kInventorySlots - 20u);
}

TEST(Inventory, UniqueGearNeverStacks) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const ItemId stick = c.items.find("stick").value();
    Inventory inv;
    inv.add(c.items, {stick, 1, 0});
    EXPECT_EQ(inv.add(c.items, {stick, 1, 77}), 0u);
    EXPECT_EQ(inv.slot(0).count, 1);
    EXPECT_EQ(inv.slot(1), (ItemStack{stick, 1, 77}));
    EXPECT_TRUE(inv.move(c.items, 1, 0)); // different instances swap rather than merge
    EXPECT_EQ(inv.slot(0).instance, 77u);
}

TEST(Inventory, MoveMergesOrSwapsAndTakeOne) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const ItemId stick = c.items.find("stick").value();
    const ItemId stone = c.items.itemForBlock(b.core.stone);
    Inventory inv;
    inv.setSlot(0, {stick, 10, 0});
    inv.setSlot(5, {stick, 10, 0});
    inv.setSlot(6, {stone, 3, 0});
    EXPECT_TRUE(inv.move(c.items, 0, 5));
    EXPECT_EQ(inv.slot(5).count, 16);
    EXPECT_EQ(inv.slot(0).count, 4);
    EXPECT_TRUE(inv.move(c.items, 6, 0));
    EXPECT_EQ(inv.slot(0).item, stone);
    EXPECT_EQ(inv.slot(6).item, stick);
    EXPECT_FALSE(inv.move(c.items, 0, kInventorySlots));
    EXPECT_TRUE(inv.takeOne(0));
    EXPECT_TRUE(inv.takeOne(0));
    EXPECT_TRUE(inv.takeOne(0));
    EXPECT_TRUE(inv.slot(0).empty());
    EXPECT_FALSE(inv.takeOne(0));
}

TEST(Inventory, MoveCountSplitsOntoEmptyOrMatchingSlots) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const ItemId stick = c.items.find("stick").value();
    const ItemId stone = c.items.itemForBlock(b.core.stone);
    Inventory inv;
    inv.setSlot(0, {stick, 10, 0});
    inv.setSlot(2, {stone, 3, 0});
    EXPECT_TRUE(inv.moveCount(c.items, 0, 1, 5)); // half onto an empty slot
    EXPECT_EQ(inv.slot(0).count, 5);
    EXPECT_EQ(inv.slot(1).count, 5);
    EXPECT_EQ(inv.slot(1).item, stick);
    EXPECT_TRUE(inv.moveCount(c.items, 0, 1, 1)); // one at a time onto a match
    EXPECT_EQ(inv.slot(0).count, 4);
    EXPECT_EQ(inv.slot(1).count, 6);
    EXPECT_FALSE(inv.moveCount(c.items, 0, 2, 1)); // different item: no swap
    EXPECT_EQ(inv.slot(2).count, 3);
    inv.setSlot(3, {stick, 15, 0});
    EXPECT_TRUE(inv.moveCount(c.items, 0, 3, 4)); // only as many as fit (16)
    EXPECT_EQ(inv.slot(3).count, 16);
    EXPECT_EQ(inv.slot(0).count, 3);
    EXPECT_FALSE(inv.moveCount(c.items, 0, 3, 1));
    EXPECT_TRUE(inv.moveCount(c.items, 0, 4, 99)); // more than held moves it all
    EXPECT_TRUE(inv.slot(0).empty());
    EXPECT_EQ(inv.slot(4).count, 3);
    EXPECT_FALSE(inv.moveCount(c.items, 0, 4, 1));
}

TEST(Inventory, CraftIsAllOrNothing) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const Recipe& planks = c.recipes.get(c.recipes.find("planks"));
    const ItemId log = c.items.itemForBlock(b.log);
    const ItemId plank = c.items.itemForBlock(b.planks);
    Inventory inv;
    EXPECT_FALSE(inv.canCraft(c.items, planks));
    inv.add(c.items, {log, 2, 0});
    EXPECT_TRUE(inv.craft(c.items, planks));
    EXPECT_EQ(inv.count(log), 1u);
    EXPECT_EQ(inv.count(plank), 4u);

    // No room for the output: nothing is consumed.
    const ItemId stone = c.items.itemForBlock(b.core.stone);
    Inventory full;
    full.setSlot(0, {log, 2, 0});
    for (u32 i = 1; i < kInventorySlots; ++i)
        full.setSlot(i, {stone, 64, 0});
    const Inventory before = full;
    EXPECT_FALSE(full.craft(c.items, planks));
    EXPECT_EQ(full, before);
}

#include "dc/items/player_save.hpp"

TEST(PlayerSave, RoundTripsByItemName) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    SavedPlayer p;
    p.name = "Dante of Florence";
    p.hasPosition = true;
    p.position = vec3(12.5f, -31.25f, 0.1f);
    p.selectedSlot = 4;
    p.inventory.setSlot(0, {c.items.find("stick").value(), 9, 0});
    p.inventory.setSlot(35, {c.items.itemForBlock(b.core.stone), 64, 0});
    p.inventory.setSlot(7, {c.items.find("stick").value(), 1, 42});
    SavedPlayer q;
    q.name = "Virgil";
    const std::string text = encodeSavedPlayers(std::vector<SavedPlayer>{p, q}, c.items);

    std::vector<std::string> warnings;
    const std::vector<SavedPlayer> back = decodeSavedPlayers(text, c.items, &warnings);
    EXPECT_TRUE(warnings.empty());
    ASSERT_EQ(back.size(), 2u);
    EXPECT_EQ(back[0].name, p.name);
    EXPECT_TRUE(back[0].hasPosition);
    EXPECT_EQ(back[0].position, p.position);
    EXPECT_EQ(back[0].selectedSlot, 4);
    EXPECT_EQ(back[0].inventory, p.inventory);
    EXPECT_FALSE(back[1].hasPosition);

    // Items are saved by name: different content numbering still loads, unknown names are skipped.
    Content other;
    ASSERT_TRUE(loadContent("[item pebble]\nkind = material\n[item stick]\nkind = material\n", b.r, other).ok());
    warnings.clear();
    const std::vector<SavedPlayer> moved = decodeSavedPlayers(text + "slot 99 stick 1\n", other.items, &warnings);
    ASSERT_EQ(moved.size(), 2u);
    EXPECT_EQ(moved[0].inventory.slot(0).item, other.items.find("stick").value());
    EXPECT_EQ(warnings.size(), 1u); // slot 99 is outside a player and out of range
    EXPECT_TRUE(decodeSavedPlayers("player A\nslot 0 unobtainium 3\nend\n", c.items, &warnings)[0]
                    .inventory.slot(0)
                    .empty());
}

TEST(Inventory, ArmourSlotsAreNotStorage) {
    Blocks b;
    Content c;
    ASSERT_TRUE(loadContent(kSample, b.r, c).ok());
    const ItemId stick = c.items.find("stick").value();
    Inventory inv;
    inv.add(c.items, {stick, 10000, 0});
    for (u32 i = kFirstArmorSlot; i < kTotalSlots; ++i)
        EXPECT_TRUE(inv.slot(i).empty()) << i;
    EXPECT_EQ(inv.slots().size(), kTotalSlots);
    EXPECT_EQ(inv.armor().size(), kArmorSlots);
    EXPECT_EQ(armorSlot(ArmorSlot::Head), kFirstArmorSlot);
    EXPECT_EQ(armorSlot(ArmorSlot::Feet), kOffhandSlot - 1);
    EXPECT_FALSE(isArmorSlot(kOffhandSlot));
    EXPECT_TRUE(isWornSlot(kOffhandSlot));
    EXPECT_FALSE(isArmorSlot(kInventorySlots - 1));
}
