#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <random>

#include "dc/meshing/vertex.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/light.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/region.hpp"
#include "dc/world/world.hpp"

using namespace dc;
using namespace dc::world;

TEST(Coords, NegativeVoxelsMapToCorrectChunk) {
    EXPECT_EQ(chunkOf({0, 0, 0}), ChunkCoord(0, 0, 0));
    EXPECT_EQ(chunkOf({31, 31, 31}), ChunkCoord(0, 0, 0));
    EXPECT_EQ(chunkOf({32, 0, 0}), ChunkCoord(1, 0, 0));
    EXPECT_EQ(chunkOf({-1, -1, -1}), ChunkCoord(-1, -1, -1));
    EXPECT_EQ(chunkOf({-32, -33, 0}), ChunkCoord(-1, -2, 0));
    EXPECT_EQ(localOf({-1, -32, -33}), ivec3(31, 0, 31));
}

TEST(Coords, RoundTrip) {
    for (int x : {-70, -33, -32, -1, 0, 1, 31, 32, 95})
        for (int y : {-1000, -1, 0, 64})
            for (int z : {-5, 0, 40}) {
                const ivec3 v{x, y, z};
                EXPECT_EQ(toWorld(chunkOf(v), localOf(v)), v);
            }
}

TEST(Coords, LocalIndexRoundTrip) {
    for (u32 i = 0; i < kChunkVolume; i += 97)
        EXPECT_EQ(localIndex(localFromIndex(i)), i);
    EXPECT_EQ(localIndex(1, 0, 0), 1u);
    EXPECT_EQ(localIndex(0, 0, 1), 32u);
    EXPECT_EQ(localIndex(0, 1, 0), 1024u);
}

TEST(Coords, FaceOrderIsFrozen) {
    EXPECT_EQ(faceNormal(Face::PosX), ivec3(1, 0, 0));
    EXPECT_EQ(faceNormal(Face::NegY), ivec3(0, -1, 0));
    EXPECT_EQ(oppositeFace(Face::PosZ), Face::NegZ);
    EXPECT_EQ(oppositeFace(Face::NegX), Face::PosX);
}

TEST(BlockRegistry, AirIsZeroAndNamesAreUnique) {
    BlockRegistry r;
    EXPECT_EQ(r.find("air"), kAir);
    EXPECT_FALSE(r.isSolid(kAir));
    const CoreBlocks b = registerCoreBlocks(r);
    EXPECT_NE(b.stone, kInvalidBlock);
    EXPECT_EQ(r.find("stone"), b.stone);
    EXPECT_EQ(r.add(BlockDesc::uniform("stone", "x")), kInvalidBlock);
    EXPECT_TRUE(r.isOpaque(b.stone));
}

TEST(BlockRegistry, FaceTexturesShareLayers) {
    BlockRegistry r;
    const CoreBlocks b = registerCoreBlocks(r);
    EXPECT_EQ(r.texture(b.grass, Face::NegY), r.texture(b.dirt, Face::PosY)); // grass bottom is dirt
    EXPECT_NE(r.texture(b.grass, Face::PosY), r.texture(b.grass, Face::PosX));
    const auto names = r.textureNames();
    EXPECT_EQ(names[r.texture(b.grass, Face::PosY)], "grass_top");
}

TEST(ChunkData, SetGetUniformRevision) {
    ChunkData c;
    EXPECT_TRUE(c.isEmpty());
    const u32 r0 = c.revision();
    c.set(ivec3(1, 2, 3), 5);
    EXPECT_EQ(c.get(ivec3(1, 2, 3)), 5);
    EXPECT_FALSE(c.isUniform());
    EXPECT_GT(c.revision(), r0);
}

TEST(ChunkData, EncodeDecodeRoundTrip) {
    ChunkData c(3);
    auto uniform = decodeChunk(encodeChunk(c));
    ASSERT_TRUE(uniform);
    EXPECT_EQ(uniform->get(100u), 3);
    c.set(ivec3(31, 31, 31), 9);
    auto mixed = decodeChunk(encodeChunk(c));
    ASSERT_TRUE(mixed);
    EXPECT_EQ(mixed->get(ivec3(31, 31, 31)), 9);
    EXPECT_EQ(mixed->get(ivec3(0, 0, 0)), 3);
    std::vector<std::byte> junk{std::byte{42}};
    EXPECT_FALSE(decodeChunk(junk));
}

