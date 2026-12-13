// Swimming (fluids). Deterministic like the rest of player movement: the
// server and client prediction run it with the same inputs and world.

#include "swim.hpp"

#include <algorithm>
#include <cmath>

namespace dc::world {
namespace {

Fluid sample(const FluidQuery& q, vec3 p) {
    return q(ivec3(static_cast<i32>(std::floor(p.x)), static_cast<i32>(std::floor(p.y)),
                   static_cast<i32>(std::floor(p.z))));
}

f32 approach(f32 current, f32 target, f32 maxDelta) {
    if (current < target)
        return std::min(current + maxDelta, target);
    return std::max(current - maxDelta, target);
}

} // namespace

Immersion playerImmersion(const MoveState& s, const FluidQuery& fluidAt, const PlayerShape& shape) {
    Immersion imm;
    if (!fluidAt)
        return imm;
    const f32 eye = s.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    const Fluid feet = sample(fluidAt, s.position + vec3(0.0f, 0.1f, 0.0f));
    const Fluid waist = sample(fluidAt, s.position + vec3(0.0f, 0.8f, 0.0f));
    const Fluid eyes = sample(fluidAt, s.position + vec3(0.0f, eye, 0.0f));
    imm.feet = feet != Fluid::None;
    imm.waist = waist != Fluid::None;
    imm.eyes = eyes != Fluid::None;
    imm.fluid = imm.waist ? waist : feet;
    return imm;
}

namespace detail {

SwimMode swimMode(const Immersion& imm, const MoveInput& input) {
    if (input.fly || imm.fluid == Fluid::None)
        return SwimMode::None;
    return imm.waist ? SwimMode::Swimming : SwimMode::Wading;
}

void swimVelocity(MoveState& s, const MoveInput& input, const Immersion& imm, vec3 wishDir, const MoveTuning& t,
                  f32 dt) {
    const bool lava = imm.fluid == Fluid::Lava;
    const f32 scale = lava ? t.lavaSpeedScale : 1.0f;
    const f32 speed = t.swimSpeed * (input.sprint ? 1.4f : 1.0f) * scale;
    const vec3 wish = wishDir * speed;
    const f32 accel = t.swimAccel * dt;
    s.velocity.x = approach(s.velocity.x, wish.x, accel);
    s.velocity.z = approach(s.velocity.z, wish.z, accel);

    f32 target;
    if (input.jump)
        target = t.swimUpSpeed * scale;
    else if (input.crouch)
        target = -t.swimDownSpeed * scale;
    else if (lava)
        target = -t.floatSpeed; // lava has no buoyancy: sink slowly
    else
        target = t.floatSpeed; // buoyant: rise until the waist leaves the water, then gravity pulls back (bobbing)
    // Fast entry speeds bleed off quickly (water drag grows with speed).
    const f32 drag = std::abs(s.velocity.y - target) * 6.0f * dt;
    s.velocity.y = approach(s.velocity.y, target, accel + drag);
}

} // namespace detail
} // namespace dc::world
