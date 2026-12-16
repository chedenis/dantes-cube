// Structures (workstream M, Phase 2): dungeons, mineshafts, ruins,
// catacombs and shipwrecks from game::StructurePass, their loot chests (filled once per world
// by the sim) and monster spawners.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"
#include "structures.hpp"
#include "towns.hpp"

// Private sim helpers (white box).
#include "structure_sim.hpp"

using namespace dc;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
};

constexpr worldgen::Seed kSeed{0xC0FFEEull};

// Every structure of a kind within `radius` metres of the origin (any height).
std::vector<game::StructureInfo> find(const game::StructurePass& pass, const worldgen::Generator& g,
                                      game::StructureKind kind, i32 radius) {
    std::vector<game::StructureInfo> out;
    for (game::StructureInfo& s : pass.structuresIn(g, ivec3(-radius, -520, -radius), ivec3(radius, 200, radius)))
        if (s.kind == kind)
            out.push_back(std::move(s));
    return out;
}

// Generates the chunks covering [lo, hi] and returns their blocks, in the given order.
std::map<std::tuple<i32, i32, i32>, world::ChunkData> generate(const worldgen::Generator& g, ivec3 lo, ivec3 hi,
                                                                bool reverse) {
    std::vector<world::ChunkCoord> coords;
    const ivec3 a = world::chunkOf(lo).v, b = world::chunkOf(hi).v;
    for (i32 y = a.y; y <= b.y; ++y)
        for (i32 z = a.z; z <= b.z; ++z)
            for (i32 x = a.x; x <= b.x; ++x)
                coords.push_back(world::ChunkCoord{ivec3(x, y, z)});
    if (reverse)
        std::reverse(coords.begin(), coords.end());
    std::map<std::tuple<i32, i32, i32>, world::ChunkData> out;
    for (const world::ChunkCoord& c : coords)
        out.emplace(std::tuple(c.v.x, c.v.y, c.v.z), g.generate(c));
    return out;
}

world::BlockId blockIn(const std::map<std::tuple<i32, i32, i32>, world::ChunkData>& chunks, ivec3 v) {
    const world::ChunkCoord c = world::chunkOf(v);
    return chunks.at(std::tuple(c.v.x, c.v.y, c.v.z)).get(v - c.origin());
}

struct Worldgen {
    Game game;
    std::shared_ptr<game::TownPass> towns = std::make_shared<game::TownPass>(game.r);
    std::shared_ptr<game::StructurePass> structures = std::make_shared<game::StructurePass>(game.r, towns);
    worldgen::Generator g{game.r, kSeed};
    Worldgen() {
        g.addFeaturePass(towns);
        g.addFeaturePass(structures);
    }
};

} // namespace

TEST(StructureBlocks, SpawnersAreUnobtainableAndDropNothing) {
    Game g;
    ASSERT_EQ(g.b.structures.spawners.size(), 3u);
    for (world::BlockId s : g.b.structures.spawners) {
        EXPECT_TRUE(g.r.info(s).solid);
        EXPECT_TRUE(std::find(g.content->unobtainable.begin(), g.content->unobtainable.end(), s) !=
                    g.content->unobtainable.end());
    }
    const std::vector<sim::SpawnerRule> rules = game::spawnerRules(g.r);
    ASSERT_EQ(rules.size(), 3u);
    for (const sim::SpawnerRule& rule : rules)
        EXPECT_TRUE(creatures::defaultCatalog().find(rule.creature).has_value()) << rule.creature;
}

TEST(StructureBlocks, ShipDoorsAreOpenPanelsRegisteredLast) {
    Game g;
    ASSERT_NE(g.b.shipwreck.door, world::kInvalidBlock);
    ASSERT_NE(g.b.shipwreck.doorTop, world::kInvalidBlock);
    // Newest blocks go last: four facings of each half.
    EXPECT_EQ(static_cast<usize>(g.b.shipwreck.doorTop) + 4, g.r.size());
    for (world::BlockId b : {g.b.shipwreck.door, g.b.shipwreck.doorTop}) {
        const world::BlockInfo& info = g.r.info(b);
        EXPECT_FALSE(info.solid) << "swimmers pass through a door stuck open";
        EXPECT_FALSE(info.climbable);
        EXPECT_EQ(info.shape, world::BlockShape::Ladder);
        EXPECT_TRUE(std::find(g.content->unobtainable.begin(), g.content->unobtainable.end(), b) !=
                    g.content->unobtainable.end());
    }
}

