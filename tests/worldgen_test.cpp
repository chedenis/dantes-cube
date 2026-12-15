#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <thread>
#include <utility>
#include <vector>

#include "dc/worldgen/generator.hpp"

using namespace dc;
using namespace dc::worldgen;

namespace {

struct Blocks {
    world::BlockRegistry registry;
    world::CoreBlocks core;
    WorldgenBlocks extra;
    Blocks() {
        core = world::registerCoreBlocks(registry);
        extra = registerWorldgenBlocks(registry);
    }
};

// The later ores are game content (registered after every other block); the
// generator only looks them up by name. Adds them like game content does.
void addLaterOres(Blocks& b) {
    b.extra.copperOre = b.registry.add(world::BlockDesc::uniform("copper_ore", "copper_ore"));
    b.extra.azuriteOre = b.registry.add(world::BlockDesc::uniform("azurite_ore", "azurite_ore"));
    b.extra.jadeOre = b.registry.add(world::BlockDesc::uniform("jade_ore", "jade_ore"));
}

u64 fnv1a(const std::vector<std::byte>& bytes, u64 h = 0xcbf29ce484222325ull) {
    for (std::byte b : bytes)
        h = (h ^ static_cast<u64>(b)) * 0x100000001b3ull;
    return h;
}

// Block ids in localIndex order, little-endian: independent of the chunk storage/encoding format.
std::vector<std::byte> denseBytes(const world::ChunkData& c) {
    std::vector<world::BlockId> ids(world::kChunkVolume);
    c.copyTo(ids);
    std::vector<std::byte> out;
    out.reserve(ids.size() * 2);
    for (world::BlockId id : ids) {
        out.push_back(static_cast<std::byte>(id & 0xFF));
        out.push_back(static_cast<std::byte>(id >> 8));
    }
    return out;
}

// Counts of each block id in a chunk.
std::vector<u32> histogram(const world::ChunkData& c, usize ids) {
    std::vector<u32> n(ids, 0);
    for (u32 i = 0; i < world::kChunkVolume; ++i)
        ++n[c.get(i)];
    return n;
}

} // namespace

TEST(Generator, IsDeterministic) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Generator a(r, Seed{42});
    Generator b(r, Seed{42});
    for (world::ChunkCoord c : {world::ChunkCoord(0, -1, 0), world::ChunkCoord(3, -20, -7), world::ChunkCoord(0, 4, 0)})
        EXPECT_EQ(world::encodeChunk(a.generate(c)), world::encodeChunk(b.generate(c)));
}

TEST(Generator, DifferentSeedsDiffer) {
    Blocks b;
    Generator a(b.registry, Seed{1});
    Generator c(b.registry, Seed{2});
    EXPECT_NE(world::encodeChunk(a.generate({0, -1, 0})), world::encodeChunk(c.generate({0, -1, 0})));
}

// Golden values: generation must be bit-identical on every platform, compiler
// and SIMD level (server and clients both generate). If this fails after an
// intentional change to generation, update the constant in the same PR and say
// so: it changes every existing world.
// 2026-12-15 (playtest fixes): dry descent shafts through hell's lava and no
// cave lava pools on the hell crust changed both values.
TEST(Generator, MatchesGoldenHash) {
    Blocks b;
    Generator g(b.registry, Seed{0xD47E5C0BEull});
    u64 h = 0xcbf29ce484222325ull;
    for (world::ChunkCoord c : {world::ChunkCoord(0, 0, 0), world::ChunkCoord(0, -1, 0), world::ChunkCoord(-5, -1, 9),
                                world::ChunkCoord(2, -3, -2), world::ChunkCoord(1, -8, 1), world::ChunkCoord(-3, -17, 4),
                                world::ChunkCoord(7, -30, -7), world::ChunkCoord(-1000, -200, 1000)})
        h = fnv1a(denseBytes(g.generate(c)), h);
    EXPECT_EQ(h, 0x22d261febb65e4fcull) << std::hex << "actual 0x" << h;
}