TEST(World, SetGetAndDirtyNeighbours) {
    BlockRegistry r;
    const CoreBlocks b = registerCoreBlocks(r);
    World w(r);
    EXPECT_FALSE(w.setBlock({0, 0, 0}, b.stone)); // not loaded
    w.insertChunk({0, 0, 0}, ChunkData{});
    w.insertChunk({-1, 0, 0}, ChunkData{});
    std::vector<ChunkCoord> dirty;
    w.drainDirty(dirty);
    EXPECT_EQ(dirty.size(), 2u);

    dirty.clear();
    EXPECT_TRUE(w.setBlock({0, 5, 5}, b.stone)); // on the -X border
    EXPECT_EQ(w.getBlock({0, 5, 5}), b.stone);
    w.drainDirty(dirty);
    EXPECT_EQ(dirty.size(), 2u); // itself and the -X neighbour
    EXPECT_EQ(w.getBlock({1000, 0, 0}), kAir);
}

TEST(World, NeighborhoodHasBorder) {
    BlockRegistry r;
    const CoreBlocks b = registerCoreBlocks(r);
    World w(r);
    w.insertChunk({0, 0, 0}, ChunkData{});
    w.insertChunk({1, 0, 0}, ChunkData{b.stone});
    const ChunkNeighborhood n = w.gatherNeighborhood({0, 0, 0});
    EXPECT_EQ(n.at(32, 4, 4), b.stone);
    EXPECT_EQ(n.at(31, 4, 4), kAir);
    EXPECT_EQ(n.at(-1, 4, 4), kAir);
}

TEST(Physics, OverlapsVoxel) {
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    const Aabb box = playerBounds(s);
    EXPECT_TRUE(overlapsVoxel(box, {0, 0, 0}));
    EXPECT_TRUE(overlapsVoxel(box, {0, 1, 0}));
    EXPECT_FALSE(overlapsVoxel(box, {0, 2, 0}));
    EXPECT_FALSE(overlapsVoxel(box, {1, 0, 0}));
}

// ---- Palette chunks -------------------------------------------------------

TEST(ChunkData, PaletteGrowsThroughEveryWidth) {
    // 300 distinct ids forces 0 -> 1 -> 2 -> 4 -> 8 -> 16 bits (direct mode).
    ChunkData c;
    std::vector<BlockId> expect(kChunkVolume, kAir);
    std::mt19937 rng(7);
    for (u32 n = 0; n < 20000; ++n) {
        const u32 i = rng() % kChunkVolume;
        const auto id = static_cast<BlockId>(1 + (n % 300));
        c.set(i, id);
        expect[i] = id;
    }
    for (u32 i = 0; i < kChunkVolume; ++i)
        ASSERT_EQ(c.get(i), expect[i]) << "voxel " << i;
    std::vector<BlockId> dense(kChunkVolume);
    c.copyTo(dense);
    EXPECT_EQ(dense, expect);
}

TEST(ChunkData, UniformDetectionAndCompactMemory) {
    ChunkData c(7);
    EXPECT_TRUE(c.isUniform());
    EXPECT_LT(c.memoryBytes(), 64u);
    c.set(100u, 8);
    EXPECT_FALSE(c.isUniform());
    c.set(100u, 7); // back to all 7s (palette still has two entries)
    EXPECT_TRUE(c.isUniform());
    EXPECT_EQ(c.get(100u), 7);

    // Two block types: 1 bit per voxel = 4 KiB of indices, not 64 KiB.
    ChunkData terrain;
    for (u32 i = 0; i < kChunkVolume / 2; ++i)
        terrain.set(i, 1);
    // Edits widen one step early (to 2 bits) so the next new id doesn't repack again;
    // copyFrom() and decodeChunk() always build the tightest layout.
    EXPECT_LE(terrain.memoryBytes(), 8u * 1024 + 64);
    std::vector<BlockId> dense(kChunkVolume);
    terrain.copyTo(dense);
    ChunkData tight;
    tight.copyFrom(dense);
    EXPECT_LE(tight.memoryBytes(), 4u * 1024 + 64);
}

