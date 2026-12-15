// Player movement against voxels (WS8; shaped collision, step-up and
// ladders with block shapes; swimming with fluids). Shared by the server sim
// and client prediction, so it must stay deterministic: no randomness, no time
// queries, no dependence on iteration order of containers.
//
// Each step: pick the wish velocity from input and yaw, accelerate toward it,
// apply gravity (or fly, swim, or climb a ladder), then move one axis at a
// time (Y, X, Z). Every axis move clips against the collision boxes of all
// voxels the swept box touches, so even a 60 m/s fall cannot tunnel through a
// floor or a slab. On the ground, a blocked horizontal move retries raised by
// up to stepHeight (slabs, stairs) and keeps whichever got further.

#include "dc/world/physics.hpp"

#include "dc/world/fluid.hpp"
#include "dc/world/shapes.hpp"
#include "dc/world/world.hpp"

#include "swim.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace dc::world {
namespace {

// Slack for float error at boundaries. Boxes that touch a face (or overlap it
// by less than this) do not count as inside it.
constexpr f32 kEps = 1e-3f;

i32 floorI(f32 v) {
    return static_cast<i32>(std::floor(v));
}

VoxelCollision fullCube() {
    VoxelCollision c;
    c.boxes[0] = {vec3(0.0f), vec3(1.0f)};
    c.count = 1;
    return c;
}

// Calls fn(worldBox, collision) for every collision box of every voxel that
// `region` touches (touching faces included).
template <class Fn> void forEachBox(const Aabb& region, const CollisionQuery& query, Fn&& fn) {
    const ivec3 lo(floorI(region.min.x - kEps), floorI(region.min.y - kEps), floorI(region.min.z - kEps));
    const ivec3 hi(floorI(region.max.x + kEps), floorI(region.max.y + kEps), floorI(region.max.z + kEps));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x) {
                const VoxelCollision c = query({x, y, z});
                const vec3 o(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z));
                for (u32 i = 0; i < c.count && i < c.boxes.size(); ++i)
                    fn(Aabb{c.boxes[i].min + o, c.boxes[i].max + o});
            }
}

bool overlapsOn(const Aabb& a, const Aabb& b, int axis) {
    return a.min[axis] < b.max[axis] - kEps && a.max[axis] > b.min[axis] + kEps;
}

// Returns how far the box can move along `axis` (same sign as delta, |result| <= |delta|).
f32 sweepAxis(const Aabb& box, int axis, f32 delta, const CollisionQuery& query, bool& blocked) {
    blocked = false;
    if (delta == 0.0f)
        return 0.0f;
    const int a1 = (axis + 1) % 3;
    const int a2 = (axis + 2) % 3;
    Aabb swept = box;
    if (delta > 0.0f)
        swept.max[axis] += delta;
    else
        swept.min[axis] += delta;
    f32 allowed = delta;
    forEachBox(swept, query, [&](const Aabb& b) {
        if (!overlapsOn(box, b, a1) || !overlapsOn(box, b, a2))
            return;
        if (delta > 0.0f && b.min[axis] >= box.max[axis] - kEps) {
            const f32 gap = std::max(b.min[axis] - box.max[axis], 0.0f);
            if (gap < allowed) {
                allowed = gap;
                blocked = true;
            }
        } else if (delta < 0.0f && b.max[axis] <= box.min[axis] + kEps) {
            const f32 gap = std::min(b.max[axis] - box.min[axis], 0.0f);
            if (gap > allowed) {
                allowed = gap;
                blocked = true;
            }
        }
    });
    return allowed;
}

bool boxBlocked(const Aabb& box, const CollisionQuery& query) {
    bool hit = false;
    forEachBox(box, query, [&](const Aabb& b) {
        hit = hit || (overlapsOn(box, b, 0) && overlapsOn(box, b, 1) && overlapsOn(box, b, 2));
    });
    return hit;
}

bool touchesClimbable(const Aabb& box, const CollisionQuery& query) {
    const ivec3 lo(floorI(box.min.x + kEps), floorI(box.min.y + kEps), floorI(box.min.z + kEps));
    const ivec3 hi(floorI(box.max.x - kEps), floorI(box.max.y - kEps), floorI(box.max.z - kEps));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x)
                if (query({x, y, z}).climbable)
                    return true;
    return false;
}

f32 approach(f32 current, f32 target, f32 maxDelta) {
    if (current < target)
        return std::min(current + maxDelta, target);
    return std::max(current - maxDelta, target);
}

