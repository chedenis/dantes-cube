// Fixes from the end-to-end playtest (2026-12-15): content file hygiene,
// meat drops, a safe shaft down from spawn, dry routes through hell's lava,
// death drops out of lava, and the small issues.

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/items/content.hpp"
#include "dc/items/tools.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/light.hpp"
#include "dc/world/world.hpp"
#include "structures/hell.hpp"
#include "item_content.hpp"
#include "structures/structures.hpp"
#include "towns/towns.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <tuple>
#include <memory>
#include <optional>
#include <vector>
#include <sstream>
#include <string>

using namespace dc;

namespace {

std::string contentText() {
    const auto bytes = fs::readText(DC_CONTENT_FILE);
    return bytes ? *bytes : std::string{};
}

} // namespace

// Every name in content.dcc must exist in this build: a typo or a block that
// never landed is silently skipped at load time otherwise.
TEST(PlaytestFixes, ContentNamesAreAllKnown) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content content;
    const std::string text = contentText();
    ASSERT_FALSE(text.empty());
    const items::ContentLoadResult res = items::loadContent(text, r, content, game::blockFamily(r));
    EXPECT_TRUE(res.ok());
    std::string all;
    for (const std::string& w : res.warnings)
        all += "\n  " + w;
    EXPECT_TRUE(res.warnings.empty()) << res.warnings.size() << " unknown names:" << all;
}

// One [loot <creature>] section per creature, so a creature's drops are all in one place.
TEST(PlaytestFixes, LootSectionsAreNotRepeated) {
    std::istringstream in(contentText());
    std::map<std::string, int> seen;
    std::string line, dups;
    while (std::getline(in, line))
        if (line.rfind("[loot ", 0) == 0 && ++seen[line] == 2)
            dups += " " + line;
    EXPECT_TRUE(dups.empty()) << "repeated:" << dups;
}

// ---- a safe shaft straight down from spawn --------------------------------------

namespace {

struct TownWorld {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<game::TownPass> towns = std::make_shared<game::TownPass>(r);
    std::shared_ptr<game::StructurePass> structures = std::make_shared<game::StructurePass>(r, towns);
    worldgen::Generator g;
    explicit TownWorld(u64 seed) : g(r, worldgen::Seed{seed}) {
        g.addFeaturePass(towns);
        g.addFeaturePass(structures);
    }
};

} // namespace

// The guide says to dig straight down from spawn. That shaft used to land in
// the home town's burial hall, beside a bone knight spawner. Now no structure
// touches the spawn column and every catacomb spawner is out of a spawner's
// 16 m reach of it.
TEST(PlaytestFixes, DiggingDownFromSpawnMissesTheCatacomb) {
    for (u64 seed : {1ull, 2ull, 3ull, 7ull, 11ull, 12ull, 42ull, 0xC0FFEEull, 0xBEEFull, 1234ull}) {
        TownWorld w(seed);
        const std::optional<game::TownInfo> home = w.towns->townInCell(w.g, ivec2(0));
        ASSERT_TRUE(home.has_value()) << seed;
        const ivec2 spawn(0, 0);
        for (const game::StructureInfo& s : w.structures->structuresIn(w.g, ivec3(-48, -600, -48), ivec3(48, 200, 48))) {
            const bool onColumn = s.lo.x <= spawn.x + 1 && s.hi.x >= spawn.x - 1 && s.lo.z <= spawn.y + 1 && s.hi.z >= spawn.y - 1;
            EXPECT_FALSE(onColumn && s.kind == game::StructureKind::Catacomb)
                << "seed " << seed << ": catacomb " << s.lo.x << "," << s.lo.z << " .. " << s.hi.x << "," << s.hi.z;
            for (ivec3 at : s.kind == game::StructureKind::Catacomb ? s.spawners : std::vector<ivec3>{}) {
                const f32 d = glm::length(vec2(static_cast<f32>(at.x - spawn.x), static_cast<f32>(at.z - spawn.y)));
                EXPECT_GT(d, 17.0f) << "seed " << seed << ": spawner at " << at.x << "," << at.y << "," << at.z;
            }
        }
    }
}

