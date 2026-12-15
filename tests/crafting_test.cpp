// Crafting end to end: the game's content file, server-side pickup, placement
// and crafting rules, replication to the owner, and the nature feature pass.

#include "blocks.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"
#include "nature_features.hpp"
#include "net_test_client.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::RecipeId recipe(const char* name) const { return content->recipes.find(name); }
};

// Flat, cave-free world with the game's content (the sim fixture of sim_test.cpp).
struct SurvivalSim {
    bool timed = false; // SimConfig::checkBreakTime: off so scripted edits break at once
    Game g;
    sim::Sim sim{g.r, [this] {
                     sim::SimConfig c;
                     c.checkBreakTime = timed;
                     c.viewRadiusChunks = 2;
                     c.generator.surfaceAmplitude = 0;
                     c.generator.caveDensity = 0.0f;
                     c.content = g.content;
                     return c;
                 }()};
    net::PlayerId p = sim.addPlayer("Dante");
    i32 y = sim.generator().surfaceHeight(0, 0);
    u32 seq = 0;

    SurvivalSim() = default;
    explicit SurvivalSim(bool timedBreaks) : timed(timedBreaks) {}

    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0, bool attack = false) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        c.attack = attack;
        return sim.tick(std::span(&c, 1));
    }
    void settle() {
        for (int i = 0; i < 20; ++i)
            send();
    }
    const items::Inventory& inv() const { return sim.player(p)->inventory; }
    // In the inventory or lying on the ground (in a shaft too narrow to climb into).
    u32 owned(items::ItemId item) const {
        u32 n = inv().count(item);
        for (const sim::Sim::DroppedItem& d : sim.droppedItems())
            if (d.stack.item == item)
                n += d.stack.count;
        return n;
    }
    // Walks to the nearest item lying on the ground, again and again, until
    // none are left (picked up) or maxTicks pass. Returns whether all went.
    bool collect(int maxTicks = 600) {
        for (int i = 0; i < maxTicks; ++i) {
            const std::vector<sim::Sim::DroppedItem> items = sim.droppedItems();
            if (items.empty())
                return true;
            const vec3 at = sim.player(p)->move.position;
            vec3 to = items[0].position;
            for (const sim::Sim::DroppedItem& d : items)
                if (glm::distance(d.position, at) < glm::distance(to, at))
                    to = d.position;
            net::PlayerCommand c;
            c.player = p;
            c.sequence = ++seq;
            const vec2 d(to.x - at.x, to.z - at.z);
            if (glm::length(d) > 0.2f) {
                c.move.move = {0.0f, 1.0f};
                c.move.yaw = std::atan2(-d.x, -d.y); // yaw 0 looks down -Z
                c.move.jump = true;                  // up out of dug holes
            }
            sim.tick(std::span(&c, 1));
        }
        return sim.droppedItems().empty();
    }
    static net::InventoryRequest craft(items::RecipeId r, u8 times = 1) {
        return {net::InventoryOp::Craft, r, times, 0, 0};
    }
};

u32 itemEntities(const sim::TickResult& r) {
    return static_cast<u32>(std::count_if(r.entities.begin(), r.entities.end(),
                                          [](const net::EntityState& e) { return e.kind == net::EntityKind::Item; }));
}

} // namespace

namespace {

// Generates a (2r)^2 x 4 chunk block of world and checks every tree in its
// inner part. Returns how many trunks it found.
u32 checkTrees(const Game& g, const worldgen::Generator& gen, i32 r) {
    const game::NatureBlocks n = game::NatureBlocks::find(g.r);
    const i32 span = 2 * r * 32, y0 = -64, ySpan = 128;
    std::vector<world::BlockId> v(static_cast<usize>(span * span * ySpan));
    for (i32 cz = -r; cz < r; ++cz)
        for (i32 cx = -r; cx < r; ++cx)
            for (i32 cy = y0 / 32; cy < (y0 + ySpan) / 32; ++cy) {
                const world::ChunkData c = gen.generate(world::ChunkCoord(cx, cy, cz));
                for (u32 i = 0; i < world::kChunkVolume; ++i) {
                    const ivec3 l = world::localFromIndex(i);
                    const ivec3 w = ivec3(cx, cy, cz) * 32 + l;
                    v[static_cast<usize>((w.x + r * 32) + (w.z + r * 32) * span + (w.y - y0) * span * span)] = c.get(i);
                }
            }
    auto at = [&](i32 x, i32 y, i32 z) {
        return v[static_cast<usize>((x + r * 32) + (z + r * 32) * span + (y - y0) * span * span)];
    };
    auto isLog = [&](world::BlockId b) { return b == n.oakLog || b == n.pineLog || b == n.blackwoodLog; };
    auto isLeaf = [&](world::BlockId b) { return b == n.oakLeaves || b == n.pineNeedles || b == n.blackwoodLeaves; };
    u32 trunks = 0;
    const i32 lo = -r * 32 + 4, hi = r * 32 - 4; // stay clear of the generated block's edge
    for (i32 z = lo; z < hi; ++z)
        for (i32 x = lo; x < hi; ++x)
            for (i32 y = y0 + 1; y < y0 + ySpan - 1; ++y) {
                const world::BlockId b = at(x, y, z);
                if (!isLog(b))
                    continue;
                // Top of a trunk: capped by leaves and ringed by leaves.
                if (!isLog(at(x, y + 1, z))) {
                    EXPECT_TRUE(isLeaf(at(x, y + 1, z))) << "trunk top uncapped at " << x << "," << y << "," << z;
                    for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                        EXPECT_TRUE(isLeaf(at(x + d.x, y, z + d.y)) || isLog(at(x + d.x, y, z + d.y)))
                            << "trunk top bare at " << x << "," << y << "," << z;
                }
                // Bottom of a trunk: on solid, non-foliage ground, and the ground is not a cliff edge.
                if (!isLog(at(x, y - 1, z))) {
                    ++trunks;
                    const world::BlockId below = at(x, y - 1, z);
                    EXPECT_TRUE(g.r.isSolid(below) && !isLeaf(below)) << "floating trunk at " << x << "," << y << "," << z;
                    const i32 ground = gen.surfaceHeight(x, z);
                    for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                        EXPECT_LE(std::abs(gen.surfaceHeight(x + d.x, z + d.y) - ground), 1)
                            << "steep ground at " << x << "," << z;
                }
            }
    return trunks;
}

} // namespace

