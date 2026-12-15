// Workstream I: experience, enchantments, the enchanting table, anvil,
// grindstone and smithing table (dc/items/enchant.hpp), their content, the
// server side (orbs, stations, effects) and saving.

#include <gtest/gtest.h>

#include <filesystem>
#include <set>

#include "blocks.hpp"
#include "chests.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/player_save.hpp"
#include "dc/items/tools.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

using namespace dc;
using items::EnchantId;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n = 1) const { return {item(name), n, 0, 0}; }
    items::ItemStack enchanted(const char* name, EnchantId id, u8 level) const {
        items::ItemStack s = stack(name);
        items::addEnchant(s, {static_cast<u8>(id), level});
        return s;
    }
};

const Game& shared() {
    static const Game g;
    return g;
}

} // namespace

// ---- Experience ---------------------------------------------------------------

TEST(Experience, LevelsFollowMinecraftsCurve) {
    EXPECT_EQ(items::xpToNextLevel(0), 7u);
    EXPECT_EQ(items::xpToNextLevel(15), 37u);
    EXPECT_EQ(items::xpToNextLevel(16), 42u);
    EXPECT_EQ(items::xpToNextLevel(30), 112u);
    EXPECT_EQ(items::xpToNextLevel(31), 121u);
    EXPECT_EQ(items::xpForLevel(30), 1395u);
    EXPECT_EQ(items::xpLevelOf(0).level, 0u);
    EXPECT_EQ(items::xpLevelOf(7).level, 1u);
    EXPECT_EQ(items::xpLevelOf(1395).level, 30u);
    EXPECT_NEAR(items::xpLevelOf(1395 + 56).progress, 0.5f, 1e-4f);
}

TEST(Experience, SpendingLevelsKeepsTheBarFraction) {
    const u32 total = items::xpForLevel(10) + items::xpToNextLevel(10) / 2;
    const std::optional<u32> left = items::spendLevels(total, 3);
    ASSERT_TRUE(left.has_value());
    EXPECT_EQ(items::xpLevelOf(*left).level, 7u);
    EXPECT_NEAR(items::xpLevelOf(*left).progress, 0.5f, 0.1f);
    EXPECT_FALSE(items::spendLevels(items::xpForLevel(2), 3).has_value());
    EXPECT_EQ(items::xpDroppedOnDeath(items::xpForLevel(5)), 35u);
    EXPECT_EQ(items::xpDroppedOnDeath(items::xpForLevel(40)), 100u);
}

TEST(Experience, BigRewardsBecomeAFewOrbs) {
    const std::vector<u16> orbs = items::splitXpOrbs(100);
    u32 sum = 0;
    for (u16 o : orbs)
        sum += o;
    EXPECT_EQ(sum, 100u);
    EXPECT_LE(orbs.size(), 4u);
    EXPECT_TRUE(items::splitXpOrbs(0).empty());
}

// ---- Enchantments ---------------------------------------------------------------

TEST(Enchantments, CatalogHasOurOwnNamesForEveryRole) {
    const auto all = items::enchantCatalog();
    ASSERT_EQ(all.size(), items::kEnchantCount);
    std::set<std::string_view> names;
    for (usize i = 1; i < all.size(); ++i) {
        EXPECT_EQ(static_cast<usize>(all[i].id), i);
        EXPECT_GE(all[i].maxLevel, 1);
        EXPECT_TRUE(names.insert(all[i].name).second) << all[i].name;
        EXPECT_EQ(items::enchantByName(all[i].name), all[i].id);
        // Pairs that exclude each other say so both ways.
        if (all[i].conflictsWith != EnchantId::None) {
            EXPECT_EQ(items::enchantInfo(all[i].conflictsWith).conflictsWith, all[i].id) << all[i].name;
        }
    }
    EXPECT_EQ(items::enchantLabel({static_cast<u8>(EnchantId::Keen), 3}), "Keen III");
    EXPECT_EQ(items::enchantLabel({static_cast<u8>(EnchantId::Gentle), 1}), "Gentle");
    EXPECT_TRUE(items::enchantInfo(EnchantId::Mend).treasure);
}

