#include "dc/creatures/interpolation.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dc::creatures {
namespace {

f32 lerpAngle(f32 a, f32 b, f32 t) {
    constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
    f32 d = std::fmod(b - a, kTwoPi);
    if (d > std::numbers::pi_v<f32>)
        d -= kTwoPi;
    else if (d < -std::numbers::pi_v<f32>)
        d += kTwoPi;
    return a + d * t;
}

} // namespace

EntityInterpolator::EntityInterpolator(f32 delayTicks) : m_delay(delayTicks) {}

void EntityInterpolator::push(net::Tick tick, std::span<const net::EntityState> entities,
                              std::span<const net::EntityId> despawned) {
    for (net::EntityId id : despawned)
        m_tracks.erase(id);
    for (const net::EntityState& e : entities) {
        Track& t = m_tracks[e.id];
        if (t.count > 0) {
            const Sample& newest = t.samples[t.count - 1];
            if (tick <= newest.tick)
                continue; // late or duplicate
            if (e.health < newest.state.health)
                t.hurt = 1.0f;
        }
        if (t.count == kHistory) {
            std::move(t.samples.begin() + 1, t.samples.end(), t.samples.begin());
            --t.count;
        }
        t.samples[t.count++] = {tick, e};
    }
    m_newest = std::max(m_newest, tick);
}

void EntityInterpolator::update(f32 dt, f32 tickRateHz, std::vector<SmoothedEntity>& out) {
    out.clear();
    const f64 target = static_cast<f64>(m_newest) - static_cast<f64>(m_delay);
    if (!m_clockStarted || std::abs(m_renderTick - target) > 6.0) {
        m_renderTick = target;
        m_clockStarted = true;
    } else {
        m_renderTick += static_cast<f64>(std::max(dt, 0.0f) * tickRateHz);
        m_renderTick += (target - m_renderTick) * 0.05; // drift toward the ideal delay
    }
    for (auto& [id, t] : m_tracks) {
        SmoothedEntity s;
        const Sample& newest = t.samples[t.count - 1];
        s.state = newest.state;
        if (t.count >= 2) {
            // The pair around the render time; past the newest, extrapolate a
            // little along the last pair; before the oldest, hold the oldest.
            usize i = 0;
            while (i + 2 < t.count && static_cast<f64>(t.samples[i + 1].tick) <= m_renderTick)
                ++i;
            const Sample& a = t.samples[i];
            const Sample& b = t.samples[i + 1];
            const f64 span = static_cast<f64>(b.tick - a.tick);
            const f32 alpha =
                static_cast<f32>(std::clamp((m_renderTick - static_cast<f64>(a.tick)) / span, 0.0, 1.25));
            s.state = alpha < 1.0f ? a.state : b.state; // discrete fields (anim, health) of the state reached
            s.state.position = glm::mix(a.state.position, b.state.position, alpha);
            s.state.yaw = lerpAngle(a.state.yaw, b.state.yaw, std::min(alpha, 1.0f));
            s.state.pitch = glm::mix(a.state.pitch, b.state.pitch, std::min(alpha, 1.0f));
            s.state.velocity = glm::mix(a.state.velocity, b.state.velocity, std::min(alpha, 1.0f));
        }
        // Walk phase from horizontal distance covered: ~one stride per 0.9 m.
        if (t.hasLast) {
            const vec3 d = s.state.position - t.lastPos;
            const f32 dist = std::sqrt(d.x * d.x + d.z * d.z) + std::abs(d.y) * 0.3f;
            t.phase = std::fmod(t.phase + dist * 7.0f, 2.0f * std::numbers::pi_v<f32> * 64.0f);
        }
        t.lastPos = s.state.position;
        t.hasLast = true;
        t.hurt = std::max(0.0f, t.hurt - dt * 3.0f);
        s.walkPhase = t.phase;
        s.hurt = t.hurt;
        out.push_back(s);
    }
}

} // namespace dc::creatures
