#pragma once
// Client-side smoothing of replicated entities. Server states arrive at 30 Hz
// (sometimes late or out of order); the client draws them a little in the
// past (keeping a few recent states per entity), interpolating between the
// two states around the render time, and
// tracks a walk phase per entity from the distance it covered so legs swing
// at the right speed.

#include <array>
#include <span>
#include <unordered_map>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"

namespace dc::creatures {

struct SmoothedEntity {
    net::EntityState state; // position and yaw interpolated
    f32 walkPhase = 0.0f;   // radians
    f32 hurt = 0.0f;        // 0..1, set when health dropped recently
};

class EntityInterpolator {
public:
    // delayTicks: how far behind the newest server tick to draw (2 = 67 ms at 30 Hz).
    explicit EntityInterpolator(f32 delayTicks = 2.0f);

    // Feed every ServerUpdate: its tick, entity states and despawns.
    void push(net::Tick tick, std::span<const net::EntityState> entities, std::span<const net::EntityId> despawned);

    // Advances the render clock by dt seconds (tickRateHz server ticks per second)
    // and writes every entity's state at the render time.
    void update(f32 dt, f32 tickRateHz, std::vector<SmoothedEntity>& out);

    f64 renderTick() const { return m_renderTick; }
    usize size() const { return m_tracks.size(); }

private:
    struct Sample {
        net::Tick tick = 0;
        net::EntityState state;
    };
    // Recent states, oldest first. More than the render delay, so the render
    // time always falls between two of them even when packets bunch up.
    static constexpr usize kHistory = 6;
    struct Track {
        std::array<Sample, kHistory> samples;
        usize count = 0;
        f32 phase = 0.0f;
        f32 hurt = 0.0f;
        vec3 lastPos{0.0f};
        bool hasLast = false;
    };
    std::unordered_map<net::EntityId, Track> m_tracks;
    net::Tick m_newest = 0;
    f64 m_renderTick = 0.0;
    bool m_clockStarted = false;
    f32 m_delay;
};

} // namespace dc::creatures
