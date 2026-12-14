// Tree and leaf drops (docs/gameplay-plan.md section 6 F): chance drops in
// the content file, shears keeping leaves whole, and saplings growing trees.
#include <gtest/gtest.h>

#include <filesystem>
#include <map>

#include "blocks.hpp"
#include "dc/items/content.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/shapes.hpp"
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
};

// Counts what `n` breaks of `block` holding `held` give, by item.
std::map<items::ItemId, u32> rollMany(const Game& g, world::BlockId block, const items::ItemStack& held, u32 n) {
    std::map<items::ItemId, u32> got;
    for (u32 i = 0; i < n; ++i)
        for (const items::ItemStack& s : items::harvestDrops(*g.content, block, held, 0x5EED0000ull + i))
            got[s.item] += s.count;
    return got;
}

// Speeds saplings up for tests: same trees, grown after half a second.
class FastGrowth final : public sim::GrowthRules {
public:
    explicit FastGrowth(std::shared_ptr<const sim::GrowthRules> inner) : m_inner(std::move(inner)) {}
    bool grows(world::BlockId b) const override { return m_inner->grows(b); }
    f32 growSeconds(world::BlockId, f32) const override { return 0.5f; }
    void grow(const std::function<world::BlockId(ivec3)>& at, ivec3 pos, world::BlockId b, u64 seed,
              std::vector<std::pair<ivec3, world::BlockId>>& out) const override {
        m_inner->grow(at, pos, b, seed, out);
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
    c.growth = std::make_shared<FastGrowth>(game::makeTreeGrowth(g.r));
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

} // namespace

TEST(LeafDrops, ContentParsesChanceAndKeep) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    world::BlockDesc leaf = world::BlockDesc::uniform("test_leaves", "stone");
    const world::BlockId leaves = r.add(leaf);
    items::Content c;
    const items::ContentLoadResult res = items::loadContent(R"(
[item stick]
kind = material
[drop test_leaves]
item = none
keep = shears
chance = stick 1-2 25%
chance = missing_item 1 5%
)", r, c);
    ASSERT_TRUE(res.ok()) << res.errors.front();
    EXPECT_EQ(res.warnings.size(), 1u); // the unknown item is skipped with a warning
    const items::BlockDropRule* rule = c.dropRuleFor(leaves);
    ASSERT_NE(rule, nullptr);
    EXPECT_EQ(rule->keepWith, items::ToolType::Shears);
    ASSERT_EQ(rule->chance.size(), 1u);
    EXPECT_EQ(rule->chance[0].min, 1);
    EXPECT_EQ(rule->chance[0].max, 2);
    EXPECT_FLOAT_EQ(rule->chance[0].chance, 0.25f);
    EXPECT_TRUE(c.dropFor(leaves).empty());

    items::Content bad;
    EXPECT_FALSE(items::loadContent("[item stick]\n[drop test_leaves]\nchance = stick 1 150%\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[drop test_leaves]\nkeep = spoon\n", r, bad).ok());
}

TEST(LeafDrops, OakLeavesByHandGiveSticksSaplingsAndApplesAtTheirRates) {
    Game g;
    constexpr u32 kN = 20000;
    const auto got = rollMany(g, g.b.surface.oakLeaves, {}, kN);
    const auto rate = [&](const char* name) {
        const auto it = got.find(g.item(name));
        return it == got.end() ? 0.0 : static_cast<double>(it->second) / kN;
    };
    EXPECT_EQ(rate("oak_leaves"), 0.0); // no leaves without shears
    EXPECT_NEAR(rate("stick"), 0.20, 0.015);
    EXPECT_NEAR(rate("oak_sapling"), 0.05, 0.008);
    EXPECT_NEAR(rate("apple"), 0.01, 0.004);
}

TEST(LeafDrops, ShearsKeepLeavesWholeAndRollNothing) {
    Game g;
    const items::ItemStack shears{g.item("shears"), 1, 0};
    ASSERT_NE(shears.item, items::kNoItem);
    for (u64 seed = 0; seed < 200; ++seed) {
        const auto d = items::harvestDrops(*g.content, g.b.surface.oakLeaves, shears, seed);
        ASSERT_EQ(d.size(), 1u);
        EXPECT_EQ(d[0].item, g.item("oak_leaves"));
        EXPECT_EQ(d[0].count, 1);
    }
}

