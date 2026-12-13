// First-person camera maths (WS4). The crosshair pick ray is the camera's
// forward axis, which is exactly the ray through the centre of its viewport.

#include "dc/client/camera.hpp"

#include <algorithm>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace dc::client {

vec3 FirstPersonCamera::forward() const {
    const f32 cp = glm::cos(pitch);
    return {-glm::sin(yaw) * cp, glm::sin(pitch), -glm::cos(yaw) * cp};
}

vec3 FirstPersonCamera::right() const {
    return {glm::cos(yaw), 0.0f, -glm::sin(yaw)};
}

void FirstPersonCamera::addLook(vec2 d) {
    constexpr f32 kLimit = glm::radians(89.5f);
    constexpr f32 kPi = glm::pi<f32>();
    // Keep yaw in [-pi, pi) so hours of turning do not lose float precision.
    yaw = yaw + d.x;
    if (yaw >= kPi || yaw < -kPi)
        yaw -= glm::two_pi<f32>() * glm::floor((yaw + kPi) / glm::two_pi<f32>());
    pitch = std::clamp(pitch + d.y, -kLimit, kLimit);
}

mat4 FirstPersonCamera::viewMatrix() const {
    return glm::lookAt(position, position + forward(), kUp);
}

mat4 FirstPersonCamera::projectionMatrix(f32 aspect) const {
    mat4 p = glm::perspective(verticalFovRadians, aspect, nearPlane, farPlane);
    p[1][1] *= -1.0f; // Vulkan clip space has +Y down
    return p;
}

world::Ray FirstPersonCamera::crosshairRay() const {
    return {position, forward()};
}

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