TEST(Enchantments, EachGoesOnTheRightGear) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    EXPECT_TRUE(items::enchantFits(c, g.item("iron_sword"), EnchantId::Keen));
    EXPECT_FALSE(items::enchantFits(c, g.item("iron_pickaxe"), EnchantId::Keen));
    EXPECT_TRUE(items::enchantFits(c, g.item("iron_pickaxe"), EnchantId::Swift));
    EXPECT_TRUE(items::enchantFits(c, g.item("hunting_bow"), EnchantId::Draw));
    EXPECT_FALSE(items::enchantFits(c, g.item("iron_sword"), EnchantId::Draw));
    EXPECT_TRUE(items::enchantFits(c, g.item("iron_boots"), EnchantId::Featherfall));
    EXPECT_FALSE(items::enchantFits(c, g.item("iron_helmet"), EnchantId::Featherfall));
    EXPECT_TRUE(items::enchantFits(c, g.item("iron_helmet"), EnchantId::Gills));
    EXPECT_TRUE(items::enchantFits(c, g.item("iron_helmet"), EnchantId::Sturdy));
    EXPECT_FALSE(items::enchantFits(c, g.item("stick"), EnchantId::Sturdy));
    EXPECT_TRUE(items::enchantFits(c, g.item("book"), EnchantId::Bramble));
    const items::ItemStack s = g.enchanted("iron_pickaxe", EnchantId::Gentle, 1);
    EXPECT_TRUE(items::enchantConflicts(s, EnchantId::Bounty));
    EXPECT_FALSE(items::enchantConflicts(s, EnchantId::Swift));
}

TEST(Enchantments, EffectsMatchMinecraftNumbers) {
    const Game& g = shared();
    EXPECT_FLOAT_EQ(items::enchantDamageBonus(g.enchanted("iron_sword", EnchantId::Keen, 5), false), 3.0f);
    EXPECT_FLOAT_EQ(items::enchantDamageBonus(g.enchanted("iron_sword", EnchantId::Slayer, 2), true), 5.0f);
    EXPECT_FLOAT_EQ(items::enchantDamageBonus(g.enchanted("iron_sword", EnchantId::Slayer, 2), false), 0.0f);
    EXPECT_FLOAT_EQ(items::bowDamageMultiplier(g.enchanted("hunting_bow", EnchantId::Draw, 1)), 1.5f);
    EXPECT_FLOAT_EQ(items::swiftSpeedFactor(g.enchanted("iron_pickaxe", EnchantId::Swift, 2), 6.0f), 11.0f / 6.0f);
    const std::vector<items::ItemStack> worn = {g.enchanted("iron_boots", EnchantId::Featherfall, 4),
                                                g.enchanted("iron_helmet", EnchantId::Guard, 4)};
    EXPECT_EQ(items::protectionFactor(worn, items::HitKind::Fall), 16u);
    EXPECT_EQ(items::protectionFactor(worn, items::HitKind::Attack), 4u);
    EXPECT_EQ(items::protectionFactor(worn, items::HitKind::Other), 0u);
    EXPECT_FLOAT_EQ(items::protectionReducedDamage(10.0f, 16), 3.6f);
    // Sturdy III wears a tool on about a quarter of its uses.
    u32 wore = 0;
    for (u64 seed = 0; seed < 4000; ++seed)
        wore += items::sturdyWears(g.enchanted("iron_pickaxe", EnchantId::Sturdy, 3), false, seed) ? 1u : 0u;
    EXPECT_NEAR(static_cast<f32>(wore) / 4000.0f, 0.25f, 0.03f);
}

TEST(Enchantments, MiningWithSwiftGentleAndBounty) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    const world::BlockId stone = *g.r.find("stone");
    const items::ItemStack plain = g.stack("iron_pickaxe");
    const items::ItemStack swift = g.enchanted("iron_pickaxe", EnchantId::Swift, 3);
    EXPECT_LT(items::breakSeconds(c, g.r, stone, swift), items::breakSeconds(c, g.r, stone, plain) * 0.6f);
    // Gentle keeps stone whole (no cobblestone).
    const auto gentle = items::harvestDrops(c, stone, g.enchanted("iron_pickaxe", EnchantId::Gentle, 1), 1);
    ASSERT_EQ(gentle.size(), 1u);
    EXPECT_EQ(gentle[0].item, g.item("stone"));
    // Bounty multiplies ore drops on average.
    const world::BlockId coal = *g.r.find("coal_ore");
    u32 plainCount = 0, bountyCount = 0;
    for (u64 seed = 0; seed < 400; ++seed) {
        for (const items::ItemStack& s : items::harvestDrops(c, coal, plain, seed))
            plainCount += s.count;
        for (const items::ItemStack& s : items::harvestDrops(c, coal, g.enchanted("iron_pickaxe", EnchantId::Bounty, 3), seed))
            bountyCount += s.count;
    }
    EXPECT_GT(bountyCount, plainCount * 2);
    // Wear: Sturdy III takes far fewer points over many uses.
    items::ItemStack sturdy = g.enchanted("iron_pickaxe", EnchantId::Sturdy, 3);
    items::ItemStack bare = plain;
    for (int i = 0; i < 100; ++i) {
        items::addWear(c, sturdy);
        items::addWear(c, bare);
    }
    EXPECT_EQ(bare.wear, 100);
    EXPECT_LT(sturdy.wear, 45);
}

