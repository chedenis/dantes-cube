// Food plants (docs/food.md, "Bone meal, melons, pumpkins and sugar cane"):
// bone meal hurries growing blocks along, melon and pumpkin stems ripen and
// put fruit beside them, sugar cane grows by water and pops off without it,
// and where all of it comes from in the world.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <tuple>

#include "blocks.hpp"
#include "dc/items/content.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "dc/worldgen/generator.hpp"
#include "item_content.hpp"
#include "nature_features.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    const items::ItemDesc& info(const char* name) const { return content->items.info(item(name)); }
};

using Grown = std::vector<std::pair<ivec3, world::BlockId>>;

// A sparse world for the growth rules: farmland at y = -1 under x,z in
// [-1, 1], grass elsewhere below 0, air above, plus whatever `set` adds.
struct Patch {
    const Game& g;
    std::map<std::tuple<i32, i32, i32>, world::BlockId> set;
    world::BlockId operator()(ivec3 v) const {
        if (auto it = set.find({v.x, v.y, v.z}); it != set.end())
            return it->second;
        if (v.y == -1 && std::abs(v.x) <= 1 && std::abs(v.z) <= 1)
            return g.b.town.farmland;
        return v.y < 0 ? g.b.core.grass : world::kAir;
    }
    void put(ivec3 v, world::BlockId b) { set[{v.x, v.y, v.z}] = b; }
};

// Everything grows after half a second in the sim tests.
class FastGrowth final : public sim::GrowthRules {
public:
    explicit FastGrowth(std::shared_ptr<const sim::GrowthRules> inner) : m_inner(std::move(inner)) {}
    bool grows(world::BlockId b) const override { return m_inner->grows(b); }
    f32 growSeconds(world::BlockId, f32) const override { return 0.5f; }
    void grow(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b, u64 seed,
              Grown& out) const override {
        m_inner->grow(at, pos, b, seed, out);
    }
    bool canStay(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b) const override {
        return m_inner->canStay(at, pos, b);
    }

private:
    std::shared_ptr<const sim::GrowthRules> m_inner;
};

// Slow growth: only bone meal changes anything within a test.
class SlowGrowth final : public sim::GrowthRules {
public:
    explicit SlowGrowth(std::shared_ptr<const sim::GrowthRules> inner) : m_inner(std::move(inner)) {}
    bool grows(world::BlockId b) const override { return m_inner->grows(b); }
    f32 growSeconds(world::BlockId, f32) const override { return 1.0e6f; }
    void grow(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b, u64 seed,
              Grown& out) const override {
        m_inner->grow(at, pos, b, seed, out);
    }
    bool canStay(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b) const override {
        return m_inner->canStay(at, pos, b);
    }

private:
    std::shared_ptr<const sim::GrowthRules> m_inner;
};

// A pond beside the sim's spawn: sand at (3, h, 0) with a water source in
// the ground at (4, h, 0) and `cane` blocks of sugar cane on the sand.
class PondPass final : public worldgen::FeaturePass {
public:
    PondPass(const Game& g, i32 cane) : m_g(g), m_cane(cane) {}
    void apply(const worldgen::Generator& gen, world::ChunkCoord coord, world::ChunkData& chunk) const override {
        const i32 h = gen.surfaceHeight(3, 0);
        const auto put = [&](ivec3 v, world::BlockId b) {
            if (world::chunkOf(v) == coord)
                chunk.set(world::localOf(v), b);
        };
        put(ivec3(3, h, 0), m_g.b.core.sand);
        put(ivec3(4, h, 0), m_g.block("water"));
        for (i32 k = 1; k <= m_cane; ++k)
            put(ivec3(3, h + k, 0), m_g.b.plants.sugarCane);
    }

private:
    const Game& m_g;
    i32 m_cane;
};

