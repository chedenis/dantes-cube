// Farming (docs/farming.md): hoes till soil, seeds from tall grass and ferns,
// crops on farmland that ripen stage by stage (faster near water), harvests.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <tuple>

#include "blocks.hpp"
#include "dc/items/content.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    world::BlockId farmland() const { return b.town.farmland; }
};

std::map<items::ItemId, u32> rollMany(const Game& g, world::BlockId block, u32 n) {
    std::map<items::ItemId, u32> got;
    for (u32 i = 0; i < n; ++i)
        for (const items::ItemStack& s : items::harvestDrops(*g.content, block, {}, 0xFA4A0000ull + i))
            got[s.item] += s.count;
    return got;
}

// A small sparse world for the growth rules: farmland at y = -1 under x,z in
// [-1, 1], grass elsewhere below 0, air above, plus whatever `set` adds.
struct Patch {
    const Game& g;
    std::map<std::tuple<i32, i32, i32>, world::BlockId> set;
    world::BlockId operator()(ivec3 v) const {
        if (auto it = set.find({v.x, v.y, v.z}); it != set.end())
            return it->second;
        if (v.y == -1 && std::abs(v.x) <= 1 && std::abs(v.z) <= 1)
            return g.farmland();
        return v.y < 0 ? g.b.core.grass : world::kAir;
    }
};

// Crops grow after half a second in tests; everything else as in the game.
class FastGrowth final : public sim::GrowthRules {
public:
    explicit FastGrowth(std::shared_ptr<const sim::GrowthRules> inner) : m_inner(std::move(inner)) {}
    bool grows(world::BlockId b) const override { return m_inner->grows(b); }
    f32 growSeconds(world::BlockId, f32) const override { return 0.5f; }
    void grow(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b, u64 seed,
              std::vector<std::pair<ivec3, world::BlockId>>& out) const override {
        m_inner->grow(at, pos, b, seed, out);
    }
    bool canStay(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b) const override {
        return m_inner->canStay(at, pos, b);
    }

private:
    std::shared_ptr<const sim::GrowthRules> m_inner;
};

sim::SimConfig flatConfig(const Game& g) {
    sim::SimConfig c;
    c.viewRadiusChunks = 1;
    c.checkBreakTime = false;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.lakeDensity = 0.0f;
    c.generator.lavaPoolDensity = 0.0f;
    c.content = g.content;
    c.growth = std::make_shared<FastGrowth>(game::makeGameGrowth(g.r));
    return c;
}

void tick(sim::Sim& s, net::PlayerId p, u32& seq, net::EditRequest edit = {}, u8 slot = 0) {
    net::PlayerCommand c;
    c.player = p;
    c.sequence = ++seq;
    c.edit = edit;
    c.selectedSlot = slot;
    s.tick(std::span(&c, 1));
}

u32 countDropped(const sim::Sim& s, items::ItemId item) {
    u32 n = 0;
    for (const sim::Sim::DroppedItem& d : s.droppedItems())
        n += d.stack.item == item ? d.stack.count : 0u;
    return n;
}

} // namespace

TEST(Farming, CropStagesAndSeedItemsAreRegistered) {
    Game g;
    for (const auto* stages : {&g.b.crops.wheat, &g.b.crops.carrot, &g.b.crops.potato, &g.b.crops.glowberry})
        for (world::BlockId s : *stages) {
            ASSERT_NE(s, world::kInvalidBlock);
            EXPECT_EQ(g.r.shape(s), world::BlockShape::Cross);
            EXPECT_FALSE(g.r.isSolid(s));
            EXPECT_EQ(g.r.info(s).hardness, 0.0f);
        }
    EXPECT_EQ(g.r.info(g.b.crops.glowberry[3]).lightEmission, 9);
    EXPECT_EQ(g.r.info(g.b.crops.glowberry[2]).lightEmission, 0);
    // Seeds plant the first stage; carrots and potatoes are planted as they are.
    EXPECT_EQ(g.content->items.info(g.item("wheat_seeds")).block, g.b.crops.wheat[0]);
    EXPECT_EQ(g.content->items.info(g.item("carrot")).block, g.b.crops.carrot[0]);
    EXPECT_EQ(g.content->items.info(g.item("potato")).block, g.b.crops.potato[0]);
    EXPECT_EQ(g.content->items.info(g.item("glowberry")).block, g.b.crops.glowberry[0]);
    EXPECT_EQ(g.content->items.info(g.item("wheat")).block, world::kInvalidBlock);
    EXPECT_EQ(g.content->items.info(g.item("carrot")).kind, items::ItemKind::Consumable);
    EXPECT_TRUE(g.content->items.info(g.item("potato")).hasTag("food"));
}