TEST(Enchantments, SaveTokensRoundTrip) {
    const Game& g = shared();
    items::ItemStack s = g.enchanted("iron_sword", EnchantId::Keen, 3);
    items::addEnchant(s, {static_cast<u8>(EnchantId::Sturdy), 2});
    s.repairCost = 3;
    const std::string extras = items::encodeStackExtras(s);
    EXPECT_EQ(extras, " ench keen 3 sturdy 2 rc 3");
    items::ItemStack back = g.stack("iron_sword");
    ASSERT_TRUE(items::decodeStackExtras(extras, back));
    EXPECT_EQ(back, s);
    items::ItemStack bad = g.stack("iron_sword");
    EXPECT_FALSE(items::decodeStackExtras(" ench keen", bad));
    // Unknown names (a later version's enchantment) are skipped, not fatal.
    items::ItemStack later = g.stack("iron_sword");
    EXPECT_TRUE(items::decodeStackExtras(" ench sharpness 9 keen 1", later));
    EXPECT_EQ(items::enchantLevel(later, EnchantId::Keen), 1);

    items::SavedPlayer p;
    p.name = "Dante";
    p.xp = 352;
    p.enchantSeed = 91827;
    p.inventory.setSlot(4, s);
    const auto decoded =
        items::decodeSavedPlayers(items::encodeSavedPlayers(std::span(&p, 1), g.content->items), g.content->items);
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded[0].xp, 352u);
    EXPECT_EQ(decoded[0].enchantSeed, 91827u);
    EXPECT_EQ(decoded[0].inventory.slot(4), s);
}

TEST(Enchantments, EnchantedStacksNeverMergeWithPlainOnes) {
    const Game& g = shared();
    items::Inventory inv;
    inv.add(g.content->items, g.enchanted("enchanted_book", EnchantId::Keen, 1));
    inv.add(g.content->items, g.stack("book", 1));
    inv.add(g.content->items, g.stack("book", 1));
    EXPECT_EQ(inv.slot(0).item, g.item("enchanted_book"));
    EXPECT_EQ(inv.slot(1), g.stack("book", 2));
}

// ---- Enchanting table -------------------------------------------------------

TEST(EnchantingTable, BookshelvesRaiseTheOffers) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    u32 none = 0, full = 0;
    for (u32 seed = 1; seed <= 50; ++seed) {
        none += items::enchantOffers(c, g.stack("iron_sword"), 0, seed)[2].cost;
        full += items::enchantOffers(c, g.stack("iron_sword"), 15, seed)[2].cost;
        const auto o = items::enchantOffers(c, g.stack("iron_sword"), 15, seed);
        EXPECT_EQ(o[2].cost, 30) << seed; // max(base, 2 * shelves) with 15 shelves
    }
    EXPECT_LE(none, 50u * 8u);
    EXPECT_GT(full, none * 3);
    // Not enchantable or already enchanted: no offers.
    EXPECT_EQ(items::enchantOffers(c, g.stack("stick"), 15, 1)[0].cost, 0);
    EXPECT_EQ(items::enchantOffers(c, g.enchanted("iron_sword", EnchantId::Keen, 1), 15, 1)[0].cost, 0);
}

TEST(EnchantingTable, TheHintIsAlwaysAmongTheResults) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    for (const char* name : {"iron_sword", "iron_pickaxe", "garnet_chestplate", "hunting_bow", "book"})
        for (u32 seed = 1; seed <= 40; ++seed) {
            const items::ItemStack item = g.stack(name);
            const auto offers = items::enchantOffers(c, item, 15, seed);
            for (u32 i = 0; i < items::kEnchantOffers; ++i) {
                if (offers[i].cost == 0)
                    continue;
                const items::ItemStack out = items::applyEnchantOffer(c, item, 15, seed, i);
                ASSERT_TRUE(items::isEnchanted(out)) << name;
                EXPECT_EQ(items::enchantLevel(out, static_cast<EnchantId>(offers[i].hint.id)), offers[i].hint.level)
                    << name << " seed " << seed;
                for (const items::Enchant& e : out.enchants) {
                    if (e.level == 0)
                        continue;
                    const auto id = static_cast<EnchantId>(e.id);
                    EXPECT_FALSE(items::enchantInfo(id).treasure);
                    EXPECT_LE(e.level, items::enchantInfo(id).maxLevel);
                    EXPECT_TRUE(items::enchantFits(c, out.item, id)) << items::enchantInfo(id).name;
                }
                if (std::string(name) == "book") {
                    EXPECT_EQ(out.item, g.item("enchanted_book"));
                }
            }
        }
}

