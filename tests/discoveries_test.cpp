// Discoverable areas (docs/discoveries.md): game::DiscoveryPass plans thirteen
// rare colourful places from the surface to hell, and game::DiscoveryWatcher
// announces them and applies the hell areas' hazards.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>

#include "blocks.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/chunk.hpp"
#include "discoveries.hpp"
#include "item_content.hpp"
#include "structures.hpp"
#include "towns.hpp"

using namespace dc;
using game::DiscoveryKind;

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    world::BlockId block(const char* name) const { return r.find(name).value_or(world::kInvalidBlock); }
};

constexpr worldgen::Seed kSeed{1};

struct Worldgen {
    Game game;
    std::shared_ptr<game::TownPass> towns = std::make_shared<game::TownPass>(game.r);
    std::shared_ptr<game::StructurePass> structures = std::make_shared<game::StructurePass>(game.r, towns);
    std::shared_ptr<game::DiscoveryPass> discoveries = std::make_shared<game::DiscoveryPass>(game.r, towns, structures);
    worldgen::Generator g{game.r, kSeed};
    explicit Worldgen(bool withPass = true) {
        if (withPass)
            g.addFeaturePass(discoveries);
    }

    // Box to search per depth band.
    std::pair<ivec3, ivec3> band(DiscoveryKind k, i32 reach) const {
        const worldgen::GeneratorParams& gp = g.params();
        i32 y0 = gp.seaLevel - 40, y1 = g.maxSurfaceHeight() + 16;
        if (k >= DiscoveryKind::GeodePocket && k <= DiscoveryKind::CrystalIceCave)
            y0 = gp.deepStart, y1 = gp.seaLevel;
        else if (k >= DiscoveryKind::VerdigrisVault && k <= DiscoveryKind::BoneOrchard)
            y0 = gp.hellStart, y1 = gp.deepStart;
        else if (k >= DiscoveryKind::ObsidianGlassworks)
            y0 = gp.hellStart - 9 * gp.hellCircleThickness, y1 = gp.hellStart;
        return {ivec3(-reach, y0, -reach), ivec3(reach, y1, reach)};
    }
    std::optional<game::DiscoveryInfo> nearest(DiscoveryKind k, i32 reach = 3000) const {
        const auto [lo, hi] = band(k, reach);
        std::optional<game::DiscoveryInfo> best;
        i64 bestD = 0;
        for (game::DiscoveryInfo& d : discoveries->areasIn(g, lo, hi)) {
            if (d.kind != k)
                continue;
            const i64 dd = i64(d.centre.x) * d.centre.x + i64(d.centre.z) * d.centre.z;
            if (!best || dd < bestD) {
                best = d;
                bestD = dd;
            }
        }
        return best;
    }
    // Every block of the area's bounds, generated.
    std::map<world::BlockId, u32> census(const game::DiscoveryInfo& a) const {
        std::map<world::BlockId, u32> n;
        const world::ChunkCoord c0 = world::chunkOf(a.lo), c1 = world::chunkOf(a.hi);
        for (i32 y = c0.v.y; y <= c1.v.y; ++y)
            for (i32 z = c0.v.z; z <= c1.v.z; ++z)
                for (i32 x = c0.v.x; x <= c1.v.x; ++x) {
                    const world::ChunkCoord c(x, y, z);
                    const world::ChunkData d = g.generate(c);
                    for (i32 ly = 0; ly < world::kChunkSize; ++ly)
                        for (i32 lz = 0; lz < world::kChunkSize; ++lz)
                            for (i32 lx = 0; lx < world::kChunkSize; ++lx) {
                                const ivec3 v = c.origin() + ivec3(lx, ly, lz);
                                if (glm::all(glm::greaterThanEqual(v, a.lo)) && glm::all(glm::lessThanEqual(v, a.hi)))
                                    ++n[d.get(ivec3(lx, ly, lz))];
                            }
                }
        return n;
    }
    world::BlockId at(ivec3 v) const {
        const world::ChunkCoord c = world::chunkOf(v);
        return g.generate(c).get(v - c.origin());
    }
};

