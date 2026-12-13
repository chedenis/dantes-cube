// Player movement against voxels (WS8). Shared by the server sim and client
// prediction, so it must stay deterministic: no randomness, no time queries,
// no dependence on iteration order of containers.
//
// Each step: pick the wish velocity from input and yaw, accelerate toward it,
// apply gravity (or fly), then move one axis at a time (Y, X, Z), stopping at
// the first solid voxel layer in the way. The sweep tests every voxel layer
// the box passes through, so even a 60 m/s fall cannot tunnel through a floor.

#include "dc/world/physics.hpp"

#include "dc/world/fluid.hpp"
#include "dc/world/world.hpp"

#include "swim.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace dc::world {
namespace {

// Slack for float error at voxel boundaries. Boxes that touch a voxel face
// (or overlap it by less than this) do not count as inside it.
constexpr f32 kEps = 1e-3f;

i32 floorI(f32 v) {
    return static_cast<i32>(std::floor(v));
}
i32 ceilI(f32 v) {
    return static_cast<i32>(std::ceil(v));
}

// Voxel index range [lo, hi] a box covers on one axis, ignoring touching faces.
void coverRange(const Aabb& box, int axis, i32& lo, i32& hi) {
    lo = floorI(box.min[axis] + kEps);
    hi = ceilI(box.max[axis] - kEps) - 1;
}

bool layerBlocked(const Aabb& box, int axis, i32 layer, const SolidQuery& isSolid) {
    const int a1 = (axis + 1) % 3;
    const int a2 = (axis + 2) % 3;
    i32 lo1, hi1, lo2, hi2;
    coverRange(box, a1, lo1, hi1);
    coverRange(box, a2, lo2, hi2);
    for (i32 i = lo1; i <= hi1; ++i)
        for (i32 j = lo2; j <= hi2; ++j) {
            ivec3 v(0);
            v[axis] = layer;
            v[a1] = i;
            v[a2] = j;
            if (isSolid(v))
                return true;
        }
    return false;
}

// Returns how far the box can move along `axis` (same sign as delta, |result| <= |delta|).
f32 sweepAxis(const Aabb& box, int axis, f32 delta, const SolidQuery& isSolid, bool& blocked) {
    blocked = false;
    if (delta > 0.0f) {
        const i32 first = ceilI(box.max[axis] - kEps);
        const i32 last = ceilI(box.max[axis] + delta - kEps) - 1;
        for (i32 layer = first; layer <= last; ++layer)
            if (layerBlocked(box, axis, layer, isSolid)) {
                blocked = true;
                return std::clamp(static_cast<f32>(layer) - box.max[axis], 0.0f, delta);
            }
    } else if (delta < 0.0f) {
        const i32 first = floorI(box.min[axis] + kEps) - 1;
        const i32 last = floorI(box.min[axis] + delta + kEps);
        for (i32 layer = first; layer >= last; --layer)
            if (layerBlocked(box, axis, layer, isSolid)) {
                blocked = true;
                return std::clamp(static_cast<f32>(layer + 1) - box.min[axis], delta, 0.0f);
            }
    }
    return delta;
}

bool boxBlocked(const Aabb& box, const SolidQuery& isSolid) {
    i32 lo[3], hi[3];
    for (int a = 0; a < 3; ++a)
        coverRange(box, a, lo[a], hi[a]);
    for (i32 y = lo[1]; y <= hi[1]; ++y)
        for (i32 z = lo[2]; z <= hi[2]; ++z)
            for (i32 x = lo[0]; x <= hi[0]; ++x)
                if (isSolid({x, y, z}))
                    return true;
    return false;
}

f32 approach(f32 current, f32 target, f32 maxDelta) {
    if (current < target)
        return std::min(current + maxDelta, target);
    return std::max(current - maxDelta, target);
}

} // namespace