// With biomes off, generation is exactly the single grassland of before the
// biomes PR (its golden value), so a biome bug can't hide in shared code.
TEST(Generator, BiomesOffMatchesPreBiomeGoldenHash) {
    Blocks b;
    GeneratorParams p;
    p.biomes = false;
    Generator g(b.registry, Seed{0xD47E5C0BEull}, p);
    u64 h = 0xcbf29ce484222325ull;
    for (world::ChunkCoord c : {world::ChunkCoord(0, 0, 0), world::ChunkCoord(0, -1, 0), world::ChunkCoord(-5, -1, 9),
                                world::ChunkCoord(2, -3, -2), world::ChunkCoord(1, -8, 1), world::ChunkCoord(-3, -17, 4),
                                world::ChunkCoord(7, -30, -7), world::ChunkCoord(-1000, -200, 1000)})
        h = fnv1a(denseBytes(g.generate(c)), h);
    EXPECT_EQ(h, 0x43a242a66f9ad494ull) << std::hex << "actual 0x" << h;
}

TEST(Generator, SkyIsAirAndUndergroundIsMostlySolid) {
    Blocks b;
    Generator g(b.registry, Seed{1});
    EXPECT_TRUE(g.generate({0, 10, 0}).isEmpty());
    EXPECT_TRUE(g.generate({5, 1, -3}).isEmpty()); // y 32..63 is above the highest hill (24)
    for (world::ChunkCoord c : {world::ChunkCoord(0, -3, 0), world::ChunkCoord(0, -10, 0), world::ChunkCoord(0, -100, 0)}) {
        const auto n = histogram(g.generate(c), b.registry.size());
        const u32 open = n[world::kAir] + n[b.extra.lava];
        EXPECT_LT(open, world::kChunkVolume * 7 / 10) << "chunk y " << c.v.y;
        EXPECT_GT(open, 0u) << "caves expected in chunk y " << c.v.y;
    }
    EXPECT_EQ(g.stratumAt(-100 * 32), Stratum::Hell);
    EXPECT_EQ(g.stratumAt(100), Stratum::Sky);
}

TEST(Generator, StrataUseTheirRock) {
    Blocks b;
    Generator g(b.registry, Seed{7});
    auto count = [&](i32 cy, world::BlockId id) {
        u32 total = 0;
        for (i32 x = 0; x < 4; ++x)
            total += histogram(g.generate({x, cy, 0}), b.registry.size())[id];
        return total;
    };
    EXPECT_GT(count(-2, b.core.stone), 0u);                     // y -64..-33: stone
    EXPECT_EQ(count(-2, b.extra.deepstone), 0u);
    EXPECT_GT(count(-8, b.extra.deepstone), 0u);                 // y -256..-225: deep
    EXPECT_EQ(count(-8, b.core.stone), 0u);
    EXPECT_GT(count(-18, b.extra.ash), 0u);                      // circle 1 (y -513..-608): ash
    EXPECT_GT(count(-21, b.core.hellrock), 0u);                  // circle 2: hellrock
    EXPECT_GT(count(-24, b.extra.brimstone), 0u);                // circle 3: brimstone
    EXPECT_GT(count(-19, b.extra.lava), 0u);                     // circle 1's lava lakes (y -608..-577)
}

TEST(Generator, CaveLavaPoolsOnlyWhenEnabled) {
    Blocks b;
    GeneratorParams p;
    p.lavaPoolDensity = 0.0f;
    Generator dry(b.registry, Seed{7}, p);
    Generator wet(b.registry, Seed{7});
    u32 dryLava = 0, wetLava = 0;
    for (i32 x = -6; x < 6; ++x)
        for (i32 z = -6; z < 6; ++z) {
            dryLava += histogram(dry.generate({x, -8, z}), b.registry.size())[b.extra.lava];
            wetLava += histogram(wet.generate({x, -8, z}), b.registry.size())[b.extra.lava];
        }
    EXPECT_EQ(dryLava, 0u); // without pools, lava only in hell
    EXPECT_GT(wetLava, 0u); // deep caves flood with lava here and there
}

