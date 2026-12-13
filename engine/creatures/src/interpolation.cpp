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
        if (t.hasB) {
            if (tick <= t.b.tick)
                continue; // late or duplicate
            if (e.health < t.b.state.health)
                t.hurt = 1.0f;
            t.a = t.b;
            t.hasA = true;
        }
        t.b = {tick, e};
        t.hasB = true;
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
        s.state = t.b.state;
        if (t.hasA && t.b.tick > t.a.tick) {
            const f64 span = static_cast<f64>(t.b.tick - t.a.tick);
            const f32 alpha = static_cast<f32>(
                std::clamp((m_renderTick - static_cast<f64>(t.a.tick)) / span, 0.0, 1.25));
            s.state.position = glm::mix(t.a.state.position, t.b.state.position, alpha);
            s.state.yaw = lerpAngle(t.a.state.yaw, t.b.state.yaw, std::min(alpha, 1.0f));
            s.state.pitch = glm::mix(t.a.state.pitch, t.b.state.pitch, std::min(alpha, 1.0f));
            if (alpha < 1.0f) // the newest anim only once we have reached its state
                s.state.anim = t.a.state.anim;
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