// Moves X then Z from `s`; returns which axes were blocked.
void moveHorizontal(MoveState& s, const PlayerShape& shape, const CollisionQuery& q, f32 dt, bool& bx,
                    bool& bz) {
    s.position.x += sweepAxis(playerBounds(s, shape), 0, s.velocity.x * dt, q, bx);
    s.position.z += sweepAxis(playerBounds(s, shape), 2, s.velocity.z * dt, q, bz);
}

// The tuning with the state's status-effect and shield modifiers applied.
MoveTuning scaledTuning(const MoveState& s, const MoveTuning& base) {
    if (s.speedScale == 1.0f && s.jumpScale == 1.0f && !s.slowFalling)
        return base;
    MoveTuning t = base;
    const f32 k = std::max(s.speedScale, 0.0f);
    t.walkSpeed *= k;
    t.sprintSpeed *= k;
    t.crouchSpeed *= k;
    t.swimSpeed *= k;
    t.jumpVelocity *= std::max(s.jumpScale, 0.0f);
    if (s.slowFalling)
        t.maxFallSpeed = std::min(t.maxFallSpeed, kSlowFallSpeed);
    return t;
}

MoveState stepImpl(const MoveState& state, const MoveInput& input, const CollisionQuery& query,
                   const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape, const MoveTuning& baseTuning) {
    const MoveTuning tuning = scaledTuning(state, baseTuning);
    if (input.noclip) {
        // Spectators: plain flying with nothing to collide with or swim in.
        MoveInput flying = input;
        flying.fly = true;
        flying.noclip = false; // jump flies up, crouch flies down
        MoveState s = stepImpl(state, flying, [](ivec3) { return VoxelCollision{}; }, FluidQuery{}, dt, shape, baseTuning);
        s.onGround = false;
        s.onLadder = false;
        s.crouching = false;
        return s;
    }
    MoveState s = state;
    if (!(dt > 0.0f))
        return s;

    // Crouch; standing up needs head room.
    if (input.crouch && !input.fly) {
        s.crouching = true;
    } else if (s.crouching) {
        MoveState standing = s;
        standing.crouching = false;
        if (!boxBlocked(playerBounds(standing, shape), query))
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

    s.onLadder = !input.fly && swim != detail::SwimMode::Swimming && touchesClimbable(playerBounds(s, shape), query);

    const f32 accel = (s.onGround || input.fly || s.onLadder ? tuning.groundAccel : tuning.airAccel) * dt;
    if (swim != detail::SwimMode::Swimming) {
        s.velocity.x = approach(s.velocity.x, wish.x, accel);
        s.velocity.z = approach(s.velocity.z, wish.z, accel);
    }

    if (swim == detail::SwimMode::Swimming) {
        detail::swimVelocity(s, input, imm, depth, right, forward, move, tuning, dt);
    } else if (input.fly) {
        const f32 up = (input.jump ? 1.0f : 0.0f) - (input.crouch ? 1.0f : 0.0f);
        s.velocity.y = approach(s.velocity.y, up * speed, tuning.groundAccel * dt);
    } else if (s.onLadder) {
        // Jump or walk forward climbs, crouch holds on, otherwise slide down.
        if (input.jump || move.y > 0.1f)
            s.velocity.y = tuning.climbSpeed;
        else if (input.crouch)
            s.velocity.y = 0.0f;
        else
            s.velocity.y = -tuning.climbSpeed;
    } else {
        if (input.jump && s.onGround)
            s.velocity.y = tuning.jumpVelocity;
        s.velocity.y = std::max(s.velocity.y - tuning.gravity * dt, -tuning.maxFallSpeed);
    }

    // Move Y first so landing is resolved before sliding along walls.
    bool blocked = false;
    const f32 vyBefore = s.velocity.y;
    s.onGround = false;
    {
        const f32 delta = s.velocity.y * dt;
        s.position.y += sweepAxis(playerBounds(s, shape), 1, delta, query, blocked);
        if (blocked) {
            if (delta < 0.0f)
                s.onGround = true;
            s.velocity.y = 0.0f;
        }
    }
    // Standing still on the ground still counts as grounded (no downward motion this step).
    auto probeGround = [&](MoveState& m) {
        if (!m.onGround && !input.fly && m.velocity.y <= 0.0f) {
            bool below = false;
            sweepAxis(playerBounds(m, shape), 1, -2.0f * kEps, query, below);
            m.onGround = below;
        }
    };
    probeGround(s);

    const MoveState beforeHorizontal = s;
    bool bx = false, bz = false;
    moveHorizontal(s, shape, query, dt, bx, bz);

    // Step up: retry the horizontal move from up to stepHeight higher, then
    // settle back down, and keep it if it got further.
    if ((bx || bz) && beforeHorizontal.onGround && tuning.stepHeight > 0.0f && !input.fly) {
        MoveState up = beforeHorizontal;
        bool b = false;
        up.position.y += sweepAxis(playerBounds(up, shape), 1, tuning.stepHeight, query, b);
        bool ux = false, uz = false;
        moveHorizontal(up, shape, query, dt, ux, uz);
        const f32 drop = up.position.y - beforeHorizontal.position.y;
        up.position.y += sweepAxis(playerBounds(up, shape), 1, -drop, query, b);
        auto dist2 = [&](const MoveState& m) {
            const vec2 d(m.position.x - beforeHorizontal.position.x, m.position.z - beforeHorizontal.position.z);
            return glm::dot(d, d);
        };
        if (dist2(up) > dist2(s) + kEps * kEps) {
            s.position = up.position;
            bx = ux;
            bz = uz;
        }
    }
    const bool hitWall = bx || bz;
    ivec3 wallDir{0};
    if (bx) {
        wallDir.x = s.velocity.x > 0.0f ? 1 : -1;
        s.velocity.x = 0.0f;
    }
    if (bz) {
        wallDir.z = s.velocity.z > 0.0f ? 1 : -1;
        s.velocity.z = 0.0f;
    }
    auto isSolid = [&](ivec3 v) { return query(v).count > 0; };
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
    s.onGround = false;
    if (s.velocity.y <= 0.0f)
        probeGround(s);
    return s;
}

CollisionQuery fromSolid(const SolidQuery& isSolid) {
    return [&isSolid](ivec3 v) { return isSolid(v) ? fullCube() : VoxelCollision{}; };
}

} // namespace

