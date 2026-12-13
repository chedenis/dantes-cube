#pragma once
// Debug fly camera: noclip, no gravity, moves where it looks. Mouse or right
// stick looks, WASD or left stick moves, Jump rises, Crouch sinks, Sprint is
// faster. Real walking (gravity, collision) is dc::world::stepMovement (WS8).

#include "dc/client/camera.hpp"
#include "dc/platform/input.hpp"

namespace dc::sandbox {

struct DebugFlyCamera {
    client::FirstPersonCamera camera;
    f32 speed = 8.0f; // metres per second
    f32 sprintMultiplier = 4.0f;

    void update(const platform::InputSnapshot& input, f32 dt);
};

} // namespace dc::sandbox
