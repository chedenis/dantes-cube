#include <gtest/gtest.h>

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

TEST(RegionStore, InMemoryRoundTrip) {
    auto store = RegionStore::open("unused");
    ASSERT_TRUE(store);
    ChunkData c(4);
    EXPECT_TRUE(store->saveChunk({1, -2, 3}, c));
    auto loaded = store->loadChunk({1, -2, 3});
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->get(0u), 4);
    EXPECT_FALSE(store->loadChunk({0, 0, 0}));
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
