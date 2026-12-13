// Demo script (WS7). Player 1: look around while the world streams in, walk
// and hop forward, dig a few blocks out of the ground, pick another block and
// build a short wall, then turn to look at it. Players 2-4 (split screen)
// wander off in their own directions and dig now and then.

#include "autopilot.hpp"

#include <cmath>

namespace dc::game {
namespace {

void hold(platform::InputSnapshot& s, platform::Action a) { s.down.set(static_cast<usize>(a)); }
void tap(platform::InputSnapshot& s, platform::Action a) {
    s.down.set(static_cast<usize>(a));
    s.pressed.set(static_cast<usize>(a));
}

} // namespace

platform::InputSnapshot Autopilot::input(u32 player, f64 t, f32 dt) {
    using platform::Action;
    platform::InputSnapshot s;
    s.connected = true;
    s.device = player == 0 ? platform::DeviceKind::KeyboardMouse : platform::DeviceKind::Gamepad;
    if (player >= platform::kMaxLocalPlayers)
        return s;
    f32& pitch = m_pitch[player];
    f32 targetPitch = 0.0f;
    f32 yawRate = 0.0f;
    auto clickEvery = [&](f64 period, Action a) {
        if (t - m_lastClick[player] >= period) {
            m_lastClick[player] = t;
            tap(s, a);
        }
    };

    if (player == 0) {
        if (t < 3.0) { // the world streams in; pan across it
            yawRate = 0.35f;
            targetPitch = -0.15f;
        } else if (t < 7.0) { // walk and hop over the hills
            s.move = {0.0f, 1.0f};
            hold(s, Action::Sprint);
            hold(s, Action::Jump);
            targetPitch = -0.2f;
            yawRate = 0.1f;
        } else if (t < 8.0) { // stop and look at the ground
            targetPitch = -0.75f;
        } else if (t < 10.5) { // dig in
            targetPitch = -0.75f;
            clickEvery(0.45, Action::Break);
        } else if (t < 11.0) { // pick a different block
            if (t - m_lastClick[player] >= 0.2) {
                m_lastClick[player] = t;
                tap(s, Action::NextItem);
            }
            targetPitch = -0.45f;
        } else if (t < 14.0) { // build, sweeping sideways
            targetPitch = -0.45f;
            yawRate = 0.25f;
            clickEvery(0.3, Action::Place);
        } else { // step back and look at the result
            yawRate = -0.12f;
            targetPitch = -0.3f;
            if (t < 16.0) {
                s.move = {0.0f, -1.0f};
                hold(s, Action::Jump);
            }
        }
    } else {
        const f32 phase = static_cast<f32>(player) * 2.1f;
        const f32 tf = static_cast<f32>(t);
        yawRate = 0.25f * std::sin(tf * 0.4f + phase);
        targetPitch = -0.3f + 0.15f * std::sin(tf * 0.7f + phase);
        if (t > 2.0) {
            s.move = {0.3f * std::sin(tf * 0.5f + phase), 0.9f};
            hold(s, Action::Jump);
        }
        if (t > 8.0 && std::fmod(t + phase, 4.0) < 1.0) {
            targetPitch = -0.8f;
            clickEvery(0.5, Action::Break);
        }
    }

    // Steer pitch smoothly toward the target; report it as a look delta.
    const f32 dPitch = (targetPitch - pitch) * std::min(1.0f, 4.0f * dt);
    pitch += dPitch;
    s.look = {yawRate * dt, dPitch};
    if (player == 0 && !m_turned && t >= 3.0) { // face the chosen route once, before walking
        m_turned = true;
        s.look.x += m_heading;
    }
    return s;
}

} // namespace dc::game
