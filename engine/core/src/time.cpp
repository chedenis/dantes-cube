#include "dc/core/time.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

namespace dc {
namespace {
const auto g_epoch = std::chrono::steady_clock::now();
}

u64 nowNanoseconds() {
    return static_cast<u64>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_epoch).count());
}

void FixedTicker::advance(f64 seconds) {
    // Clamp so a long stall (debugger, loading) does not cause a spiral of catch-up ticks.
    m_accumulator = std::min(m_accumulator + std::max(seconds, 0.0), m_step * m_maxTicks);
}

bool FixedTicker::consumeTick() {
    if (m_accumulator + 1e-9 < m_step)
        return false;
    m_accumulator = std::max(m_accumulator - m_step, 0.0);
    return true;
}

void sleepFor(f64 seconds) {
    if (seconds > 0.0)
        std::this_thread::sleep_for(std::chrono::duration<f64>(seconds));
}

} // namespace dc