TEST(StructureContent, EveryLootTableExists) {
    Game g;
    for (const char* t : {"dungeon_chest", "deep_dungeon_chest", "mineshaft_chest", "ruin_chest", "ruin_cellar_chest",
                          "crypt_chest", "shipwreck_supply_chest", "shipwreck_treasure_chest",
                          "shipwreck_map_chest"}) {
        const items::LootTable* table = g.content->lootFor(t);
        ASSERT_NE(table, nullptr) << t;
        EXPECT_GE(table->drops.size(), 8u) << t;
    }
}

TEST(StructurePass, EveryKindAppearsNearTheOrigin) {
    Worldgen w;
    // The home town always has a crypt, so the catacomb behind its gate is there.
    EXPECT_EQ(find(*w.structures, w.g, game::StructureKind::Catacomb, 200).size(), 1u);
    EXPECT_GT(find(*w.structures, w.g, game::StructureKind::Dungeon, 300).size(), 10u);
    EXPECT_GE(find(*w.structures, w.g, game::StructureKind::Mineshaft, 1200).size(), 1u);
    EXPECT_GE(find(*w.structures, w.g, game::StructureKind::Ruin, 1200).size(), 3u);
}

TEST(StructurePass, DungeonsAreBuriedInRockWithASpawnerAndChests) {
    Worldgen w;
    const std::vector<game::StructureInfo> dungeons = find(*w.structures, w.g, game::StructureKind::Dungeon, 300);
    ASSERT_FALSE(dungeons.empty());
    for (const game::StructureInfo& d : dungeons) {
        const worldgen::Stratum st = w.g.stratumAt(d.origin.y);
        EXPECT_TRUE(st == worldgen::Stratum::Stone || st == worldgen::Stratum::Deep);
        EXPECT_LE(d.hi.y, w.g.surfaceHeight(d.origin.x, d.origin.z) - 16 + 1);
        EXPECT_EQ(d.spawners.size(), 1u);
        EXPECT_GE(d.chests.size(), 1u);
        EXPECT_LE(d.chests.size(), 2u);
    }
}

TEST(StructurePass, StampedWholeWhicheverChunkComesFirst) {
    Worldgen w;
    const std::vector<game::StructureInfo> dungeons = find(*w.structures, w.g, game::StructureKind::Dungeon, 300);
    ASSERT_FALSE(dungeons.empty());
    const game::StructureInfo& d = dungeons.front();
    const auto fwd = generate(w.g, d.lo, d.hi, false);
    const auto rev = generate(w.g, d.lo, d.hi, true);
    for (const auto& [k, chunk] : fwd)
        for (u32 i = 0; i < world::kChunkVolume; i += 7)
            ASSERT_EQ(chunk.get(i), rev.at(k).get(i));
    // The spawner and the chests are where the plan says.
    for (const ivec3& s : d.spawners) {
        const world::BlockId b = blockIn(fwd, s);
        EXPECT_TRUE(b == w.game.block("spawner_gloomling") || b == w.game.block("spawner_bone_knight"));
    }
    for (const sim::GeneratedChest& c : d.chests)
        EXPECT_EQ(blockIn(fwd, c.voxel), w.game.b.storage.chest);
}

TEST(StructurePass, ChestsInChunkListsOnlyThatChunksChests) {
    Worldgen w;
    const std::vector<game::StructureInfo> all = find(*w.structures, w.g, game::StructureKind::Mineshaft, 1200);
    ASSERT_FALSE(all.empty());
    usize chests = 0;
    for (const game::StructureInfo& m : all)
        for (const sim::GeneratedChest& c : m.chests) {
            std::vector<sim::GeneratedChest> listed;
            w.structures->chestsInChunk(w.g, world::chunkOf(c.voxel), listed);
            EXPECT_TRUE(std::any_of(listed.begin(), listed.end(),
                                    [&](const sim::GeneratedChest& x) { return x.voxel == c.voxel && x.loot == c.loot; }));
            for (const sim::GeneratedChest& x : listed)
                EXPECT_TRUE(world::chunkOf(x.voxel) == world::chunkOf(c.voxel));
            EXPECT_EQ(w.g.generate(world::chunkOf(c.voxel)).get(c.voxel - world::chunkOf(c.voxel).origin()),
                      w.game.b.storage.chest);
            ++chests;
        }
    EXPECT_GT(chests, 0u);
}

