// See server_thread.hpp.

#include "server_thread.hpp"

#include <chrono>

namespace dc::game {
namespace {
// Wake a little more often than the 30 Hz tick so a tick starts close to when it is due.
constexpr std::chrono::milliseconds kWakeInterval{5};
} // namespace

ServerThread::ServerThread(sim::Server& server, AfterUpdate afterUpdate)
    : m_server(server), m_afterUpdate(std::move(afterUpdate)) {
    m_thread = std::thread([this] { run(); });
}

ServerThread::~ServerThread() {
    m_stop.store(true, std::memory_order_relaxed);
    m_thread.join();
}

void ServerThread::run() {
    using Clock = std::chrono::steady_clock;
    Clock::time_point last = Clock::now();
    while (!m_stop.load(std::memory_order_relaxed)) {
        const Clock::time_point now = Clock::now();
        const f64 elapsed = std::chrono::duration<f64>(now - last).count();
        last = now;
        const f64 seconds = m_paused.load(std::memory_order_relaxed) ? 0.0 : elapsed;
        {
            std::lock_guard lock(m_mutex);
            m_server.update(seconds);
            if (m_afterUpdate)
                m_afterUpdate(m_server, seconds);
        }
        std::this_thread::sleep_until(now + kWakeInterval);
    }
}

} // namespace dc::game
