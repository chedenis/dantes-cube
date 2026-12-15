#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/replicator.hpp"
#include "dc/net/transport.hpp"

#include <gtest/gtest.h>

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

// ---- Protocol encoding ------------------------------------------------------

namespace {
template <class T> T roundTrip(const T& msg) {
    const auto bytes = encodeMessage(Message{msg});
    auto decoded = decodeMessage(bytes);
    EXPECT_TRUE(decoded.has_value());
    EXPECT_TRUE(decoded && std::holds_alternative<T>(*decoded));
    return decoded && std::holds_alternative<T>(*decoded) ? std::get<T>(*decoded) : T{};
}
} // namespace

TEST(Protocol, RoundTripsEveryMessage) {
    ClientHello hello;
    hello.localPlayerNames = {"Dante", "Virgil"};
    EXPECT_EQ(roundTrip(hello).localPlayerNames, hello.localPlayerNames);

    ServerWelcome welcome;
    welcome.tick = 77;
    welcome.worldSeed = 0xDEADBEEFCAFEull;
    welcome.players = {3, 4};
    const auto w = roundTrip(welcome);
    EXPECT_EQ(w.tick, 77u);
    EXPECT_EQ(w.worldSeed, welcome.worldSeed);
    EXPECT_EQ(w.players, welcome.players);

    PlayerCommand cmd;
    cmd.player = 9;
    cmd.sequence = 1000;
    cmd.move.move = {0.5f, -1.0f};
    cmd.move.yaw = -2.25f;
    cmd.move.jump = true;
    cmd.move.fly = true;
    cmd.pitch = 0.3f;
    cmd.edit = {EditKind::Place, {-5, -600, 7}, {0, 0, -1}, 12};
    cmd.selectedSlot = 3;
    const auto c = roundTrip(ClientCommands{{cmd, cmd}}).commands;
    ASSERT_EQ(c.size(), 2u);
    EXPECT_EQ(c[1].sequence, 1000u);
    EXPECT_EQ(c[1].move.move, cmd.move.move);
    EXPECT_EQ(c[1].move.yaw, cmd.move.yaw);
    EXPECT_TRUE(c[1].move.jump && c[1].move.fly && !c[1].move.crouch && !c[1].move.sprint);
    EXPECT_EQ(c[1].edit.kind, EditKind::Place);
    EXPECT_EQ(c[1].edit.target, cmd.edit.target);
    EXPECT_EQ(c[1].edit.normal, cmd.edit.normal);
    EXPECT_EQ(c[1].edit.block, 12);
    EXPECT_EQ(c[1].selectedSlot, 3);

    ServerUpdate u;
    u.tick = 5;
    world::MoveState ms;
    ms.position = {1.0f, -2.0f, 3.5f};
    ms.onGround = true;
    u.acks.push_back({2, 40, ms});
    u.entities.push_back({7, EntityKind::Monster, 0, vec3(1.0f), vec3(-1.0f), 1.0f, -0.5f, false, true});
    u.despawned = {8, 9};
    u.edits.push_back({{1, 2, 3}, 4, 2});
    u.chunks.push_back({world::ChunkCoord(1, -2, 3), world::encodeChunk(world::ChunkData(4))});
    u.unloadChunks.push_back(world::ChunkCoord(-1, -1, -1));
    const auto d = roundTrip(u);
    EXPECT_EQ(d.tick, 5u);
    ASSERT_EQ(d.acks.size(), 1u);
    EXPECT_EQ(d.acks[0].state.position, ms.position);
    EXPECT_TRUE(d.acks[0].state.onGround);
    ASSERT_EQ(d.entities.size(), 1u);
    EXPECT_EQ(d.entities[0].kind, EntityKind::Monster);
    EXPECT_TRUE(d.entities[0].crouching);
    EXPECT_EQ(d.despawned, u.despawned);
    ASSERT_EQ(d.edits.size(), 1u);
    EXPECT_EQ(d.edits[0].voxel, ivec3(1, 2, 3));
    ASSERT_EQ(d.chunks.size(), 1u);
    EXPECT_EQ(d.chunks[0].coord, world::ChunkCoord(1, -2, 3));
    EXPECT_EQ(d.chunks[0].data, u.chunks[0].data);
    EXPECT_EQ(d.unloadChunks, u.unloadChunks);

    EXPECT_EQ(roundTrip(Disconnect{"bye"}).reason, "bye");
}