TEST(GameContent, LoadsCleanly) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    EXPECT_GE(g.content->recipes.size(), 10u); // more as town and shaped blocks land
    for (const char* name : {"stick", "coal", "iron_ingot", "workbench", "furnace", "oak_planks", "cobblestone"})
        EXPECT_NE(g.item(name), items::kNoItem) << name;
    EXPECT_NE(g.recipe("oak_planks"), items::kNoRecipe);
    EXPECT_EQ(g.content->recipes.get(g.recipe("iron_ingot")).station, "furnace");
}

// Ches's rule: every block in the game can be obtained, naturally or by crafting.
TEST(GameContent, EveryBlockIsObtainable) {
    Game g;
    ASSERT_NE(g.content, nullptr);
    const std::vector<world::BlockId> missing = items::unobtainableBlocks(*g.content, g.r, game::blockFamily(g.r));
    std::string names;
    for (world::BlockId b : missing)
        names += g.r.info(b).name + " ";
    EXPECT_TRUE(missing.empty()) << "no natural source or recipe for: " << names;
}

TEST(GameContent, EveryNaturalBlockIsGenerated) {
    // Blocks listed as natural must really appear: terrain and ores from
    // worldgen, the rest from the nature pass. Checked for the pass's blocks.
    Game g;
    worldgen::Generator gen(g.r, worldgen::Seed{7});
    gen.addFeaturePass(game::makeNatureFeatures(g.r));
    std::unordered_map<world::BlockId, u32> seen;
    for (i32 cz = -3; cz < 3; ++cz)
        for (i32 cx = -3; cx < 3; ++cx)
            for (i32 cy = -1; cy <= 1; ++cy) {
                const world::ChunkData c = gen.generate(world::ChunkCoord(cx, cy, cz));
                for (u32 i = 0; i < world::kChunkVolume; ++i)
                    ++seen[c.get(i)];
            }
    const game::NatureBlocks n = game::NatureBlocks::find(g.r);
    for (world::BlockId b : {n.oakLog, n.oakLeaves, n.gravel, n.clay})
        EXPECT_GT(seen[b], 0u) << g.r.info(b).name;
    // Pines grow on hills; at least one tree species must be present.
    EXPECT_GT(seen[n.pineLog] + seen[n.oakLog], 0u);
}

TEST(NatureFeatures, TreesAgreeAcrossChunkBordersAndStandOnGround) {
    Game g;
    worldgen::Generator gen(g.r, worldgen::Seed{11});
    gen.addFeaturePass(game::makeNatureFeatures(g.r));
    // Regenerating gives identical chunks (pure), whatever the order.
    const world::ChunkCoord a(0, 0, 0), b(1, 0, 0);
    const world::ChunkData b1 = gen.generate(b);
    const world::ChunkData a1 = gen.generate(a);
    const world::ChunkData a2 = gen.generate(a), b2 = gen.generate(b);
    for (u32 i = 0; i < world::kChunkVolume; ++i) {
        ASSERT_EQ(a2.get(i), a1.get(i));
        ASSERT_EQ(b2.get(i), b1.get(i));
    }
    EXPECT_GT(checkTrees(g, gen, 2), 0u);
}

// Ches's playtest rules: a trunk never pokes out of its crown, never floats,
// and never stands on a steep slope. Checked over a few seeds on the default
// (hilly, caved) terrain, whole trees, across chunk borders.
TEST(NatureFeatures, TreesAreCappedRootedAndOnGentleGround) {
    Game g;
    u32 trees = 0;
    for (u64 seed : {0xDA17E5C0BEull, 3ull, 1234ull}) {
        worldgen::Generator gen(g.r, worldgen::Seed{seed});
        gen.addFeaturePass(game::makeNatureFeatures(g.r));
        trees += checkTrees(g, gen, 3);
    }
    EXPECT_GT(trees, 20u);
}

namespace {

// Stands in for a town: after the trees, it cuts the ground in a disc down to
// a flat plaza 6 m below the surface at its centre, clearing the terrain (but,
// like the town pass, not what stands on it).
struct FlattenPass final : worldgen::FeaturePass {
    ivec3 disc; // x, z, radius
    void apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const override {
        const ivec3 o = coord.origin();
        const i32 plaza = g.surfaceHeight(disc.x, disc.y) - 6;
        for (i32 z = 0; z < world::kChunkSize; ++z)
            for (i32 x = 0; x < world::kChunkSize; ++x) {
                const i32 dx = o.x + x - disc.x, dz = o.z + z - disc.y;
                if (dx * dx + dz * dz > disc.z * disc.z)
                    continue;
                const i32 top = g.surfaceHeight(o.x + x, o.z + z);
                for (i32 y = 0; y < world::kChunkSize; ++y)
                    if (o.y + y > plaza && o.y + y <= top)
                        chunk.set(ivec3(x, y, z), world::kAir);
            }
    }
};

u32 floatingLogs(const Game& g, const worldgen::Generator& gen, i32 r) {
    const game::NatureBlocks n = game::NatureBlocks::find(g.r);
    u32 floating = 0;
    for (i32 cz = -r; cz < r; ++cz)
        for (i32 cx = -r; cx < r; ++cx)
            for (i32 cy = -2; cy < 2; ++cy) {
                const world::ChunkData c = gen.generate(world::ChunkCoord(cx, cy, cz));
                for (u32 i = 0; i < world::kChunkVolume; ++i) {
                    const ivec3 l = world::localFromIndex(i);
                    const world::BlockId b = c.get(i);
                    if (l.y > 0 && (b == n.oakLog || b == n.pineLog || b == n.blackwoodLog) &&
                        c.get(l - ivec3(0, 1, 0)) == world::kAir)
                        ++floating;
                }
            }
    return floating;
}

} // namespace