TEST(EnchantingTable, CountsShelvesInTheRingAroundIt) {
    EXPECT_EQ(items::countBookshelves([](i32, i32, i32) { return true; }), items::kMaxBookshelves);
    EXPECT_EQ(items::countBookshelves([](i32 dx, i32 dy, i32) { return dy == 0 && dx == 2; }), 5u);
    EXPECT_EQ(items::countBookshelves([](i32 dx, i32, i32 dz) { return dx == 1 && dz == 0; }), 0u);
}

// ---- Anvil, grindstone, smithing -------------------------------------------

TEST(Anvil, RepairsWithMaterialAndCombinesEnchantments) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    items::ItemStack worn = g.stack("iron_pickaxe");
    worn.wear = 200; // of 250
    const items::StationResult r = items::anvilResult(c, worn, g.stack("iron_ingot", 5));
    ASSERT_FALSE(r.output.empty());
    EXPECT_EQ(r.output.wear, 0);
    EXPECT_EQ(r.rightUsed, 4u); // 62 per ingot
    EXPECT_EQ(r.levelCost, 4u);
    EXPECT_EQ(r.output.repairCost, 1);
    // The prior-work penalty grows each time.
    items::ItemStack again = r.output;
    again.wear = 100;
    EXPECT_EQ(items::anvilResult(c, again, g.stack("iron_ingot", 1)).levelCost, 2u);

    // Same levels go up one; different keep the higher.
    const items::StationResult up = items::anvilResult(c, g.enchanted("iron_sword", EnchantId::Keen, 2),
                                                       g.enchanted("iron_sword", EnchantId::Keen, 2));
    EXPECT_EQ(items::enchantLevel(up.output, EnchantId::Keen), 3);
    const items::StationResult book =
        items::anvilResult(c, g.stack("iron_sword"), g.enchanted("enchanted_book", EnchantId::Sturdy, 3));
    EXPECT_EQ(items::enchantLevel(book.output, EnchantId::Sturdy), 3);
    // A book that does not fit the item, or nothing to do, makes nothing.
    EXPECT_TRUE(items::anvilResult(c, g.stack("iron_sword"), g.enchanted("enchanted_book", EnchantId::Swift, 1)).output.empty());
    EXPECT_TRUE(items::anvilResult(c, g.stack("iron_sword"), g.stack("iron_ingot", 3)).output.empty());
    EXPECT_TRUE(items::anvilResult(c, g.stack("iron_sword"), g.stack("garnet", 1)).output.empty());
    // Too expensive past 39 levels.
    items::ItemStack old = g.enchanted("iron_sword", EnchantId::Keen, 5);
    old.repairCost = 6;
    old.wear = 10;
    EXPECT_TRUE(items::anvilResult(c, old, g.stack("iron_ingot", 1)).tooExpensive);
}

TEST(Grindstone, StripsEnchantmentsForSomeExperience) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    items::ItemStack sword = g.enchanted("iron_sword", EnchantId::Keen, 4);
    sword.repairCost = 3;
    const items::StationResult r = items::grindstoneResult(c, sword, {}, 7);
    EXPECT_FALSE(items::isEnchanted(r.output));
    EXPECT_EQ(r.output.repairCost, 0);
    EXPECT_GT(r.xpReturned, 0u);
    const items::StationResult b = items::grindstoneResult(c, {}, g.enchanted("enchanted_book", EnchantId::Gentle, 1), 7);
    EXPECT_EQ(b.output.item, g.item("book"));
    // Two damaged copies join; a plain item alone does nothing.
    items::ItemStack a = g.stack("iron_sword"), d = g.stack("iron_sword");
    a.wear = d.wear = 200;
    EXPECT_LT(items::grindstoneResult(c, a, d, 1).output.wear, 200);
    EXPECT_TRUE(items::grindstoneResult(c, g.stack("iron_sword"), {}, 1).output.empty());
}