TEST(StructurePass, RuinsKeepOffTownsAndWater) {
    Worldgen w;
    const std::vector<game::StructureInfo> ruins = find(*w.structures, w.g, game::StructureKind::Ruin, 1500);
    ASSERT_FALSE(ruins.empty());
    for (const game::StructureInfo& r : ruins) {
        EXPECT_GT(r.origin.y, w.g.params().seaLevel + 1);
        EXPECT_FALSE(w.g.nearWaterFeature(r.origin.x, r.origin.z, 4));
        for (const game::TownInfo& t : w.towns->townsNear(w.g, ivec2(r.origin.x, r.origin.z), 1024)) {
            const f32 d = glm::length(vec2(t.centre.x - r.origin.x, t.centre.z - r.origin.z));
            EXPECT_GT(d, static_cast<f32>(t.radius + t.blend));
        }
    }
    // And trees keep off ruins.
    const game::ReservedGround reserved = game::worldReservedGround(w.towns, w.structures);
    const ivec3 c = ruins.front().origin;
    const std::vector<ivec3> discs = reserved(w.g, ivec2(c.x - 4, c.z - 4), ivec2(c.x + 4, c.z + 4));
    EXPECT_TRUE(std::any_of(discs.begin(), discs.end(), [&](ivec3 d) { return d.x == c.x && d.y == c.z; }));
}

TEST(StructurePass, CatacombOpensBehindTheCryptGate) {
    Worldgen w;
    const std::vector<game::StructureInfo> cats = find(*w.structures, w.g, game::StructureKind::Catacomb, 200);
    ASSERT_EQ(cats.size(), 1u);
    const game::StructureInfo& c = cats.front();
    const std::optional<game::TownInfo> home = w.towns->townInCell(w.g, ivec2(0));
    ASSERT_TRUE(home.has_value());
    EXPECT_EQ(c.origin, home->cryptGate);
    ASSERT_EQ(c.spawners.size(), 1u);
    EXPECT_GE(c.chests.size(), 1u);
    const auto chunks = generate(w.g, c.lo, c.hi, false);
    EXPECT_EQ(blockIn(chunks, c.spawners.front()), w.game.block("spawner_bone_knight"));
    // The gate itself is untouched: still obsidian round hellrock.
    EXPECT_EQ(blockIn(chunks, c.origin), w.game.block("hellrock"));
}