TEST(Protocol, RejectsMalformedInput) {
    EXPECT_FALSE(decodeMessage({}));
    const std::byte unknown[] = {std::byte{200}};
    EXPECT_FALSE(decodeMessage(unknown));

    ServerUpdate u;
    u.edits.push_back({{1, 2, 3}, 4, 2});
    auto bytes = encodeMessage(Message{u});
    for (usize n = 1; n < bytes.size(); ++n) // every truncation fails
        EXPECT_FALSE(decodeMessage(std::span(bytes).first(n))) << n;
    bytes.push_back(std::byte{0}); // trailing garbage fails
    EXPECT_FALSE(decodeMessage(bytes));

    // A count claiming billions of elements must not allocate them.
    std::vector<std::byte> huge = {static_cast<std::byte>(MessageType::ClientCommands), std::byte{0xFF},
                                   std::byte{0xFF}, std::byte{0xFF}, std::byte{0x7F}};
    EXPECT_FALSE(decodeMessage(huge));

    // Out-of-range enum.
    PlayerCommand cmd;
    auto c = encodeMessage(Message{ClientCommands{{cmd}}});
    c[1 + 4 + 4 + 4 + 8 + 4 + 1 + 4] = std::byte{9}; // edit.kind
    EXPECT_FALSE(decodeMessage(c));
}

// ---- Loopback transport ---------------------------------------------------

namespace {
std::vector<std::byte> payload(u8 v) {
    return {std::byte{v}};
}
std::vector<TransportEvent> drain(Transport& t) {
    std::vector<TransportEvent> out;
    t.receive(out);
    return out;
}
} // namespace

TEST(Loopback, ConnectsDeliversAndDisconnects) {
    LoopbackNetwork net;
    auto server = net.createServer();
    auto client = net.connectClient();
    auto se = drain(*server);
    ASSERT_EQ(se.size(), 1u);
    EXPECT_EQ(se[0].type, TransportEvent::Type::Connected);
    const ConnectionId id = se[0].connection;
    ASSERT_EQ(drain(*client).size(), 1u);

    ASSERT_TRUE(client->send(kServerConnection, Channel::Reliable, payload(1)));
    EXPECT_TRUE(drain(*server).empty()); // nothing until flush
    client->flush();
    se = drain(*server);
    ASSERT_EQ(se.size(), 1u);
    EXPECT_EQ(se[0].connection, id);
    EXPECT_EQ(se[0].payload, payload(1));

    server->send(id, Channel::Chunks, payload(2));
    server->flush();
    auto ce = drain(*client);
    ASSERT_EQ(ce.size(), 1u);
    EXPECT_EQ(ce[0].channel, Channel::Chunks);
    EXPECT_EQ(server->stats(id).messagesSent, 1u);

    client.reset();
    se = drain(*server);
    ASSERT_EQ(se.size(), 1u);
    EXPECT_EQ(se[0].type, TransportEvent::Type::Disconnected);
    EXPECT_FALSE(server->send(id, Channel::Reliable, payload(3)));
}

TEST(Loopback, LatencyLossAndReliableOrdering) {
    LinkConditions c;
    c.latencyMs = 100.0f;
    c.jitterMs = 50.0f;
    c.lossPercent = 30.0f;
    LoopbackNetwork net(c);
    auto server = net.createServer();
    auto client = net.connectClient();
    drain(*server);
    drain(*client);
    for (u8 i = 0; i < 100; ++i) {
        client->send(kServerConnection, Channel::Reliable, payload(i));
        client->send(kServerConnection, Channel::Unreliable, payload(i));
    }
    client->flush();
    EXPECT_TRUE(drain(*server).empty()); // still in flight
    net.advanceTime(10.0);
    std::vector<u8> reliable;
    usize unreliable = 0;
    for (const TransportEvent& e : drain(*server)) {
        if (e.channel == Channel::Reliable)
            reliable.push_back(static_cast<u8>(e.payload[0]));
        else
            ++unreliable;
    }
    ASSERT_EQ(reliable.size(), 100u); // reliable: nothing lost, order kept
    for (u8 i = 0; i < 100; ++i)
        EXPECT_EQ(reliable[i], i);
    EXPECT_LT(unreliable, 90u); // ~30% lost
    EXPECT_GT(unreliable, 50u);
}

// ---- Replicator -----------------------------------------------------------

namespace {
struct RepWorld {
    world::BlockRegistry registry;
    world::CoreBlocks blocks = world::registerCoreBlocks(registry);
    world::World world{registry};
    std::vector<world::ChunkCoord> coords;
    explicit RepWorld(i32 n) {
        for (i32 i = 0; i < n; ++i) {
            coords.emplace_back(i, 0, 0);
            world.insertChunk(coords.back(), world::ChunkData(blocks.stone));
        }
    }
};
} // namespace

