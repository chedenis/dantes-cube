#include "fly_camera.hpp"

namespace dc::sandbox {

void DebugFlyCamera::update(const platform::InputSnapshot& in, f32 dt) {
    using platform::Action;
    camera.addLook(in.look);

    const f32 vertical = (in.isDown(Action::Jump) ? 1.0f : 0.0f) - (in.isDown(Action::Crouch) ? 1.0f : 0.0f);
    vec3 dir = camera.forward() * in.move.y + camera.right() * in.move.x + kUp * vertical;
    const f32 len2 = glm::dot(dir, dir);
    if (len2 > 1.0f)
        dir /= glm::sqrt(len2);

    const f32 v = speed * (in.isDown(Action::Sprint) ? sprintMultiplier : 1.0f);
    camera.position += dir * (v * dt);
}

} // namespace dc::sandbox