TEST(Smithing, GarnetGearBecomesHellfireKeepingItsEnchantments) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    for (const char* piece : {"pickaxe", "shovel", "axe", "hoe", "sword", "helmet", "chestplate", "leggings", "boots"}) {
        items::ItemStack base = g.enchanted(("garnet_" + std::string(piece)).c_str(), EnchantId::Sturdy, 3);
        base.wear = 100;
        const items::StationResult r = items::smithingResult(c, base, g.stack("hellfire_shard", 5));
        ASSERT_EQ(r.output.item, g.item(("hellfire_" + std::string(piece)).c_str())) << piece;
        EXPECT_EQ(items::enchantLevel(r.output, EnchantId::Sturdy), 3);
        EXPECT_GT(r.output.wear, 100); // the same share of a longer durability
        EXPECT_EQ(r.rightUsed, 2u);
    }
    EXPECT_TRUE(items::smithingResult(c, g.stack("garnet_pickaxe"), g.stack("hellfire_shard", 1)).output.empty());
    EXPECT_TRUE(items::smithingResult(c, g.stack("iron_pickaxe"), g.stack("hellfire_shard", 2)).output.empty());
}

// ---- Content ----------------------------------------------------------------

TEST(EnchantingContent, StationsItemsAndGearAreWiredUp) {
    const Game& g = shared();
    const items::Content& c = *g.content;
    EXPECT_EQ(c.enchantingTableBlock, g.b.enchanting.enchantingTable);
    EXPECT_EQ(c.bookshelfBlock, g.b.enchanting.bookshelf);
    EXPECT_EQ(c.anvilBlock, g.b.enchanting.anvil);
    EXPECT_EQ(c.grindstoneBlock, g.b.enchanting.grindstone);
    EXPECT_EQ(c.smithingBlock, g.b.enchanting.smithingTable);
    EXPECT_EQ(c.enchantFuel, g.item("azurite"));
    EXPECT_EQ(c.book, g.item("book"));
    EXPECT_EQ(c.enchantedBook, g.item("enchanted_book"));
    // Everything that wears can be enchanted (bows at 1) except shears, and repairs with something.
    for (usize i = 1; i < c.items.size(); ++i) {
        const items::ItemDesc& d = c.items.info(static_cast<items::ItemId>(i));
        if (d.durability == 0)
            continue;
        if (d.name != "shears") {
            EXPECT_GT(d.enchantability, 0) << d.name;
        }
        if (d.weapon.type != items::WeaponClass::Bow) {
            EXPECT_FALSE(d.repairWith.empty()) << d.name;
        }
    }
    EXPECT_EQ(c.items.info(g.item("wooden_sword")).repairWith.size(), 8u); // any planks
    // Ores give experience; smelting does too.
    EXPECT_TRUE(c.dropRuleFor(*g.r.find("garnet_ore"))->givesXp());
    EXPECT_GT(c.recipes.get(c.recipes.find("iron_ingot")).xp, 0.0f);
    // Smithing recipes are flagged and cannot be crafted by hand.
    EXPECT_TRUE(c.recipes.get(c.recipes.find("hellfire_pickaxe")).smithing);
}

TEST(EnchantingContent, MalformedSmithingRecipesAreErrors) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content c;
    const items::ContentLoadResult res = items::loadContent(
        "[enchanting]\nsmithing = smithing_table\n[item a]\n[recipe bad]\nin = 2 a\nout = a\nstation = smithing_table\n", r, c);
    EXPECT_FALSE(res.ok());
}

// ---- Server -----------------------------------------------------------------

namespace {

struct World {
    const Game& g = shared();
    std::filesystem::path dir;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    u32 seq = 0;
    ivec3 at{0};

    explicit World(std::filesystem::path saveDir = {}, bool cheats = false) : dir(std::move(saveDir)) {
        sim::SimConfig c;
        c.cheats = cheats;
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
    const sim::PlayerInfo& me() const { return *sim->player(p); }
    const items::Inventory& inv() const { return me().inventory; }
    u8 slotOf(items::ItemId item) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (inv().slot(i).item == item)
                return i;
        return 255;
    }
    void place(const char* block, ivec3 v) {
        sim->give(p, g.stack(block));
        send();
        const world::BlockId id = *g.r.find(block);
        ASSERT_EQ(send({net::EditKind::Place, v - ivec3(0, 1, 0), {0, 1, 0}, id}, {}, slotOf(g.item(block))).edits.size(), 1u);
    }
    static net::InventoryRequest open(ivec3 v) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenContainer;
        r.container = v;
        return r;
    }
    static net::InventoryRequest move(u32 from, u32 to, u8 count = 0) {
        net::InventoryRequest r;
        r.op = count ? net::InventoryOp::MoveCount : net::InventoryOp::MoveSlot;
        r.from = static_cast<u8>(from);
        r.to = static_cast<u8>(to);
        r.times = count;
        return r;
    }
    static constexpr u32 kC = net::kContainerSlotBase;
};

} // namespace