TEST(LeafDrops, EveryLeafDropsItsOwnSaplingAndOnlyOaksDropApples) {
    Game g;
    const std::pair<const char*, const char*> kLeaves[] = {
        {"oak_leaves", "oak_sapling"},       {"birch_leaves", "birch_sapling"},   {"pine_needles", "pine_sapling"},
        {"jungle_leaves", "jungle_sapling"}, {"acacia_leaves", "acacia_sapling"}, {"dark_oak_leaves", "dark_oak_sapling"},
        {"cherry_leaves", "cherry_sapling"}};
    for (const auto& [leaves, sapling] : kLeaves) {
        const world::BlockId b = g.block(leaves);
        ASSERT_NE(b, world::kInvalidBlock) << leaves;
        ASSERT_NE(g.item(sapling), items::kNoItem) << sapling;
        const auto got = rollMany(g, b, {}, 2000);
        EXPECT_GT(got.count(g.item(sapling)), 0u) << leaves;
        EXPECT_GT(got.count(g.item("stick")), 0u) << leaves;
        const bool oak = std::string_view(leaves) == "oak_leaves" || std::string_view(leaves) == "dark_oak_leaves";
        EXPECT_EQ(got.count(g.item("apple")) > 0, oak) << leaves;
        EXPECT_EQ(got.count(g.item(leaves)), 0u) << leaves;
        EXPECT_EQ(g.r.shape(g.block(sapling)), world::BlockShape::Cross);
    }
}

TEST(LeafDrops, DropsAreAPureFunctionOfTheSeedAndOtherBlocksAreUnchanged) {
    Game g;
    for (u64 seed = 0; seed < 50; ++seed)
        EXPECT_EQ(items::harvestDrops(*g.content, g.b.surface.oakLeaves, {}, seed),
                  items::harvestDrops(*g.content, g.b.surface.oakLeaves, {}, seed));
    const auto dirt = items::harvestDrops(*g.content, g.b.core.dirt, {}, 7);
    ASSERT_EQ(dirt.size(), 1u);
    EXPECT_EQ(dirt[0].item, g.item("dirt"));
    EXPECT_TRUE(items::harvestDrops(*g.content, g.b.core.stone, {}, 7).empty()); // needs a pickaxe
}

TEST(LeafDrops, SaplingsAndApplesAreObtainable) {
    Game g;
    const auto missing = items::unobtainableBlocks(*g.content, g.r, game::blockFamily(g.r));
    for (const char* s : {"oak_sapling", "pine_sapling", "cherry_sapling", "oak_leaves"})
        EXPECT_EQ(std::count(missing.begin(), missing.end(), g.block(s)), 0) << s;
}

TEST(SaplingGrowth, GrowsAnOakOnGrassWhereThereIsRoom) {
    Game g;
    const auto growth = game::makeTreeGrowth(g.r);
    const world::BlockId sapling = g.block("oak_sapling");
    EXPECT_TRUE(growth->grows(sapling));
    EXPECT_FALSE(growth->grows(g.b.core.dirt));
    const f32 lo = growth->growSeconds(sapling, 0.0f), hi = growth->growSeconds(sapling, 1.0f);
    EXPECT_GE(lo, 60.0f);
    EXPECT_LE(hi, 900.0f);
    EXPECT_LT(lo, hi);

    std::map<std::tuple<i32, i32, i32>, world::BlockId> world;
    const auto at = [&](ivec3 v) {
        if (auto it = world.find({v.x, v.y, v.z}); it != world.end())
            return it->second;
        return v.y < 0 ? g.b.core.grass : world::kAir;
    };
    world[{0, 0, 0}] = sapling;
    std::vector<std::pair<ivec3, world::BlockId>> out;
    growth->grow(at, ivec3(0), sapling, 42, out);
    ASSERT_FALSE(out.empty());
    u32 logs = 0, leaves = 0;
    bool baseIsLog = false;
    for (const auto& [v, b] : out) {
        logs += b == g.b.surface.oakLog;
        leaves += b == g.b.surface.oakLeaves;
        baseIsLog = baseIsLog || (v == ivec3(0) && b == g.b.surface.oakLog);
    }
    EXPECT_TRUE(baseIsLog);
    EXPECT_GE(logs, 4u);
    EXPECT_GE(leaves, 20u);

    // No soil: nothing. A stone block in the trunk's way: nothing (tries again later).
    out.clear();
    growth->grow([&](ivec3 v) { return v.y < 0 ? g.b.core.stone : at(v); }, ivec3(0), sapling, 42, out);
    EXPECT_TRUE(out.empty());
    world[{0, 2, 0}] = g.b.core.stone;
    growth->grow(at, ivec3(0), sapling, 42, out);
    EXPECT_TRUE(out.empty());
    // Unloaded world above: nothing.
    world.erase({0, 2, 0});
    growth->grow([&](ivec3 v) { return v.y > 1 ? world::kInvalidBlock : at(v); }, ivec3(0), sapling, 42, out);
    EXPECT_TRUE(out.empty());
}