TEST(Replicator, StreamsChunksWithinCapsNearestFirst) {
    RepWorld w(10);
    Replicator rep(ReplicatorSettings{4, 1u << 20});
    rep.addClient(1);
    ReplicationInput in;
    in.world = &w.world;
    in.wantedChunks = w.coords;
    usize total = 0;
    for (Tick t = 1; t <= 3; ++t) {
        in.tick = t;
        const ServerUpdate u = rep.buildUpdate(1, in);
        if (t == 1) {
            ASSERT_EQ(u.chunks.size(), 4u);
            EXPECT_EQ(u.chunks[0].coord, w.coords[0]);
        }
        total += u.chunks.size();
    }
    EXPECT_EQ(total, 10u); // each chunk once
    EXPECT_TRUE(rep.buildUpdate(1, in).chunks.empty());
    EXPECT_TRUE(rep.buildUpdate(2, in).chunks.empty()); // unknown client gets nothing
}

TEST(Replicator, ByteCapAlwaysAllowsOneChunk) {
    RepWorld w(3);
    Replicator rep(ReplicatorSettings{8, 1}); // 1 byte budget
    rep.addClient(1);
    ReplicationInput in;
    in.world = &w.world;
    in.wantedChunks = w.coords;
    EXPECT_EQ(rep.buildUpdate(1, in).chunks.size(), 1u);
}

TEST(Replicator, EditsOnlyForHeldChunksAndUnloadAfterGrace) {
    RepWorld w(2);
    Replicator rep;
    rep.addClient(1);
    ReplicationInput in;
    in.world = &w.world;
    in.tick = 1;
    in.wantedChunks = std::span(w.coords).first(1);
    const std::vector<BlockEdit> edits = {{{1, 1, 1}, 0, 1}, {{33, 1, 1}, 0, 1}}; // chunk 0 and chunk 1
    in.edits = edits;
    ServerUpdate u = rep.buildUpdate(1, in);
    EXPECT_EQ(u.chunks.size(), 1u);
    EXPECT_TRUE(u.edits.empty()); // chunk sent now already contains them

    in.tick = 2;
    u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.edits.size(), 1u); // only the held chunk's edit
    EXPECT_EQ(u.edits[0].voxel, ivec3(1, 1, 1));

    in.edits = {};
    in.wantedChunks = {};
    in.tick = 3;
    EXPECT_TRUE(rep.buildUpdate(1, in).unloadChunks.empty()); // grace period
    in.tick = 200;
    u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.unloadChunks.size(), 1u);
    EXPECT_EQ(u.unloadChunks[0], w.coords[0]);
}

TEST(Replicator, EntityInterestAndDespawn) {
    RepWorld w(1);
    Replicator rep;
    rep.addClient(1);
    std::vector<EntityState> entities(2);
    entities[0].id = 1;
    entities[0].position = {5.0f, 5.0f, 5.0f}; // chunk (0,0,0): wanted
    entities[1].id = 2;
    entities[1].position = {500.0f, 5.0f, 5.0f}; // far away
    ReplicationInput in;
    in.world = &w.world;
    in.wantedChunks = w.coords;
    in.entities = entities;
    ServerUpdate u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.entities.size(), 1u);
    EXPECT_EQ(u.entities[0].id, 1u);
    entities.erase(entities.begin());
    in.entities = entities;
    u = rep.buildUpdate(1, in);
    EXPECT_TRUE(u.entities.empty());
    EXPECT_EQ(u.despawned, std::vector<EntityId>{1});
}

TEST(ClientWorld, IgnoresStaleEntityUpdates) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    ClientWorld cw(r);
    ServerUpdate despawn;
    despawn.tick = 10;
    despawn.despawned = {7};
    ServerUpdate stale;
    stale.tick = 9;
    EntityState e;
    e.id = 7;
    stale.entities.push_back(e);
    stale.acks.push_back({1, 5, {}});
    cw.apply(despawn);
    cw.apply(stale); // arrived late on the unreliable channel
    EXPECT_TRUE(cw.entities().empty());
    EXPECT_FALSE(cw.latestAck(1));
}

TEST(Protocol, PlayerEntitiesCarryWornArmour) {
    ServerUpdate u;
    EntityState p;
    p.id = 3;
    p.kind = EntityKind::Player;
    p.armor = {11, 12, 0, 14};
    EntityState c;
    c.id = 4;
    c.kind = EntityKind::Creature;
    u.entities = {p, c};
    const auto decoded = roundTrip(u);
    ASSERT_EQ(decoded.entities.size(), 2u);
    EXPECT_EQ(decoded.entities[0].armor, p.armor);
    EXPECT_EQ(decoded.entities[1].armor, (std::array<u16, 4>{})); // only players send armour
    // Creatures pay nothing for it on the wire.
    ServerUpdate onlyPlayer, onlyCreature;
    onlyPlayer.entities = {p};
    onlyCreature.entities = {c};
    // Players send armour + food + shield + xp + mode; creatures send growth + flags (2).
    EXPECT_EQ(encodeMessage(Message{onlyPlayer}).size(), encodeMessage(Message{onlyCreature}).size() + 14u);
}