TEST(Generator, SurfaceHeightMatchesGeneratedTerrain) {
    Blocks b;
    GeneratorParams p; // terrain only: no lakes, pools or sea life on top of it
    p.lakeDensity = p.lavaPoolDensity = p.seaweedDensity = p.coralDensity = 0.0f;
    Generator g(b.registry, Seed{99}, p);
    const world::ChunkCoord lo(-2, -1, 3), hi(-2, 0, 3);
    const auto c0 = g.generate(lo), c1 = g.generate(hi);
    for (i32 lz = 0; lz < world::kChunkSize; lz += 3) {
        for (i32 lx = 0; lx < world::kChunkSize; lx += 3) {
            const ivec3 o = lo.origin();
            const i32 h = g.surfaceHeight(o.x + lx, o.z + lz);
            ASSERT_GE(h, -32);
            ASSERT_LT(h, 32);
            auto at = [&](i32 y) { return y < 0 ? c0.get(ivec3{lx, y + 32, lz}) : c1.get(ivec3{lx, y, lz}); };
            if (h + 1 < 32) {
                const world::BlockId above = at(h + 1);
                EXPECT_TRUE(above == world::kAir || (above == b.extra.water && h < 0)) << "column " << lx << "," << lz;
            }
            const world::BlockId top = at(h);
            EXPECT_TRUE(top == b.core.grass || top == b.core.sand || top == world::kAir) << "column " << lx << "," << lz;
        }
    }
}

TEST(Generator, OresAppearInTheirDepthRanges) {
    Blocks b;
    Generator g(b.registry, Seed{3});
    std::vector<u32> shallow(b.registry.size()), deep(b.registry.size()), hell(b.registry.size());
    for (i32 x = 0; x < 6; ++x) {
        for (i32 z = 0; z < 2; ++z) {
            auto add = [&](std::vector<u32>& into, i32 cy) {
                const auto n = histogram(g.generate({x, cy, z}), b.registry.size());
                for (usize i = 0; i < n.size(); ++i)
                    into[i] += n[i];
            };
            add(shallow, -2);
            add(deep, -12);
            add(hell, -22);
        }
    }
    EXPECT_GT(shallow[b.extra.coalOre], 0u);
    EXPECT_GT(shallow[b.extra.ironOre], 0u);
    EXPECT_EQ(shallow[b.extra.garnetOre] + shallow[b.extra.hellfireOre], 0u);
    EXPECT_GT(deep[b.extra.goldOre], 0u);
    EXPECT_GT(deep[b.extra.garnetOre], 0u);
    EXPECT_EQ(deep[b.extra.coalOre] + deep[b.extra.hellfireOre], 0u);
    EXPECT_GT(hell[b.extra.hellfireOre], 0u);
    EXPECT_GT(hell[b.extra.goldOre], 0u); // nether-gold style veins in hell rock
    EXPECT_EQ(hell[b.extra.coalOre] + hell[b.extra.garnetOre] + hell[b.extra.ironOre], 0u);
}

