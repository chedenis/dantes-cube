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

// Floating: the surface settles this far above the feet (head and shoulders
// out). Swimming starts this deep; jump held floats a little higher.
constexpr f32 kFloatDepth = 1.15f;
constexpr f32 kSwimDepth = 0.6f;
constexpr f32 kDeepWater = 1.5f; // swimming even when standing on the bottom
constexpr f32 kJumpFloatDepth = 0.85f;
constexpr f32 kFloatStiffness = 3.0f; // vertical speed per metre away from the float depth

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

f32 submersion(const MoveState& s, const FluidQuery& fluidAt) {
    if (!fluidAt)
        return 0.0f;
    const i32 x = static_cast<i32>(std::floor(s.position.x));
    const i32 z = static_cast<i32>(std::floor(s.position.z));
    const i32 y0 = static_cast<i32>(std::floor(s.position.y + 0.05f));
    // The surface is the top of the highest fluid voxel in an unbroken run
    // from the feet up (checked a few voxels: deeper than that is "deep").
    i32 y = y0;
    while (y < y0 + 3 && fluidAt(ivec3(x, y, z)) != Fluid::None)
        ++y;
    if (y == y0)
        return 0.0f;
    return static_cast<f32>(y) - s.position.y;
}

bool fluidBelowFeet(const MoveState& s, const FluidQuery& fluidAt) {
    return fluidAt && sample(fluidAt, s.position - vec3(0.0f, 0.3f, 0.0f)) != Fluid::None;
}

SwimMode swimMode(const Immersion& imm, f32 depth, bool fluidBelow, const MoveInput& input) {
    if (input.fly || imm.fluid == Fluid::None)
        return SwimMode::None;
    // Water about a block deep over a floor is wading (jumps work as on land);
    // swimming needs water under the feet too, or real depth.
    return (depth >= kSwimDepth && fluidBelow) || depth >= kDeepWater ? SwimMode::Swimming : SwimMode::Wading;
}

void swimVelocity(MoveState& s, const MoveInput& input, const Immersion& imm, f32 depth, vec3 right, vec3 forward,
                  vec2 move, const MoveTuning& t, f32 dt) {
    const bool lava = imm.fluid == Fluid::Lava;
    const f32 scale = lava ? t.lavaSpeedScale : 1.0f;
    const f32 speed = t.swimSpeed * (input.sprint ? 1.4f : 1.0f) * scale;
    // Forward swims where the camera looks: down to dive, up to rise. A small
    // dead zone around level keeps an everyday glance from diving.
    const f32 pitch = std::clamp(input.pitch, -1.5707964f, 1.5707964f);
    const f32 dead = 0.2f;
    const f32 tilt = std::abs(pitch) <= dead ? 0.0f : (pitch - std::copysign(dead, pitch)) / (1.5707964f - dead) * 1.5707964f;
    const f32 along = move.y * std::cos(tilt);
    const f32 vertical = move.y * std::sin(tilt); // [-1, 1]
    const vec3 wish = (right * move.x + forward * along) * speed;
    const f32 accel = t.swimAccel * dt;
    s.velocity.x = approach(s.velocity.x, wish.x, accel);
    s.velocity.z = approach(s.velocity.z, wish.z, accel);

    // Vertical speed eases toward a target, so nothing snaps. Near the
    // surface the target shrinks with the distance to the float depth: the
    // player glides into place and rests there instead of bouncing out of
    // the water and falling back in.
    const f32 surfaceCap = (depth - kJumpFloatDepth) * kFloatStiffness * 2.0f; // never swim up out of the water
    f32 target;
    if (input.crouch)
        target = -t.swimDownSpeed * scale;
    else if (lava)
        target = input.jump ? t.swimUpSpeed * scale : -t.floatSpeed; // lava has no buoyancy: sink slowly
    else if (input.jump)
        target = std::min(t.swimUpSpeed, surfaceCap);
    else if (vertical < -0.05f)
        target = vertical * speed; // looking down: dive
    else if (vertical > 0.05f)
        target = std::min(vertical * speed, std::max(surfaceCap, 0.0f)); // looking up: rise to the surface
    else
        target = std::clamp((depth - kFloatDepth) * kFloatStiffness, -t.floatSpeed, t.floatSpeed);
    // Climbing out onto a ledge (stepMovement's boost): a ballistic hop under
    // gravity, so the water doesn't brake it halfway.
    if (s.velocity.y > t.swimUpSpeed * scale + 0.5f) {
        s.velocity.y -= t.gravity * dt;
        return;
    }
    // Fast entry speeds bleed off quickly (water drag grows with speed).
    const f32 drag = std::abs(s.velocity.y - target) * 6.0f * dt;
    s.velocity.y = approach(s.velocity.y, target, accel + drag);
}

} // namespace detail
} // namespace dc::world
