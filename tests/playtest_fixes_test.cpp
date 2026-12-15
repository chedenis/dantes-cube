// Fixes from the end-to-end playtest (2026-12-15): content file hygiene,
// meat drops, a safe shaft down from spawn, dry routes through hell's lava,
// death drops out of lava, and the small issues.

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/items/content.hpp"
#include "item_content.hpp"
#include "structures/structures.hpp"
#include "towns/towns.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <algorithm>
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