// Ore rarity is matched to Minecraft (docs/gameplay-plan.md, "Ores"): each
// ore's share of the rock around it at its best height, measured over many
// chunks, lands near its target and the usual order holds:
// coal > iron > gold > garnet > hellfire.
TEST(Generator, OreRarityMatchesTheDesignTargets) {
    Blocks b;
    addLaterOres(b);
    Generator g(b.registry, Seed{11});
    const auto& x = b.extra;
    auto share = [&](i32 cy, world::BlockId ore) {
        u64 ores = 0, rock = 0;
        for (i32 cx = 0; cx < 8; ++cx) {
            for (i32 cz = 0; cz < 4; ++cz) {
                const auto n = histogram(g.generate({cx * 3, cy, cz * 5}), b.registry.size());
                for (world::BlockId id : {b.core.stone, x.deepstone, b.core.hellrock, x.ash, x.brimstone, x.bone,
                                          x.coalOre, x.ironOre, x.goldOre, x.garnetOre, x.hellfireOre, x.copperOre,
                                          x.azuriteOre, x.jadeOre})
                    rock += n[id];
                ores += n[ore];
            }
        }
        return rock == 0 ? 0.0 : static_cast<double>(ores) / static_cast<double>(rock);
    };
    const double coal = share(-1, x.coalOre);     // y -32..-1
    const double iron = share(-3, x.ironOre);     // y -96..-65 (peak -96)
    const double gold = share(-7, x.goldOre);     // y -224..-193 (peak -224)
    const double garnet = share(-16, x.garnetOre); // y -512..-481, just above hell
    const double brimstone = share(-20, x.brimstone);
    const double hellfire = share(-20, x.hellfireOre);
    const double copper = share(-1, x.copperOre);   // y -32..-1 (peak -32)
    const double azurite = share(-5, x.azuriteOre); // y -160..-129 (peak -160)
    std::printf("ore share: copper %.4f azurite %.5f\n", copper, azurite);
    std::printf("ore share: coal %.4f iron %.4f gold %.4f garnet %.5f brimstone %.4f hellfire %.5f\n", coal, iron,
                gold, garnet, brimstone, hellfire);
    EXPECT_GT(coal, iron);
    EXPECT_GT(iron, gold);
    EXPECT_GT(gold, garnet);
    EXPECT_GT(garnet, hellfire);
    EXPECT_GT(hellfire, 0.0);
    // Within a factor of two of the targets (coal ~0.7%, iron ~0.5%, gold ~0.16%, garnet ~0.08%, hellfire ~0.015%).
    EXPECT_NEAR(coal, 0.007, 0.0035);
    EXPECT_NEAR(iron, 0.005, 0.0025);
    EXPECT_NEAR(gold, 0.0016, 0.0008);
    EXPECT_NEAR(garnet, 0.0008, 0.0004);
    EXPECT_NEAR(brimstone, 0.004, 0.002);
    EXPECT_NEAR(hellfire, 0.00015, 0.0001);
    // Copper about as common as iron, azurite about as rare as garnet (Minecraft: copper ~ iron, lapis ~ diamond).
    EXPECT_NEAR(copper, 0.0045, 0.00225);
    EXPECT_NEAR(azurite, 0.0009, 0.00045);
    EXPECT_GT(copper, gold);
    EXPECT_GT(gold, azurite);
}

