#include <gtest/gtest.h>

#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/replicator.hpp"
#include "dc/net/transport.hpp"

using namespace dc;
using namespace dc::net;

TEST(Protocol, MessageTypeTagging) {
    EXPECT_EQ(messageType(Message{ClientHello{}}), MessageType::ClientHello);
    EXPECT_EQ(messageType(Message{ServerUpdate{}}), MessageType::ServerUpdate);
    const auto bytes = encodeMessage(Message{Disconnect{"bye"}});
    ASSERT_FALSE(bytes.empty());
    EXPECT_EQ(static_cast<MessageType>(bytes[0]), MessageType::Disconnect);
}

TEST(ClientWorld, AppliesChunksEditsAndEntities) {
    world::BlockRegistry r;
    const auto b = world::registerCoreBlocks(r);
    ClientWorld cw(r);

    ServerUpdate u;
    u.tick = 5;
    u.chunks.push_back({world::ChunkCoord(0, 0, 0), world::encodeChunk(world::ChunkData{})});
    u.edits.push_back({ivec3(1, 2, 3), b.stone, 1});
    EntityState e;
    e.id = 7;
    u.entities.push_back(e);
    u.acks.push_back({1, 10, {}});
    cw.apply(u);

    EXPECT_EQ(cw.world().getBlock({1, 2, 3}), b.stone);
    EXPECT_EQ(cw.entities().size(), 1u);
    EXPECT_EQ(cw.lastServerTick(), 5u);
    ASSERT_TRUE(cw.latestAck(1));
    EXPECT_EQ(cw.latestAck(1)->lastSequence, 10u);

    ServerUpdate gone;
    gone.tick = 6;
    gone.despawned.push_back(7);
    gone.unloadChunks.push_back(world::ChunkCoord(0, 0, 0));
    cw.apply(gone);
    EXPECT_TRUE(cw.entities().empty());
    EXPECT_FALSE(cw.world().hasChunk({0, 0, 0}));
}

TEST(Loopback, CreatesEndpoints) {
    LoopbackNetwork net;
    auto server = net.createServer();
    auto client = net.connectClient();
    ASSERT_TRUE(server && client);
    EXPECT_TRUE(server->isServer());
    EXPECT_FALSE(client->isServer());
}
