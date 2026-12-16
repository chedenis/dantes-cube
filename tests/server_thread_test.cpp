// The single-player server on its own thread (game/client/server_thread.hpp).

#include "server_thread.hpp"

#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "dc/world/block.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace dc;

namespace {
sim::ServerConfig quietServer() {
    sim::ServerConfig c;
    c.sim.spawnCreatures = false;
    c.sim.viewRadiusChunks = 1;
    return c;
}

net::Tick tickOf(game::ServerThread& t, const sim::Server& s) {
    auto hold = t.lock();
    return s.stats().tick;
}
} // namespace

TEST(ServerThread, TicksOnItsOwnAndStandsStillWhenPaused) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    net::LoopbackNetwork net;
    sim::Server server(r, quietServer(), net.createServer());
    std::atomic<f64> seconds{0.0};
    std::atomic<bool> otherThread{false};
    const std::thread::id main = std::this_thread::get_id();
    {
        game::ServerThread thread(server, [&](sim::Server&, f64 s) {
            seconds.store(seconds.load() + s);
            if (std::this_thread::get_id() != main)
                otherThread.store(true);
        });
        // Nobody calls update() here: the thread does, at 30 ticks a second.
        for (int i = 0; i < 400 && tickOf(thread, server) < 5; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        EXPECT_GE(tickOf(thread, server), 5u);
        EXPECT_TRUE(otherThread.load());
        EXPECT_GT(seconds.load(), 0.1);

        thread.setPaused(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(40)); // let a running update finish
        const net::Tick paused = tickOf(thread, server);
        std::this_thread::sleep_for(std::chrono::milliseconds(200)); // six ticks' worth
        EXPECT_EQ(tickOf(thread, server), paused);

        thread.setPaused(false);
        for (int i = 0; i < 400 && tickOf(thread, server) <= paused; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        EXPECT_GT(tickOf(thread, server), paused);
    }
    // Stopped: the server is ours again and stays where it was.
    const net::Tick stopped = server.stats().tick;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(server.stats().tick, stopped);
}

TEST(ServerThread, TryLockGivesUpWhileHeld) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    net::LoopbackNetwork net;
    sim::Server server(r, quietServer(), net.createServer());
    game::ServerThread thread(server);
    auto held = thread.lock();
    std::atomic<bool> got{true};
    std::thread([&] { got.store(thread.tryLock().owns_lock()); }).join();
    EXPECT_FALSE(got.load());
    held.unlock();
    std::thread([&] { got.store(thread.tryLock().owns_lock()); }).join();
    // The server thread may hold it for a moment; it is free most of the time.
    for (int i = 0; i < 50 && !got.load(); ++i)
        std::thread([&] { got.store(thread.tryLock().owns_lock()); }).join();
    EXPECT_TRUE(got.load());
}