// The catacomb (bent or straight) is one walkable space from the gate to the
// hall's spawner: the corridor's end used to be walled off from the hall.
TEST(PlaytestFixes, CatacombHallOpensOffItsCorridor) {
    for (u64 seed : {1ull, 0xC0FFEEull}) {
        TownWorld w(seed);
        std::vector<game::StructureInfo> cats;
        for (game::StructureInfo& s : w.structures->structuresIn(w.g, ivec3(-200, -100, -200), ivec3(200, 200, 200)))
            if (s.kind == game::StructureKind::Catacomb)
                cats.push_back(std::move(s));
        ASSERT_FALSE(cats.empty()) << seed;
        const game::StructureInfo& c = cats.front();
        ASSERT_EQ(c.spawners.size(), 1u);
        std::map<std::tuple<i32, i32, i32>, world::ChunkData> chunks;
        auto at = [&](ivec3 v) {
            const world::ChunkCoord cc = world::chunkOf(v);
            auto key = std::tuple(cc.v.x, cc.v.y, cc.v.z);
            auto it = chunks.find(key);
            if (it == chunks.end())
                it = chunks.emplace(key, w.g.generate(cc)).first;
            return it->second.get(v - cc.origin());
        };
        // Flood the air at foot height (gate.y - 1) from beside the gate.
        const i32 y = c.origin.y - 1;
        std::vector<ivec3> todo, seen;
        for (ivec3 n : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
            if (at(c.origin + n + ivec3(0, -1, 0)) == world::kAir)
                todo.push_back(c.origin + n + ivec3(0, -1, 0));
        ASSERT_FALSE(todo.empty()) << seed;
        bool reached = false;
        while (!todo.empty() && !reached) {
            const ivec3 v = todo.back();
            todo.pop_back();
            if (std::find(seen.begin(), seen.end(), v) != seen.end())
                continue;
            seen.push_back(v);
            for (ivec3 n : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) {
                const ivec3 m = v + n;
                if (m == ivec3(c.spawners.front().x, y, c.spawners.front().z))
                    reached = true;
                if (m.x < c.lo.x || m.x > c.hi.x || m.z < c.lo.z || m.z > c.hi.z)
                    continue;
                if (at(m) == world::kAir)
                    todo.push_back(m);
            }
        }
        EXPECT_TRUE(reached) << "seed " << seed << ": the hall cannot be walked into from the gate";
    }
}

// ---- a dry way down through hell -----------------------------------------------

// Hell's lava seas fill each circle's lowest fifth wherever its caverns open,
// and cave lava pools flooded caves right down onto the hell crust. A shaft
// dug straight down from spawn (or from any point of the 64 m grid through
// it) now meets no lava from the surface to the abyss floor.
TEST(PlaytestFixes, ShaftFromSpawnToTheAbyssIsDry) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    const world::BlockId lava = r.find("lava").value_or(world::kInvalidBlock);
    ASSERT_NE(lava, world::kInvalidBlock);
    for (u64 seed : {1ull, 0xC0FFEEull}) {
        worldgen::Generator g(r, worldgen::Seed{seed});
        const i32 bottom = g.params().hellStart - 9 * g.params().hellCircleThickness;
        for (ivec2 shaft : {ivec2(0, 0), ivec2(64, -128)}) {
            u32 lavaInShaft = 0, lavaNearby = 0;
            for (i32 cy = world::chunkOf(ivec3(0, bottom, 0)).v.y; cy <= 0; ++cy) {
                for (ivec2 c : {ivec2(shaft.x - 2, shaft.y - 2), ivec2(shaft.x + 2, shaft.y + 2)}) {
                    const world::ChunkCoord cc = world::chunkOf(ivec3(c.x, cy * world::kChunkSize, c.y));
                    const world::ChunkData chunk = g.generate(cc);
                    for (i32 ly = 0; ly < world::kChunkSize; ++ly)
                        for (i32 lz = 0; lz < world::kChunkSize; ++lz)
                            for (i32 lx = 0; lx < world::kChunkSize; ++lx) {
                                if (chunk.get(ivec3(lx, ly, lz)) != lava)
                                    continue;
                                const ivec3 v = cc.origin() + ivec3(lx, ly, lz);
                                const i32 dx = v.x - shaft.x, dz = v.z - shaft.y;
                                if (std::abs(dx) <= 2 && std::abs(dz) <= 2)
                                    ++lavaInShaft;
                                else
                                    ++lavaNearby;
                            }
                }
            }
            EXPECT_EQ(lavaInShaft, 0u) << "seed " << seed << " shaft " << shaft.x << "," << shaft.y;
            EXPECT_GT(lavaNearby, 0u) << "seed " << seed << ": hell still has its lava seas";
        }
    }
}

