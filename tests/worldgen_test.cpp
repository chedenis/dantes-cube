#include <gtest/gtest.h>

#include <atomic>
#include <thread>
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
TEST(Generator, MatchesGoldenHash) {
    Blocks b;
    Generator g(b.registry, Seed{0xD47E5C0BEull});
    u64 h = 0xcbf29ce484222325ull;
    for (world::ChunkCoord c : {world::ChunkCoord(0, 0, 0), world::ChunkCoord(0, -1, 0), world::ChunkCoord(-5, -1, 9),
                                world::ChunkCoord(2, -3, -2), world::ChunkCoord(1, -8, 1), world::ChunkCoord(-3, -17, 4),
                                world::ChunkCoord(7, -30, -7), world::ChunkCoord(-1000, -200, 1000)})
        h = fnv1a(denseBytes(g.generate(c)), h);
    EXPECT_EQ(h, 0x02e213c521f314edull) << std::hex << "actual 0x" << h;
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
    EXPECT_EQ(count(-8, b.extra.lava) + count(-2, b.extra.lava), 0u); // lava only in hell
    EXPECT_GT(count(-19, b.extra.lava), 0u);                     // circle 1's lava lakes (y -608..-577)
}

TEST(Generator, SurfaceHeightMatchesGeneratedTerrain) {
    Blocks b;
    Generator g(b.registry, Seed{99});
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
                EXPECT_EQ(at(h + 1), world::kAir);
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
    EXPECT_EQ(hell[b.extra.coalOre] + hell[b.extra.goldOre], 0u);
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