// Jade is the emerald: only in mountain stone above +40 m, always single blocks.
// Copper and azurite stay inside their bands, and none of the three exist
// without their block (a registry without them generates exactly as before).
TEST(Generator, LaterOresKeepToTheirBands) {
    Blocks b;
    addLaterOres(b);
    Generator g(b.registry, Seed{11});
    const auto& x = b.extra;
    u64 jade = 0, mountainStone = 0;
    i32 jadeMinY = 1 << 30;
    bool jadeTouchesJade = false;
    // Find mountain columns first (the spawn area is a flat meadow), then sample their chunks.
    std::vector<std::pair<i32, i32>> peaks;
    for (i32 vx = -6000; vx <= 6000 && peaks.size() < 24; vx += 96) {
        for (i32 vz = -6000; vz <= 6000 && peaks.size() < 24; vz += 96) {
            if (g.surfaceHeight(vx, vz) >= 72)
                peaks.emplace_back(vx >> world::kChunkShift, vz >> world::kChunkShift);
        }
    }
    ASSERT_FALSE(peaks.empty()) << "no mountains found";
    for (const auto& [cx, cz] : peaks) {
        for (i32 cy = 1; cy <= 3; ++cy) {
            const world::ChunkCoord c(cx, cy, cz);
            const world::ChunkData d = g.generate(c);
            const i32 oy = c.origin().y;
            for (u32 i = 0; i < world::kChunkVolume; ++i) {
                const world::BlockId id = d.get(i);
                const ivec3 l = world::localFromIndex(i);
                const i32 lx = l.x, ly = l.y, lz = l.z;
                if (oy + ly >= 40 && (id == b.core.stone || id == x.jadeOre))
                    ++mountainStone;
                if (id != x.jadeOre)
                    continue;
                ++jade;
                jadeMinY = std::min(jadeMinY, oy + ly);
                if (lx + 1 < world::kChunkSize && d.get(world::localIndex({lx + 1, ly, lz})) == x.jadeOre)
                    jadeTouchesJade = true;
                if (ly + 1 < world::kChunkSize && d.get(world::localIndex({lx, ly + 1, lz})) == x.jadeOre)
                    jadeTouchesJade = true;
                if (lz + 1 < world::kChunkSize && d.get(world::localIndex({lx, ly, lz + 1})) == x.jadeOre)
                    jadeTouchesJade = true;
            }
        }
    }
    std::printf("jade %llu in %llu mountain stone (%.5f), lowest at y %d\n", static_cast<unsigned long long>(jade),
                static_cast<unsigned long long>(mountainStone),
                mountainStone ? static_cast<double>(jade) / static_cast<double>(mountainStone) : 0.0, jadeMinY);
    ASSERT_GT(mountainStone, 10000u) << "no mountains sampled";
    EXPECT_GT(jade, 0u);
    EXPECT_GE(jadeMinY, 40);
    EXPECT_FALSE(jadeTouchesJade);
    EXPECT_NEAR(static_cast<double>(jade) / static_cast<double>(mountainStone), 0.0006, 0.0003);

    // No copper in the deep stratum or the sky, no azurite near the surface or in hell.
    for (const world::ChunkCoord c : {world::ChunkCoord(0, -6, 0), world::ChunkCoord(3, -8, 2), world::ChunkCoord(1, -17, 1)}) {
        const auto n = histogram(g.generate(c), b.registry.size());
        EXPECT_EQ(n[x.copperOre], 0u) << "copper below y -128";
        if (c.v.y <= -17) {
            EXPECT_EQ(n[x.azuriteOre], 0u) << "azurite below y -320";
        }
    }
    for (const world::ChunkCoord c : {world::ChunkCoord(0, 0, 0), world::ChunkCoord(2, -1, 3)}) {
        const auto n = histogram(g.generate(c), b.registry.size());
        EXPECT_EQ(n[x.azuriteOre], 0u) << "azurite above y -32";
    }
}

// Adding the later ores to the registry leaves every other block where it was:
// they are placed after the older ores, from their own random draws.
TEST(Generator, LaterOresDoNotMoveOlderOres) {
    Blocks plain;
    Blocks more;
    addLaterOres(more);
    Generator a(plain.registry, Seed{5});
    Generator c(more.registry, Seed{5});
    const std::array<world::BlockId, 3> later{more.extra.copperOre, more.extra.azuriteOre, more.extra.jadeOre};
    for (const world::ChunkCoord coord : {world::ChunkCoord(0, -1, 0), world::ChunkCoord(4, -5, -2), world::ChunkCoord(-3, 2, 7)}) {
        const world::ChunkData da = a.generate(coord);
        const world::ChunkData dc2 = c.generate(coord);
        u32 moved = 0;
        for (u32 i = 0; i < world::kChunkVolume; ++i) {
            const world::BlockId nb = dc2.get(i);
            if (nb == later[0] || nb == later[1] || nb == later[2])
                continue; // a later ore replaced host rock here
            moved += nb != da.get(i) ? 1u : 0u;
        }
        EXPECT_EQ(moved, 0u);
    }
}

TEST(Generator, CoreOnlyRegistryNeverWritesInvalidIds) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Generator g(r, Seed{5});
    for (i32 cy : {-1, -6, -14, -20, -40}) {
        const auto c = g.generate({1, cy, 1});
        for (u32 i = 0; i < world::kChunkVolume; ++i)
            ASSERT_LT(c.get(i), r.size()) << "chunk y " << cy;
    }
}