TEST(ExperienceSim, OrbsDriftToPlayersAndLevelThemUp) {
    World w;
    w.sim->dropXp(w.me().move.position + vec3(3.0f, 1.0f, 0.0f), 30);
    ASSERT_FALSE(w.sim->xpOrbs().empty());
    sim::TickResult r = w.send();
    bool sawOrb = false;
    for (const net::EntityState& e : r.entities)
        sawOrb |= e.kind == net::EntityKind::XpOrb && e.count > 0;
    EXPECT_TRUE(sawOrb);
    for (int i = 0; i < 90 && !w.sim->xpOrbs().empty(); ++i)
        r = w.send();
    EXPECT_TRUE(w.sim->xpOrbs().empty());
    EXPECT_EQ(w.me().xp, 30u);
    for (const net::EntityState& e : r.entities)
        if (e.kind == net::EntityKind::Player) {
            EXPECT_EQ(e.xpLevel, items::xpLevelOf(30).level);
        }
}

TEST(ExperienceSim, XpCommandNeedsCheatsAndAddsPointsOrLevels) {
    World plain;
    EXPECT_FALSE(plain.sim->runCommand(plain.p, "/xp 50").ok);
    EXPECT_EQ(plain.me().xp, 0u);
    World w({}, true);
    EXPECT_TRUE(w.sim->runCommand(w.p, "/xp 50").ok);
    EXPECT_EQ(w.me().xp, 50u);
    EXPECT_TRUE(w.sim->runCommand(w.p, "/xp add 30L").ok);
    EXPECT_EQ(items::xpLevelOf(w.me().xp).level, items::xpLevelOf(50).level + 30u);
    const sim::CommandResult q = w.sim->runCommand(w.p, "/xp query");
    ASSERT_FALSE(q.replies.empty());
    EXPECT_NE(q.replies[0].find("Level"), std::string::npos);
    EXPECT_FALSE(w.sim->runCommand(w.p, "/xp lots").ok);
}

TEST(ExperienceSim, MendRepairsBeforeTheBarFills) {
    World w;
    items::ItemStack pick = w.g.enchanted("iron_pickaxe", EnchantId::Mend, 1);
    pick.wear = 10;
    w.sim->give(w.p, pick);
    w.send({}, {}, 0);
    w.sim->giveXp(w.p, 20);
    EXPECT_EQ(w.inv().slot(0).wear, 0);
    EXPECT_EQ(w.me().xp, 15u); // 5 points mended 10 wear
}

TEST(ExperienceSim, MiningOresDropsExperience) {
    World w;
    const ivec3 ore = w.at;
    w.place("garnet_ore", ore);
    w.sim->give(w.p, w.g.stack("iron_pickaxe"));
    w.send();
    w.send({net::EditKind::Break, ore, {0, 1, 0}, world::kAir}, {}, w.slotOf(w.g.item("iron_pickaxe")));
    u32 points = 0;
    for (const sim::Sim::XpOrb& o : w.sim->xpOrbs())
        points += o.points;
    EXPECT_GE(points + w.me().xp, 3u);
}