TEST(Farming, ContentItemBlockKeyNeedsAKnownBlock) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    items::Content c;
    const items::ContentLoadResult res = items::loadContent("[item seed]\nkind = material\nblock = stone\n"
                                                            "[item other]\nkind = material\nblock = nope\n",
                                                            r, c);
    ASSERT_TRUE(res.ok()) << res.errors.front();
    EXPECT_EQ(res.warnings.size(), 1u);
    EXPECT_EQ(c.items.info(*c.items.find("seed")).block, *r.find("stone"));
    EXPECT_EQ(c.items.info(*c.items.find("other")).block, world::kInvalidBlock);
    // The block's own item still places it and is what the block drops.
    EXPECT_EQ(c.items.itemForBlock(*r.find("stone")), *c.items.find("stone"));
}

TEST(Farming, HarvestsGiveProduceAndSeeds) {
    Game g;
    constexpr u32 kN = 4000;
    // Unripe wheat gives its seed back; ripe wheat 1 wheat and 1-3 seeds.
    for (u32 s = 0; s < 3; ++s) {
        const auto got = rollMany(g, g.b.crops.wheat[s], 50);
        EXPECT_EQ(got.at(g.item("wheat_seeds")), 50u);
        EXPECT_FALSE(got.contains(g.item("wheat")));
    }
    const auto ripe = rollMany(g, g.b.crops.wheat[3], kN);
    EXPECT_EQ(ripe.at(g.item("wheat")), kN);
    EXPECT_NEAR(static_cast<double>(ripe.at(g.item("wheat_seeds"))) / kN, 2.0, 0.1);
    // Ripe carrots: 2 plus 1-2 half the time (3.75 on average), so a farm grows.
    const auto carrots = rollMany(g, g.b.crops.carrot[3], kN);
    EXPECT_NEAR(static_cast<double>(carrots.at(g.item("carrot"))) / kN, 2.75, 0.1);
    EXPECT_EQ(rollMany(g, g.b.crops.potato[1], 10).at(g.item("potato")), 10u);
    EXPECT_GT(rollMany(g, g.b.crops.glowberry[3], 100).at(g.item("glowberry")), 200u);
}

TEST(Farming, TallGrassAndFernsGiveTheFirstSeeds) {
    Game g;
    constexpr u32 kN = 20000;
    const auto grass = rollMany(g, g.b.shaped.tallGrass, kN);
    const auto rate = [&](const std::map<items::ItemId, u32>& got, const char* name) {
        const auto it = got.find(g.item(name));
        return it == got.end() ? 0.0 : static_cast<double>(it->second) / kN;
    };
    EXPECT_EQ(rate(grass, "tall_grass"), 1.0); // still drops itself (fibre)
    EXPECT_NEAR(rate(grass, "wheat_seeds"), 0.125, 0.01);
    EXPECT_NEAR(rate(grass, "carrot"), 0.015, 0.004);
    EXPECT_NEAR(rate(grass, "potato"), 0.015, 0.004);
    const auto fern = rollMany(g, g.block("fern"), kN);
    EXPECT_NEAR(rate(fern, "glowberry"), 0.02, 0.005);
    EXPECT_NEAR(rate(fern, "wheat_seeds"), 0.08, 0.008);
}