TEST(ChunkData, PaletteRecyclesUnusedEntries) {
    // Cycling through many ids one at a time must not widen without bound.
    ChunkData c(1);
    for (u16 id = 2; id < 2000; ++id)
        c.set(5u, id);
    EXPECT_EQ(c.get(5u), 1999);
    EXPECT_EQ(c.get(6u), 1);
    EXPECT_LE(c.memoryBytes(), 16u * 1024); // stays at <= 4 bits per voxel
}

TEST(ChunkData, RevisionOnlyMovesOnRealChanges) {
    ChunkData c;
    const u32 r0 = c.revision();
    c.set(0u, kAir);
    EXPECT_EQ(c.revision(), r0);
    c.set(0u, 3);
    EXPECT_EQ(c.revision(), r0 + 1);
}

TEST(ChunkData, CopyFromBuildsTightPalette) {
    std::vector<BlockId> dense(kChunkVolume);
    for (u32 i = 0; i < kChunkVolume; ++i)
        dense[i] = static_cast<BlockId>(i % 3);
    ChunkData c;
    c.copyFrom(dense);
    for (u32 i = 0; i < kChunkVolume; i += 31)
        EXPECT_EQ(c.get(i), dense[i]);
    EXPECT_LE(c.memoryBytes(), 8u * 1024 + 64); // 2 bits per voxel
}

TEST(ChunkData, EncodeDecodeEveryWidth) {
    for (u32 kinds : {1u, 2u, 3u, 9u, 200u, 1000u}) {
        ChunkData c;
        for (u32 i = 0; i < kChunkVolume; ++i)
            c.set(i, static_cast<BlockId>((i * 2654435761u >> 7) % kinds));
        const auto bytes = encodeChunk(c);
        auto back = decodeChunk(bytes);
        ASSERT_TRUE(back) << kinds;
        for (u32 i = 0; i < kChunkVolume; ++i)
            ASSERT_EQ(back->get(i), c.get(i)) << kinds << " " << i;
        EXPECT_EQ(encodeChunk(*back), bytes); // deterministic
    }
    EXPECT_EQ(encodeChunk(ChunkData{}).size(), 6u); // uniform: header + one palette entry
}

TEST(ChunkData, DecodeRejectsCorruptInput) {
    ChunkData c;
    c.set(1u, 2);
    c.set(2u, 3);
    auto bytes = encodeChunk(c);
    auto truncated = bytes;
    truncated.pop_back();
    EXPECT_FALSE(decodeChunk(truncated));
    auto badBits = bytes;
    badBits[1] = std::byte{3};
    EXPECT_FALSE(decodeChunk(badBits));
    // 3 palette entries at 2 bits: index 3 is past the palette.
    auto badIndex = bytes;
    badIndex.back() = std::byte{0xFF};
    EXPECT_FALSE(decodeChunk(badIndex));
}

TEST(ChunkData, DecodesWs0Format) {
    std::vector<std::byte> v1{std::byte{1}, std::byte{0}, std::byte{5}, std::byte{0}};
    auto c = decodeChunk(v1);
    ASSERT_TRUE(c);
    EXPECT_TRUE(c->isUniform());
    EXPECT_EQ(c->get(0u), 5);
}

// ---- World ------------------------------------------------------------------

namespace {
struct TestWorld {
    BlockRegistry registry;
    CoreBlocks blocks = registerCoreBlocks(registry);
    World world{registry};
    // Loads an air cube of chunks from -r..r-1 on every axis.
    explicit TestWorld(i32 r = 1) {
        for (i32 y = -r; y < r; ++y)
            for (i32 z = -r; z < r; ++z)
                for (i32 x = -r; x < r; ++x)
                    world.insertChunk({x, y, z}, ChunkData{});
        std::vector<ChunkCoord> sink;
        world.drainDirty(sink);
    }
};
} // namespace