sim::SimConfig flatConfig(const Game& g, bool fast = true) {
    sim::SimConfig c;
    c.viewRadiusChunks = 1;
    c.checkBreakTime = false;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.lakeDensity = 0.0f;
    c.generator.lavaPoolDensity = 0.0f;
    c.content = g.content;
    if (fast)
        c.growth = std::make_shared<FastGrowth>(game::makeGameGrowth(g.r));
    else
        c.growth = std::make_shared<SlowGrowth>(game::makeGameGrowth(g.r));
    return c;
}

sim::TickResult tick(sim::Sim& s, net::PlayerId p, u32& seq, net::EditRequest edit = {}, u8 slot = 0) {
    net::PlayerCommand c;
    c.player = p;
    c.sequence = ++seq;
    c.edit = edit;
    c.selectedSlot = slot;
    return s.tick(std::span(&c, 1));
}

u32 countDropped(const sim::Sim& s, items::ItemId item) {
    u32 n = 0;
    for (const sim::Sim::DroppedItem& d : s.droppedItems())
        n += d.stack.item == item ? d.stack.count : 0u;
    return n;
}

u32 stageOf(const std::array<world::BlockId, 4>& stages, world::BlockId b) {
    for (u32 i = 0; i < stages.size(); ++i)
        if (stages[i] == b)
            return i;
    return 99;
}

// A sim with one player beside spawn, a hoe in slot 0 and `extra` in slot 1.
struct Farm {
    Game& g;
    sim::Sim s;
    net::PlayerId p;
    u32 seq = 0;
    ivec3 ground;
    Farm(Game& game, bool fast, items::ItemStack extra, std::vector<std::shared_ptr<const worldgen::FeaturePass>> passes = {})
        : g(game), s(game.r, [&] {
              sim::SimConfig c = flatConfig(game, fast);
              c.featurePasses = std::move(passes);
              return c;
          }()) {
        p = s.addPlayer("Dante");
        for (int i = 0; i < 10; ++i)
            step();
        s.give(p, {g.item("wooden_hoe"), 1, 0});
        s.give(p, extra);
        ground = ivec3(3, s.generator().surfaceHeight(3, 0), 0);
    }
    sim::TickResult step(net::EditRequest edit = {}, u8 slot = 0) { return tick(s, p, seq, edit, slot); }
    world::BlockId at(ivec3 v) const { return s.world().getBlock(v); }
    u32 count(u8 slot) const { return s.player(p)->inventory.slot(slot).count; }
    // Tills `ground` and plants the slot's seed on it.
    void plant(u8 slot, world::BlockId block) {
        step({net::EditKind::Place, ground, ivec3(0, 1, 0), world::kAir}, 0);
        step({net::EditKind::Place, ground, ivec3(0, 1, 0), block}, slot);
    }
    sim::TickResult boneMeal(ivec3 target, u8 slot) {
        return step({net::EditKind::Place, target, ivec3(0, 1, 0), world::kAir}, slot);
    }
};

} // namespace

// ---------------------------------------------------------------- content ---

