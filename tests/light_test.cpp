// Voxel light propagation (dc/world/light.hpp).

#include <gtest/gtest.h>

#include <deque>
#include <random>

#include "dc/world/block.hpp"
#include "dc/world/light.hpp"
#include "dc/world/world.hpp"

using namespace dc;
using namespace dc::world;

namespace {

struct Blocks {
    BlockRegistry reg;
    CoreBlocks core;
    BlockId torch, glass, lava;
    Blocks() {
        core = registerCoreBlocks(reg);
        BlockDesc t = BlockDesc::uniform("test_torch", "torch");
        t.solid = false;
        t.opaque = false;
        t.lightEmission = 14;
        torch = reg.add(t);
        BlockDesc g = BlockDesc::uniform("test_glass", "glass");
        g.opaque = false;
        glass = reg.add(g);
        BlockDesc l = BlockDesc::uniform("test_lava", "lava");
        l.opaque = true; // an opaque emitter
        l.lightEmission = 15;
        lava = reg.add(l);
    }
};

std::vector<u8> light(const LightRegion& r, const BlockRegistry& reg) {
    std::vector<u8> out;
    computeNeighborhoodLight(r, reg, out);
    EXPECT_EQ(out.size(), ChunkNeighborhood::kVolume);
    return out;
}

u32 skyAt(const std::vector<u8>& l, i32 x, i32 y, i32 z) { return skyLightOf(l[ChunkNeighborhood::index(x, y, z)]); }
u32 blockAt(const std::vector<u8>& l, i32 x, i32 y, i32 z) {
    return blockLightOf(l[ChunkNeighborhood::index(x, y, z)]);
}

void fillBox(LightRegion& r, ivec3 lo, ivec3 hi, BlockId b) { // inclusive-exclusive, region coords
    for (i32 y = lo.y; y < hi.y; ++y)
        for (i32 z = lo.z; z < hi.z; ++z)
            for (i32 x = lo.x; x < hi.x; ++x)
                r.set(x, y, z, b);
}

constexpr i32 kLo = -LightRegion::kMargin;
constexpr i32 kHi = kChunkSize + LightRegion::kMargin;

} // namespace

TEST(Light, OpenSkyIsFullAndGroundIsDark) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, kLo, kLo}, {kHi, 10, kHi}, b.core.stone); // ground below y = 10
    const auto l = light(r, b.reg);
    EXPECT_EQ(skyAt(l, 5, 10, 5), 15u);
    EXPECT_EQ(skyAt(l, 5, 32, 5), 15u);
    EXPECT_EQ(skyAt(l, 5, 9, 5), 0u); // inside stone
    EXPECT_EQ(blockAt(l, 5, 20, 5), 0u);
}

TEST(Light, SealedCaveIsPitchBlackAndATorchLightsIt) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, kLo, kLo}, {kHi, kHi, kHi}, b.core.stone);
    fillBox(r, {4, 4, 4}, {28, 12, 28}, kAir);
    auto l = light(r, b.reg);
    EXPECT_EQ(skyAt(l, 10, 6, 10), 0u);
    EXPECT_EQ(blockAt(l, 10, 6, 10), 0u);

    r.set(10, 4, 10, b.torch);
    l = light(r, b.reg);
    EXPECT_EQ(blockAt(l, 10, 4, 10), 14u);
    EXPECT_EQ(blockAt(l, 11, 4, 10), 13u);
    EXPECT_EQ(blockAt(l, 13, 6, 11), 14u - 6u); // Manhattan distance 6 in open air
    EXPECT_EQ(blockAt(l, 25, 4, 10), 0u);       // 15 steps away
    EXPECT_EQ(skyAt(l, 10, 6, 10), 0u);
}

TEST(Light, OpaqueEmittersShineButHoldNoLight) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, kLo, kLo}, {kHi, kHi, kHi}, b.core.stone);
    fillBox(r, {4, 4, 4}, {28, 12, 28}, kAir);
    fillBox(r, {4, 4, 4}, {8, 5, 8}, b.lava); // lava pool on the floor
    const auto l = light(r, b.reg);
    EXPECT_EQ(blockAt(l, 5, 4, 5), 0u);  // inside lava (opaque)
    EXPECT_EQ(blockAt(l, 5, 5, 5), 14u); // just above it
}