// Ches's playtest: trees floated over the home town, whose plaza pass lowered
// the hills after the trees were placed on them. Reserved ground keeps trees
// off land another pass reshapes.
TEST(NatureFeatures, NoTreesOnReservedGround) {
    Game g;
    const ivec3 disc(10, 5, 40);
    const worldgen::Seed seed{0xDA17E5C0BEull};
    auto flatten = std::make_shared<FlattenPass>();
    flatten->disc = disc;
    {
        // Without the reservation the flattening strands trees in mid air.
        worldgen::Generator gen(g.r, seed);
        gen.addFeaturePass(game::makeNatureFeatures(g.r));
        gen.addFeaturePass(flatten);
        EXPECT_GT(floatingLogs(g, gen, 3), 0u);
    }
    u32 calls = 0;
    worldgen::Generator gen(g.r, seed);
    gen.addFeaturePass(game::makeNatureFeatures(g.r, [&](const worldgen::Generator&, ivec2 lo, ivec2 hi) {
        ++calls;
        EXPECT_LT(lo.x, hi.x);
        EXPECT_LT(lo.y, hi.y);
        return std::vector<ivec3>{disc};
    }));
    gen.addFeaturePass(flatten);
    EXPECT_EQ(floatingLogs(g, gen, 3), 0u);
    EXPECT_GT(checkTrees(g, gen, 3), 0u); // trees still grow outside the disc
    EXPECT_GT(calls, 0u);
}

TEST(SurvivalSim, BreakingPicksUpTheDrop) {
    SurvivalSim s;
    s.settle();
    const sim::TickResult r = s.send({net::EditKind::Break, {2, s.y, 0}, {0, 1, 0}, world::kAir});
    ASSERT_EQ(r.edits.size(), 1u);
    // The drop lies on the ground first; nothing goes straight into the inventory.
    EXPECT_TRUE(r.inventories.empty());
    EXPECT_TRUE(s.inv().slot(0).empty());
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    EXPECT_EQ(itemEntities(r), 1u);
    // Walking up to it picks it up.
    ASSERT_TRUE(s.collect());
    const world::BlockId top = s.g.b.core.grass;
    EXPECT_EQ(s.inv().slot(0).item, s.g.content->dropFor(top).item);
    EXPECT_EQ(s.inv().slot(0).count, 1);
    // Stone drops cobblestone (with a pickaxe, which lands in slot 1).
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("wooden_pickaxe"), 1, 0}), 0u);
    s.send({net::EditKind::Break, {2, s.y - 1, 0}, {0, 1, 0}, world::kAir}, {}, 1);
    s.send({net::EditKind::Break, {2, s.y - 2, 0}, {0, 1, 0}, world::kAir}, {}, 1);
    s.send({net::EditKind::Break, {2, s.y - 3, 0}, {0, 1, 0}, world::kAir}, {}, 1);
    s.send({net::EditKind::Break, {2, s.y - 4, 0}, {0, 1, 0}, world::kAir}, {}, 1);
    s.send({net::EditKind::Break, {2, s.y - 5, 0}, {0, 1, 0}, world::kAir}, {}, 1);
    EXPECT_TRUE(s.collect());
    EXPECT_GE(s.inv().count(s.g.item("cobblestone")), 1u);
    EXPECT_EQ(s.inv().count(s.g.item("stone")), 0u);
}

TEST(SurvivalSim, ABrokenBlockIsSeenOnTheGroundBeforePickup) {
    SurvivalSim s;
    s.settle();
    // Dig the block under the player's feet: the drop lands right on them, yet
    // stays on the ground for a moment so it is always seen first.
    const vec3 feet = s.sim.player(s.p)->move.position;
    const ivec3 under = world::voxelAt(feet - vec3(0.0f, 0.5f, 0.0f));
    const world::BlockId was = s.sim.world().getBlock(under);
    const sim::TickResult r = s.send({net::EditKind::Break, under, {0, 1, 0}, world::kAir});
    ASSERT_EQ(r.edits.size(), 1u);
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    const sim::Sim::DroppedItem d = s.sim.droppedItems()[0];
    EXPECT_GT(d.velocity.y, 0.0f); // pops up out of the block
    EXPECT_EQ(d.stack.item, s.g.content->dropFor(was).item);
    for (int i = 0; i < 10; ++i) // a third of a second
        EXPECT_TRUE(s.send().inventories.empty());
    EXPECT_EQ(s.sim.droppedItems().size(), 1u);
    // Standing there, it is picked up soon after.
    bool picked = false;
    for (int i = 0; i < 60 && !picked; ++i)
        picked = !s.send().inventories.empty();
    EXPECT_TRUE(picked);
    EXPECT_TRUE(s.sim.droppedItems().empty());
    EXPECT_EQ(s.inv().count(d.stack.item), 1u);
}