TEST(EnchantingSim, PlayersEnchantAtTheTable) {
    World w;
    w.place("enchanting_table", w.at);
    w.sim->giveXp(w.p, items::xpForLevel(30));
    w.sim->give(w.p, w.g.stack("iron_sword"));
    w.sim->give(w.p, w.g.stack("azurite", 5));
    w.send();
    sim::TickResult r = w.send({}, World::open(w.at));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::EnchantingTable);
    ASSERT_TRUE(w.me().containerOpen);
    ASSERT_NE(w.slotOf(w.g.item("iron_sword")), 255) << "sword";
    w.send({}, World::move(w.slotOf(w.g.item("iron_sword")), World::kC + items::kEnchantItemSlot));
    EXPECT_TRUE(w.me().containerOpen) << "after move";
    EXPECT_EQ(w.inv().count(w.g.item("iron_sword")), 0u) << "after move";
    // Only azurite goes into the second slot.
    w.send({}, World::move(w.slotOf(w.g.item("azurite")), World::kC + items::kEnchantFuelSlot));
    EXPECT_EQ(w.me().station[items::kEnchantItemSlot].item, w.g.item("iron_sword"));
    EXPECT_EQ(w.me().station[items::kEnchantFuelSlot].count, 5);
    const auto offers = items::enchantOffers(*w.g.content, w.me().station[0], 0, w.me().enchantSeed);
    // The best offer there is (without bookshelves a low roll leaves the
    // bottom offers empty): offer i spends i + 1 levels and azurite.
    u8 best = 0;
    for (u8 i = 0; i < items::kEnchantOffers; ++i)
        if (offers[i].cost > 0)
            best = i;
    ASSERT_GT(offers[best].cost, 0);
    const u32 before = items::xpLevelOf(w.me().xp).level;
    net::InventoryRequest pick;
    pick.op = net::InventoryOp::Enchant;
    pick.to = best;
    w.send({}, pick);
    EXPECT_TRUE(items::isEnchanted(w.me().station[0]));
    EXPECT_EQ(items::xpLevelOf(w.me().xp).level, before - (best + 1u));
    EXPECT_EQ(w.me().station[1].count, 5 - (best + 1));
    // Closing gives the items back.
    net::InventoryRequest close;
    close.op = net::InventoryOp::CloseContainer;
    w.send({}, close);
    const u8 s = w.slotOf(w.g.item("iron_sword"));
    ASSERT_NE(s, 255);
    EXPECT_TRUE(items::isEnchanted(w.inv().slot(s)));
    EXPECT_EQ(w.inv().count(w.g.item("azurite")), 5u - (best + 1u));
}

TEST(EnchantingSim, AnvilRepairsAndChargesLevels) {
    World w;
    w.place("anvil", w.at);
    items::ItemStack worn = w.g.stack("iron_pickaxe");
    worn.wear = 200;
    w.sim->give(w.p, worn);
    w.sim->give(w.p, w.g.stack("iron_ingot", 5));
    w.send();
    w.send({}, World::open(w.at));
    w.send({}, World::move(w.slotOf(w.g.item("iron_pickaxe")), World::kC + items::kStationLeft));
    w.send({}, World::move(w.slotOf(w.g.item("iron_ingot")), World::kC + items::kStationRight));
    sim::TickResult r = w.send();
    // Without levels the output can't be taken.
    w.send({}, World::move(World::kC + items::kStationOutput, 30));
    EXPECT_TRUE(w.inv().slot(30).empty());
    w.sim->giveXp(w.p, items::xpForLevel(10));
    r = w.send();
    w.send({}, World::move(World::kC + items::kStationOutput, 30));
    EXPECT_EQ(w.inv().slot(30).item, w.g.item("iron_pickaxe"));
    EXPECT_EQ(w.inv().slot(30).wear, 0);
    EXPECT_EQ(items::xpLevelOf(w.me().xp).level, 6u);
    EXPECT_TRUE(w.me().station[items::kStationLeft].empty());
    EXPECT_EQ(w.me().station[items::kStationRight].count, 1);
    (void)r;
}

TEST(EnchantingSim, SmithingTableUpgradesGarnetGear) {
    World w;
    w.place("smithing_table", w.at);
    w.sim->give(w.p, w.g.enchanted("garnet_sword", EnchantId::Keen, 4));
    w.sim->give(w.p, w.g.stack("hellfire_shard", 2));
    w.send();
    // Not craftable from the inventory.
    w.send({}, {net::InventoryOp::Craft, w.g.content->recipes.find("hellfire_sword"), 1, 0, 0});
    EXPECT_EQ(w.inv().count(w.g.item("hellfire_sword")), 0u);
    w.send({}, World::open(w.at));
    w.send({}, World::move(w.slotOf(w.g.item("garnet_sword")), World::kC + items::kStationLeft));
    const sim::TickResult r =
        w.send({}, World::move(w.slotOf(w.g.item("hellfire_shard")), World::kC + items::kStationRight));
    ASSERT_FALSE(r.containers.empty());
    ASSERT_EQ(r.containers.back().slots.size(), 3u);
    EXPECT_EQ(r.containers.back().slots[2].item, w.g.item("hellfire_sword"));
    w.send({}, World::move(World::kC + items::kStationOutput, 31));
    EXPECT_EQ(w.inv().slot(31).item, w.g.item("hellfire_sword"));
    EXPECT_EQ(items::enchantLevel(w.inv().slot(31), EnchantId::Keen), 4);
    EXPECT_TRUE(w.me().station[0].empty());
    EXPECT_TRUE(w.me().station[1].empty());
}

