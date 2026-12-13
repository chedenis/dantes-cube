// WS0 reference implementation of the camera maths. WS4 owns this file.

#include "dc/client/camera.hpp"

#include <algorithm>

#include <glm/gtc/matrix_transform.hpp>

namespace dc::client {

vec3 FirstPersonCamera::forward() const {
    const f32 cp = glm::cos(pitch);
    return {-glm::sin(yaw) * cp, glm::sin(pitch), -glm::cos(yaw) * cp};
}

vec3 FirstPersonCamera::right() const { return {glm::cos(yaw), 0.0f, -glm::sin(yaw)}; }

void FirstPersonCamera::addLook(vec2 d) {
    constexpr f32 kLimit = glm::radians(89.5f);
    yaw += d.x;
    pitch = std::clamp(pitch + d.y, -kLimit, kLimit);
}

mat4 FirstPersonCamera::viewMatrix() const { return glm::lookAt(position, position + forward(), kUp); }

mat4 FirstPersonCamera::projectionMatrix(f32 aspect) const {
    mat4 p = glm::perspective(verticalFovRadians, aspect, nearPlane, farPlane);
    p[1][1] *= -1.0f; // Vulkan clip space has +Y down
    return p;
}

world::Ray FirstPersonCamera::crosshairRay() const { return {position, forward()}; }

render::View FirstPersonCamera::makeView(const render::Viewport& vp, f32 aspect, f32 viewDistance) const {
    render::View v;
    v.position = position;
    v.viewMatrix = viewMatrix();
    v.projMatrix = projectionMatrix(aspect);
    v.viewport = vp;
    v.viewDistance = viewDistance;
    return v;
}

} // namespace dc::client