TEST(Farming, EveryCropIsObtainable) {
    Game g;
    const auto missing = items::unobtainableBlocks(*g.content, g.r, game::blockFamily(g.r));
    for (const char* s : {"farmland", "hay_bale"})
        EXPECT_EQ(std::count(missing.begin(), missing.end(), g.block(s)), 0) << s;
}

// Farmland comes only from a hoe: no recipe makes it, it breaks into dirt,
// and the obtainability check still finds it (through [till]).
TEST(Farming, FarmlandOnlyFromHoeing) {
    Game g;
    const items::ItemId farmlandItem = g.content->items.itemForBlock(g.farmland());
    for (const items::Recipe& rc : g.content->recipes.all())
        EXPECT_NE(rc.output.item, farmlandItem) << "a recipe makes farmland";
    EXPECT_EQ(g.content->dropFor(g.farmland()).item, g.item("dirt"));
    EXPECT_EQ(g.content->tilledFrom(g.block("grass")), g.farmland());
    EXPECT_EQ(g.content->tilledFrom(g.block("dirt")), g.farmland());
    const auto missing = items::unobtainableBlocks(*g.content, g.r, game::blockFamily(g.r));
    EXPECT_EQ(std::count(missing.begin(), missing.end(), g.farmland()), 0);
}

TEST(CropGrowth, StagesAdvanceOnFarmlandOnly) {
    Game g;
    const auto growth = game::makeCropGrowth(g.r);
    const auto& wheat = g.b.crops.wheat;
    for (u32 s = 0; s < 3; ++s)
        EXPECT_TRUE(growth->grows(wheat[s]));
    EXPECT_FALSE(growth->grows(wheat[3])); // ripe
    EXPECT_FALSE(growth->grows(g.b.core.dirt));
    EXPECT_GE(growth->growSeconds(wheat[0], 0.0f), 30.0f);
    EXPECT_LE(growth->growSeconds(wheat[0], 1.0f), 120.0f);

    Patch world{g, {}};
    world.set[{0, -2, 3}] = g.block("water"); // hydrates the farmland
    std::vector<std::pair<ivec3, world::BlockId>> out;
    growth->grow(std::cref(world), ivec3(0), wheat[0], 7, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].first, ivec3(0));
    EXPECT_EQ(out[0].second, wheat[1]);
    // On grass nothing grows.
    out.clear();
    growth->grow(std::cref(world), ivec3(5, 0, 0), wheat[0], 7, out);
    EXPECT_TRUE(out.empty());
    // canStay: farmland below, or an unloaded world below.
    EXPECT_TRUE(growth->canStay(std::cref(world), ivec3(0), wheat[2]));
    EXPECT_FALSE(growth->canStay(std::cref(world), ivec3(5, 0, 0), wheat[3]));
    EXPECT_TRUE(growth->canStay([](ivec3) { return world::kInvalidBlock; }, ivec3(5, 0, 0), wheat[0]));
    EXPECT_TRUE(growth->canStay(std::cref(world), ivec3(5, 0, 0), g.b.core.stone)); // not a crop
}

TEST(CropGrowth, WaterNearbyMakesCropsGrowAboutThreeTimesFaster) {
    Game g;
    const auto growth = game::makeCropGrowth(g.r);
    const world::BlockId water = g.block("water");
    ASSERT_NE(water, world::kInvalidBlock);
    const auto successes = [&](const Patch& w) {
        u32 n = 0;
        std::vector<std::pair<ivec3, world::BlockId>> out;
        for (u64 seed = 0; seed < 3000; ++seed) {
            out.clear();
            growth->grow(std::cref(w), ivec3(0), g.b.crops.carrot[1], seed * 0x9E3779B97F4A7C15ull, out);
            n += out.empty() ? 0u : 1u;
        }
        return n;
    };
    Patch dry{g, {}};
    Patch wet{g, {}};
    wet.set[{4, -1, 0}] = water;  // 4 blocks away at the farmland's level: in reach
    Patch far{g, {}};
    far.set[{5, -1, 0}] = water;  // 5 away: too far
    Patch above{g, {}};
    above.set[{-2, 0, 2}] = water; // one level above the farmland counts
    EXPECT_EQ(successes(wet), 3000u);
    EXPECT_EQ(successes(above), 3000u);
    EXPECT_NEAR(successes(dry) / 3000.0, 1.0 / 3.0, 0.04);
    EXPECT_NEAR(successes(far) / 3000.0, 1.0 / 3.0, 0.04);
}