TEST(FoodPlants, BlocksAndItemsAreRegistered) {
    Game g;
    const game::PlantBlocks& p = g.b.plants;
    for (world::BlockId b : {p.sugarCane, p.melon, p.pumpkin})
        ASSERT_NE(b, world::kInvalidBlock);
    EXPECT_EQ(g.r.shape(p.sugarCane), world::BlockShape::Cross);
    EXPECT_FALSE(g.r.isSolid(p.sugarCane));
    EXPECT_TRUE(g.r.isSolid(p.melon) && g.r.isOpaque(p.pumpkin));
    for (const auto* stages : {&p.melonStem, &p.pumpkinStem})
        for (world::BlockId s : *stages) {
            ASSERT_NE(s, world::kInvalidBlock);
            EXPECT_EQ(g.r.shape(s), world::BlockShape::Cross);
            EXPECT_EQ(g.r.info(s).hardness, 0.0f);
        }
    // The plants come after the older blocks (saved ids never move); only
    // newer blocks (the cartography table) follow them.
    EXPECT_GT(p.sugarCane, g.b.food.campfire);
    EXPECT_EQ(p.pumpkinStem[3] + 1u, g.b.trading.cartographyTable);
    // Seeds plant stems; sugar cane is its own item.
    EXPECT_EQ(g.info("melon_seeds").block, p.melonStem[0]);
    EXPECT_EQ(g.info("pumpkin_seeds").block, p.pumpkinStem[0]);
    EXPECT_EQ(g.info("sugar_cane").block, p.sugarCane);
    EXPECT_TRUE(g.info("bone_meal").hasTag("fertilizer"));
    // New items come after the older food (item ids only ever append).
    EXPECT_GT(g.item("bone_meal"), g.item("gilded_apple"));
    EXPECT_LT(g.item("pumpkin_pie"), g.item("cake")); // cake (integration pass) appended after
    EXPECT_LT(g.item("cake"), g.item("raw_beef")); // playtest meats appended after cake
    EXPECT_EQ(g.item("cooked_mutton") + 1u, g.content->items.size());
}

TEST(FoodPlants, FoodValuesAndRecipes) {
    Game g;
    EXPECT_EQ(g.info("melon_slice").food.points, 2);
    EXPECT_FLOAT_EQ(g.info("melon_slice").food.saturation, 0.3f);
    EXPECT_EQ(g.info("pumpkin_pie").food.points, 8);
    EXPECT_FLOAT_EQ(g.info("pumpkin_pie").food.saturation, 0.3f);
    EXPECT_FALSE(g.info("sugar").isFood());
    const auto recipe = [&](const char* name) -> const items::Recipe& {
        const items::RecipeId id = g.content->recipes.find(name);
        EXPECT_NE(id, items::kNoRecipe) << name;
        return g.content->recipes.get(id == items::kNoRecipe ? 0 : id);
    };
    const items::Recipe& meal = recipe("bone_meal");
    EXPECT_EQ(meal.inputs.at(0).item, g.item("bone"));
    EXPECT_EQ(meal.output.item, g.item("bone_meal"));
    EXPECT_EQ(meal.output.count, 3);
    EXPECT_TRUE(meal.station.empty()); // by hand
    EXPECT_EQ(recipe("sugar").inputs.at(0).item, g.item("sugar_cane"));
    EXPECT_TRUE(recipe("sugar").station.empty());
    EXPECT_EQ(recipe("melon_seeds").inputs.at(0).item, g.item("melon_slice"));
    EXPECT_EQ(recipe("pumpkin_seeds").inputs.at(0).item, g.item("pumpkin"));
    const items::Recipe& pie = recipe("pumpkin_pie");
    EXPECT_EQ(pie.station, "workbench");
    EXPECT_EQ(pie.inputs.size(), 2u);
    EXPECT_EQ(pie.output.item, g.item("pumpkin_pie"));
}

TEST(FoodPlants, MelonsBreakIntoThreeToSevenSlicesAndPumpkinsDropThemselves) {
    Game g;
    u32 lo = 99, hi = 0;
    for (u32 i = 0; i < 400; ++i) {
        u32 slices = 0;
        for (const items::ItemStack& s : items::harvestDrops(*g.content, g.b.plants.melon, {}, 0x3E10ull + i * 7919))
            slices += s.item == g.item("melon_slice") ? s.count : 0u;
        lo = std::min(lo, slices);
        hi = std::max(hi, slices);
    }
    EXPECT_EQ(lo, 3u);
    EXPECT_EQ(hi, 7u);
    const auto pumpkin = items::harvestDrops(*g.content, g.b.plants.pumpkin, {}, 5);
    ASSERT_EQ(pumpkin.size(), 1u);
    EXPECT_EQ(pumpkin[0].item, g.item("pumpkin"));
    // Every stem stage gives its seed back.
    for (world::BlockId s : g.b.plants.melonStem)
        EXPECT_EQ(g.content->dropFor(s).item, g.item("melon_seeds"));
    for (world::BlockId s : g.b.plants.pumpkinStem)
        EXPECT_EQ(g.content->dropFor(s).item, g.item("pumpkin_seeds"));
}