Aabb playerBounds(const MoveState& s, const PlayerShape& shape) {
    const f32 h = s.crouching ? shape.crouchHeight : shape.height;
    return {s.position - vec3(shape.halfWidth, 0.0f, shape.halfWidth),
            s.position + vec3(shape.halfWidth, h, shape.halfWidth)};
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    return stepMovement(state, input, isSolid, FluidQuery{}, dt, shape, tuning);
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid,
                       const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape, const MoveTuning& tuning) {
    MoveState s = state;
    if (!(dt > 0.0f))
        return s;

    // Crouch; standing up needs head room.
    if (input.crouch && !input.fly) {
        s.crouching = true;
    } else if (s.crouching) {
        MoveState standing = s;
        standing.crouching = false;
        if (!boxBlocked(playerBounds(standing, shape), isSolid))
            s.crouching = false;
    }

    // Wish direction from yaw: yaw 0 looks down -Z, positive yaw turns toward -X.
    const f32 sy = std::sin(input.yaw);
    const f32 cy = std::cos(input.yaw);
    const vec3 forward(-sy, 0.0f, -cy);
    const vec3 right(cy, 0.0f, -sy);
    vec2 move = glm::clamp(input.move, vec2(-1.0f), vec2(1.0f));
    const f32 len = glm::length(move);
    if (len > 1.0f)
        move /= len;
    const Immersion imm = fluidAt ? playerImmersion(s, fluidAt, shape) : Immersion{};
    const f32 depth = imm.fluid != Fluid::None ? detail::submersion(s, fluidAt) : 0.0f;
    const bool fluidBelow = imm.fluid != Fluid::None && detail::fluidBelowFeet(s, fluidAt);
    const detail::SwimMode swim = detail::swimMode(imm, depth, fluidBelow, input);
    const f32 surfaceY = s.position.y + depth; // fluid surface over the feet (when depth > 0)
    const f32 wade = swim == detail::SwimMode::Wading ? (imm.fluid == Fluid::Lava ? 0.5f : 0.8f) : 1.0f;
    const f32 speed =
        (s.crouching ? tuning.crouchSpeed : (input.sprint ? tuning.sprintSpeed : tuning.walkSpeed)) * wade;
    const vec3 wish = (right * move.x + forward * move.y) * speed;

    const f32 accel = (s.onGround || input.fly ? tuning.groundAccel : tuning.airAccel) * dt;
    if (swim != detail::SwimMode::Swimming) {
        s.velocity.x = approach(s.velocity.x, wish.x, accel);
        s.velocity.z = approach(s.velocity.z, wish.z, accel);
    }

    if (swim == detail::SwimMode::Swimming) {
        detail::swimVelocity(s, input, imm, depth, right, forward, move, tuning, dt);
    } else if (input.fly) {
        const f32 up = (input.jump ? 1.0f : 0.0f) - (input.crouch ? 1.0f : 0.0f);
        s.velocity.y = approach(s.velocity.y, up * speed, tuning.groundAccel * dt);
    } else {
        if (input.jump && s.onGround)
            s.velocity.y = tuning.jumpVelocity;
        s.velocity.y = std::max(s.velocity.y - tuning.gravity * dt, -tuning.maxFallSpeed);
    }

    // Move Y first so landing is resolved before sliding along walls.
    bool blocked = false;
    bool hitWall = false;
    ivec3 wallDir{0};
    const f32 vyBefore = s.velocity.y;
    s.onGround = false;
    static constexpr int kAxes[3] = {1, 0, 2};
    for (int axis : kAxes) {
        const f32 delta = s.velocity[axis] * dt;
        const f32 moved = sweepAxis(playerBounds(s, shape), axis, delta, isSolid, blocked);
        s.position[axis] += moved;
        if (blocked) {
            if (axis == 1 && delta < 0.0f)
                s.onGround = true;
            if (axis != 1) {
                hitWall = true;
                wallDir[axis] = delta > 0.0f ? 1 : -1;
            }
            s.velocity[axis] = 0.0f;
        }
    }
    // In water or lava, swimming or wading into a ledge climbs out, with jump
    // held or just pushing toward it. The ledge is the first spot in front
    // with room to stand, at most three blocks above the feet, and its top must
    // sit between a block below the surface (a lip under a floating swimmer)
    // and a block above it. Once per climb (not while already rising), near
    // the surface only. A taller wall or a deep underwater step gives no
    // boost, so holding jump can't hop up walls or bounce along the bottom.
    const bool pushing = wallDir != ivec3(0) && glm::dot(vec2(wish.x, wish.z), vec2(wallDir.x, wallDir.z)) > 0.3f * speed;
    if (swim != detail::SwimMode::None && depth > 0.0f && hitWall && (input.jump || pushing) && vyBefore < 1.0f &&
        depth < detail::kClimbOutDepth) {
        // Every voxel column the box's blocked face touches (one or two along
        // the face): the ledge is high enough for all of them.
        const Aabb box = playerBounds(s, shape);
        const f32 probe = 0.05f;
        const int axis = wallDir.x != 0 ? 0 : 2;
        const int side = 2 - axis;
        const f32 at = wallDir[axis] > 0 ? box.max[axis] + probe : box.min[axis] - probe;
        const i32 lo = static_cast<i32>(std::floor(box.min[side] + kEps));
        const i32 hi = static_cast<i32>(std::ceil(box.max[side] - kEps)) - 1;
        const i32 feetY = static_cast<i32>(std::floor(s.position.y + kEps));
        std::optional<i32> top; // first free voxel above solid ground in front, with head room
        for (i32 c = lo; c <= hi; ++c) {
            ivec3 v(0);
            v[axis] = static_cast<i32>(std::floor(at));
            v[side] = c;
            std::optional<i32> colTop;
            for (i32 y = feetY; y <= feetY + 3 && !colTop; ++y) {
                v.y = y;
                if (!isSolid(v) && !isSolid(v + ivec3(0, 1, 0)) && (y == feetY || isSolid(v - ivec3(0, 1, 0))))
                    colTop = y;
            }
            if (!colTop) {
                top.reset();
                break;
            }
            top = top ? std::max(*top, *colTop) : *colTop;
        }
        // Measured from the waterline, which is what the player sees as the
        // floor: a bank one block above the water climbs out even from
        // shallow water where it is two blocks above the bottom.
        if (top && static_cast<f32>(*top) >= surfaceY - 1.0f && static_cast<f32>(*top) <= surfaceY + 1.01f) {
            const f32 rise = std::max(static_cast<f32>(*top) - s.position.y, 0.0f) + 0.4f; // margin: discrete steps lose a little
            const f32 exitV = swim == detail::SwimMode::Swimming
                                  ? tuning.fluidExitVelocity * (imm.fluid == Fluid::Lava ? 0.85f : 1.0f)
                                  : 0.0f;
            const f32 v = std::max(std::sqrt(2.0f * tuning.gravity * std::min(rise, 2.6f)), exitV);
            s.velocity.y = std::max(s.velocity.y, v);
        }
    }
    // Standing still on the ground still counts as grounded (no downward motion this step).
    if (!s.onGround && !input.fly && s.velocity.y <= 0.0f) {
        bool below = false;
        sweepAxis(playerBounds(s, shape), 1, -2.0f * kEps, isSolid, below);
        s.onGround = below;
    }
    return s;
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const World& world, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    const BlockRegistry& reg = world.registry();
    return stepMovement(
        state, input, [&](ivec3 v) { return reg.isSolid(world.getBlock(v)); },
        [&](ivec3 v) { return reg.fluid(world.getBlock(v)); }, dt, shape, tuning);
}

bool overlapsVoxel(const Aabb& box, ivec3 voxel) {
    const vec3 vmin(voxel);
    const vec3 vmax = vmin + vec3(1.0f);
    return box.min.x < vmax.x && box.max.x > vmin.x && box.min.y < vmax.y && box.max.y > vmin.y &&
           box.min.z < vmax.z && box.max.z > vmin.z;
}

} // namespace dc::world