TEST(World, SetGetAcrossChunksAndNegativeCoords) {
    TestWorld t(2);
    const ivec3 spots[] = {{0, 0, 0}, {-1, -1, -1}, {31, 31, 31}, {32, -33, 5}, {-64, -64, -64}, {63, 63, 63}};
    for (const ivec3& v : spots)
        EXPECT_TRUE(t.world.setBlock(v, t.blocks.stone)) << v.x << "," << v.y << "," << v.z;
    for (const ivec3& v : spots)
        EXPECT_EQ(t.world.getBlock(v), t.blocks.stone);
    EXPECT_EQ(t.world.getBlock({1, 0, 0}), kAir);
    EXPECT_FALSE(t.world.setBlock({0, -65, 0}, t.blocks.stone)); // chunk not loaded
    EXPECT_EQ(t.world.getBlock({0, -65, 0}), kAir);
}

TEST(World, DeepCoordinatesWork) {
    // Depth is unbounded: a chunk ~2 million metres down behaves like any other.
    TestWorld t(0);
    const ChunkCoord deep{0, -65536, 0};
    t.world.insertChunk(deep, ChunkData{t.blocks.hellrock});
    const ivec3 v = deep.origin() + ivec3(3, 4, 5);
    EXPECT_EQ(t.world.getBlock(v), t.blocks.hellrock);
    EXPECT_TRUE(t.world.setBlock(v, kAir));
    EXPECT_EQ(t.world.getBlock(v), kAir);
}

TEST(World, DirtyQueueListsEachChunkOnce) {
    TestWorld t(1);
    std::vector<ChunkCoord> dirty;
    t.world.setBlock({5, 5, 5}, t.blocks.stone);
    t.world.setBlock({6, 5, 5}, t.blocks.dirt);
    t.world.setBlock({6, 5, 5}, t.blocks.dirt); // no change, no extra entry
    EXPECT_EQ(t.world.dirtyCount(), 1u);
    t.world.drainDirty(dirty);
    ASSERT_EQ(dirty.size(), 1u);
    EXPECT_EQ(dirty[0], ChunkCoord(0, 0, 0));
    EXPECT_EQ(t.world.dirtyCount(), 0u);

    // A corner voxel touches 7 neighbours (faces, edges and the corner).
    dirty.clear();
    t.world.setBlock({0, 0, 0}, t.blocks.stone);
    t.world.drainDirty(dirty);
    EXPECT_EQ(dirty.size(), 8u);

    // Removed chunks drop out of the queue.
    dirty.clear();
    t.world.setBlock({-5, -5, -5}, t.blocks.stone);
    ASSERT_TRUE(t.world.removeChunk({-1, -1, -1}));
    EXPECT_EQ(t.world.dirtyCount(), 0u);
    t.world.drainDirty(dirty);
    EXPECT_TRUE(dirty.empty());
}

TEST(World, InsertReplaceAndRemove) {
    TestWorld t(0);
    t.world.insertChunk({0, 0, 0}, ChunkData{t.blocks.stone});
    EXPECT_EQ(t.world.getBlock({1, 1, 1}), t.blocks.stone); // also primes the lookup cache
    t.world.insertChunk({0, 0, 0}, ChunkData{t.blocks.dirt});
    EXPECT_EQ(t.world.getBlock({1, 1, 1}), t.blocks.dirt);
    EXPECT_EQ(t.world.chunkCount(), 1u);
    auto removed = t.world.removeChunk({0, 0, 0});
    ASSERT_TRUE(removed);
    EXPECT_EQ(removed->get(0u), t.blocks.dirt);
    EXPECT_EQ(t.world.getBlock({1, 1, 1}), kAir); // cache must not outlive the chunk
    EXPECT_FALSE(t.world.hasChunk({0, 0, 0}));
    EXPECT_FALSE(t.world.removeChunk({0, 0, 0}));
}