TEST(Protocol, PlayerEntitiesCarryTheFoodBar) {
    ServerUpdate u;
    EntityState p;
    p.id = 3;
    p.kind = EntityKind::Player;
    p.food = 13;
    EntityState c;
    c.id = 4;
    c.kind = EntityKind::Creature;
    c.food = 9; // not sent for creatures
    u.entities = {p, c};
    const auto decoded = roundTrip(u);
    ASSERT_EQ(decoded.entities.size(), 2u);
    EXPECT_EQ(decoded.entities[0].food, 13);
    EXPECT_EQ(decoded.entities[1].food, 0);
}

TEST(Protocol, ExperienceEnchantsAndStationsRoundTrip) {
    ServerUpdate u;
    EntityState p;
    p.id = 3;
    p.kind = EntityKind::Player;
    p.xpLevel = 31;
    p.xpBar = 200;
    EntityState orb;
    orb.id = 9;
    orb.kind = EntityKind::XpOrb;
    orb.count = 17;
    u.entities = {p, orb};

    InventorySnapshot inv;
    inv.player = 3;
    SlotState sword;
    sword.item = 40;
    sword.count = 1;
    sword.wear = 12;
    sword.enchants = {1, 3, 17, 1, 0, 0, 0, 0}; // keen 3, sturdy 1
    sword.repairCost = 2;
    inv.slots = {SlotState{}, sword};
    u.inventories = {inv};

    ContainerSnapshot table;
    table.player = 3;
    table.kind = ContainerKind::EnchantingTable;
    table.slots = {sword, SlotState{}};
    table.enchantOffers = {EnchantOfferState{3, 1, 1}, EnchantOfferState{12, 8, 2}, EnchantOfferState{30, 9, 1}};
    ContainerSnapshot anvil;
    anvil.player = 3;
    anvil.kind = ContainerKind::Anvil;
    anvil.slots = {sword, sword, sword};
    anvil.levelCost = 7;
    u.containers = {table, anvil};

    const auto decoded = roundTrip(u);
    ASSERT_EQ(decoded.entities.size(), 2u);
    EXPECT_EQ(decoded.entities[0].xpLevel, 31);
    EXPECT_EQ(decoded.entities[0].xpBar, 200);
    EXPECT_EQ(decoded.entities[1].kind, EntityKind::XpOrb);
    EXPECT_EQ(decoded.entities[1].count, 17);
    ASSERT_EQ(decoded.inventories.size(), 1u);
    EXPECT_EQ(decoded.inventories[0].slots, inv.slots);
    ASSERT_EQ(decoded.containers.size(), 2u);
    EXPECT_EQ(decoded.containers[0], table);
    EXPECT_EQ(decoded.containers[1], anvil);
}

TEST(Protocol, EnchantOpRoundTrips) {
    ClientCommands cc;
    PlayerCommand c;
    c.player = 1;
    c.inventory.op = InventoryOp::Enchant;
    c.inventory.to = 2;
    cc.commands = {c};
    const auto bytes = encodeMessage(Message{cc});
    const auto m = decodeMessage(bytes);
    ASSERT_TRUE(m.has_value());
    const auto& got = std::get<ClientCommands>(*m);
    ASSERT_EQ(got.commands.size(), 1u);
    EXPECT_EQ(got.commands[0].inventory.op, InventoryOp::Enchant);
    EXPECT_EQ(got.commands[0].inventory.to, 2);
}

TEST(Protocol, CreaturesCarryGrowthAndFlags) {
    ServerUpdate u;
    EntityState baby;
    baby.id = 5;
    baby.kind = EntityKind::Creature;
    baby.growth = 40;
    baby.creatureFlags = kCreatureTamed | kCreatureSitting;
    baby.owner = 2;
    EntityState p;
    p.id = 3;
    p.kind = EntityKind::Player;
    p.growth = 7; // not sent for players
    p.creatureFlags = kCreatureInLove;
    EntityState item;
    item.id = 6;
    item.kind = EntityKind::Item;
    u.entities = {baby, p, item};
    const auto decoded = roundTrip(u);
    ASSERT_EQ(decoded.entities.size(), 3u);
    EXPECT_EQ(decoded.entities[0].growth, 40);
    EXPECT_EQ(decoded.entities[0].creatureFlags, kCreatureTamed | kCreatureSitting);
    EXPECT_EQ(decoded.entities[0].owner, 2u);
    EXPECT_EQ(decoded.entities[1].growth, 255);
    EXPECT_EQ(decoded.entities[1].creatureFlags, 0);
    EXPECT_EQ(decoded.entities[2].growth, 255);
}