// The blocks each area must show (at least `min` of each).
struct Signature {
    DiscoveryKind kind;
    std::vector<const char*> blocks;
    u32 min;
};

const std::vector<Signature> kSignatures{
    {DiscoveryKind::CandyMeadow, {"candy_grass", "mint_grass", "candy_mushroom_block", "mushroom_stem", "sugar_crystal"}, 4},
    {DiscoveryKind::PaintedMesa, {"lavender_terracotta", "white_terracotta", "orange_terracotta", "turquoise_terracotta", "water"}, 4},
    {DiscoveryKind::AutumnHollow, {"autumn_red_leaves", "autumn_gold_leaves", "autumn_copper_leaves", "leaf_litter"}, 4},
    {DiscoveryKind::GlassDunes, {"sunset_sand", "rose_glass"}, 4},
    {DiscoveryKind::RainbowFalls, {"travertine", "travertine_aqua", "travertine_yellow", "water"}, 4},
    {DiscoveryKind::GeodePocket, {"calcite"}, 10},
    {DiscoveryKind::GlowshroomGrotto, {"glow_mycelium", "glowshroom_blue", "glowshroom_magenta", "mushroom_stem"}, 4},
    {DiscoveryKind::CrystalIceCave, {"packed_ice", "bubble_ice", "icicle"}, 4},
    {DiscoveryKind::VerdigrisVault, {"verdigris_bricks", "cut_verdigris", "verdigris_block", "jade_ore", "copper_lantern", "chest"}, 1},
    {DiscoveryKind::InkGarden, {"inkstone", "ink_vine", "ink_pool"}, 4},
    {DiscoveryKind::BoneOrchard, {"ash", "bone", "glow_moss"}, 4},
    {DiscoveryKind::ObsidianGlassworks, {"obsidian_glass", "molten_glass"}, 4},
    {DiscoveryKind::SulfurFlats, {"sulfur_crust", "sulfur_vent"}, 4},
};

} // namespace

TEST(DiscoveryBlocks, RegisteredLastAndObtainable) {
    Game g;
    // Newest blocks go last: nothing registered after the discovery blocks.
    EXPECT_EQ(g.b.discovery.sulfurVent, static_cast<world::BlockId>(g.r.size() - 1));
    EXPECT_GT(g.b.discovery.candyGrass, g.b.trading.cartographyTable);
    auto content = game::loadGameContent(g.r, DC_CONTENT_FILE);
    ASSERT_TRUE(content);
    for (const char* name : {"candy_grass", "sugar_crystal", "amethyst_cluster", "molten_glass", "ink_vine", "leaf_litter"})
        EXPECT_TRUE(content->items.find(name).has_value()) << name;
    // Glowing things glow; the deep ones are dark but for what they light.
    EXPECT_GT(g.r.info(g.b.discovery.glowshroomBlue).lightEmission, 0);
    EXPECT_GT(g.r.info(g.b.discovery.inkVine).lightEmission, 0);
    EXPECT_GT(g.r.info(g.b.discovery.sulfurVent).lightEmission, 0);
    EXPECT_EQ(g.r.info(g.b.discovery.inkstone).lightEmission, 0);
}

TEST(DiscoveryKinds, NamesRoundTrip) {
    for (usize i = 0; i < game::kDiscoveryKindCount; ++i) {
        const auto k = static_cast<DiscoveryKind>(i);
        EXPECT_EQ(game::parseDiscoveryKind(game::toString(k)), k);
        EXPECT_FALSE(game::displayName(k).empty());
    }
    EXPECT_FALSE(game::parseDiscoveryKind("candyland").has_value());
}