TEST(World, NeighborhoodMatchesGetBlockEverywhere) {
    TestWorld t(0);
    std::mt19937 rng(3);
    for (i32 y = -1; y <= 1; ++y)
        for (i32 z = -1; z <= 1; ++z)
            for (i32 x = -1; x <= 1; ++x) {
                if ((x + y + z) % 2 == 0) {
                    ChunkData c;
                    for (int k = 0; k < 2000; ++k)
                        c.set(rng() % kChunkVolume, static_cast<BlockId>(1 + rng() % 4));
                    t.world.insertChunk({x, y, z}, std::move(c));
                } else if (x != 1) {
                    t.world.insertChunk({x, y, z}, ChunkData{t.blocks.sand}); // uniform fast path
                } // x == 1 odd chunks stay unloaded
            }
    const ChunkNeighborhood n = t.world.gatherNeighborhood({0, 0, 0});
    EXPECT_EQ(n.centerRevision, t.world.findChunk({0, 0, 0})->revision());
    for (i32 y = -1; y <= kChunkSize; ++y)
        for (i32 z = -1; z <= kChunkSize; ++z)
            for (i32 x = -1; x <= kChunkSize; ++x)
                ASSERT_EQ(n.at(x, y, z), t.world.getBlock({x, y, z})) << x << "," << y << "," << z;
}

// ---- Raycast ----------------------------------------------------------------

TEST(Raycast, HitsFirstSolidWithFaceNormal) {
    TestWorld t(1);
    t.world.setBlock({0, 0, -5}, t.blocks.stone);
    t.world.setBlock({0, 0, -8}, t.blocks.dirt);
    // Eye at the centre of voxel (0,0,0), looking down -Z (yaw 0).
    auto hit = t.world.raycast({{0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, -1.0f}}, 10.0f);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->block, ivec3(0, 0, -5));
    EXPECT_EQ(hit->normal, ivec3(0, 0, 1)); // entered through the +Z face
    EXPECT_EQ(hit->id, t.blocks.stone);
    EXPECT_NEAR(hit->distance, 4.5f, 1e-5f);
    EXPECT_EQ(hit->block + hit->normal, ivec3(0, 0, -4)); // where "place" puts a block
}

TEST(Raycast, RespectsMaxDistance) {
    TestWorld t(1);
    t.world.setBlock({0, 0, -5}, t.blocks.stone);
    EXPECT_FALSE(t.world.raycast({{0.5f, 0.5f, 0.5f}, {0, 0, -1}}, 4.4f));
    EXPECT_TRUE(t.world.raycast({{0.5f, 0.5f, 0.5f}, {0, 0, -1}}, 4.6f));
    EXPECT_FALSE(t.world.raycast({{0.5f, 0.5f, 0.5f}, {0, 0, 1}}, 20.0f)); // nothing behind
}

TEST(Raycast, DiagonalAndNegativeDirections) {
    TestWorld t(1);
    t.world.setBlock({-3, -3, 2}, t.blocks.stone);
    // From above-right, going down and left: enters (-3,-3,2) through its top.
    auto hit = t.world.raycast({{-2.2f, 5.0f, 2.5f}, {-0.1f, -1.0f, 0.0f}}, 20.0f);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->block, ivec3(-3, -3, 2));
    EXPECT_EQ(hit->normal, ivec3(0, 1, 0));
    EXPECT_NEAR(hit->distance, 7.0f * glm::length(vec3(-0.1f, -1.0f, 0.0f)), 1e-4f);
    // Unnormalized direction gives the same metric distance.
    auto hit2 = t.world.raycast({{-2.2f, 5.0f, 2.5f}, {-1.0f, -10.0f, 0.0f}}, 20.0f);
    ASSERT_TRUE(hit2);
    EXPECT_NEAR(hit2->distance, hit->distance, 1e-4f);
}