// ---- death in lava -------------------------------------------------------------

namespace {

// A 5 x 5 lava pit, 3 deep, east of the origin of a flat world.
class LavaPit final : public worldgen::FeaturePass {
public:
    explicit LavaPit(world::BlockId lava) : m_lava(lava) {}
    void apply(const worldgen::Generator& g, world::ChunkCoord c, world::ChunkData& chunk) const override {
        const i32 h = g.surfaceHeight(0, 0);
        for (i32 y = h - 2; y <= h; ++y)
            for (i32 z = -2; z <= 2; ++z)
                for (i32 x = 6; x <= 10; ++x)
                    if (world::chunkOf(ivec3(x, y, z)) == c)
                        chunk.set(ivec3(x, y, z) - c.origin(), m_lava);
    }

private:
    world::BlockId m_lava;
};

} // namespace

// Dying in lava used to spill everything into the lava, where it sank out of
// reach until it despawned. Now it spills on the last solid ground the player
// stood on, at the pit's edge.
TEST(PlaytestFixes, DeathInLavaDropsOnTheLastSafeGround) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    auto content = game::loadGameContent(r, DC_CONTENT_FILE);
    ASSERT_NE(content, nullptr);
    sim::SimConfig c;
    c.checkBreakTime = false;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.biomes = false;
    c.generator.lakeDensity = 0.0f;
    c.generator.lavaPoolDensity = 0.0f;
    c.spawnCreatures = false;
    c.content = content;
    c.featurePasses.push_back(std::make_shared<LavaPit>(*r.find("lava")));
    sim::Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    u32 seq = 0;
    auto run = [&](u32 ticks) {
        for (u32 i = 0; i < ticks; ++i) {
            net::PlayerCommand cmd;
            cmd.player = p;
            cmd.sequence = ++seq;
            sim.tick(std::span(&cmd, 1));
        }
    };
    run(30); // stands on the ground at spawn
    const vec3 safe = sim.player(p)->move.position;
    ASSERT_TRUE(sim.player(p)->move.onGround);
    sim.give(p, {*content->items.find("cobblestone"), 20, 0});
    const i32 h = sim.generator().surfaceHeight(0, 0);
    sim.teleport(p, vec3(8.5f, static_cast<f32>(h - 2), 0.5f));
    const u32 deaths = sim.player(p)->deaths;
    for (u32 i = 0; i < 30 * 60 && sim.player(p)->deaths == deaths; ++i)
        run(1);
    ASSERT_GT(sim.player(p)->deaths, deaths) << "lava should kill";
    const std::vector<sim::Sim::DroppedItem> drops = sim.droppedItems();
    ASSERT_FALSE(drops.empty());
    for (const sim::Sim::DroppedItem& d : drops) {
        EXPECT_LT(glm::distance(vec2(d.position.x, d.position.z), vec2(safe.x, safe.z)), 1.5f);
        EXPECT_GT(d.position.y, static_cast<f32>(h)); // on the ground, not in the pit
    }
}

// ---- the lair is lit -----------------------------------------------------------

