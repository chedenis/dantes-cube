#pragma once
// Runs a single-player game's in-process server on a thread of its own, like
// Minecraft's integrated server, so a slow tick (a flood settling into caves,
// a crowd of creatures) never holds up a frame. The client still talks to the
// server only through the loopback transport, which is thread-safe.
//
// Anything else that touches the Sim from the frame thread (the coordinate
// HUD, the time-of-day flag, saving when the session ends) takes lock() or
// tryLock() first. Work that belongs with each tick (the discovery watcher,
// autosave) goes in the afterUpdate callback, which runs on the server thread
// with the lock held.

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

#include "dc/core/types.hpp"
#include "dc/sim/server.hpp"

namespace dc::game {

class ServerThread : NonCopyable {
public:
    // Called after every Server::update with the seconds it was given (0 while paused).
    using AfterUpdate = std::function<void(sim::Server&, f64 seconds)>;

    ServerThread(sim::Server& server, AfterUpdate afterUpdate = {});
    ~ServerThread(); // stops the thread; the server is left as the last update made it

    // A paused server keeps handling messages but its clock stands still.
    void setPaused(bool paused) { m_paused.store(paused, std::memory_order_relaxed); }

    // Holds the server still while the caller reads or changes the Sim.
    [[nodiscard]] std::unique_lock<std::mutex> lock() { return std::unique_lock(m_mutex); }
    // As lock(), but gives up instead of waiting for a tick to finish (check owns_lock()).
    [[nodiscard]] std::unique_lock<std::mutex> tryLock() { return std::unique_lock(m_mutex, std::try_to_lock); }

private:
    void run();

    sim::Server& m_server;
    AfterUpdate m_afterUpdate;
    std::mutex m_mutex;
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};

} // namespace dc::game