TEST(EnchantingSim, EnchantedSlotsReachTheClient) {
    World w;
    w.sim->give(w.p, w.g.enchanted("iron_sword", EnchantId::Keen, 3));
    const sim::TickResult r = w.send();
    ASSERT_FALSE(r.inventories.empty());
    const net::SlotState& s = r.inventories.back().slots[0];
    EXPECT_EQ(s.enchants[0], static_cast<u8>(EnchantId::Keen));
    EXPECT_EQ(s.enchants[1], 3);
}

TEST(EnchantingSim, ExperienceIsSavedWithThePlayer) {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("dc_xp_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
    std::filesystem::remove_all(dir);
    {
        World w(dir);
        w.sim->giveXp(w.p, 500);
        w.sim->give(w.p, w.g.enchanted("iron_sword", EnchantId::Keen, 2));
        w.send();
        ASSERT_TRUE(w.sim->save());
    }
    {
        World w(dir);
        EXPECT_EQ(w.me().xp, 500u);
        EXPECT_EQ(items::enchantLevel(w.inv().slot(0), EnchantId::Keen), 2);
    }
    std::filesystem::remove_all(dir);
}

TEST(EnchantingContent, ChestsKeepEnchantments) {
    const Game& g = shared();
    sim::SavedChest c;
    c.voxel = {1, 2, 3};
    c.slots[4] = g.enchanted("iron_sword", EnchantId::Keen, 3);
    c.slots[4].repairCost = 2;
    c.slots[5] = g.enchanted("enchanted_book", EnchantId::Mend, 1);
    c.slots[6] = g.stack("cobblestone", 9);
    const std::string text = sim::encodeChests(std::span(&c, 1), g.content->items);
    std::vector<std::string> warnings;
    const auto back = sim::decodeChests(text, g.content->items, &warnings);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_TRUE(warnings.empty());
    EXPECT_EQ(back[0].slots, c.slots);
}

// ---- Featherfall and fall damage (integration with the sim's fall damage) ----

namespace {
// Health lost walking off a 10 m pillar wearing `boots` (none if empty).
int healthLostFalling(const items::ItemStack& boots) {
    const Game& g = shared();
    World w;
    if (!boots.empty()) {
        w.sim->give(w.p, boots);
        w.send();
        w.send({}, World::move(w.slotOf(boots.item), items::kFirstArmorSlot + 3));
        EXPECT_EQ(w.me().inventory.slot(items::kFirstArmorSlot + 3).item, boots.item);
    }
    constexpr i32 kHeight = 10;
    const vec3 start = w.me().move.position;
    for (i32 k = 0; k < kHeight; ++k) { // climb beside it so every block is in reach
        w.sim->teleport(w.p, vec3(start.x, start.y + static_cast<f32>(k), start.z));
        w.place("stone", w.at + ivec3(0, k, 0));
    }
    w.sim->teleport(w.p, vec3(w.at) + vec3(0.5f, static_cast<f32>(kHeight), 0.5f));
    int lowest = 0; // food heals quickly, so take the lowest health seen
    auto step = [&](world::MoveInput m) {
        net::PlayerCommand c;
        c.player = w.p;
        c.sequence = ++w.seq;
        c.move = m;
        w.sim->tick(std::span(&c, 1));
        lowest = std::min(lowest, static_cast<int>(w.me().health));
    };
    for (int i = 0; i < 30; ++i)
        step({});
    EXPECT_TRUE(w.me().move.onGround);
    const int before = w.me().health;
    lowest = before;
    world::MoveInput walk;
    walk.move = {1.0f, 0.0f}; // strafe right = +x at yaw 0
    for (int i = 0; i < 20; ++i)
        step(walk);
    for (int i = 0; i < 60; ++i)
        step({});
    EXPECT_NEAR(w.me().move.position.y, static_cast<f32>(w.at.y), 1e-3f) << "landed on the ground";
    (void)g;
    return before - lowest;
}
} // namespace

TEST(Enchanting, FeatherfallSoftensFalls) {
    const Game& g = shared();
    const int bare = healthLostFalling({});
    EXPECT_EQ(bare, 7); // 10 m: one point per metre past 3
    EXPECT_EQ(healthLostFalling(g.stack("iron_boots")), bare) << "plain armour doesn't soften falls";
    const int feather = healthLostFalling(g.enchanted("iron_boots", EnchantId::Featherfall, 4));
    EXPECT_GT(feather, 0);
    EXPECT_LT(feather, bare - 2);
}