TEST(FoodPlants, EveryPlantIsObtainable) {
    Game g;
    const auto missing = items::unobtainableBlocks(*g.content, g.r, game::blockFamily(g.r));
    for (const char* s : {"sugar_cane", "melon", "pumpkin"})
        EXPECT_EQ(std::count(missing.begin(), missing.end(), g.block(s)), 0) << s;
}

// ------------------------------------------------------------ growth rules ---

TEST(PlantGrowth, StemsRipenThenPutFruitBesideThem) {
    Game g;
    const auto growth = game::makePlantGrowth(g.r);
    const auto& stem = g.b.plants.melonStem;
    for (world::BlockId s : stem)
        EXPECT_TRUE(growth->grows(s)); // ripe stems keep growing fruit
    EXPECT_FALSE(growth->grows(g.b.plants.melon));
    Patch w{g, {}};
    w.put(ivec3(0, -2, 3), g.block("water"));
    Grown out;
    growth->grow(std::cref(w), ivec3(0), stem[0], 7, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], std::make_pair(ivec3(0), stem[1]));

    // Ripe: a melon on a free side, on farmland, dirt or grass; never two at a time.
    std::map<std::tuple<i32, i32, i32>, u32> spots;
    for (u64 seed = 0; seed < 64; ++seed) {
        out.clear();
        growth->grow(std::cref(w), ivec3(0), stem[3], seed << 13, out);
        ASSERT_EQ(out.size(), 1u);
        EXPECT_EQ(out[0].second, g.b.plants.melon);
        const ivec3 d = out[0].first;
        EXPECT_EQ(d.y, 0);
        EXPECT_EQ(std::abs(d.x) + std::abs(d.z), 1);
        ++spots[{d.x, d.y, d.z}];
    }
    EXPECT_EQ(spots.size(), 4u); // any of the four sides
    Patch withFruit = w;
    withFruit.put(ivec3(0, 0, 1), g.b.plants.melon);
    out.clear();
    growth->grow(std::cref(withFruit), ivec3(0), stem[3], 1, out);
    EXPECT_TRUE(out.empty());
    // No room on any side: nothing.
    Patch boxed = w;
    for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
        boxed.put(d, g.b.core.stone);
    out.clear();
    growth->grow(std::cref(boxed), ivec3(0), stem[3], 1, out);
    EXPECT_TRUE(out.empty());
    // A pumpkin stem grows pumpkins; stems need farmland.
    out.clear();
    growth->grow(std::cref(w), ivec3(0), g.b.plants.pumpkinStem[3], 1, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].second, g.b.plants.pumpkin);
    EXPECT_TRUE(growth->canStay(std::cref(w), ivec3(0), stem[2]));
    EXPECT_FALSE(growth->canStay(std::cref(w), ivec3(5, 0, 0), stem[2]));
}