TEST(SurvivalSim, PlacingSpendsTheSelectedHotbarItem) {
    SurvivalSim s;
    s.settle();
    const ivec3 ground{2, s.y, 0};
    const world::BlockId planks = s.g.b.surface.oakPlanks;
    // Nothing held: rejected.
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {0, 1, 0}, planks}).edits.empty());
    EXPECT_EQ(s.sim.give(s.p, {s.g.item("oak_planks"), 2, 0}), 0u);
    s.send();
    // Wrong slot or wrong block: rejected.
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {0, 1, 0}, planks}, {}, 3).edits.empty());
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {0, 1, 0}, s.g.b.core.stone}).edits.empty());
    // Right slot: placed and spent.
    const sim::TickResult r = s.send({net::EditKind::Place, ground, {0, 1, 0}, planks});
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(s.inv().count(s.g.item("oak_planks")), 1u);
    ASSERT_EQ(r.inventories.size(), 1u);
    EXPECT_EQ(r.inventories[0].slots[0].count, 1);
}

TEST(SurvivalSim, CraftingByHandAndAtStations) {
    SurvivalSim s;
    s.settle();
    s.sim.give(s.p, {s.g.item("oak_log"), 3, 0});
    s.send({}, SurvivalSim::craft(s.g.recipe("oak_planks"), 2));
    EXPECT_EQ(s.inv().count(s.g.item("oak_planks")), 8u);
    EXPECT_EQ(s.inv().count(s.g.item("oak_log")), 1u);

    // Not enough inputs: no change.
    s.sim.give(s.p, {s.g.item("cobblestone"), 7, 0});
    s.send({}, SurvivalSim::craft(s.g.recipe("furnace")));
    EXPECT_EQ(s.inv().count(s.g.item("furnace")), 0u);

    // Ladders need a workbench in reach.
    s.sim.give(s.p, {s.g.item("stick"), 7, 0});
    s.send({}, SurvivalSim::craft(s.g.recipe("ladder")));
    EXPECT_EQ(s.inv().count(s.g.item("ladder")), 0u);
    s.send({}, SurvivalSim::craft(s.g.recipe("workbench")));
    ASSERT_EQ(s.inv().count(s.g.item("workbench")), 1u);
    const u8 benchSlot = [&] {
        for (u8 i = 0; i < items::kHotbarSlots; ++i)
            if (s.inv().slot(i).item == s.g.item("workbench"))
                return i;
        return u8{0};
    }();
    ASSERT_EQ(s.send({net::EditKind::Place, {2, s.y, 0}, {0, 1, 0}, s.g.b.crafting.workbench}, {}, benchSlot)
                  .edits.size(),
              1u);
    if (s.g.item("ladder") != items::kNoItem) {
        s.send({}, SurvivalSim::craft(s.g.recipe("ladder")));
        EXPECT_EQ(s.inv().count(s.g.item("ladder")), 3u);
    }
    s.send({}, SurvivalSim::craft(s.g.recipe("stick_from_oak")));
    EXPECT_EQ(s.inv().count(s.g.item("stick")), s.g.item("ladder") != items::kNoItem ? 4u : 11u);

    // Bad recipe ids and slot moves are validated.
    s.send({}, SurvivalSim::craft(items::kNoRecipe));
    const items::Inventory before = s.inv();
    s.send({}, {net::InventoryOp::MoveSlot, 0, 1, 0, 200});
    EXPECT_EQ(s.inv(), before);
    s.send({}, {net::InventoryOp::MoveSlot, 0, 1, 0, 20});
    EXPECT_EQ(s.inv().slot(20), before.slot(0));
}

TEST(SurvivalSim, WithoutContentPlacementStaysFree) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    sim::SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    sim::Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    EXPECT_EQ(sim.give(p, {1, 1, 0}), 1u);
    net::PlayerCommand cmd;
    cmd.player = p;
    for (u32 i = 1; i <= 20; ++i) {
        cmd.sequence = i;
        EXPECT_TRUE(sim.tick(std::span(&cmd, 1)).inventories.empty());
    }
    cmd.sequence = 21;
    cmd.edit = {net::EditKind::Place, {2, sim.generator().surfaceHeight(2, 0), 0}, {0, 1, 0}, b.stone};
    EXPECT_EQ(sim.tick(std::span(&cmd, 1)).edits.size(), 1u);
}

TEST(Protocol, InventoryFieldsRoundTrip) {
    net::ClientCommands cmds;
    net::PlayerCommand c;
    c.player = 4;
    c.sequence = 9;
    c.selectedSlot = 7;
    c.inventory = {net::InventoryOp::Craft, 513, 8, 3, 30};
    cmds.commands.push_back(c);
    auto back = net::decodeMessage(net::encodeMessage(cmds));
    ASSERT_TRUE(back);
    const net::PlayerCommand& d = std::get<net::ClientCommands>(*back).commands.at(0);
    EXPECT_EQ(d.inventory.op, net::InventoryOp::Craft);
    EXPECT_EQ(d.inventory.recipe, 513);
    EXPECT_EQ(d.inventory.times, 8);
    EXPECT_EQ(d.inventory.to, 30);
    EXPECT_EQ(d.selectedSlot, 7);

    net::ServerUpdate u;
    u.inventories.push_back({4, {{1, 2, 0}, {}, {700, 64, 123456}}});
    auto ub = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(ub);
    const auto& inv = std::get<net::ServerUpdate>(*ub).inventories.at(0);
    EXPECT_EQ(inv.player, 4u);
    ASSERT_EQ(inv.slots.size(), 3u);
    EXPECT_EQ(inv.slots[2], (net::SlotState{700, 64, 123456}));

    net::ServerWelcome w;
    w.contentHash = 0xABCDEF0123ull;
    auto wb = net::decodeMessage(net::encodeMessage(w));
    ASSERT_TRUE(wb);
    EXPECT_EQ(std::get<net::ServerWelcome>(*wb).contentHash, 0xABCDEF0123ull);

    // A bad op is rejected rather than misread.
    std::vector<std::byte> bytes = net::encodeMessage(cmds);
    const usize opAt = bytes.size() - 20; // op, recipe(2), times, from, to, container(12), item(2)
    bytes[opAt] = std::byte{11};
    EXPECT_FALSE(net::decodeMessage(bytes));
}

