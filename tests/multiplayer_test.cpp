// End-to-end multiplayer: a headless authoritative server and two clients.
// A block edit by one client must show up in the other client's world, over
// in-process loopback (single player / split screen path) and over
// GameNetworkingSockets on localhost (online path).

#include "dc/core/time.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "net_test_client.hpp"

#include <functional>
#include <gtest/gtest.h>

using namespace dc;
using dc::test::NetTestClient;

namespace {

constexpr f64 kTick = 1.0 / 30.0;

// A solid surface block a few metres from spawn, and the voxel above it.
// Set by Fixture from the generator (flat terrain, so every column matches spawn).
ivec3 kGround{3, -1, 0};
ivec3 kPlaced{3, 0, 0};

struct Fixture {
    world::BlockRegistry registry;
    world::CoreBlocks blocks = world::registerCoreBlocks(registry);

    static sim::ServerConfig config() {
        sim::ServerConfig c;
        c.sim.viewRadiusChunks = 2;           // keeps the tests fast
        c.sim.generator.surfaceAmplitude = 0; // flat, cave-free terrain
        c.sim.generator.caveDensity = 0.0f;
        c.sim.spawnCreatures = false;         // these tests count player entities
        return c;
    }

    Fixture() {
        const sim::ServerConfig c = config();
        const worldgen::Generator gen(registry, c.sim.seed, c.sim.generator);
        kGround = {3, gen.surfaceHeight(3, 0), 0};
        kPlaced = kGround + ivec3(0, 1, 0);
    }
};

net::EditRequest place(world::BlockId block) {
    return {net::EditKind::Place, kGround, {0, 1, 0}, block};
}
net::EditRequest dig(ivec3 voxel) {
    return {net::EditKind::Break, voxel, {0, 1, 0}, world::kAir};
}

bool hasGround(NetTestClient& c) {
    return c.world().world().hasChunk(world::chunkOf(kGround));
}

// Loopback: deterministic simulated time.
bool runLoopback(sim::Server& server, net::LoopbackNetwork& network, std::vector<NetTestClient*> clients,
                 const std::function<bool()>& done, int maxTicks = 300) {
    for (int i = 0; i < maxTicks; ++i) {
        for (NetTestClient* c : clients) {
            c->pump();
            c->tick();
        }
        server.update(kTick);
        network.advanceTime(kTick);
        for (NetTestClient* c : clients)
            c->pump();
        if (done())
            return true;
    }
    return false;
}

// Real network: wall-clock time.
[[maybe_unused]] bool runRealtime(sim::Server& server, std::vector<NetTestClient*> clients,
                                  const std::function<bool()>& done, f64 timeoutSeconds = 10.0) {
    Stopwatch total;
    Stopwatch frame;
    f64 sinceTick = 0.0;
    while (total.elapsedSeconds() < timeoutSeconds) {
        const f64 dt = frame.elapsedSeconds();
        frame.reset();
        sinceTick += dt;
        for (NetTestClient* c : clients)
            c->pump();
        if (sinceTick >= kTick) {
            sinceTick = 0.0;
            for (NetTestClient* c : clients)
                c->tick();
        }
        server.update(dt);
        if (done())
            return true;
        sleepFor(0.002);
    }
    return false;
}

} // namespace