TEST(PlantGrowth, SugarCaneNeedsWaterBesideItsSoilAndGrowsThreeTall) {
    Game g;
    const auto growth = game::makePlantGrowth(g.r);
    const world::BlockId cane = g.b.plants.sugarCane;
    const world::BlockId water = g.block("water");
    Patch w{g, {}};
    w.put(ivec3(10, -1, 0), g.b.core.sand);
    w.put(ivec3(11, -1, 0), water);
    EXPECT_TRUE(growth->canStay(std::cref(w), ivec3(10, 0, 0), cane));  // sand beside water
    EXPECT_FALSE(growth->canStay(std::cref(w), ivec3(20, 0, 0), cane)); // grass, no water
    EXPECT_FALSE(growth->canStay(std::cref(w), ivec3(11, 0, 0), cane)); // on the water itself
    w.put(ivec3(10, 0, 0), cane);
    EXPECT_TRUE(growth->canStay(std::cref(w), ivec3(10, 1, 0), cane)); // on more cane
    Patch stone = w;
    stone.put(ivec3(10, -1, 0), g.b.core.stone);
    EXPECT_FALSE(growth->canStay(std::cref(stone), ivec3(10, 0, 0), cane));

    Grown out;
    growth->grow(std::cref(w), ivec3(10, 0, 0), cane, 1, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], std::make_pair(ivec3(10, 1, 0), cane));
    w.put(ivec3(10, 1, 0), cane);
    out.clear();
    growth->grow(std::cref(w), ivec3(10, 0, 0), cane, 1, out); // not the top: nothing
    EXPECT_TRUE(out.empty());
    growth->grow(std::cref(w), ivec3(10, 1, 0), cane, 1, out);
    ASSERT_EQ(out.size(), 1u);
    w.put(ivec3(10, 2, 0), cane);
    out.clear();
    growth->grow(std::cref(w), ivec3(10, 2, 0), cane, 1, out); // three tall: done
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(game::kSugarCaneMaxHeight, 3);
    // Without water it does not grow.
    Patch dry{g, {}};
    dry.put(ivec3(10, 0, 0), cane);
    out.clear();
    growth->grow(std::cref(dry), ivec3(10, 0, 0), cane, 1, out);
    EXPECT_TRUE(out.empty());
}

TEST(PlantGrowth, GameGrowthCoversThePlants) {
    Game g;
    const auto all = game::makeGameGrowth(g.r);
    EXPECT_TRUE(all->grows(g.b.plants.sugarCane));
    EXPECT_TRUE(all->grows(g.b.plants.pumpkinStem[0]));
    EXPECT_TRUE(all->grows(g.b.crops.wheat[0]));
    EXPECT_TRUE(all->grows(g.block("oak_sapling")));
    Patch w{g, {}};
    EXPECT_FALSE(all->canStay(std::cref(w), ivec3(5, 0, 0), g.b.plants.sugarCane));
    EXPECT_TRUE(all->canStay(std::cref(w), ivec3(5, 0, 0), g.b.plants.pumpkin));
}

// -------------------------------------------------------------- bone meal ---

TEST(BoneMealSim, AdvancesACropTwoToFiveStagesAndIsUsedUp) {
    Game g;
    for (int run = 0; run < 6; ++run) {
        Farm f(g, false, {g.item("wheat_seeds"), 1, 0});
        f.s.give(f.p, {g.item("bone_meal"), 5, 0});
        // Run the sim a few ticks apart so the rolls differ.
        for (int i = 0; i < run; ++i)
            f.step();
        f.plant(1, g.b.crops.wheat[0]);
        const ivec3 crop = f.ground + ivec3(0, 1, 0);
        ASSERT_EQ(f.at(crop), g.b.crops.wheat[0]);
        // Slot 1 emptied, so bone meal is in slot 2.
        ASSERT_EQ(f.s.player(f.p)->inventory.slot(2).item, g.item("bone_meal"));
        const sim::TickResult r = f.boneMeal(crop, 2);
        const u32 stage = stageOf(g.b.crops.wheat, f.at(crop));
        EXPECT_GE(stage, 1u); // at least one stage even on dry farmland, at most ripe
        EXPECT_LE(stage, 3u);
        EXPECT_EQ(f.count(2), 4u);
        EXPECT_TRUE(std::any_of(r.edits.begin(), r.edits.end(), [&](const net::BlockEdit& e) { return e.voxel == crop; }));
        // Ripe: bone meal does nothing and is kept.
        for (int i = 0; i < 4 && f.at(crop) != g.b.crops.wheat[3]; ++i)
            f.boneMeal(crop, 2);
        ASSERT_EQ(f.at(crop), g.b.crops.wheat[3]);
        const u32 left = f.count(2);
        f.boneMeal(crop, 2);
        EXPECT_EQ(f.count(2), left);
    }
}