TEST(DiscoveryPass, EveryKindExistsAndIsRare) {
    Worldgen w(false);
    std::array<u32, game::kDiscoveryKindCount> counts{};
    const worldgen::GeneratorParams& gp = w.g.params();
    for (const game::DiscoveryInfo& d : w.discoveries->areasIn(
             w.g, ivec3(-2000, gp.hellStart - 9 * gp.hellCircleThickness, -2000), ivec3(2000, w.g.maxSurfaceHeight() + 16, 2000)))
        ++counts[static_cast<usize>(d.kind)];
    u32 surface = 0;
    for (usize i = 0; i < counts.size(); ++i) {
        EXPECT_GT(counts[i], 0u) << game::toString(static_cast<DiscoveryKind>(i));
        if (i <= static_cast<usize>(DiscoveryKind::RainbowFalls))
            surface += counts[i];
    }
    // Rare: a handful of surface areas in 16 km^2, not one on every hill.
    EXPECT_LE(surface, 60u);
    EXPECT_LE(counts[static_cast<usize>(DiscoveryKind::VerdigrisVault)], 80u);
}

TEST(DiscoveryPass, NothingNearSpawn) {
    Worldgen w(false);
    for (const game::DiscoveryInfo& d : w.discoveries->areasIn(w.g, ivec3(-200, -20, -200), ivec3(200, 120, 200)))
        EXPECT_GT(std::abs(d.centre.x) + std::abs(d.centre.z), 100) << game::toString(d.kind);
}

TEST(DiscoveryPass, EachAreaShowsItsBlocks) {
    Worldgen w;
    for (const Signature& s : kSignatures) {
        const std::optional<game::DiscoveryInfo> a = w.nearest(s.kind);
        ASSERT_TRUE(a) << game::toString(s.kind);
        const std::map<world::BlockId, u32> n = w.census(*a);
        for (const char* name : s.blocks) {
            const world::BlockId b = w.game.block(name);
            ASSERT_NE(b, world::kInvalidBlock) << name;
            const auto it = n.find(b);
            EXPECT_GE(it == n.end() ? 0u : it->second, s.min) << game::toString(s.kind) << ": " << name;
        }
    }
}

TEST(DiscoveryPass, GeodesHaveCrystalsInside) {
    Worldgen w;
    const std::optional<game::DiscoveryInfo> a = w.nearest(DiscoveryKind::GeodePocket);
    ASSERT_TRUE(a);
    const std::map<world::BlockId, u32> n = w.census(*a);
    u32 crystal = 0, clusters = 0;
    for (const char* name : {"amethyst_block", "citrine_block", "rose_quartz_block"})
        if (auto it = n.find(w.game.block(name)); it != n.end())
            crystal += it->second;
    for (const char* name : {"amethyst_cluster", "citrine_cluster", "rose_quartz_cluster"})
        if (auto it = n.find(w.game.block(name)); it != n.end())
            clusters += it->second;
    EXPECT_GE(crystal, 20u);
    EXPECT_GE(clusters, 3u);
    EXPECT_EQ(w.at(a->centre), world::kAir); // hollow
}

TEST(DiscoveryPass, SameBlocksWhicheverChunkComesFirst) {
    Worldgen w;
    const std::optional<game::DiscoveryInfo> a = w.nearest(DiscoveryKind::CandyMeadow);
    ASSERT_TRUE(a);
    // A second pass and generator (fresh caches), chunks in the opposite order.
    Worldgen other;
    const world::ChunkCoord c0 = world::chunkOf(a->lo), c1 = world::chunkOf(a->hi);
    std::vector<world::ChunkCoord> coords;
    for (i32 y = c0.v.y; y <= c1.v.y; ++y)
        for (i32 z = c0.v.z; z <= c1.v.z; ++z)
            for (i32 x = c0.v.x; x <= c1.v.x; ++x)
                coords.emplace_back(x, y, z);
    std::vector<std::vector<std::byte>> first;
    for (const world::ChunkCoord& c : coords)
        first.push_back(world::encodeChunk(w.g.generate(c)));
    for (usize i = coords.size(); i-- > 0;)
        EXPECT_EQ(world::encodeChunk(other.g.generate(coords[i])), first[i]);
}