TEST(Generator, DeepstoneHasItsOwnTopAndBottomTexture) {
    Blocks b;
    for (world::Face f : {world::Face::PosY, world::Face::NegY})
        EXPECT_EQ(b.registry.textureNames()[b.registry.texture(b.extra.deepstone, f)], "deepstone_top");
    for (world::Face f : {world::Face::PosX, world::Face::NegX, world::Face::PosZ, world::Face::NegZ})
        EXPECT_EQ(b.registry.textureNames()[b.registry.texture(b.extra.deepstone, f)], "deepstone");
}

// Art direction: nothing acts like X-ray, so ores and band rock do not glow; only lava lights caves.
TEST(Generator, OnlyLavaEmitsLight) {
    Blocks b;
    const world::BlockId ids[] = {b.extra.deepstone, b.extra.coalOre, b.extra.ironOre, b.extra.goldOre,
                                  b.extra.garnetOre, b.extra.obsidian, b.extra.ash, b.extra.brimstone,
                                  b.extra.bone, b.extra.hellfireOre};
    for (world::BlockId id : ids)
        EXPECT_EQ(b.registry.info(id).lightEmission, 0) << b.registry.info(id).name;
    EXPECT_EQ(b.registry.info(b.extra.lava).lightEmission, 15);
}

TEST(Generator, HellCircles) {
    Blocks b;
    GeneratorParams p;
    p.hellStart = -512;
    p.hellCircleThickness = 96;
    Generator g(b.registry, Seed{1}, p);
    EXPECT_EQ(g.hellCircle(0), 0);
    EXPECT_EQ(g.hellCircle(-512), 0);
    EXPECT_EQ(g.hellCircle(-513), 1);
    EXPECT_EQ(g.hellCircle(-608), 1);
    EXPECT_EQ(g.hellCircle(-609), 2);
    EXPECT_EQ(g.hellCircle(-512 - 96 * 20), 20); // no bottom
}

TEST(Generator, GeneratesInParallelIdenticallyToSerial) {
    Blocks b;
    const Generator g(b.registry, Seed{11});
    std::vector<world::ChunkCoord> coords;
    for (i32 i = 0; i < 32; ++i)
        coords.emplace_back(i % 4, -1 - i, i / 4);
    std::vector<std::vector<std::byte>> serial(coords.size()), parallel(coords.size());
    for (usize i = 0; i < coords.size(); ++i)
        serial[i] = world::encodeChunk(g.generate(coords[i]));
    std::atomic<usize> next{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&] {
            for (usize i = next.fetch_add(1); i < coords.size(); i = next.fetch_add(1))
                parallel[i] = world::encodeChunk(g.generate(coords[i]));
        });
    for (auto& t : threads)
        t.join();
    EXPECT_EQ(serial, parallel);
}

namespace {

// A toy quest site: a 3x3x3 bone cube centred on one voxel every 64 m cell,
// placed purely from hashAt so neighbouring chunks agree.
struct BoneShrine final : FeaturePass {
    world::BlockId bone;
    explicit BoneShrine(world::BlockId b) : bone(b) {}
    static ivec3 centreFor(const Generator& g, ivec3 cell) {
        const u64 h = g.hashAt(cell, 0x5A1E);
        return cell * 64 + ivec3(static_cast<i32>(h % 64), static_cast<i32>((h >> 8) % 64), static_cast<i32>((h >> 16) % 64));
    }
    void apply(const Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const override {
        const ivec3 o = coord.origin();
        const ivec3 cell{o.x >> 6, o.y >> 6, o.z >> 6};
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dy = -1; dy <= 1; ++dy)
                for (i32 dx = -1; dx <= 1; ++dx) {
                    const ivec3 c = centreFor(g, cell + ivec3(dx, dy, dz));
                    for (i32 z = -1; z <= 1; ++z)
                        for (i32 y = -1; y <= 1; ++y)
                            for (i32 x = -1; x <= 1; ++x) {
                                const ivec3 l = c + ivec3(x, y, z) - o;
                                if (world::isLocalInBounds(l))
                                    chunk.set(l, bone);
                            }
                }
    }
};

} // namespace