TEST(StructurePass, ShipwrecksLieUnderwaterOnTheSeaFloor) {
    Worldgen w;
    const std::vector<game::StructureInfo> ships = find(*w.structures, w.g, game::StructureKind::Shipwreck, 2500);
    ASSERT_GE(ships.size(), 3u);
    const i32 sea = w.g.params().seaLevel;
    const world::BlockId water = w.game.block("water");
    bool sawCabin = false;
    for (usize i = 0; i < ships.size(); ++i) {
        const game::StructureInfo& s = ships[i];
        for (const game::TownInfo& t : w.towns->townsNear(w.g, ivec2(s.origin.x, s.origin.z), 1024)) {
            const f32 d = glm::length(vec2(t.centre.x - s.origin.x, t.centre.z - s.origin.z));
            EXPECT_GT(d, static_cast<f32>(t.radius + t.blend + 12)) << i;
        }
        EXPECT_LE(s.origin.y, sea - w.structures->params().shipwreckMinDepth) << i;
        EXPECT_EQ(w.g.biomeAt(s.origin.x, s.origin.z, w.g.surfaceHeight(s.origin.x, s.origin.z)), worldgen::Biome::Ocean);
        EXPECT_TRUE(s.spawners.empty());
        EXPECT_GE(s.chests.size(), 2u);
        EXPECT_LE(s.chests.size(), 3u);
        EXPECT_EQ(s.chests.front().loot, "shipwreck_supply_chest");
        for (const sim::GeneratedChest& c : s.chests)
            sawCabin |= c.voxel.y > s.origin.y + 4;
        if (i < 3 && sawCabin) {
            const auto cab = generate(w.g, s.lo, s.hi, false);
            u32 bells = 0, shelves = 0;
            for (i32 y = s.lo.y; y <= s.hi.y; ++y)
                for (i32 z = s.lo.z; z <= s.hi.z; ++z)
                    for (i32 x = s.lo.x; x <= s.hi.x; ++x) {
                        const world::BlockId b = blockIn(cab, ivec3(x, y, z));
                        bells += b == w.game.block("bell") ? 1u : 0u;
                        shelves += b == w.game.block("bookshelf") ? 1u : 0u;
                    }
            EXPECT_EQ(bells, 1u) << "the ship's bell on the quarterdeck";
            EXPECT_EQ(shelves, 2u);
        }
        if (i >= 3)
            continue; // stamping is checked on a few
        const auto chunks = generate(w.g, s.lo, s.hi, false);
        for (const sim::GeneratedChest& c : s.chests)
            EXPECT_EQ(blockIn(chunks, c.voxel), w.game.b.storage.chest);
        // Open sea over it (towns reshape the ground, so wrecks keep off them).
        const auto top = generate(w.g, ivec3(s.origin.x, sea, s.origin.z), ivec3(s.origin.x, sea, s.origin.z), false);
        EXPECT_EQ(blockIn(top, ivec3(s.origin.x, sea, s.origin.z)), water) << i;
        // No air pockets under the sea and no stray water above it: the ship
        // is flooded, and nothing it adds would spill.
        u32 planks = 0;
        for (i32 y = s.lo.y; y <= s.hi.y; ++y)
            for (i32 z = s.lo.z; z <= s.hi.z; ++z)
                for (i32 x = s.lo.x; x <= s.hi.x; ++x) {
                    const world::BlockId b = blockIn(chunks, ivec3(x, y, z));
                    if (y <= sea)
                        ASSERT_NE(b, world::kAir) << "air pocket at " << x << "," << y << "," << z;
                    else
                        ASSERT_NE(b, water) << "water above the sea at " << x << "," << y << "," << z;
                    planks += b == w.game.block("oak_planks") || b == w.game.block("pine_planks") ? 1u : 0u;
                }
        EXPECT_GT(planks, 120u) << "a hull";
        // Furnished: the crew quarters' door (both halves), barrels and a bunk.
        std::map<std::string, u32> seen;
        for (i32 y = s.lo.y; y <= s.hi.y; ++y)
            for (i32 z = s.lo.z; z <= s.hi.z; ++z)
                for (i32 x = s.lo.x; x <= s.hi.x; ++x) {
                    const world::BlockId b = blockIn(chunks, ivec3(x, y, z));
                    const world::BlockId fam = w.game.r.info(b).family;
                    ++seen[w.game.r.info(fam).name];
                }
        EXPECT_GE(seen["ship_door"], 1u) << i;
        EXPECT_EQ(seen["ship_door"], seen["ship_door_top"]) << i;
        EXPECT_GE(seen["barrel"], 1u) << i;
        EXPECT_GE(seen["bed_white"], 1u) << i;
        EXPECT_GE(seen["lantern"], 1u) << i;
        // Whichever chunk comes first.
        const auto rev = generate(w.g, s.lo, s.hi, true);
        for (const auto& [k, chunk] : chunks)
            for (u32 v = 0; v < world::kChunkVolume; v += 5)
                ASSERT_EQ(chunk.get(v), rev.at(k).get(v));
    }
    EXPECT_TRUE(sawCabin) << "some wreck lies deep enough for its stern cabin";
}

// ---- sim: loot chests and spawners -------------------------------------------

namespace {

// Puts a chest and a spawner beside the origin of a flat world.
class TestSite final : public worldgen::FeaturePass {
public:
    TestSite(world::BlockId chest, world::BlockId spawner, world::BlockId torch) : m_chest(chest), m_spawner(spawner), m_torch(torch) {}
    static ivec3 chestAt(const worldgen::Generator& g) { return ivec3(3, g.surfaceHeight(3, 0) + 1, 0); }
    static ivec3 spawnerAt(const worldgen::Generator& g) { return ivec3(2, g.surfaceHeight(2, 3) + 1, 3); }
    void apply(const worldgen::Generator& g, world::ChunkCoord c, world::ChunkData& chunk) const override {
        auto put = [&](ivec3 v, world::BlockId b) {
            if (b != world::kInvalidBlock && world::chunkOf(v) == c)
                chunk.set(v - c.origin(), b);
        };
        put(chestAt(g), m_chest);
        put(spawnerAt(g), m_spawner);
        put(spawnerAt(g) + ivec3(0, 1, 0), m_torch);
    }

private:
    world::BlockId m_chest, m_spawner, m_torch;
};

struct SiteSim {
    Game g;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = net::kInvalidPlayer;
    u32 seq = 0;
    sim::SimConfig c;