TEST(DiscoveryPass, VaultChestIsListedForLoot) {
    Worldgen w;
    const std::optional<game::DiscoveryInfo> a = w.nearest(DiscoveryKind::VerdigrisVault);
    ASSERT_TRUE(a);
    ASSERT_EQ(a->chests.size(), 1u);
    EXPECT_EQ(a->chests[0].loot, "verdigris_chest");
    EXPECT_EQ(w.at(a->chests[0].voxel), w.game.block("chest"));
    std::vector<sim::GeneratedChest> chests;
    w.discoveries->chestsInChunk(w.g, world::chunkOf(a->chests[0].voxel), chests);
    ASSERT_EQ(chests.size(), 1u);
    EXPECT_EQ(chests[0].voxel, a->chests[0].voxel);
}

TEST(DiscoveryPass, AreaAtFindsTheArea) {
    Worldgen w(false);
    for (DiscoveryKind k : {DiscoveryKind::CandyMeadow, DiscoveryKind::GlowshroomGrotto, DiscoveryKind::SulfurFlats}) {
        const std::optional<game::DiscoveryInfo> a = w.nearest(k);
        ASSERT_TRUE(a);
        const std::optional<game::DiscoveryInfo> here = w.discoveries->areaAt(w.g, a->centre + ivec3(1, 1, 1));
        ASSERT_TRUE(here) << game::toString(k);
        EXPECT_EQ(here->kind, k);
        EXPECT_FALSE(w.discoveries->areaAt(w.g, a->centre + ivec3(a->radius + 20, 1, 0)).has_value());
    }
}

TEST(DiscoveryPass, TreesKeepOffSurfaceAreas) {
    Worldgen w(false);
    const std::optional<game::DiscoveryInfo> a = w.nearest(DiscoveryKind::CandyMeadow);
    ASSERT_TRUE(a);
    const game::ReservedGround reserved = game::worldReservedGround(w.towns, w.structures, w.discoveries);
    const std::vector<ivec3> discs = reserved(w.g, ivec2(a->centre.x, a->centre.z), ivec2(a->centre.x, a->centre.z));
    EXPECT_TRUE(std::any_of(discs.begin(), discs.end(), [&](ivec3 d) {
        return d.x == a->centre.x && d.y == a->centre.z && d.z >= a->radius;
    }));
}

// ---- the watcher ------------------------------------------------------------------

namespace {

struct Visit {
    Game g;
    std::shared_ptr<const items::Content> content = game::loadGameContent(g.r, DC_CONTENT_FILE);
    std::shared_ptr<game::DiscoveryPass> pass = std::make_shared<game::DiscoveryPass>(g.r);
    std::unique_ptr<sim::Sim> sim;
    std::unique_ptr<game::DiscoveryWatcher> watcher;
    net::PlayerId p = net::kInvalidPlayer;
    u32 seq = 0;