TEST(BoneMealSim, OnWateredFarmlandACropJumpsAtLeastTwoStages) {
    Game g;
    // A pond beside the farmland (the PondPass water at (4, h, 0)) hydrates it.
    Farm f(g, false, {g.item("wheat_seeds"), 1, 0}, {std::make_shared<PondPass>(g, 0)});
    f.s.give(f.p, {g.item("bone_meal"), 1, 0});
    f.ground = ivec3(2, f.ground.y, 0);
    f.plant(1, g.b.crops.wheat[0]);
    const ivec3 crop = f.ground + ivec3(0, 1, 0);
    ASSERT_EQ(f.at(crop), g.b.crops.wheat[0]);
    f.boneMeal(crop, 2);
    EXPECT_GE(stageOf(g.b.crops.wheat, f.at(crop)), 2u);
    EXPECT_EQ(f.count(2), 0u);
}

TEST(BoneMealSim, DoesNothingOnBlocksThatDoNotGrow) {
    Game g;
    Farm f(g, false, {g.item("bone_meal"), 5, 0});
    f.step({net::EditKind::Place, f.ground, ivec3(0, 1, 0), world::kAir}, 0); // farmland
    ASSERT_EQ(f.at(f.ground), g.b.town.farmland);
    const sim::TickResult r = f.boneMeal(f.ground, 1);
    EXPECT_TRUE(r.edits.empty());
    EXPECT_EQ(f.at(f.ground), g.b.town.farmland);
    EXPECT_EQ(f.count(1), 5u);
}

TEST(BoneMealSim, SproutsGrassAndFlowersOnGrass) {
    Game g;
    Farm f(g, false, {g.item("bone_meal"), 1, 0});
    // A grass block near spawn with grass all round it.
    ivec3 lawn(0, -1000, 0);
    for (i32 z = -3; z <= 3 && lawn.y < -999; ++z)
        for (i32 x = -4; x <= 4 && lawn.y < -999; ++x) {
            bool all = true;
            for (i32 dz = -1; dz <= 1; ++dz)
                for (i32 dx = -1; dx <= 1; ++dx)
                    all = all && f.at(ivec3(x + dx, f.ground.y, z + dz)) == g.b.core.grass &&
                          f.at(ivec3(x + dx, f.ground.y + 1, z + dz)) == world::kAir;
            if (all)
                lawn = ivec3(x, f.ground.y, z);
        }
    ASSERT_EQ(f.at(lawn), g.b.core.grass);
    const sim::TickResult r = f.boneMeal(lawn, 1);
    EXPECT_EQ(f.count(1), 0u);
    u32 plants = 0;
    for (const net::BlockEdit& e : r.edits)
        if (e.block == g.block("tall_grass") || e.block == g.block("flower_red") || e.block == g.block("flower_gold")) {
            ++plants;
            EXPECT_EQ(f.at(e.voxel - ivec3(0, 1, 0)), g.b.core.grass);
        }
    EXPECT_GE(plants, 5u);
}

TEST(BoneMealSim, SaplingsGrowIntoTreesSometimes) {
    Game g;
    Farm f(g, false, {g.item("oak_sapling"), 1, 0});
    f.s.give(f.p, {g.item("bone_meal"), 64, 0});
    const ivec3 spot = f.ground + ivec3(0, 1, 0);
    f.step({net::EditKind::Place, f.ground, ivec3(0, 1, 0), g.block("oak_sapling")}, 1);
    ASSERT_EQ(f.at(spot), g.block("oak_sapling"));
    u32 uses = 0;
    while (f.at(spot) == g.block("oak_sapling") && uses < 40) {
        f.boneMeal(spot, 2);
        ++uses;
        EXPECT_EQ(f.count(2), 64u - uses); // used up even when the 45% roll fails
    }
    EXPECT_EQ(f.at(spot), g.block("oak_log"));
    EXPECT_LT(uses, 40u);
}