TEST(Light, ShaftCarriesSkyLightDownThenItFadesSideways) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, kLo, kLo}, {kHi, kHi, kHi}, b.core.stone);
    fillBox(r, {4, 2, 4}, {28, 8, 28}, kAir);   // cave
    fillBox(r, {10, 8, 10}, {11, kHi, 11}, kAir); // 1x1 shaft up to the region top
    // Only the shaft's column is open to the sky.
    std::fill(r.skyOpen.begin(), r.skyOpen.end(), u8{0});
    r.skyOpen[LightRegion::column(10, 10)] = 1;
    const auto l = light(r, b.reg);
    EXPECT_EQ(skyAt(l, 10, 30, 10), 15u);
    EXPECT_EQ(skyAt(l, 10, 2, 10), 15u); // straight down the shaft to the cave floor
    EXPECT_EQ(skyAt(l, 13, 2, 10), 12u);
    EXPECT_EQ(skyAt(l, 27, 7, 27), 0u); // too far
}

TEST(Light, GlassLetsLightThrough) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, 20, kLo}, {kHi, 21, kHi}, b.glass); // glass roof
    const auto l = light(r, b.reg);
    EXPECT_EQ(skyAt(l, 5, 10, 5), 15u);
}

TEST(Light, LightCrossesChunkBordersFromTheMargin) {
    Blocks b;
    LightRegion r;
    fillBox(r, {kLo, kLo, kLo}, {kHi, kHi, kHi}, b.core.stone);
    fillBox(r, {-12, 4, 4}, {6, 6, 6}, kAir); // tunnel from the -X neighbour into the chunk
    r.set(-10, 4, 4, b.torch);               // torch in the neighbouring chunk
    const auto l = light(r, b.reg);
    EXPECT_EQ(blockAt(l, -1, 4, 4), 14u - 9u);
    EXPECT_EQ(blockAt(l, 3, 4, 4), 14u - 13u);
}