    Visit() {
        sim::SimConfig c;
        c.seed = kSeed;
        c.viewRadiusChunks = 1;
        c.spawnCreatures = false;
        c.content = content;
        c.featurePasses.push_back(pass);
        sim = std::make_unique<sim::Sim>(g.r, c);
        watcher = std::make_unique<game::DiscoveryWatcher>(pass, g.r);
        p = sim->addPlayer("Dante");
    }
    void step(u32 ticks = 1) {
        for (u32 i = 0; i < ticks; ++i) {
            net::PlayerCommand cmd;
            cmd.player = p;
            cmd.sequence = ++seq;
            sim->tick(std::span(&cmd, 1));
        }
    }
    // Stand on the floor of the nearest area of this kind (near a block of `near`, if given).
    std::optional<game::DiscoveryInfo> goTo(DiscoveryKind k, world::BlockId near = world::kInvalidBlock) {
        const worldgen::Generator& gen = sim->generator();
        const worldgen::GeneratorParams& gp = gen.params();
        const ivec3 lo(-1500, gp.hellStart - 8 * gp.hellCircleThickness, -1500), hi(1500, gp.hellStart, 1500);
        std::optional<game::DiscoveryInfo> a;
        for (const game::DiscoveryInfo& d : pass->areasIn(gen, lo, hi))
            if (d.kind == k) {
                a = d;
                break;
            }
        if (!a)
            return a;
        ivec3 stand = a->centre + ivec3(0, 1, 0);
        if (near != world::kInvalidBlock) {
            // Find the block in the generated floor around the centre.
            for (i32 r = 0; r < a->radius && stand == a->centre + ivec3(0, 1, 0); ++r)
                for (i32 dz = -r; dz <= r; ++dz)
                    for (i32 dx = -r; dx <= r; ++dx) {
                        for (i32 dy = 0; dy <= 3; ++dy) {
                            const ivec3 v = a->centre + ivec3(dx, dy, dz);
                            const world::ChunkCoord c = world::chunkOf(v);
                            if (gen.generate(c).get(v - c.origin()) == near) {
                                stand = v + ivec3(2, 1, 0);
                                dz = dx = r + 1;
                                break;
                            }
                        }
                    }
        }
        sim->teleport(p, vec3(stand) + vec3(0.5f, 0.0f, 0.5f));
        step(3);
        return a;
    }
    std::vector<std::string> messages(f32 seconds) {
        std::vector<std::string> out;
        for (u32 i = 0; i < static_cast<u32>(seconds * 30.0f); ++i) {
            net::PlayerCommand cmd;
            cmd.player = p;
            cmd.sequence = ++seq;
            const sim::TickResult r = sim->tick(std::span(&cmd, 1));
            for (const net::ChatMessage& m : r.chat)
                out.push_back(m.text);
            watcher->update(*sim, 1.0f / 30.0f);
        }
        // Messages queued by the watcher after the last tick come with the next one.
        const sim::TickResult r = sim->tick({});
        for (const net::ChatMessage& m : r.chat)
            out.push_back(m.text);
        return out;
    }
};

bool anyContains(const std::vector<std::string>& v, std::string_view s) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& m) { return m.find(s) != std::string::npos; });
}

} // namespace

TEST(DiscoveryWatcher, AnnouncesAnAreaOnce) {
    Visit v;
    ASSERT_TRUE(v.goTo(DiscoveryKind::SulfurFlats));
    const std::vector<std::string> first = v.messages(2.5f);
    EXPECT_TRUE(anyContains(first, "You found the Sulfur Flats!"));
    EXPECT_FALSE(anyContains(v.messages(2.5f), "You found"));
}

TEST(DiscoveryWatcher, SulfurFumesPoisonUnlessWaterBreathing) {
    Visit v;
    ASSERT_TRUE(v.goTo(DiscoveryKind::SulfurFlats, v.g.b.discovery.sulfurVent));
    const net::EntityId e = v.sim->player(v.p)->entity;
    const std::vector<std::string> msgs = v.messages(2.5f);
    EXPECT_TRUE(anyContains(msgs, "sulfur fumes"));
    ASSERT_NE(v.sim->effects(e), nullptr);
    EXPECT_TRUE(v.sim->effects(e)->has(items::EffectType::Poison));

    Visit w;
    ASSERT_TRUE(w.goTo(DiscoveryKind::SulfurFlats, w.g.b.discovery.sulfurVent));
    const net::EntityId we = w.sim->player(w.p)->entity;
    w.sim->applyEffect(we, {items::EffectType::WaterBreathing, 0, 120.0f, 1.0f});
    EXPECT_FALSE(anyContains(w.messages(2.5f), "sulfur fumes"));
    EXPECT_FALSE(w.sim->effects(we)->has(items::EffectType::Poison));
}
