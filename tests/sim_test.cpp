#include <gtest/gtest.h>

#include "dc/sim/server.hpp"
#include "dc/sim/sim.hpp"

using namespace dc;
using namespace dc::sim;

TEST(ChunksInRadius, NearestFirstAndSpherical) {
    const auto chunks = chunksInRadius(world::ChunkCoord(10, -3, 2), 2);
    ASSERT_FALSE(chunks.empty());
    EXPECT_EQ(chunks.front(), world::ChunkCoord(10, -3, 2));
    EXPECT_EQ(chunks.size(), 33u); // lattice points with x^2+y^2+z^2 <= 4
    EXPECT_TRUE(chunksInRadius({}, -1).empty());
}

TEST(Sim, TicksAndTracksPlayers) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Sim sim(r, SimConfig{});
    const net::PlayerId p = sim.addPlayer("Dante");
    EXPECT_NE(p, net::kInvalidPlayer);
    net::PlayerCommand cmd;
    cmd.player = p;
    cmd.sequence = 3;
    const TickResult res = sim.tick(std::span(&cmd, 1));
    EXPECT_EQ(res.tick, 1u);
    ASSERT_EQ(res.acks.size(), 1u);
    EXPECT_EQ(res.acks[0].lastSequence, 3u);
    EXPECT_FALSE(sim.chunksNear(p).empty());
    sim.removePlayer(p);
    EXPECT_EQ(sim.player(p), nullptr);
}

TEST(Server, RunsFixedTicks) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    Server server(r, ServerConfig{}, nullptr);
    server.update(1.0 / 30.0 + 1e-6);
    server.update(1.0 / 30.0);
    EXPECT_EQ(server.stats().tick, 2u);
}