TEST(Raycast, CrossesChunkBordersAndStartsInsideBlock) {
    TestWorld t(1);
    t.world.setBlock({-1, 10, 10}, t.blocks.grass);
    auto hit = t.world.raycast({{20.5f, 10.5f, 10.5f}, {-1, 0, 0}}, 30.0f);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->block, ivec3(-1, 10, 10));
    EXPECT_EQ(hit->normal, ivec3(1, 0, 0));
    EXPECT_NEAR(hit->distance, 20.5f, 1e-4f);

    auto inside = t.world.raycast({{-0.5f, 10.5f, 10.5f}, {1, 0, 0}}, 5.0f);
    ASSERT_TRUE(inside);
    EXPECT_EQ(inside->block, ivec3(-1, 10, 10));
    EXPECT_EQ(inside->normal, ivec3(0));
    EXPECT_EQ(inside->distance, 0.0f);
}

TEST(Raycast, RejectsDegenerateRays) {
    TestWorld t(1);
    t.world.setBlock({0, 0, 0}, t.blocks.stone);
    EXPECT_FALSE(t.world.raycast({{0.5f, 0.5f, 0.5f}, {0, 0, 0}}, 5.0f));
    EXPECT_FALSE(t.world.raycast({{0.5f, 0.5f, 0.5f}, {NAN, 0, 0}}, 5.0f));
}

TEST(Raycast, MatchesBruteForceMarch) {
    // Random rays through a random grid: the DDA must find the same first voxel as a
    // fine-step march (ignoring rays that graze edges, where tiny steps are ambiguous).
    TestWorld t(1);
    std::mt19937 rng(11);
    std::uniform_int_distribution<i32> pos(-20, 20);
    for (int i = 0; i < 400; ++i)
        t.world.setBlock({pos(rng), pos(rng), pos(rng)}, t.blocks.stone);
    std::uniform_real_distribution<f32> uni(-1.0f, 1.0f);
    int compared = 0;
    for (int i = 0; i < 300; ++i) {
        const vec3 o{uni(rng) * 3.0f + 0.37f, uni(rng) * 3.0f + 0.41f, uni(rng) * 3.0f + 0.29f};
        const vec3 d = glm::normalize(vec3(uni(rng), uni(rng), uni(rng)) + vec3(1e-3f));
        if (t.world.getBlock(voxelAt(o)) != kAir)
            continue;
        auto hit = t.world.raycast({o, d}, 25.0f);
        std::optional<ivec3> march;
        for (f32 s = 0.0f; s <= 25.0f; s += 0.001f) {
            const ivec3 v = voxelAt(o + d * s);
            if (t.world.getBlock(v) != kAir) {
                march = v;
                break;
            }
        }
        ASSERT_EQ(hit.has_value(), march.has_value()) << i;
        if (hit) {
            EXPECT_EQ(hit->block, *march) << i;
            const vec3 entry = o + d * hit->distance;
            // The entry point lies on the face named by the normal, and the voxel in
            // front of that face is empty (that's where "place" would put a block).
            ASSERT_NE(hit->normal, ivec3(0)) << i;
            for (int a = 0; a < 3; ++a) {
                const f32 lo = static_cast<f32>(hit->block[a]);
                if (hit->normal[a] != 0)
                    EXPECT_NEAR(entry[a], hit->normal[a] > 0 ? lo + 1.0f : lo, 1e-3f) << i;
                else
                    EXPECT_TRUE(entry[a] >= lo - 1e-3f && entry[a] <= lo + 1.0f + 1e-3f) << i;
            }
            EXPECT_EQ(t.world.getBlock(hit->block + hit->normal), kAir) << i;
            ++compared;
        }
    }
    EXPECT_GT(compared, 50);
}

// ---- Region files -------------------------------------------------------------

