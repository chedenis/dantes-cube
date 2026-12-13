#pragma once
// Scripted input for demos and recordings (WS7): walks, digs, builds and looks
// around without a person, so the Milestone 1 demo can be captured on a
// machine with no keyboard, mouse or gamepad. Driven by game time, so a run
// with a fixed time step is reproducible frame for frame.

#include <array>

#include "dc/core/types.hpp"
#include "dc/platform/input.hpp"

namespace dc::game {

class Autopilot {
public:
    // heading: extra yaw (radians) for player 1's walk, to pick a route through a given world.
    // The default suits the default seed: open ground to dig in and build on.
    explicit Autopilot(f32 heading = 1.57f) : m_heading(heading) {}

    // Input for local player `player` at game time t (seconds since start), dt = frame time.
    platform::InputSnapshot input(u32 player, f64 t, f32 dt);

private:
    std::array<f32, platform::kMaxLocalPlayers> m_pitch{}; // pitch we have asked for so far
    std::array<f64, platform::kMaxLocalPlayers> m_lastClick{};
    f32 m_heading = 0.0f;
    bool m_turned = false;
};

} // namespace dc::game