TEST(Generator, FeaturePassesStampWholeStructuresAcrossChunks) {
    Blocks b;
    Generator g(b.registry, Seed{8});
    g.addFeaturePass(std::make_shared<BoneShrine>(b.extra.bone));
    const ivec3 centre = BoneShrine::centreFor(g, {0, -1, 0});
    for (i32 z = -1; z <= 1; ++z)
        for (i32 y = -1; y <= 1; ++y)
            for (i32 x = -1; x <= 1; ++x) {
                const ivec3 v = centre + ivec3(x, y, z);
                EXPECT_EQ(g.generate(world::chunkOf(v)).get(world::localOf(v)), b.extra.bone);
            }
    // Sky chunks (fast path) still run passes: only air and shrines up there.
    u32 bone = 0;
    for (i32 cx = 0; cx < 8; ++cx) {
        const auto n = histogram(g.generate({cx, 5, 0}), b.registry.size());
        EXPECT_EQ(n[world::kAir] + n[b.extra.bone], world::kChunkVolume);
        bone += n[b.extra.bone];
    }
    EXPECT_GT(bone, 0u);
}

namespace {

// Surface survey of a square of chunk columns: counts of every block id in the
// surface band (y -64..31).
std::vector<u32> surveySurface(const Generator& g, usize ids, i32 x0, i32 z0, i32 chunks) {
    std::vector<u32> n(ids, 0);
    for (i32 cz = z0; cz < z0 + chunks; ++cz)
        for (i32 cx = x0; cx < x0 + chunks; ++cx)
            for (i32 cy = -2; cy <= 0; ++cy) {
                const auto h = histogram(g.generate({cx, cy, cz}), ids);
                for (usize i = 0; i < ids; ++i)
                    n[i] += h[i];
            }
    return n;
}

} // namespace

TEST(Generator, OceansFillBelowSeaLevel) {
    Blocks b;
    Generator g(b.registry, Seed{99});
    // Every column whose terrain is under sea level holds water up to it.
    for (i32 cx = -4; cx < 4; ++cx)
        for (i32 cz = -4; cz < 4; ++cz) {
            const world::ChunkData c = g.generate({cx, -1, cz}); // y -32..-1
            const ivec3 o = world::ChunkCoord(cx, -1, cz).origin();
            for (i32 lz = 0; lz < world::kChunkSize; lz += 5)
                for (i32 lx = 0; lx < world::kChunkSize; lx += 5) {
                    const i32 h = g.surfaceHeight(o.x + lx, o.z + lz);
                    if (h >= -2)
                        continue;
                    const world::BlockId b1 = c.get(ivec3{lx, 31, lz}); // y = -1, just under sea level
                    EXPECT_NE(b.registry.info(b1).fluid, world::Fluid::None)
                        << "column " << o.x + lx << "," << o.z + lz << " h " << h;
                }
        }
}

TEST(Generator, SeaLifeLakesAndLavaPoolsAppear) {
    Blocks b;
    Generator g(b.registry, Seed{99});
    const auto n = surveySurface(g, b.registry.size(), -8, -8, 16); // 512 m square
    u32 coral = 0, fans = 0;
    for (usize i = 0; i < 4; ++i) {
        coral += n[b.extra.coralBlock[i]];
        fans += n[b.extra.coralFan[i]];
    }
    EXPECT_GT(n[b.extra.water], 10000u);
    EXPECT_GT(n[b.extra.seaweed], 50u);
    EXPECT_GT(coral, 50u);
    EXPECT_GT(fans, 10u);
    EXPECT_GT(n[b.extra.lava], 0u); // surface pools (and the odd cave pool in y -64..-33)
}

TEST(Generator, NoWaterWithoutAWaterBlock) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r); // no fluids registered: the old dry terrain
    Generator g(r, Seed{99});
    for (i32 cx = -2; cx < 2; ++cx) {
        const auto n = histogram(g.generate({cx, -1, 0}), r.size());
        u32 known = 0;
        for (u32 v : n)
            known += v;
        EXPECT_EQ(known, world::kChunkVolume);
    }
}