Aabb playerBounds(const MoveState& s, const PlayerShape& shape) {
    const f32 h = s.crouching ? shape.crouchHeight : shape.height;
    return {s.position - vec3(shape.halfWidth, 0.0f, shape.halfWidth),
            s.position + vec3(shape.halfWidth, h, shape.halfWidth)};
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    return stepImpl(state, input, fromSolid(isSolid), FluidQuery{}, dt, shape, tuning);
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid,
                       const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape, const MoveTuning& tuning) {
    return stepImpl(state, input, fromSolid(isSolid), fluidAt, dt, shape, tuning);
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const CollisionQuery& collision, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    return stepImpl(state, input, collision, FluidQuery{}, dt, shape, tuning);
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const CollisionQuery& collision,
                       const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape, const MoveTuning& tuning) {
    return stepImpl(state, input, collision, fluidAt, dt, shape, tuning);
}

VoxelCollision voxelCollision(const World& world, ivec3 voxel) {
    const BlockRegistry& reg = world.registry();
    const BlockId id = world.getBlock(voxel);
    if (id >= reg.size())
        return fullCube();
    const BlockInfo& info = reg.info(id);
    VoxelCollision c;
    c.climbable = info.climbable;
    if (!info.solid)
        return c;
    if (info.shape == BlockShape::Cube) {
        c.boxes[0] = {vec3(0.0f), vec3(1.0f)};
        c.count = 1;
        return c;
    }
    u8 links = 0;
    if (info.shape == BlockShape::Fence) {
        auto at = [&](ivec3 d) {
            const ivec3 n = voxel + d;
            return world.hasChunk(chunkOf(n)) && fenceLinksTo(reg, world.getBlock(n));
        };
        links = static_cast<u8>((at({1, 0, 0}) ? kLinkPosX : 0) | (at({-1, 0, 0}) ? kLinkNegX : 0) |
                                (at({0, 0, 1}) ? kLinkPosZ : 0) | (at({0, 0, -1}) ? kLinkNegZ : 0));
    }
    const ShapeBoxes sb = shapeBoxes(info, links, true);
    c.count = std::min<u32>(sb.count, static_cast<u32>(c.boxes.size()));
    for (u32 i = 0; i < c.count; ++i)
        c.boxes[i] = sb.boxes[i];
    return c;
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const World& world, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    const BlockRegistry& reg = world.registry();
    return stepImpl(
        state, input, [&](ivec3 v) { return voxelCollision(world, v); },
        [&](ivec3 v) { return reg.fluid(world.getBlock(v)); }, dt, shape, tuning);
}

bool overlapsVoxel(const Aabb& box, ivec3 voxel) {
    const vec3 vmin(voxel);
    const vec3 vmax = vmin + vec3(1.0f);
    return box.min.x < vmax.x && box.max.x > vmin.x && box.min.y < vmax.y && box.max.y > vmin.y &&
           box.min.z < vmax.z && box.max.z > vmin.z;
}

} // namespace dc::world