TEST(Multiplayer, LoopbackEditReplicatesToOtherClient) {
    Fixture f;
    net::LoopbackNetwork network;
    sim::Server server(f.registry, Fixture::config(), network.createServer());
    NetTestClient a(f.registry, network.connectClient(), {"Dante"});
    NetTestClient b(f.registry, network.connectClient(), {"Virgil"});

    ASSERT_TRUE(runLoopback(server, network, {&a, &b},
                            [&] { return a.welcomed() && b.welcomed() && hasGround(a) && hasGround(b); }));
    EXPECT_EQ(server.stats().clients, 2u);
    EXPECT_EQ(server.stats().players, 2u);
    EXPECT_TRUE(f.registry.isSolid(b.world().world().getBlock(kGround)));

    // A places stone; B sees it.
    a.tick(place(f.blocks.stone));
    ASSERT_TRUE(runLoopback(
        server, network, {&a, &b}, [&] { return b.world().world().getBlock(kPlaced) == f.blocks.stone; },
        10));
    EXPECT_EQ(a.world().world().getBlock(kPlaced), f.blocks.stone);
    EXPECT_EQ(server.sim().world().getBlock(kPlaced), f.blocks.stone);

    // B breaks it; A sees air again.
    b.tick(dig(kPlaced));
    ASSERT_TRUE(runLoopback(
        server, network, {&a, &b}, [&] { return a.world().world().getBlock(kPlaced) == world::kAir; }, 10));

    // Both clients see both player entities.
    EXPECT_EQ(a.world().entities().size(), 2u);
    EXPECT_EQ(b.world().entities().size(), 2u);
}

TEST(Multiplayer, LoopbackSurvivesLatencyAndLoss) {
    Fixture f;
    net::LinkConditions bad;
    bad.latencyMs = 60.0f;
    bad.jitterMs = 20.0f;
    bad.lossPercent = 20.0f;
    bad.duplicatePercent = 5.0f;
    net::LoopbackNetwork network(bad);
    sim::Server server(f.registry, Fixture::config(), network.createServer());
    NetTestClient a(f.registry, network.connectClient(), {"Dante"});
    NetTestClient b(f.registry, network.connectClient(), {"Virgil"});

    ASSERT_TRUE(runLoopback(server, network, {&a, &b},
                            [&] { return a.welcomed() && b.welcomed() && hasGround(a) && hasGround(b); }));
    // Commands go unreliable; the edit rides along in repeated packets until acknowledged.
    a.tick(place(f.blocks.stone));
    ASSERT_TRUE(runLoopback(
        server, network, {&a, &b}, [&] { return b.world().world().getBlock(kPlaced) == f.blocks.stone; },
        120));
    EXPECT_EQ(server.sim().world().getBlock(kPlaced), f.blocks.stone);
}

TEST(Multiplayer, SplitScreenClientGetsOnePlayerPerName) {
    Fixture f;
    net::LoopbackNetwork network;
    sim::Server server(f.registry, Fixture::config(), network.createServer());
    NetTestClient couch(f.registry, network.connectClient(), {"P1", "P2", "P3", "P4"});
    ASSERT_TRUE(runLoopback(server, network, {&couch}, [&] { return couch.welcomed() && hasGround(couch); }));
    EXPECT_EQ(couch.players().size(), 4u);
    EXPECT_EQ(server.stats().clients, 1u);
    EXPECT_EQ(server.stats().players, 4u);

    NetTestClient tooMany(f.registry, network.connectClient(), {"1", "2", "3", "4", "5"});
    ASSERT_TRUE(runLoopback(server, network, {&tooMany}, [&] { return tooMany.disconnected(); }, 10));
    EXPECT_FALSE(tooMany.welcomed());
    EXPECT_NE(tooMany.disconnectReason().find("local players"), std::string::npos);
}

TEST(Multiplayer, DisconnectDespawnsPlayer) {
    Fixture f;
    net::LoopbackNetwork network;
    sim::Server server(f.registry, Fixture::config(), network.createServer());
    NetTestClient a(f.registry, network.connectClient(), {"Dante"});
    auto b = std::make_unique<NetTestClient>(f.registry, network.connectClient(),
                                             std::vector<std::string>{"Virgil"});
    ASSERT_TRUE(runLoopback(server, network, {&a, b.get()}, [&] {
        return a.world().entities().size() == 2 && b->world().entities().size() == 2;
    }));
    b.reset();
    ASSERT_TRUE(runLoopback(server, network, {&a}, [&] { return a.world().entities().size() == 1; }, 10));
    EXPECT_EQ(server.stats().players, 1u);
}