namespace {
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        static std::atomic<int> counter{0};
        path = std::filesystem::temp_directory_path() /
               ("dc_world_test_" + std::to_string(std::random_device{}()) + "_" + std::to_string(counter++));
        std::filesystem::remove_all(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

ChunkData patterned(u32 seed) {
    ChunkData c;
    for (u32 i = 0; i < kChunkVolume; i += 1 + (seed % 7))
        c.set(i, static_cast<BlockId>(1 + (i + seed) % 5));
    return c;
}

void expectSame(const ChunkData& a, const ChunkData& b) {
    std::vector<BlockId> da(kChunkVolume), db(kChunkVolume);
    a.copyTo(da);
    b.copyTo(db);
    EXPECT_EQ(da, db);
}
} // namespace

TEST(RegionStore, SaveFlushReopenLoad) {
    TempDir dir;
    const ChunkCoord coords[] = {{0, 0, 0}, {1, -2, 3}, {-1, -1, -1}, {15, 15, 15}, {16, 0, 0}, {-17, -300, 40}};
    {
        auto store = RegionStore::open(dir.path);
        ASSERT_TRUE(store);
        u32 seed = 0;
        for (const ChunkCoord& c : coords)
            EXPECT_TRUE(store->saveChunk(c, patterned(seed++)));
        // Buffered chunks are visible before a flush.
        auto early = store->loadChunk({1, -2, 3});
        ASSERT_TRUE(early);
        expectSame(*early, patterned(1));
        EXPECT_TRUE(store->flush());
    }
    // r.0.0.0 holds the first four chunks; the others land in their own regions.
    EXPECT_TRUE(std::filesystem::exists(dir.path / "r.0.0.0.dcr"));
    EXPECT_TRUE(std::filesystem::exists(dir.path / "r.-1.-1.-1.dcr"));
    EXPECT_TRUE(std::filesystem::exists(dir.path / "r.-2.-19.2.dcr"));

    auto store = RegionStore::open(dir.path);
    ASSERT_TRUE(store);
    u32 seed = 0;
    for (const ChunkCoord& c : coords) {
        auto loaded = store->loadChunk(c);
        ASSERT_TRUE(loaded) << c.v.x << "," << c.v.y << "," << c.v.z;
        expectSame(*loaded, patterned(seed++));
    }
    EXPECT_FALSE(store->loadChunk({2, 2, 2}));    // same region, never saved
    EXPECT_FALSE(store->loadChunk({99, 99, 99})); // region file absent
}

TEST(RegionStore, DestructorFlushesAndOverwritesWin) {
    TempDir dir;
    {
        auto store = RegionStore::open(dir.path);
        store->saveChunk({3, 3, 3}, ChunkData{2});
        store->flush();
        store->saveChunk({3, 3, 3}, ChunkData{4}); // newer version, flushed by the destructor
    }
    auto store = RegionStore::open(dir.path);
    auto c = store->loadChunk({3, 3, 3});
    ASSERT_TRUE(c);
    EXPECT_EQ(c->get(0u), 4);
}

TEST(RegionStore, CompactsWhenMostlyGarbage) {
    TempDir dir;
    const auto file = dir.path / "r.0.0.0.dcr";
    auto store = RegionStore::open(dir.path);
    // Noisy chunks barely compress, so rewriting them piles up dead blobs fast.
    std::mt19937 rng(5);
    auto noisy = [&] {
        ChunkData c;
        for (u32 i = 0; i < kChunkVolume; ++i)
            c.set(i, static_cast<BlockId>(rng() % 200));
        return c;
    };
    std::uintmax_t largest = 0;
    ChunkData last;
    for (int round = 0; round < 40; ++round) {
        last = noisy();
        store->saveChunk({1, 1, 1}, last);
        ASSERT_TRUE(store->flush());
        largest = std::max(largest, std::filesystem::file_size(file));
    }
    EXPECT_LT(std::filesystem::file_size(file), largest); // compaction happened at least once
    EXPECT_LT(std::filesystem::file_size(file), 4u << 20);
    auto loaded = store->loadChunk({1, 1, 1});
    ASSERT_TRUE(loaded);
    expectSame(*loaded, last);
}

TEST(RegionStore, CorruptBlobIsRejectedNotCrashed) {
    TempDir dir;
    {
        auto store = RegionStore::open(dir.path);
        store->saveChunk({0, 0, 0}, patterned(3));
    }
    const auto file = dir.path / "r.0.0.0.dcr";
    {
        // Flip a byte inside the blob (after the 64 KiB table); zstd's checksum catches it.
        std::FILE* f = std::fopen(file.string().c_str(), "r+b");
        ASSERT_TRUE(f);
        std::fseek(f, 16 + 4096 * 16 + 20, SEEK_SET);
        const int ch = std::fgetc(f);
        std::fseek(f, -1, SEEK_CUR);
        std::fputc(ch ^ 0x5A, f);
        std::fclose(f);
    }
    auto store = RegionStore::open(dir.path);
    EXPECT_FALSE(store->loadChunk({0, 0, 0}));
}

TEST(RegionStore, MetaRoundTrip) {
    TempDir dir;
    {
        auto store = RegionStore::open(dir.path);
        EXPECT_FALSE(store->loadMeta());
        EXPECT_TRUE(store->saveMeta({0xDEADBEEFCAFEull, 1, 123456789ull}));
    }
    auto store = RegionStore::open(dir.path);
    auto meta = store->loadMeta();
    ASSERT_TRUE(meta);
    EXPECT_EQ(meta->seed, 0xDEADBEEFCAFEull);
    EXPECT_EQ(meta->formatVersion, 1u);
    EXPECT_EQ(meta->gameTick, 123456789ull);
}

TEST(RegionStore, WorldSaveLoadRoundTrip) {
    // The deliverable end to end: edit a world, save every chunk, load into a fresh world.
    TempDir dir;
    TestWorld a(1);
    a.world.setBlock({-7, -20, 3}, a.blocks.hellrock);
    a.world.setBlock({12, 30, -1}, a.blocks.grass);
    {
        auto store = RegionStore::open(dir.path);
        a.world.forEachChunk([&](ChunkCoord c, const ChunkData& d) { store->saveChunk(c, d); });
        ASSERT_TRUE(store->flush());
    }
    TestWorld b(0);
    auto store = RegionStore::open(dir.path);
    for (i32 y = -1; y < 1; ++y)
        for (i32 z = -1; z < 1; ++z)
            for (i32 x = -1; x < 1; ++x) {
                auto c = store->loadChunk({x, y, z});
                ASSERT_TRUE(c);
                b.world.insertChunk({x, y, z}, std::move(*c));
            }
    EXPECT_EQ(b.world.getBlock({-7, -20, 3}), a.blocks.hellrock);
    EXPECT_EQ(b.world.getBlock({12, 30, -1}), a.blocks.grass);
    EXPECT_EQ(b.world.getBlock({0, 0, 0}), kAir);
}

// ---- Light interface (header PR; propagation itself is tested with its implementation) ----

TEST(LightInterface, PackingRoundTrips) {
    using namespace dc::world;
    for (dc::u32 s = 0; s <= 15; ++s)
        for (dc::u32 b = 0; b <= 15; ++b) {
            const dc::u8 p = packLight(s, b);
            EXPECT_EQ(skyLightOf(p), s);
            EXPECT_EQ(blockLightOf(p), b);
        }
    ChunkNeighborhood n;
    EXPECT_EQ(n.lightAt(0, 0, 0), packLight(kMaxLight, 0)); // no light data = full sky
}

TEST(LightInterface, VertexLightBitsDefaultToFullSky) {
    using dc::meshing::PackedVertex;
    const auto v = PackedVertex::make(32, 32, 32, dc::world::Face::NegZ, 3, 0xFFFF, 32, 32);
    EXPECT_EQ(v.skyLight(), 15u);
    EXPECT_EQ(v.blockLight(), 0u);
    EXPECT_EQ(v.word0 >> 23, 0u); // unlit meshes keep the pre-light bit pattern
    const auto w = PackedVertex::make(1, 2, 3, dc::world::Face::PosY, 1, 7, 4, 5, 6, 13);
    EXPECT_EQ(w.skyLight(), 6u);
    EXPECT_EQ(w.blockLight(), 13u);
    EXPECT_EQ(w.x(), 1u);
    EXPECT_EQ(w.ao(), 1u);
    EXPECT_EQ(w.texture(), 7u);
    EXPECT_EQ(w.v(), 5u);
    EXPECT_EQ(w.word0 >> 31, 0u);
}
