#include <gtest/gtest.h>

#include "dc/meshing/mesher.hpp"
#include "dc/meshing/vertex.hpp"

using namespace dc;
using namespace dc::meshing;

TEST(PackedVertex, PacksAndUnpacksEveryField) {
    constexpr auto v = PackedVertex::make(32, 17, 0, world::Face::NegZ, 3, 4321, 32, 5);
    static_assert(v.x() == 32 && v.y() == 17 && v.z() == 0);
    EXPECT_EQ(v.face(), world::Face::NegZ);
    EXPECT_EQ(v.ao(), 3u);
    EXPECT_EQ(v.texture(), 4321);
    EXPECT_EQ(v.u(), 32u);
    EXPECT_EQ(v.v(), 5u);
}

TEST(PackedVertex, BitLayoutIsFrozen) {
    // The shader decodes these exact bits; update chunk.vert if this test changes.
    const auto v = PackedVertex::make(1, 1, 1, world::Face::NegX, 1, 1, 1, 1);
    EXPECT_EQ(v.word0, 1u | (1u << 6) | (1u << 12) | (1u << 18) | (1u << 21));
    EXPECT_EQ(v.word1, 1u | (1u << 16) | (1u << 22));
}

TEST(Mesher, EmptyNeighborhoodGivesEmptyMesh) {
    world::BlockRegistry r;
    world::ChunkNeighborhood n;
    n.coord = world::ChunkCoord(2, -1, 0);
    const MeshData m = meshChunk(n, r);
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.coord, n.coord);
    EXPECT_EQ(m.quadCount() * 4, m.vertices.size());
}