TEST(Multiplayer, GnsLocalhostEditReplicatesToOtherClient) {
    constexpr u16 kPort = 27531;
    Fixture f;
    auto serverTransport = net::createGnsServer(kPort);
#if !DC_WITH_GNS
    ASSERT_EQ(serverTransport, nullptr);
    GTEST_SKIP() << "built without DC_WITH_GNS";
#else
    ASSERT_NE(serverTransport, nullptr);
    sim::Server server(f.registry, Fixture::config(), std::move(serverTransport));
    const std::string address = "127.0.0.1:" + std::to_string(kPort);
    NetTestClient a(f.registry, net::createGnsClient(address), {"Dante"});
    NetTestClient b(f.registry, net::createGnsClient(address), {"Virgil", "Beatrice"}); // split screen online
    ASSERT_TRUE(a.valid());
    ASSERT_TRUE(b.valid());

    ASSERT_TRUE(runRealtime(server, {&a, &b},
                            [&] { return a.welcomed() && b.welcomed() && hasGround(a) && hasGround(b); }));
    EXPECT_EQ(server.stats().clients, 2u);
    EXPECT_EQ(server.stats().players, 3u);

    a.tick(place(f.blocks.stone));
    ASSERT_TRUE(
        runRealtime(server, {&a, &b}, [&] { return b.world().world().getBlock(kPlaced) == f.blocks.stone; }));
    b.tick(dig(kPlaced));
    ASSERT_TRUE(
        runRealtime(server, {&a, &b}, [&] { return a.world().world().getBlock(kPlaced) == world::kAir; }));
    EXPECT_GT(a.transport().stats(net::kServerConnection).bytesReceived, 0u);
#endif
}

TEST(Multiplayer, ChatReachesEveryoneAndWhispersOnlyTheirTarget) {
    Fixture f;
    net::LoopbackNetwork network;
    sim::Server server(f.registry, Fixture::config(), network.createServer());
    NetTestClient a(f.registry, network.connectClient(), {"Dante"});
    NetTestClient b(f.registry, network.connectClient(), {"Virgil"});
    NetTestClient c(f.registry, network.connectClient(), {"Beatrice"});
    ASSERT_TRUE(runLoopback(server, network, {&a, &b, &c},
                            [&] { return a.welcomed() && b.welcomed() && c.welcomed(); }));
    const auto saw = [](const NetTestClient& n, net::ChatKind kind, std::string_view text) {
        return std::any_of(n.chat().begin(), n.chat().end(),
                           [&](const net::ChatMessage& m) { return m.kind == kind && m.text == text; });
    };
    a.say("hello all");
    ASSERT_TRUE(runLoopback(server, network, {&a, &b, &c}, [&] {
        return saw(a, net::ChatKind::Chat, "hello all") && saw(b, net::ChatKind::Chat, "hello all") &&
               saw(c, net::ChatKind::Chat, "hello all");
    }, 30));
    EXPECT_TRUE(saw(c, net::ChatKind::System, "Dante joined the game"));

    a.say("/msg Virgil psst");
    ASSERT_TRUE(runLoopback(server, network, {&a, &b, &c}, [&] { return saw(b, net::ChatKind::Whisper, "psst"); }, 30));
    for (int i = 0; i < 5; ++i)
        runLoopback(server, network, {&a, &b, &c}, [] { return false; }, 1);
    EXPECT_FALSE(saw(c, net::ChatKind::Whisper, "psst"));
    // The sender's confirmation goes to the sender only.
    EXPECT_TRUE(std::any_of(a.chat().begin(), a.chat().end(),
                            [](const net::ChatMessage& m) { return m.kind == net::ChatKind::Feedback; }));
    EXPECT_FALSE(std::any_of(b.chat().begin(), b.chat().end(),
                             [](const net::ChatMessage& m) { return m.kind == net::ChatKind::Feedback; }));
}
