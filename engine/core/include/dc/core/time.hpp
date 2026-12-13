#pragma once
// Monotonic time. All engine timing uses these, never wall-clock time.

#include "dc/core/types.hpp"

namespace dc {

// Nanoseconds since an arbitrary process-local epoch (steady clock).
u64 nowNanoseconds();
inline f64 nowSeconds() { return static_cast<f64>(nowNanoseconds()) * 1e-9; }

class Stopwatch {
public:
    Stopwatch() : m_start(nowNanoseconds()) {}
    void reset() { m_start = nowNanoseconds(); }
    u64 elapsedNanoseconds() const { return nowNanoseconds() - m_start; }
    f64 elapsedMilliseconds() const { return static_cast<f64>(elapsedNanoseconds()) * 1e-6; }
    f64 elapsedSeconds() const { return static_cast<f64>(elapsedNanoseconds()) * 1e-9; }

private:
    u64 m_start;
};

// Fixed-timestep accumulator used by the sim (30 Hz) and any fixed-rate loop.
//     ticker.advance(frameSeconds); while (ticker.consumeTick()) sim.tick(...);
class FixedTicker {
public:
    explicit FixedTicker(f64 hz, u32 maxTicksPerAdvance = 5) : m_step(1.0 / hz), m_maxTicks(maxTicksPerAdvance) {}

    void advance(f64 seconds);
    bool consumeTick();
    f64 step() const { return m_step; }
    // 0..1 progress toward the next tick, for render interpolation.
    f64 alpha() const { return m_accumulator / m_step; }

private:
    f64 m_step;
    f64 m_accumulator = 0.0;
    u32 m_maxTicks;
};

void sleepFor(f64 seconds);

} // namespace dc