// The Hollow King's hall was nearly pitch black: eight pillar lanterns 18 m
// out light a 60 m hall only near themselves. Every spot of the floor a
// player can stand on now has block light of at least 6 at head height (most of it 8 or more).
TEST(PlaytestFixes, LairFloorIsLit) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    auto hell = std::make_shared<game::HellPass>(r);
    worldgen::Generator g(r, worldgen::Seed{0xC0FFEEull});
    g.addFeaturePass(hell);
    const sim::BossLair lair = hell->lair(g.params());
    const i32 A = lair.centre.y;
    world::World w(r);
    const ivec3 c0 = world::chunkOf(ivec3(-34, A - 1, -34)).v, c1 = world::chunkOf(ivec3(34, A + 18, 34)).v;
    for (i32 y = c0.y - 1; y <= c1.y + 1; ++y)
        for (i32 z = c0.z - 1; z <= c1.z + 1; ++z)
            for (i32 x = c0.x - 1; x <= c1.x + 1; ++x)
                w.insertChunk(world::ChunkCoord{ivec3(x, y, z)}, g.generate(world::ChunkCoord{ivec3(x, y, z)}));
    std::map<std::tuple<i32, i32, i32>, std::vector<u8>> light;
    auto blockLight = [&](ivec3 v) {
        const world::ChunkCoord cc = world::chunkOf(v);
        auto key = std::tuple(cc.v.x, cc.v.y, cc.v.z);
        auto it = light.find(key);
        if (it == light.end()) {
            std::vector<u8> out;
            world::computeNeighborhoodLight(world::gatherLightRegion(w, cc), r, out);
            it = light.emplace(key, std::move(out)).first;
        }
        const ivec3 l = v - cc.origin();
        return world::blockLightOf(it->second[world::ChunkNeighborhood::index(l.x, l.y, l.z)]);
    };
    u32 spots = 0, dark = 0;
    std::string where;
    const i32 R = static_cast<i32>(lair.radius);
    for (i32 z = -R; z <= R; ++z)
        for (i32 x = -R; x <= R; ++x) {
            const ivec3 head(x, A + 2, z);
            if (!r.isSolid(w.getBlock(ivec3(x, A, z))) || w.getBlock(head) != world::kAir ||
                w.getBlock(head - ivec3(0, 1, 0)) != world::kAir)
                continue; // not a place to stand
            ++spots;
            if (blockLight(head) < 6) {
                if (++dark <= 5)
                    where += " (" + std::to_string(x) + "," + std::to_string(z) + ")=" + std::to_string(blockLight(head));
            }
        }
    EXPECT_GT(spots, 1000u);
    EXPECT_EQ(dark, 0u) << dark << " of " << spots << " floor spots darker than 6:" << where;
}

// ---- shields stop the Hollow King's fireballs ----------------------------------------

TEST(PlaytestFixes, RaisedShieldStopsFireballs) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    auto content = game::loadGameContent(r, DC_CONTENT_FILE);
    ASSERT_NE(content, nullptr);
    sim::SimConfig c;
    c.checkBreakTime = false;
    c.viewRadiusChunks = 2;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    c.generator.biomes = false;
    c.spawnCreatures = false;
    c.content = content;
    c.boss.fireballDamage = 3;
    {
        sim::Sim probe(r, c);
        const net::PlayerId q = probe.addPlayer("probe");
        probe.tick({});
        sim::BossLair lair;
        lair.centre = ivec3(glm::floor(probe.player(q)->move.position)) - ivec3(0, 1, 0) + ivec3(0, 0, -12);
        c.bossLair = lair; // in front: the player looks down -Z
    }
    sim::Sim sim(r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    sim.give(p, {*content->items.find("shield"), 1, 0});
    u32 seq = 0;
    auto send = [&](net::InventoryRequest inv = {}, bool use = false) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = ++seq;
        cmd.inventory = inv;
        cmd.selectedSlot = 8; // an empty hand
        cmd.use = use;
        sim.tick(std::span(&cmd, 1));
    };
    send();
    u32 shieldSlot = items::kTotalSlots;
    for (u32 i = 0; i < items::kTotalSlots; ++i)
        if (sim.player(p)->inventory.slot(i).item == *content->items.find("shield"))
            shieldSlot = i;
    ASSERT_LT(shieldSlot, items::kTotalSlots);
    send({net::InventoryOp::MoveSlot, 0, 1, static_cast<u8>(shieldSlot), static_cast<u8>(items::kOffhandSlot)});
    ASSERT_EQ(sim.player(p)->inventory.offhand().item, *content->items.find("shield"));
    bool flew = false;
    for (u32 i = 0; i < 30 * 3; ++i) {
        send({}, true);
        flew |= sim.bossStatus().fireballs > 0;
    }
    EXPECT_TRUE(flew);
    EXPECT_EQ(sim.player(p)->deaths, 0u);
    EXPECT_EQ(sim.player(p)->health, sim.player(p)->maxHealth);
    EXPECT_GT(sim.player(p)->inventory.offhand().wear, 0u); // the shield took the hits
}

// ---- dirt paths break into dirt --------------------------------------------------

TEST(PlaytestFixes, DirtPathDropsDirt) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    auto content = game::loadGameContent(r, DC_CONTENT_FILE);
    ASSERT_NE(content, nullptr);
    const world::BlockId path = r.find("dirt_path").value_or(world::kInvalidBlock);
    ASSERT_NE(path, world::kInvalidBlock);
    const std::vector<items::ItemStack> drops = items::harvestDrops(*content, path, {}, 1);
    ASSERT_EQ(drops.size(), 1u);
    EXPECT_EQ(drops[0].item, *content->items.find("dirt"));
}