// The 16-voxel margin is enough: light for the centre equals light computed
// over a much larger world by a brute-force reference.
TEST(Light, MatchesABruteForceReferenceOverALargerWorld) {
    Blocks b;
    constexpr i32 N = 96; // reference world: [-32, 64)^3, 16 voxels beyond the region on every side
    constexpr i32 O = 32;
    std::mt19937 rng(5);
    std::vector<BlockId> world(static_cast<usize>(N * N * N), kAir);
    auto W = [&](i32 x, i32 y, i32 z) -> BlockId& { return world[static_cast<usize>((x + O) + (z + O) * N + (y + O) * N * N)]; };
    for (i32 y = -O; y < N - O; ++y)
        for (i32 z = -O; z < N - O; ++z)
            for (i32 x = -O; x < N - O; ++x) {
                const u32 roll = static_cast<u32>(rng() % 1000);
                const bool underground = y < 20 + static_cast<i32>((x * 7 + z * 3) % 9);
                BlockId v = underground ? b.core.stone : kAir;
                if (underground && roll < 380)
                    v = kAir; // swiss cheese caves
                if (roll >= 995)
                    v = b.torch;
                else if (roll >= 992)
                    v = b.lava;
                W(x, y, z) = v;
            }

    // Reference: relaxation to a fixed point over the whole world (sky open at the top).
    auto opaque = [&](BlockId id) { return b.reg.isOpaque(id); };
    std::vector<u8> refSky(world.size(), 0), refBlock(world.size(), 0);
    auto idx = [&](i32 x, i32 y, i32 z) { return static_cast<usize>((x + O) + (z + O) * N + (y + O) * N * N); };
    for (i32 z = -O; z < N - O; ++z)
        for (i32 x = -O; x < N - O; ++x)
            for (i32 y = N - O - 1; y >= -O && !opaque(W(x, y, z)); --y)
                refSky[idx(x, y, z)] = 15;
    for (usize i = 0; i < world.size(); ++i)
        refBlock[i] = static_cast<u8>(b.reg.info(world[i]).lightEmission);
    // FIFO relaxation (a different algorithm from the bucketed flood fill under test).
    auto relax = [&](std::vector<u8>& lv) {
        std::deque<usize> q;
        for (usize i = 0; i < lv.size(); ++i)
            if (lv[i] > 1)
                q.push_back(i);
        while (!q.empty()) {
            const usize i = q.front();
            q.pop_front();
            const i32 x = static_cast<i32>(i % N) - O, z = static_cast<i32>((i / N) % N) - O,
                      y = static_cast<i32>(i / (N * N)) - O;
            const ivec3 d[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            for (const ivec3& o : d) {
                const ivec3 p = ivec3(x, y, z) + o;
                if (glm::any(glm::lessThan(p, ivec3(-O))) || glm::any(glm::greaterThanEqual(p, ivec3(N - O))))
                    continue;
                const usize j = idx(p.x, p.y, p.z);
                if (!opaque(world[j]) && lv[j] + 1 < lv[i]) {
                    lv[j] = static_cast<u8>(lv[i] - 1);
                    q.push_back(j);
                }
            }
        }
    };
    relax(refSky);
    relax(refBlock);

    LightRegion r;
    for (i32 y = kLo; y < kHi; ++y)
        for (i32 z = kLo; z < kHi; ++z)
            for (i32 x = kLo; x < kHi; ++x)
                r.set(x, y, z, W(x, y, z));
    for (i32 z = kLo; z < kHi; ++z)
        for (i32 x = kLo; x < kHi; ++x) {
            bool open = true;
            for (i32 y = kHi; y < N - O; ++y)
                open = open && !opaque(W(x, y, z));
            r.skyOpen[LightRegion::column(x, z)] = open ? 1 : 0;
        }
    const auto l = light(r, b.reg);
    u32 lit = 0;
    for (i32 y = -1; y <= kChunkSize; ++y)
        for (i32 z = -1; z <= kChunkSize; ++z)
            for (i32 x = -1; x <= kChunkSize; ++x) {
                const usize i = idx(x, y, z);
                const bool op = opaque(W(x, y, z));
                ASSERT_EQ(skyAt(l, x, y, z), op ? 0u : refSky[i]) << x << "," << y << "," << z;
                ASSERT_EQ(blockAt(l, x, y, z), op ? 0u : refBlock[i]) << x << "," << y << "," << z;
                lit += refBlock[i] > 0 && !op;
            }
    EXPECT_GT(lit, 100u); // the scene really has block light in it
}

TEST(Light, GatherFromWorldFindsRoofsAndNeighbours) {
    Blocks b;
    World w(b.reg);
    const ChunkCoord c(0, 0, 0);
    // A stone chunk two chunks up roofs over the centre column; neighbours are air.
    w.insertChunk(c, ChunkData(kAir));
    w.insertChunk(ChunkCoord(0, 1, 0), ChunkData(kAir));
    ChunkData roof(kAir);
    roof.set(ivec3(5, 3, 5), b.core.stone);
    w.insertChunk(ChunkCoord(0, 2, 0), roof);
    ChunkData side(kAir);
    side.set(ivec3(30, 4, 4), b.torch); // in the -X neighbour, 2 voxels from the border
    w.insertChunk(ChunkCoord(-1, 0, 0), side);

    const LightRegion r = gatherLightRegion(w, c);
    EXPECT_EQ(r.at(-2, 4, 4), b.torch);
    EXPECT_EQ(r.skyOpen[LightRegion::column(5, 5)], 0);
    EXPECT_EQ(r.skyOpen[LightRegion::column(6, 5)], 1);
    const auto l = light(r, b.reg);
    EXPECT_EQ(blockAt(l, 0, 4, 4), 12u);
    EXPECT_EQ(skyAt(l, 6, 10, 5), 15u);
    EXPECT_EQ(skyAt(l, 5, 10, 5), 14u); // under the roof voxel: lit sideways
}