    explicit SiteSim(bool torch = false) {
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.generator.biomes = false;
        c.spawnCreatures = false;
        c.content = g.content;
        c.featurePasses.push_back(std::make_shared<TestSite>(g.b.storage.chest, g.block("spawner_gloomling"),
                                                             torch ? g.block("torch") : world::kInvalidBlock));
        c.generatedChests = [](const worldgen::Generator& gen, world::ChunkCoord cc,
                               std::vector<sim::GeneratedChest>& out) {
            if (world::chunkOf(TestSite::chestAt(gen)) == cc)
                out.push_back({TestSite::chestAt(gen), "dungeon_chest"});
        };
        c.spawners = game::spawnerRules(g.r);
    }
    void start() {
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
    }
    sim::TickResult send(net::InventoryRequest inv = {}) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        cmd.inventory = inv;
        return sim->tick(std::span(&cmd, 1));
    }
    void run(f32 seconds) {
        for (u32 i = 0; i < static_cast<u32>(seconds * 30.0f); ++i)
            send();
    }
    // Items in the chest, as its owner sees it opened.
    u32 chestItems() {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenContainer;
        r.container = TestSite::chestAt(sim->generator());
        const sim::TickResult res = send(r);
        u32 n = 0;
        for (const net::ContainerSnapshot& s : res.containers)
            for (const net::SlotState& slot : s.slots)
                n += slot.count;
        net::InventoryRequest close;
        close.op = net::InventoryOp::CloseContainer;
        send(close);
        return n;
    }
    u32 gloomlingsNear(f32 radius) const {
        std::vector<creatures::Target> out;
        sim->creatureSystem().query(vec3(TestSite::spawnerAt(sim->generator())), radius, out);
        const creatures::ArchetypeId gl = *sim->creatureSystem().catalog().find("gloomling");
        return static_cast<u32>(std::count_if(out.begin(), out.end(), [&](const creatures::Target& t) { return t.archetype == gl; }));
    }
};

} // namespace

TEST(StructureLoot, RollLootFillsSlotsInStacks) {
    Game g;
    items::LootTable t;
    t.drops.push_back({g.item("coal"), 100, 100, 1.0f});
    t.drops.push_back({g.item("iron_sword"), 1, 1, 1.0f});
    t.drops.push_back({g.item("garnet"), 1, 1, 0.0f});
    u64 rng = 7;
    sim::ChestSlots slots{};
    sim::rollLoot(*g.content, t, rng, slots);
    u32 coal = 0, swords = 0, stacks = 0, garnets = 0;
    for (const items::ItemStack& s : slots) {
        if (s.empty())
            continue;
        ++stacks;
        coal += s.item == g.item("coal") ? s.count : 0u;
        swords += s.item == g.item("iron_sword") ? s.count : 0u;
        garnets += s.item == g.item("garnet") ? s.count : 0u;
    }
    EXPECT_EQ(coal, 100u);
    EXPECT_EQ(swords, 1u);
    EXPECT_EQ(garnets, 0u);
    EXPECT_EQ(stacks, 3u); // 64 + 36 coal, one sword
}

TEST(StructureLoot, FilledChestsRoundTrip) {
    const std::vector<ivec3> v{{3, -40, 7}, {-1, 2, -300}};
    const std::vector<ivec3> back = sim::decodeFilledChests(sim::encodeFilledChests(v));
    EXPECT_EQ(back.size(), 2u);
    EXPECT_TRUE(std::find(back.begin(), back.end(), v[0]) != back.end());
    EXPECT_TRUE(std::find(back.begin(), back.end(), v[1]) != back.end());
}

TEST(StructureLoot, GeneratedChestHasLoot) {
    SiteSim s;
    s.start();
    s.run(1.0f);
    EXPECT_GT(s.chestItems(), 0u);
}

TEST(StructureLoot, AChestIsFilledOnlyOncePerWorld) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_structures_once";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        // This world already filled (and a player emptied) the chest.
        SiteSim probe;
        probe.start();
        const ivec3 at = TestSite::chestAt(probe.sim->generator());
        ASSERT_TRUE(fs::writeTextAtomic(dir / "structures.dcs", sim::encodeFilledChests(std::vector<ivec3>{at})));
    }
    SiteSim s;
    s.c.saveDir = dir;
    s.start();
    s.run(1.0f);
    EXPECT_EQ(s.chestItems(), 0u);
    // Saving keeps the record.
    ASSERT_TRUE(s.sim->save());
    const std::optional<std::string> text = fs::readText(dir / "structures.dcs");
    ASSERT_TRUE(text.has_value());
    EXPECT_NE(text->find("filled 3 "), std::string::npos);
    std::filesystem::remove_all(dir);
}