// ------------------------------------------------------- stems in the sim ---

TEST(PlantSim, RipeMelonStemPutsAMelonBesideItAndStays) {
    Game g;
    Farm f(g, true, {g.item("melon_seeds"), 1, 0});
    f.plant(1, g.b.plants.melonStem[0]);
    const ivec3 stem = f.ground + ivec3(0, 1, 0);
    ASSERT_EQ(f.at(stem), g.b.plants.melonStem[0]);
    const auto melonBeside = [&] {
        for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
            if (f.at(stem + d) == g.b.plants.melon)
                return stem + d;
        return ivec3(0, -1000, 0);
    };
    for (int i = 0; i < 1200 && melonBeside().y < -999; ++i)
        f.step();
    const ivec3 melon = melonBeside();
    ASSERT_GT(melon.y, -999) << "no melon grew";
    EXPECT_EQ(f.at(stem), g.b.plants.melonStem[3]); // the stem stays
    // Harvest it: slices drop, and the stem grows another.
    f.step({net::EditKind::Break, melon, ivec3(0, 1, 0), world::kAir});
    EXPECT_EQ(f.at(melon), world::kAir);
    const u32 slices = countDropped(f.s, g.item("melon_slice"));
    EXPECT_GE(slices, 3u);
    EXPECT_LE(slices, 7u);
    for (int i = 0; i < 1200 && melonBeside().y < -999; ++i)
        f.step();
    EXPECT_GT(melonBeside().y, -999) << "the stem grew no second melon";
}

// -------------------------------------------------------- sugar cane sim ---

TEST(PlantSim, SugarCaneGrowsThreeTallBesideWaterAndPopsWhenTheWaterGoes) {
    Game g;
    Farm f(g, true, {g.item("dirt"), 4, 0}, {std::make_shared<PondPass>(g, 1)});
    const i32 h = f.ground.y;
    ASSERT_EQ(f.at(ivec3(3, h, 0)), g.b.core.sand);
    ASSERT_EQ(f.at(ivec3(4, h, 0)), g.block("water"));
    ASSERT_EQ(f.at(ivec3(3, h + 1, 0)), g.b.plants.sugarCane);
    for (int i = 0; i < 200; ++i)
        f.step();
    EXPECT_EQ(f.at(ivec3(3, h + 2, 0)), g.b.plants.sugarCane);
    EXPECT_EQ(f.at(ivec3(3, h + 3, 0)), g.b.plants.sugarCane);
    EXPECT_EQ(f.at(ivec3(3, h + 4, 0)), world::kAir); // never taller than three

    // Fill the water in with dirt: the whole cane pops off as items.
    f.step({net::EditKind::Place, ivec3(4, h - 1, 0), ivec3(0, 1, 0), g.b.core.dirt}, 1);
    ASSERT_EQ(f.at(ivec3(4, h, 0)), g.b.core.dirt);
    for (i32 k = 1; k <= 3; ++k)
        EXPECT_EQ(f.at(ivec3(3, h + k, 0)), world::kAir) << k;
    EXPECT_EQ(countDropped(f.s, g.item("sugar_cane")), 3u);
}

