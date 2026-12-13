#pragma once
// First-person camera (frozen interface). WS4 owns the implementation.

#include "dc/core/types.hpp"
#include "dc/render/view.hpp"
#include "dc/world/raycast.hpp"

namespace dc::client {

struct FirstPersonCamera {
    vec3 position{0.0f};     // eye position
    f32 yaw = 0.0f;          // radians, see dc/core/types.hpp convention
    f32 pitch = 0.0f;        // radians, clamped to just under +-90 degrees
    f32 verticalFovRadians = glm::radians(75.0f);
    f32 nearPlane = 0.05f;
    f32 farPlane = 1024.0f;

    vec3 forward() const;    // unit look direction
    vec3 right() const;      // unit, horizontal
    void addLook(vec2 lookDelta); // x = yaw, y = pitch; clamps pitch

    mat4 viewMatrix() const;
    mat4 projectionMatrix(f32 aspect) const; // Vulkan conventions (depth 0..1)
    world::Ray crosshairRay() const;

    render::View makeView(const render::Viewport& viewport, f32 aspect, f32 viewDistance) const;
};

} // namespace dc::client