TEST(CropGrowth, GameGrowthCoversSaplingsAndCrops) {
    Game g;
    const auto all = game::makeGameGrowth(g.r);
    EXPECT_TRUE(all->grows(g.block("oak_sapling")));
    EXPECT_TRUE(all->grows(g.b.crops.potato[0]));
    EXPECT_FALSE(all->grows(g.b.crops.potato[3]));
    EXPECT_FALSE(all->grows(g.b.core.stone));
    Patch world{g, {}};
    EXPECT_FALSE(all->canStay(std::cref(world), ivec3(5, 0, 0), g.b.crops.potato[3]));
    EXPECT_TRUE(all->canStay(std::cref(world), ivec3(5, 0, 0), g.block("oak_sapling")));
}

TEST(FarmingSim, TillPlantAndHarvestRipeWheat) {
    Game g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 10; ++i)
        tick(s, p, seq);
    s.give(p, {g.item("wooden_hoe"), 1, 0});
    s.give(p, {g.item("wheat_seeds"), 4, 0});
    const ivec3 ground(3, s.generator().surfaceHeight(3, 0), 0);
    ASSERT_EQ(s.world().getBlock(ground), g.b.core.grass);

    // Seeds won't go on grass.
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), g.b.crops.wheat[0]}, 1);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), world::kAir);
    // Till with the hoe (slot 0), then plant (slot 1).
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), world::kAir}, 0);
    ASSERT_EQ(s.world().getBlock(ground), g.farmland());
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), g.b.crops.wheat[0]}, 1);
    ASSERT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.b.crops.wheat[0]);
    EXPECT_EQ(s.player(p)->inventory.slot(1).count, 3);

    // Three stages of 0.5 s on dry farmland (one attempt in three) ripen it in
    // well under 300 ticks.
    for (int i = 0; i < 300 && s.world().getBlock(ground + ivec3(0, 1, 0)) != g.b.crops.wheat[3]; ++i)
        tick(s, p, seq);
    ASSERT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.b.crops.wheat[3]);
    for (int i = 0; i < 40; ++i) // ripe: stays ripe
        tick(s, p, seq);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.b.crops.wheat[3]);

    tick(s, p, seq, {net::EditKind::Break, ground + ivec3(0, 1, 0), ivec3(0, 1, 0), world::kAir});
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), world::kAir);
    EXPECT_EQ(countDropped(s, g.item("wheat")), 1u);
    EXPECT_GE(countDropped(s, g.item("wheat_seeds")), 1u);
}

TEST(FarmingSim, BreakingTheFarmlandPopsTheCrop) {
    Game g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 10; ++i)
        tick(s, p, seq);
    s.give(p, {g.item("wooden_hoe"), 1, 0});
    s.give(p, {g.item("potato"), 1, 0});
    const ivec3 ground(3, s.generator().surfaceHeight(3, 0), 0);
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), world::kAir}, 0);
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), g.b.crops.potato[0]}, 1);
    ASSERT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.b.crops.potato[0]);
    tick(s, p, seq, {net::EditKind::Break, ground, ivec3(1, 0, 0), world::kAir});
    EXPECT_EQ(s.world().getBlock(ground), world::kAir);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), world::kAir);
    EXPECT_EQ(countDropped(s, g.item("potato")), 1u); // the potato comes back
    for (int i = 0; i < 60; ++i) // and nothing grows where it was
        tick(s, p, seq);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), world::kAir);
}