TEST(PlantSim, BreakingTheBottomOfASugarCaneBreaksTheRest) {
    Game g;
    Farm f(g, false, {g.item("dirt"), 1, 0}, {std::make_shared<PondPass>(g, 3)});
    const i32 h = f.ground.y;
    ASSERT_EQ(f.at(ivec3(3, h + 3, 0)), g.b.plants.sugarCane);
    f.step({net::EditKind::Break, ivec3(3, h + 1, 0), ivec3(0, 1, 0), world::kAir});
    for (i32 k = 1; k <= 3; ++k)
        EXPECT_EQ(f.at(ivec3(3, h + k, 0)), world::kAir) << k;
    EXPECT_EQ(countDropped(f.s, g.item("sugar_cane")), 3u);
    // And it can only be planted where it may stand.
    f.s.give(f.p, {g.item("sugar_cane"), 1, 0}); // slot 2 (dirt is in slot 1)
    ASSERT_EQ(f.s.player(f.p)->inventory.slot(2).item, g.item("sugar_cane"));
    f.step({net::EditKind::Place, ivec3(-2, h, 1), ivec3(0, 1, 0), g.b.plants.sugarCane}, 2);
    EXPECT_EQ(f.at(ivec3(-2, h + 1, 1)), world::kAir); // dry grass
    f.step({net::EditKind::Place, ivec3(3, h, 0), ivec3(0, 1, 0), g.b.plants.sugarCane}, 2);
    EXPECT_EQ(f.at(ivec3(3, h + 1, 0)), g.b.plants.sugarCane); // sand by the water
}

// --------------------------------------------------------------- worldgen ---

TEST(PlantWorldgen, SugarCaneByWaterAndPumpkinPatches) {
    Game g;
    // Seed 0x5EED has a forest lake around (-149, -268) (biomes_test NoTreesOverLakes).
    worldgen::Generator gen(g.r, worldgen::Seed{0x5EED});
    gen.addFeaturePass(game::makeNatureFeatures(g.r));
    std::map<std::tuple<i32, i32, i32>, world::ChunkData> cache;
    auto at = [&](ivec3 v) {
        const world::ChunkCoord c = world::chunkOf(v);
        auto it = cache.find({c.v.x, c.v.y, c.v.z});
        if (it == cache.end())
            it = cache.emplace(std::tuple{c.v.x, c.v.y, c.v.z}, gen.generate(c)).first;
        return it->second.get(world::localOf(v));
    };
    const world::BlockId cane = g.b.plants.sugarCane, water = g.block("water");
    u32 canes = 0, fruit = 0;
    for (i32 z = -360; z < -170; ++z)
        for (i32 x = -250; x < -50; ++x) {
            const i32 top = gen.surfaceHeight(x, z);
            for (i32 y = top - 3; y <= top + 4; ++y) {
                const world::BlockId b = at(ivec3(x, y, z));
                if (b == g.b.plants.pumpkin || b == g.b.plants.melon) {
                    ++fruit;
                    EXPECT_TRUE(at(ivec3(x, y - 1, z)) == g.b.core.grass || at(ivec3(x, y - 1, z)) == g.block("podzol"));
                }
                if (b != cane)
                    continue;
                ++canes;
                const world::BlockId below = at(ivec3(x, y - 1, z));
                if (below == cane)
                    continue;
                bool wet = false;
                for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                    wet = wet || at(ivec3(x, y - 1, z) + d) == water;
                EXPECT_TRUE(wet) << x << "," << y << "," << z;
            }
        }
    EXPECT_GT(canes, 0u);
    EXPECT_GT(fruit, 0u);
}

// Integration pass: cake from wheat, sugar (cane) and eggs (hens).
TEST(FoodPlants, CakeFromWheatSugarAndEggs) {
    Game g;
    EXPECT_EQ(g.info("cake").food.points, 14);
    const items::RecipeId id = g.content->recipes.find("cake");
    ASSERT_NE(id, items::kNoRecipe);
    const items::Recipe& r = g.content->recipes.get(id);
    EXPECT_EQ(r.station, "workbench");
    EXPECT_EQ(r.output.item, g.item("cake"));
    std::vector<std::string> in;
    for (const auto& st : r.inputs)
        in.emplace_back(g.content->items.info(st.item).name);
    std::sort(in.begin(), in.end());
    EXPECT_EQ(in, (std::vector<std::string>{"egg", "sugar", "wheat"}));
}
