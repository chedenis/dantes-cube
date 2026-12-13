// PackedVertex bit layout (meshing/vertex.hpp): the shaders decode the same bits.

#include "dc/meshing/vertex.hpp"

#include <gtest/gtest.h>

using namespace dc;
using dc::meshing::PackedVertex;
using dc::world::Face;

TEST(PackedVertexLayout, CubeModeKeepsUvAndHasNoFlags) {
    const PackedVertex v = PackedVertex::make(31, 32, 5, Face::NegZ, 2, 0xBEEF, 32, 17);
    EXPECT_EQ(v.word0, 31u | (32u << 6) | (5u << 12) | (5u << 18) | (2u << 21));
    EXPECT_EQ(v.word1, 0xBEEFu | (32u << 16) | (17u << 22));
    EXPECT_FALSE(v.planar());
    EXPECT_FALSE(v.cutout());
    EXPECT_EQ(v.u(), 32u);
    EXPECT_EQ(v.v(), 17u);
    // Without the planar bit the eighths read as whole voxels.
    EXPECT_EQ(v.x8(), 31u * 8);
    EXPECT_EQ(v.y8(), 32u * 8);
}

TEST(PackedVertexLayout, PlanarModeStoresEighthsInTheUvField) {
    const PackedVertex v = PackedVertex::makePlanar(5 * 8 + 3, 32 * 8, 7, Face::PosY, 3, 0x1234, true);
    EXPECT_TRUE(v.planar());
    EXPECT_TRUE(v.cutout());
    EXPECT_EQ(v.x(), 5u);
    EXPECT_EQ(v.y(), 32u);
    EXPECT_EQ(v.z(), 0u);
    EXPECT_EQ(v.x8(), 43u);
    EXPECT_EQ(v.y8(), 256u);
    EXPECT_EQ(v.z8(), 7u);
    EXPECT_EQ(v.texture(), 0x1234u);
    EXPECT_EQ(v.face(), Face::PosY);
    EXPECT_EQ(v.ao(), 3u);
    // Exact bits: eighths at 16..24, planar 28, cutout 29; word0 bits 23..31 untouched.
    EXPECT_EQ(v.word1, 0x1234u | (3u << 16) | (0u << 19) | (7u << 22) | (1u << 28) | (1u << 29));
    EXPECT_EQ(v.word0 >> 23, 0u);
    EXPECT_FALSE(PackedVertex::makePlanar(0, 0, 0, Face::PosX, 3, 1, false).cutout());
}