TEST(SaplingGrowth, APlantedSaplingBecomesATreeInTheSim) {
    Game g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 10; ++i)
        tick(s, p, seq);
    const world::BlockId sapling = g.block("birch_sapling");
    s.give(p, {g.item("birch_sapling"), 1, 0});
    const i32 y = s.generator().surfaceHeight(3, 0);
    const ivec3 ground(3, y, 0);
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), sapling});
    ASSERT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), sapling);
    for (int i = 0; i < 40; ++i) // 0.5 s growth time plus a margin
        tick(s, p, seq);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.block("birch_log"));
    u32 leaves = 0;
    for (i32 dy = 2; dy < 12; ++dy)
        for (i32 dz = -3; dz <= 3; ++dz)
            for (i32 dx = -3; dx <= 3; ++dx)
                leaves += s.world().getBlock(ground + ivec3(dx, dy, dz)) == g.block("birch_leaves");
    EXPECT_GE(leaves, 20u);
}

TEST(SaplingGrowth, ABrokenSaplingNeverGrows) {
    Game g;
    sim::Sim s(g.r, flatConfig(g));
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 10; ++i)
        tick(s, p, seq);
    const world::BlockId sapling = g.block("oak_sapling");
    s.give(p, {g.item("oak_sapling"), 1, 0});
    const ivec3 ground(3, s.generator().surfaceHeight(3, 0), 0);
    tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), sapling});
    tick(s, p, seq, {net::EditKind::Break, ground + ivec3(0, 1, 0), ivec3(0, 1, 0), world::kAir});
    for (int i = 0; i < 40; ++i)
        tick(s, p, seq);
    for (i32 dy = 1; dy < 8; ++dy)
        EXPECT_EQ(s.world().getBlock(ground + ivec3(0, dy, 0)), world::kAir);
}

TEST(SaplingGrowth, SaplingsInASavedWorldGrowAfterLoading) {
    Game g;
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_sapling_save_test";
    std::filesystem::remove_all(dir);
    sim::SimConfig c = flatConfig(g);
    c.saveDir = dir;
    const world::BlockId sapling = g.block("pine_sapling");
    ivec3 ground;
    {
        sim::SimConfig noGrowth = c;
        noGrowth.growth = nullptr; // planted in a session where nothing grows
        sim::Sim s(g.r, noGrowth);
        const net::PlayerId p = s.addPlayer("Dante");
        u32 seq = 0;
        for (int i = 0; i < 10; ++i)
            tick(s, p, seq);
        s.give(p, {g.item("pine_sapling"), 1, 0});
        ground = ivec3(3, s.generator().surfaceHeight(3, 0), 0);
        tick(s, p, seq, {net::EditKind::Place, ground, ivec3(0, 1, 0), sapling});
        ASSERT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), sapling);
        ASSERT_TRUE(s.save());
    }
    sim::Sim s(g.r, c);
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 60; ++i)
        tick(s, p, seq);
    EXPECT_EQ(s.world().getBlock(ground + ivec3(0, 1, 0)), g.block("pine_log"));
    std::filesystem::remove_all(dir);
}

TEST(LeafDrops, LeavesBrokenByHandInTheSimDropNoLeaves) {
    Game g;
    // A wall of oak leaves next to the spawn, from a test feature pass.
    struct LeafWall final : worldgen::FeaturePass {
        world::BlockId leaves;
        explicit LeafWall(world::BlockId l) : leaves(l) {}
        void apply(const worldgen::Generator& gen, world::ChunkCoord coord, world::ChunkData& chunk) const override {
            const ivec3 o = coord.origin();
            for (i32 z = -2; z <= 2; ++z)
                for (i32 dy = 1; dy <= 3; ++dy) {
                    const ivec3 v(3, gen.surfaceHeight(3, z) + dy, z);
                    if (world::isLocalInBounds(v - o))
                        chunk.set(v - o, leaves);
                }
        }
    };
    sim::SimConfig c = flatConfig(g);
    c.featurePasses.push_back(std::make_shared<LeafWall>(g.b.surface.oakLeaves));
    sim::Sim s(g.r, c);
    const net::PlayerId p = s.addPlayer("Dante");
    u32 seq = 0;
    for (int i = 0; i < 10; ++i)
        tick(s, p, seq);
    const i32 y = s.generator().surfaceHeight(3, 0);
    u32 broken = 0;
    for (i32 z = -2; z <= 2; ++z)
        for (i32 dy = 1; dy <= 3; ++dy) {
            const ivec3 v(3, y + dy, z);
            ASSERT_EQ(s.world().getBlock(v), g.b.surface.oakLeaves);
            tick(s, p, seq, {net::EditKind::Break, v, ivec3(-1, 0, 0), world::kAir});
            broken += s.world().getBlock(v) == world::kAir;
        }
    EXPECT_EQ(broken, 15u);
    for (const sim::Sim::DroppedItem& d : s.droppedItems()) {
        EXPECT_NE(d.stack.item, g.item("oak_leaves"));
        EXPECT_TRUE(d.stack.item == g.item("stick") || d.stack.item == g.item("oak_sapling") ||
                    d.stack.item == g.item("apple"));
    }
}
