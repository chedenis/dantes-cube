#include <gtest/gtest.h>

#include "dc/worldgen/generator.hpp"

using namespace dc;
using namespace dc::worldgen;

TEST(Generator, IsDeterministic) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Generator a(r, Seed{42});
    Generator b(r, Seed{42});
    for (world::ChunkCoord c : {world::ChunkCoord(0, -1, 0), world::ChunkCoord(3, -20, -7), world::ChunkCoord(0, 4, 0)})
        EXPECT_EQ(world::encodeChunk(a.generate(c)), world::encodeChunk(b.generate(c)));
}

TEST(Generator, SkyIsAirAndDeepIsSolid) {
    world::BlockRegistry r;
    const auto blocks = world::registerCoreBlocks(r);
    Generator g(r, Seed{1});
    EXPECT_TRUE(g.generate({0, 10, 0}).isEmpty());
    const auto hell = g.generate({0, -100, 0});
    EXPECT_TRUE(hell.isUniform());
    EXPECT_EQ(hell.get(0u), blocks.hellrock);
    EXPECT_EQ(g.stratumAt(-100 * 32), Stratum::Hell);
    EXPECT_EQ(g.stratumAt(100), Stratum::Sky);
}