TEST(Multiplayer, LoopbackInventoryReplicatesOnlyToOwner) {
    Game g;
    sim::ServerConfig sc;
    sc.sim.viewRadiusChunks = 2;
    sc.sim.generator.surfaceAmplitude = 0;
    sc.sim.generator.caveDensity = 0.0f;
    sc.sim.content = g.content;
    sc.sim.checkBreakTime = false; // the scripted dig is one command
    net::LoopbackNetwork network;
    sim::Server server(g.r, sc, network.createServer());
    test::NetTestClient a(g.r, network.connectClient(), {"Dante"});
    test::NetTestClient b(g.r, network.connectClient(), {"Virgil"});
    const ivec3 ground{3, worldgen::Generator(g.r, sc.sim.seed, sc.sim.generator).surfaceHeight(3, 0), 0};

    auto run = [&](const std::function<bool()>& done, int maxTicks = 300, net::EditRequest edit = {},
                   net::InventoryRequest inv = {}) {
        for (int i = 0; i < maxTicks; ++i) {
            a.pump();
            a.tick(i == 0 ? edit : net::EditRequest{}, {}, i == 0 ? inv : net::InventoryRequest{});
            b.pump();
            b.tick();
            server.update(1.0 / 30.0);
            network.advanceTime(1.0 / 30.0);
            a.pump();
            b.pump();
            if (done())
                return true;
        }
        return false;
    };
    ASSERT_TRUE(run([&] {
        return a.welcomed() && b.welcomed() && a.world().world().hasChunk(world::chunkOf(ground)) &&
               a.world().inventory(a.players()[0]);
    }));
    const net::PlayerId pa = a.players()[0];
    EXPECT_EQ(a.world().inventory(pa)->slots.size(), items::kTotalSlots);
    EXPECT_EQ(b.world().inventory(pa), nullptr); // never sent to other clients

    // Dig: the drop lies on the ground; given items show up in A's replicated inventory.
    ASSERT_TRUE(run([&] { return !server.sim().droppedItems().empty(); }, 30,
                    {net::EditKind::Break, ground, {0, 1, 0}, world::kAir}));
    EXPECT_EQ(a.world().inventory(pa)->slots[0].count, 0);
    server.sim().give(pa, {g.item("dirt"), 1, 0});
    ASSERT_TRUE(run([&] { return a.world().inventory(pa)->slots[0].count == 1; }, 30));
    // Craft logs into planks through the protocol.
    server.sim().give(pa, {g.item("oak_log"), 1, 0});
    ASSERT_TRUE(run(
        [&] {
            const auto* inv = a.world().inventory(pa);
            return std::any_of(inv->slots.begin(), inv->slots.end(),
                               [&](const net::SlotState& s) { return s.item == g.item("oak_planks") && s.count == 4; });
        },
        30, {}, {net::InventoryOp::Craft, g.recipe("oak_planks"), 1, 0, 0}));
}

TEST(SurvivalSim, FullInventoryDropsThePickupInTheWorld) {
    SurvivalSim s;
    s.settle();
    // Fill every slot with something that is not dirt or grass.
    while (s.sim.give(s.p, {s.g.item("stick"), 64, 0}) == 0) {
    }
    const sim::TickResult r = s.send({net::EditKind::Break, {1, s.y, 0}, {0, 1, 0}, world::kAir});
    ASSERT_EQ(r.edits.size(), 1u);
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    EXPECT_EQ(itemEntities(r), 1u);
    const sim::Sim::DroppedItem d = s.sim.droppedItems()[0];
    EXPECT_EQ(d.stack.item, s.g.content->dropFor(s.g.b.core.grass).item);
    const auto it = std::find_if(r.entities.begin(), r.entities.end(),
                                 [&](const net::EntityState& e) { return e.id == d.entity; });
    ASSERT_NE(it, r.entities.end());
    EXPECT_EQ(it->item, d.stack.item);
    EXPECT_EQ(it->count, 1);

    // It falls into the hole and rests on the block below.
    for (int i = 0; i < 30; ++i)
        s.send();
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    EXPECT_NEAR(s.sim.droppedItems()[0].position.y, static_cast<f32>(s.y) + 0.01f, 0.005f)
        << "rests on the block under the hole";
    EXPECT_EQ(s.inv().count(d.stack.item), 0u); // still full: it stays

    // Make room: the player is close enough, so it is picked up and despawns.
    std::vector<net::EntityId> despawned = s.send({}, {net::InventoryOp::Drop, 0, 64, 0, 0}).despawned; // throw sticks away
    for (int i = 0; i < 5 && s.sim.droppedItems().size() > 1; ++i) {
        const sim::TickResult r2 = s.send();
        despawned.insert(despawned.end(), r2.despawned.begin(), r2.despawned.end());
    }
    EXPECT_EQ(s.inv().count(d.stack.item), 1u);
    EXPECT_TRUE(std::find(despawned.begin(), despawned.end(), d.entity) != despawned.end());
    ASSERT_EQ(s.sim.droppedItems().size(), 1u); // only the thrown sticks remain
    EXPECT_EQ(s.sim.droppedItems()[0].stack.item, s.g.item("stick"));
}

TEST(SurvivalSim, ThrownItemsWaitThenGetPickedUpOrExpire) {
    SurvivalSim s;
    s.settle();
    s.sim.give(s.p, {s.g.item("stick"), 10, 0});
    s.send({}, {net::InventoryOp::Drop, 0, 3, 0, 0});
    EXPECT_EQ(s.inv().count(s.g.item("stick")), 7u);
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    EXPECT_EQ(s.sim.droppedItems()[0].stack.count, 3);
    // Drop from an empty slot or a bad slot: nothing.
    s.send({}, {net::InventoryOp::Drop, 0, 1, 5, 0});
    s.send({}, {net::InventoryOp::Drop, 0, 1, 200, 0});
    EXPECT_EQ(s.sim.droppedItems().size(), 1u);
    // Not picked straight back up while the delay runs, then it lies where it landed
    // (thrown ~4 m/s forward, out of reach of the player standing still).
    for (int i = 0; i < 60; ++i)
        s.send();
    EXPECT_EQ(s.inv().count(s.g.item("stick")), 7u);
    ASSERT_EQ(s.sim.droppedItems().size(), 1u);
    EXPECT_EQ(s.sim.droppedItems()[0].velocity, vec3(0.0f));
    EXPECT_GT(glm::length(s.sim.droppedItems()[0].position - s.sim.player(s.p)->move.position), 1.5f);
}