TEST(Spawners, SpawnNearAPlayerUpToTheCap) {
    SiteSim s;
    s.c.spawner.nearbyRadius = 64.0f; // count every gloomling, wherever it wanders
    s.c.spawner.maxNearby = 5;
    s.start();
    s.run(1.0f);
    EXPECT_EQ(s.gloomlingsNear(64.0f), 0u); // first burst after 2 s
    s.run(2.5f);
    const u32 first = s.gloomlingsNear(64.0f);
    EXPECT_GE(first, 1u);
    EXPECT_LE(first, 4u);
    s.run(200.0f); // many bursts later: full, and no more
    EXPECT_EQ(s.gloomlingsNear(64.0f), 5u);
}

TEST(Spawners, IdleWhenNobodyIsNear) {
    SiteSim s;
    s.c.spawner.activationRadius = 1.5f; // the player stands ~3.5 m away
    s.start();
    s.run(20.0f);
    EXPECT_EQ(s.gloomlingsNear(16.0f), 0u);
}

TEST(Spawners, OffInPeaceful) {
    SiteSim s;
    s.c.difficulty = world::Difficulty::Peaceful;
    s.start();
    s.run(20.0f);
    EXPECT_EQ(s.gloomlingsNear(16.0f), 0u);
}

TEST(Spawners, ATorchOnTopShutsItOff) {
    SiteSim s(true);
    s.c.spawner.maxLight = 7; // a torch (14) lights every spot within reach above 7
    s.start();
    s.run(20.0f);
    EXPECT_EQ(s.gloomlingsNear(16.0f), 0u);
}

TEST(Spawners, BreakingOneStopsIt) {
    SiteSim s;
    s.c.spawner.minDelaySeconds = s.c.spawner.maxDelaySeconds = 1.0f;
    s.start();
    s.run(1.0f);
    const ivec3 at = TestSite::spawnerAt(s.sim->generator());
    ASSERT_EQ(s.sim->world().getBlock(at), s.g.block("spawner_gloomling"));
    // Break it the way a player would: walk up and dig.
    net::PlayerCommand cmd;
    cmd.player = s.p;
    cmd.sequence = ++s.seq;
    cmd.edit = {net::EditKind::Break, at, {0, 1, 0}, world::kAir};
    s.sim->tick(std::span(&cmd, 1));
    ASSERT_EQ(s.sim->world().getBlock(at), world::kAir);
    s.sim->creatureSystem().clear();
    s.run(10.0f);
    EXPECT_EQ(s.gloomlingsNear(16.0f), 0u);
}

// Integration pass: chest books come enchanted, and every structure chest can
// hold potions or enchanted books.
TEST(StructureLoot, EnchantedBooksInChestsCarryAnEnchantment) {
    Game g;
    items::LootTable t;
    t.drops.push_back({g.content->enchantedBook, 1, 1, 1.0f});
    for (u64 seed = 1; seed <= 20; ++seed) {
        u64 rng = seed;
        sim::ChestSlots slots{};
        sim::rollLoot(*g.content, t, rng, slots);
        u32 books = 0;
        for (const items::ItemStack& s : slots) {
            if (s.empty())
                continue;
            ++books;
            EXPECT_EQ(s.item, g.content->enchantedBook);
            EXPECT_GT(s.enchants[0].level, 0) << "seed " << seed;
        }
        EXPECT_EQ(books, 1u);
    }
}

TEST(StructureLoot, ChestsCanHoldPotionsAndBooks) {
    Game g;
    for (const char* name : {"dungeon_chest", "deep_dungeon_chest", "mineshaft_chest", "ruin_chest",
                             "ruin_cellar_chest", "crypt_chest", "fortress_chest", "fortress_tower_chest"}) {
        const items::LootTable* t = g.content->lootFor(name);
        ASSERT_NE(t, nullptr) << name;
        bool special = false;
        for (const items::LootDrop& d : t->drops) {
            const std::string_view item = g.content->items.info(d.item).name;
            special = special || d.item == g.content->enchantedBook || item.ends_with("_potion");
        }
        EXPECT_TRUE(special) << name;
    }
}