TEST(SurvivalSim, ItemsExpire) {
    Game g;
    sim::SimConfig c;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.content = g.content;
    c.itemLifetimeSeconds = 0.5f;
    sim::Sim sim(g.r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    sim.give(p, {g.item("stick"), 1, 0});
    net::PlayerCommand cmd;
    cmd.player = p;
    cmd.sequence = 1;
    cmd.inventory = {net::InventoryOp::Drop, 0, 1, 0, 0};
    sim.tick(std::span(&cmd, 1));
    ASSERT_EQ(sim.droppedItems().size(), 1u);
    const net::EntityId id = sim.droppedItems()[0].entity;
    bool despawned = false;
    for (u32 i = 2; i < 40; ++i) {
        cmd.sequence = i;
        cmd.inventory = {};
        const sim::TickResult r = sim.tick(std::span(&cmd, 1));
        despawned = despawned || std::find(r.despawned.begin(), r.despawned.end(), id) != r.despawned.end();
    }
    EXPECT_TRUE(despawned);
    EXPECT_TRUE(sim.droppedItems().empty());
}

TEST(SurvivalSim, InventoriesAndPositionsAreSavedWithTheWorld) {
    Game g;
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_crafting_save_test";
    std::filesystem::remove_all(dir);
    sim::SimConfig c;
    c.viewRadiusChunks = 1;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.content = g.content;
    c.saveDir = dir;
    vec3 where{0.0f};
    {
        sim::Sim sim(g.r, c);
        const net::PlayerId a = sim.addPlayer("Dante");
        const net::PlayerId b = sim.addPlayer("Virgil");
        sim.give(a, {g.item("iron_ingot"), 5, 0});
        sim.give(b, {g.item("coal"), 2, 0});
        net::PlayerCommand cmd;
        cmd.player = a;
        for (u32 i = 1; i <= 15; ++i) {
            cmd.sequence = i;
            cmd.move.move = vec2(0.0f, 1.0f);
            cmd.selectedSlot = 3;
            sim.tick(std::span(&cmd, 1));
        }
        where = sim.player(a)->move.position;
        sim.removePlayer(b); // left earlier in the session
        ASSERT_TRUE(sim.save());
    }
    sim::Sim sim(g.r, c);
    const net::PlayerId v = sim.addPlayer("Virgil");
    const net::PlayerId d = sim.addPlayer("Dante");
    const net::PlayerId d2 = sim.addPlayer("Dante"); // a second "Dante" must not duplicate the items
    EXPECT_EQ(sim.player(d)->inventory.count(g.item("iron_ingot")), 5u);
    EXPECT_EQ(sim.player(d)->selectedSlot, 3);
    EXPECT_EQ(sim.player(d)->move.position, where);
    EXPECT_EQ(sim.player(v)->inventory.count(g.item("coal")), 2u);
    EXPECT_EQ(sim.player(d2)->inventory.count(g.item("iron_ingot")), 0u);
    std::filesystem::remove_all(dir);
}
// A playtest found a lone pine log hanging in the air: a trunk whose roots
// grew down a hole under it stopped at the chunk border (or at the old 8 m
// limit) while the hole went on below. Every log must rest on solid ground or
// on another log, over a wide area of hilly, caved terrain.
TEST(NatureFeatures, NoLogHangsOverAir) {
    Game g;
    const game::NatureBlocks n = game::NatureBlocks::find(g.r);
    auto isLog = [&](world::BlockId b) { return b == n.oakLog || b == n.pineLog || b == n.blackwoodLog; };
    u32 logs = 0;
    for (u64 seed : {0xDA17E5C0BEull, 7ull, 99ull}) {
        worldgen::Generator gen(g.r, worldgen::Seed{seed});
        gen.addFeaturePass(game::makeNatureFeatures(g.r));
        for (i32 cz = -8; cz < 8; ++cz)
            for (i32 cx = -8; cx < 8; ++cx) {
                std::optional<world::ChunkData> below;
                for (i32 cy = -2; cy < 2; ++cy) {
                    world::ChunkData c = gen.generate(world::ChunkCoord(cx, cy, cz));
                    for (u32 i = 0; i < world::kChunkVolume; ++i) {
                        const ivec3 l = world::localFromIndex(i);
                        if (!isLog(c.get(i)))
                            continue;
                        ++logs;
                        if (l.y == 0 && !below)
                            continue; // bottom of the scanned range
                        const world::BlockId u = l.y > 0 ? c.get(l - ivec3(0, 1, 0)) : below->get(ivec3(l.x, 31, l.z));
                        EXPECT_TRUE(isLog(u) || (g.r.isSolid(u) && u != n.oakLeaves && u != n.pineNeedles &&
                                                 u != n.blackwoodLeaves))
                            << "log over " << g.r.info(u).name << " at " << cx * 32 + l.x << "," << cy * 32 + l.y << ","
                            << cz * 32 + l.z << " seed " << seed;
                    }
                    below = std::move(c);
                }
            }
    }
    EXPECT_GT(logs, 5000u);
}

// ---- Mining tools (dc/items/tools.hpp, SimConfig::checkBreakTime) ----------

TEST(GameContent, ToolsAreCraftableAtAWorkbench) {
    Game g;
    for (const char* tier : {"wooden", "stone", "iron", "golden", "garnet", "hellfire"})
        for (const char* tool : {"pickaxe", "shovel", "axe", "hoe"}) {
            const std::string name = std::string(tier) + "_" + tool;
            const items::ItemId id = g.item(name.c_str());
            ASSERT_NE(id, items::kNoItem) << name;
            const items::ItemDesc& d = g.content->items.info(id);
            EXPECT_EQ(d.kind, items::ItemKind::Tool) << name;
            EXPECT_EQ(d.maxStack, 1) << name;
            EXPECT_GT(d.durability, 0) << name;
            const std::vector<items::RecipeId> rs = g.content->recipes.producing(id);
            ASSERT_EQ(rs.size(), 1u) << name;
            // Hellfire gear is a smithing upgrade of garnet gear (docs/enchanting.md).
            EXPECT_EQ(g.content->recipes.get(rs[0]).station,
                      std::string(tier) == "hellfire" ? "smithing_table" : "workbench")
                << name;
        }
    EXPECT_NE(g.item("shears"), items::kNoItem);
    // Tier order: every better material harvests at least as much.
    const auto tierOf = [&](const char* n) { return g.content->items.info(g.item(n)).tool.tier; };
    EXPECT_LT(tierOf("wooden_pickaxe"), tierOf("stone_pickaxe"));
    EXPECT_LT(tierOf("stone_pickaxe"), tierOf("iron_pickaxe"));
    EXPECT_LT(tierOf("iron_pickaxe"), tierOf("garnet_pickaxe"));
    EXPECT_LT(tierOf("garnet_pickaxe"), tierOf("hellfire_pickaxe"));
    EXPECT_EQ(tierOf("golden_pickaxe"), tierOf("stone_pickaxe"));
}

TEST(GameContent, OresNeedTheRightPickaxe) {
    Game g;
    const items::Content& c = *g.content;
    const auto held = [&](const char* name) { return items::ItemStack{g.item(name), 1, 0}; };
    const world::BlockId stone = g.b.core.stone, iron = *g.r.find("iron_ore"), obsidian = *g.r.find("obsidian");
    EXPECT_FALSE(items::canHarvest(c, stone, {}));
    EXPECT_TRUE(items::canHarvest(c, stone, held("wooden_pickaxe")));
    EXPECT_FALSE(items::canHarvest(c, stone, held("wooden_shovel")));
    EXPECT_FALSE(items::canHarvest(c, iron, held("wooden_pickaxe")));
    EXPECT_TRUE(items::canHarvest(c, iron, held("stone_pickaxe")));
    EXPECT_TRUE(items::canHarvest(c, iron, held("golden_pickaxe")));
    EXPECT_FALSE(items::canHarvest(c, obsidian, held("iron_pickaxe")));
    EXPECT_TRUE(items::canHarvest(c, obsidian, held("garnet_pickaxe")));
    // Dirt, logs and leaves drop by hand (leaves roll their chance drops;
    // shears keep them whole, see LeafDrops tests).
    EXPECT_TRUE(items::canHarvest(c, g.b.core.dirt, {}));
    EXPECT_TRUE(items::canHarvest(c, g.b.surface.oakLog, {}));
    EXPECT_TRUE(items::canHarvest(c, g.b.surface.oakLeaves, {}));
    EXPECT_TRUE(items::canHarvest(c, g.b.surface.oakLeaves, held("shears")));
    // Variants follow their family: stone stairs need a pickaxe too.
    EXPECT_EQ(c.miningFor(*g.r.find("stone_stairs_east")).tool, items::ToolType::Pickaxe);
}

TEST(GameContent, TheRightToolIsFaster) {
    Game g;
    const items::Content& c = *g.content;
    const auto secs = [&](world::BlockId b, const char* tool) {
        return items::breakSeconds(c, g.r, b, tool ? items::ItemStack{g.item(tool), 1, 0} : items::ItemStack{});
    };
    const world::BlockId stone = g.b.core.stone, log = g.b.surface.oakLog, dirt = g.b.core.dirt;
    const f32 hand = g.r.info(stone).hardness;
    EXPECT_FLOAT_EQ(secs(stone, nullptr), hand * items::kUnharvestablePenalty);
    EXPECT_LT(secs(stone, "wooden_pickaxe"), hand);
    EXPECT_LT(secs(stone, "stone_pickaxe"), secs(stone, "wooden_pickaxe"));
    EXPECT_LT(secs(stone, "iron_pickaxe"), secs(stone, "stone_pickaxe"));
    EXPECT_LT(secs(stone, "golden_pickaxe"), secs(stone, "iron_pickaxe"));
    EXPECT_LT(secs(log, "stone_axe"), secs(log, nullptr));
    EXPECT_FLOAT_EQ(secs(log, "stone_pickaxe"), secs(log, nullptr)); // wrong tool: like a hand
    EXPECT_LT(secs(dirt, "wooden_shovel"), secs(dirt, nullptr));
    EXPECT_EQ(secs(*g.r.find("torch"), "iron_pickaxe"), 0.0f);
}

TEST(SurvivalSim, BreaksWaitForTheHoldTime) {
    SurvivalSim s(true);
    s.settle();
    const ivec3 ground{2, s.y, 0};
    // A break with no attack held before it is refused (a cheating client).
    EXPECT_TRUE(s.send({net::EditKind::Break, ground, {0, 1, 0}, world::kAir}, {}, 0, true).edits.empty());
    // Grass by hand takes its hardness in seconds: hold attack that long, then break.
    const f32 need = items::breakSeconds(*s.g.content, s.g.r, s.g.b.core.grass, {});
    const int ticks = static_cast<int>(std::ceil(need * 0.8f * 30.0f));
    for (int i = 0; i < ticks; ++i)
        s.send({}, {}, 0, true);
    EXPECT_EQ(s.send({net::EditKind::Break, ground, {0, 1, 0}, world::kAir}, {}, 0, true).edits.size(), 1u);
    // The timer starts again after each break.
    EXPECT_TRUE(s.send({net::EditKind::Break, ground - ivec3(0, 1, 0), {0, 1, 0}, world::kAir}, {}, 0, true).edits.empty());
    // Letting go resets it.
    for (int i = 0; i < ticks; ++i)
        s.send({}, {}, 0, true);
    s.send();
    EXPECT_TRUE(s.send({net::EditKind::Break, ground - ivec3(0, 1, 0), {0, 1, 0}, world::kAir}, {}, 0, true).edits.empty());
}

TEST(SurvivalSim, APickaxeMinesStoneFasterAndWears) {
    SurvivalSim s(true);
    s.settle();
    const items::ItemId pick = s.g.item("stone_pickaxe");
    ASSERT_EQ(s.sim.give(s.p, {pick, 1, 0}), 0u);
    s.send();
    // Dig out the grass and dirt first; every block broken wears the pickaxe.
    i32 y = s.y;
    u16 broken = 0;
    for (; s.sim.world().getBlock({2, y, 0}) != s.g.b.core.stone; --y, ++broken) {
        for (int i = 0; i < 120; ++i)
            if (!s.send({net::EditKind::Break, {2, y, 0}, {0, 1, 0}, world::kAir}, {}, 0, true).edits.empty())
                break;
        ASSERT_GT(y, s.y - 8);
    }
    const f32 need = items::breakSeconds(*s.g.content, s.g.r, s.g.b.core.stone, {pick, 1, 0});
    EXPECT_LT(need, s.g.r.info(s.g.b.core.stone).hardness);
    int held = 0;
    while (s.send({net::EditKind::Break, {2, y, 0}, {0, 1, 0}, world::kAir}, {}, 0, true).edits.empty())
        ASSERT_LT(++held, 60);
    EXPECT_LE(held, static_cast<int>(std::ceil(need * 30.0f)) + 1);
    EXPECT_EQ(s.owned(s.g.item("cobblestone")), 1u);
    EXPECT_EQ(s.inv().slot(0).item, pick);
    EXPECT_EQ(s.inv().slot(0).wear, broken + 1);
}

TEST(SurvivalSim, StoneByHandDropsNothingAndToolsBreak) {
    SurvivalSim s;
    s.settle();
    for (i32 y = s.y; y > s.y - 6; --y)
        s.send({net::EditKind::Break, {2, y, 0}, {0, 1, 0}, world::kAir}, {}, 4);
    EXPECT_EQ(s.owned(s.g.item("cobblestone")), 0u);
    // A pickaxe with one use left breaks on the next block.
    const items::ItemId pick = s.g.item("wooden_pickaxe");
    const u16 durability = s.g.content->items.info(pick).durability;
    ASSERT_EQ(s.sim.give(s.p, {pick, 1, 0, static_cast<u16>(durability - 1)}), 0u);
    s.send();
    u32 slot = 0;
    while (s.inv().slot(slot).item != pick)
        ASSERT_LT(++slot, items::kHotbarSlots);
    i32 y = s.y;
    while (s.sim.world().getBlock({1, y, 0}) != s.g.b.core.stone)
        s.send({net::EditKind::Break, {1, y--, 0}, {0, 1, 0}, world::kAir}, {}, 4);
    const sim::TickResult r = s.send({net::EditKind::Break, {1, y, 0}, {0, 1, 0}, world::kAir}, {}, static_cast<u8>(slot));
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(s.inv().count(pick), 0u); // used up
    EXPECT_GE(s.owned(s.g.item("cobblestone")), 1u); // the last use still counts
}

TEST(SurvivalSim, AHoeTillsDirtIntoFarmland) {
    SurvivalSim s;
    s.settle();
    ASSERT_EQ(s.sim.give(s.p, {s.g.item("wooden_hoe"), 1, 0}), 0u);
    s.send();
    const ivec3 ground{2, s.y, 0};
    const world::BlockId farmland = *s.g.r.find("farmland");
    // Only from the top.
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {1, 0, 0}, world::kAir}).edits.empty());
    const sim::TickResult r = s.send({net::EditKind::Place, ground, {0, 1, 0}, world::kAir});
    ASSERT_EQ(r.edits.size(), 1u);
    EXPECT_EQ(s.sim.world().getBlock(ground), farmland);
    EXPECT_EQ(s.inv().slot(0).wear, 1);
    // Farmland can't be tilled again, and the hoe places nothing.
    EXPECT_TRUE(s.send({net::EditKind::Place, ground, {0, 1, 0}, world::kAir}).edits.empty());
}

TEST(SurvivalSim, PlayersShowTheirHeldItemAndSwing) {
    SurvivalSim s;
    s.settle();
    const items::ItemId axe = s.g.item("iron_axe");
    ASSERT_EQ(s.sim.give(s.p, {axe, 1, 0}), 0u);
    const auto me = [&](const sim::TickResult& r) {
        for (const net::EntityState& e : r.entities)
            if (e.kind == net::EntityKind::Player && e.owner == s.p)
                return e;
        return net::EntityState{};
    };
    const net::EntityState idle = me(s.send());
    EXPECT_EQ(idle.item, axe);
    const net::EntityState first = me(s.send({}, {}, 0, true));
    EXPECT_NE(first.anim & net::kAnimSwingMask, idle.anim & net::kAnimSwingMask);
    net::EntityState later = first;
    for (int i = 0; i < 10; ++i)
        later = me(s.send({}, {}, 0, true));
    EXPECT_NE(later.anim, first.anim); // keeps swinging while held
    EXPECT_EQ(me(s.send({}, {}, 1)).item, items::kNoItem);
}
