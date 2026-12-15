// Moving creatures: walkers and hoppers follow their path with simple box
// physics (gravity, step-up jumps, floating in water); swimmers and fliers
// steer in 3D and stay inside their medium.

#include <algorithm>
#include <cmath>

#include "internal.hpp"

namespace dc::creatures::detail {
namespace {

constexpr f32 kGravity = 28.0f;
constexpr f32 kMaxFall = 40.0f;
// Enough to lift the feet clearly over one block.
// Archetype jump velocities are for hopping and fleeing; a step up always
// uses at least this, or the creature bounces off the ledge again and again.
// The sim integrates velocity before position at 30 Hz, which peaks about
// v * dt / 2 lower than v^2 / 2g: 9.2 m/s rises ~1.35 m per tick-stepped jump,
// a clear margin over one block (8.2 m/s only reached ~1.04 m and could
// catch the ledge edge depending on float rounding).
constexpr f32 kStepJumpVelocity = 9.2f;
constexpr f32 kEps = 1e-3f;

f32 approach(f32 v, f32 target, f32 step) {
    return v < target ? std::min(v + step, target) : std::max(v - step, target);
}

f32 turnYaw(f32 yaw, f32 target, f32 maxStep) {
    constexpr f32 kPi = 3.14159265f;
    f32 d = std::fmod(target - yaw + 3.0f * kPi, 2.0f * kPi) - kPi;
    d = std::clamp(d, -maxStep, maxStep);
    f32 y = yaw + d;
    if (y > kPi)
        y -= 2.0f * kPi;
    else if (y < -kPi)
        y += 2.0f * kPi;
    return y;
}

bool inMedium(const Env& w, vec3 p, Medium med) { return w.at(p) == med; }

void walk(const Env& w, const ArchetypeDesc& a, Motion& m, Brain& b, Nav& nav, f32 dt) {
    // Where to go next: the path's next cell, or the goal directly.
    vec3 target(0.0f);
    bool moving = false;
    const ivec3 feet = ivec3(glm::floor(m.pos + vec3(0.0f, 0.01f, 0.0f)));
    while (nav.next < nav.path.size()) {
        const ivec3 c = nav.path[nav.next];
        const vec3 centre = vec3(c) + vec3(0.5f, 0.0f, 0.5f);
        const vec2 d(centre.x - m.pos.x, centre.z - m.pos.z);
        if (glm::dot(d, d) < 0.09f && std::abs(static_cast<f32>(c.y - feet.y)) < 1.5f) {
            ++nav.next;
            continue;
        }
        target = centre;
        moving = true;
        break;
    }
    if (!moving && b.hasGoal && nav.path.empty() && !nav.pending) {
        const vec2 d(b.goal.x - m.pos.x, b.goal.z - m.pos.z);
        if (glm::dot(d, d) > 0.16f) {
            target = b.goal;
            moving = true;
        } else {
            b.hasGoal = false;
        }
    }
    if (!moving && nav.next >= nav.path.size() && !nav.path.empty()) {
        nav.path.clear();
        nav.next = 0;
        b.hasGoal = false;
    }

    // Blocked: jump only if what stopped us is a one-block step we fit on top
    // of. Sliding along a wall or a tree trunk also reports blocked, and
    // jumping there just bounces in place.
    bool stepAhead = false;
    if (m.blocked && moving) {
        vec2 dir(target.x - m.pos.x, target.z - m.pos.z);
        const f32 len = glm::length(dir);
        if (len > 1e-3f) {
            dir /= len;
            const vec2 probe = vec2(m.pos.x, m.pos.z) + dir * (a.halfWidth + 0.35f);
            const ivec3 c(static_cast<i32>(std::floor(probe.x)), feet.y, static_cast<i32>(std::floor(probe.y)));
            const i32 cells = shapeOf(a).heightCells;
            stepAhead = w.at(c) == Medium::Solid && w.at(feet + ivec3(0, cells, 0)) != Medium::Solid;
            for (i32 h = 1; h <= cells && stepAhead; ++h)
                stepAhead = w.at(c + ivec3(0, h, 0)) != Medium::Solid;
        }
    }
    if (moving && !stepAhead && nav.next < nav.path.size() && nav.path[nav.next].y > feet.y) {
        // Distance from our box to the near edge of the higher cell.
        const ivec3 c = nav.path[nav.next];
        const f32 dx = std::max({static_cast<f32>(c.x) - m.pos.x, m.pos.x - static_cast<f32>(c.x + 1), 0.0f});
        const f32 dz = std::max({static_cast<f32>(c.z) - m.pos.z, m.pos.z - static_cast<f32>(c.z + 1), 0.0f});
        stepAhead = std::max(dx, dz) < a.halfWidth + 0.3f;
    }
    const bool wet = m.medium == Medium::Water || m.medium == Medium::Lava;
    f32 speed = b.running ? a.runSpeed : a.walkSpeed;
    if (wet)
        speed *= 0.6f;
    vec2 wish(0.0f);
    if (moving) {
        const vec2 d(target.x - m.pos.x, target.z - m.pos.z);
        const f32 len = glm::length(d);
        if (len > 1e-3f)
            wish = d / len * speed;
    }

    if (a.locomotion == Locomotion::Hopper && !wet) {
        if (m.onGround) {
            if (moving) {
                m.vel.x = wish.x;
                m.vel.z = wish.y;
                m.vel.y = stepAhead ? std::max(a.jumpVelocity, kStepJumpVelocity) : a.jumpVelocity * 0.7f;
            } else {
                m.vel.x = approach(m.vel.x, 0.0f, 20.0f * dt);
                m.vel.z = approach(m.vel.z, 0.0f, 20.0f * dt);
            }
        } else if (moving) {
            // Keep pushing forward in the air: a hop that started against a
            // ledge has its forward speed zeroed by the wall until it clears it.
            m.vel.x = approach(m.vel.x, wish.x, 10.0f * dt);
            m.vel.z = approach(m.vel.z, wish.y, 10.0f * dt);
        }
    } else {
        // Full control while climbing a ledge: the wall zeroes our forward
        // speed mid-jump, and weak air control left us short of the top.
        const f32 accel = (m.onGround || wet || stepAhead ? 20.0f : 5.0f) * dt;
        m.vel.x = approach(m.vel.x, wish.x, accel);
        m.vel.z = approach(m.vel.z, wish.y, accel);
        // Step up when the ledge is right in front of us (or a wall stopped us),
        // not as soon as the next path cell is higher: jumping early lands the
        // hop before the ledge and the creature bounces in place.
        if (m.onGround && moving && stepAhead)
            m.vel.y = std::max(a.jumpVelocity, kStepJumpVelocity);
    }

    if (wet) {
        // Float with the head out: buoyant below the surface, gravity above it.
        const bool headUnder = w.at(m.pos + vec3(0.0f, a.height * 0.6f, 0.0f)) != Medium::Air;
        m.vel.y = headUnder ? approach(m.vel.y, 1.5f, 8.0f * dt) : m.vel.y - kGravity * 0.3f * dt;
        // Climb out onto a bank one block high; a taller bank only bounces.
        if (m.blocked && moving && !headUnder && stepAhead)
            m.vel.y = std::max(a.jumpVelocity, kStepJumpVelocity);
    } else {
        m.vel.y = std::max(m.vel.y - kGravity * dt, -kMaxFall);
    }

    moveBox(w, m.pos, m.vel, a.halfWidth, a.height, m.vel * dt, m.onGround, m.blocked);

    // Face where we are going, or what we are looking at.
    const f32 hs = std::sqrt(m.vel.x * m.vel.x + m.vel.z * m.vel.z);
    if (hs > 0.2f)
        m.yaw = turnYaw(m.yaw, yawOf(vec3(m.vel.x, 0.0f, m.vel.z)), a.turnRate * dt);
    else if (b.hasLookAt)
        m.yaw = turnYaw(m.yaw, yawOf(b.lookAt - m.pos), a.turnRate * 0.5f * dt);
    m.pitch = 0.0f;
}

void steer(const Env& w, const ArchetypeDesc& a, Motion& m, Brain& b, std::span<const Neighbour> flockmates, f32 dt) {
    const Medium med = homeMedium(a);
    const vec3 centre = m.pos + vec3(0.0f, a.height * 0.5f, 0.0f);
    if (a.locomotion == Locomotion::Swimmer && !inMedium(w, centre, med)) {
        // Stranded: flop toward the goal (Escape points it at the nearest water).
        m.vel.y = std::max(m.vel.y - kGravity * dt, -kMaxFall);
        if (m.onGround) {
            m.vel.x = approach(m.vel.x, 0.0f, 10.0f * dt);
            m.vel.z = approach(m.vel.z, 0.0f, 10.0f * dt);
            if (b.rng.uniform() < 3.0f * dt) {
                vec3 dir = b.hasGoal ? b.goal - m.pos : forwardOf(b.rng.range(-3.14f, 3.14f));
                dir.y = 0.0f;
                if (glm::length(dir) > 1e-3f)
                    dir = glm::normalize(dir);
                m.vel = dir * 1.6f + vec3(0.0f, 4.5f, 0.0f);
            }
        }
        moveBox(w, m.pos, m.vel, a.halfWidth, a.height, m.vel * dt, m.onGround, m.blocked);
        return;
    }

    if (b.behaviour == Behaviour::Roost && b.hasGoal && glm::distance(m.pos, b.goal) < 0.4f) {
        m.pos = b.goal;
        m.vel = vec3(0.0f);
        m.pitch = 0.0f;
        return; // hanging from the ceiling
    }

    const f32 speed = b.running ? a.runSpeed : a.walkSpeed;
    vec3 accel(0.0f);
    if (b.hasGoal) {
        accel += seek(centre, m.vel, b.goal + vec3(0.0f, a.height * 0.5f, 0.0f), speed, 1.5f) * 2.0f;
        if (glm::distance(centre, b.goal) < 0.6f && b.behaviour != Behaviour::Roost)
            b.hasGoal = false;
    } else {
        // Idle drifting: hold position gently.
        accel -= m.vel * 1.5f;
    }
    if (a.schools && !flockmates.empty()) {
        FlockParams fp;
        fp.neighbourRadius = 8.0f; // matches the school gather radius in system.cpp
        accel += flock(centre, m.vel, flockmates, fp);
    }

    // Stay inside the medium: probe ahead and around.
    const vec3 heading = glm::length(m.vel) > 0.05f ? glm::normalize(m.vel) : forwardOf(m.yaw);
    const f32 probe = std::max(0.8f, glm::length(m.vel) * 0.8f);
    if (!inMedium(w, centre + heading * probe, med)) {
        static constexpr f32 kAngles[] = {1.5707964f, -1.5707964f, 3.14159265f};
        vec3 escape = -heading;
        for (const vec3 dir : {vec3(0, 1, 0), vec3(0, -1, 0)})
            if (inMedium(w, centre + dir * probe, med) && med != Medium::Air) {
                escape = dir;
                break;
            }
        for (const f32 ang : kAngles) {
            const vec3 d = forwardOf(m.yaw + ang);
            if (inMedium(w, centre + d * probe, med)) {
                escape = d;
                break;
            }
        }
        accel += escape * speed * 4.0f;
    }
    if (med == Medium::Water && !inMedium(w, centre + vec3(0.0f, a.height * 0.5f + 0.5f, 0.0f), med))
        accel.y -= 1.5f; // keep fish below the surface
    if (med == Medium::Air && w.at(centre - vec3(0.0f, 1.2f, 0.0f)) == Medium::Solid)
        accel.y += 2.0f; // bats keep off the floor

    vec3 desired = m.vel + accel * dt;
    const f32 len = glm::length(desired);
    if (len > speed)
        desired *= speed / len;
    m.vel = turnToward(m.vel, desired, a.turnRate * dt);

    // Move one axis at a time; refuse to leave the medium or enter solid.
    for (int axis = 0; axis < 3; ++axis) {
        vec3 next = m.pos;
        next[axis] += m.vel[axis] * dt;
        const vec3 nc = next + vec3(0.0f, a.height * 0.5f, 0.0f);
        if (inMedium(w, nc, med) && boxFree(w, next, a.halfWidth, a.height))
            m.pos = next;
        else
            m.vel[axis] = 0.0f;
    }
    m.onGround = false;

    const f32 sp = glm::length(m.vel);
    if (sp > 0.05f) {
        const f32 hs = std::sqrt(m.vel.x * m.vel.x + m.vel.z * m.vel.z);
        if (hs > 0.03f)
            m.yaw = turnYaw(m.yaw, yawOf(m.vel), a.turnRate * 2.0f * dt);
        m.pitch = approach(m.pitch, std::clamp(std::asin(std::clamp(m.vel.y / sp, -1.0f, 1.0f)), -0.7f, 0.7f),
                           3.0f * dt);
    } else {
        m.pitch = approach(m.pitch, 0.0f, 2.0f * dt);
    }
}

} // namespace

bool boxFree(const Env& w, vec3 pos, f32 hw, f32 height) {
    const ivec3 lo(glm::floor(vec3(pos.x - hw + kEps, pos.y + kEps, pos.z - hw + kEps)));
    const ivec3 hi(glm::floor(vec3(pos.x + hw - kEps, pos.y + height - kEps, pos.z + hw - kEps)));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x)
                if (w.at(ivec3(x, y, z)) == Medium::Solid)
                    return false;
    return true;
}

void moveBox(const Env& w, vec3& pos, vec3& vel, f32 hw, f32 height, vec3 delta, bool& onGround, bool& blocked) {
    onGround = false;
    blocked = false;
    // Sub-steps of at most 0.4 m so fast creatures cannot tunnel through a voxel.
    const f32 maxComp = std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
    const i32 steps = std::max(1, static_cast<i32>(std::ceil(maxComp / 0.4f)));
    const vec3 step = delta / static_cast<f32>(steps);
    for (i32 s = 0; s < steps; ++s) {
        for (int axis : {1, 0, 2}) {
            const f32 d = step[axis];
            if (d == 0.0f)
                continue;
            vec3 next = pos;
            next[axis] += d;
            if (boxFree(w, next, hw, height)) {
                pos = next;
                continue;
            }
            // Snap to the face we hit.
            const f32 lo = axis == 1 ? 0.0f : hw;
            const f32 hi = axis == 1 ? height : hw;
            vec3 snapped = pos;
            if (d > 0.0f)
                snapped[axis] = std::floor(pos[axis] + hi + d) - hi - kEps;
            else
                snapped[axis] = std::floor(pos[axis] - lo + d) + 1.0f + lo + kEps;
            if ((d > 0.0f ? snapped[axis] >= pos[axis] : snapped[axis] <= pos[axis]) && boxFree(w, snapped, hw, height))
                pos = snapped;
            if (axis == 1 && d < 0.0f)
                onGround = true;
            if (axis != 1)
                blocked = true;
            vel[axis] = 0.0f;
        }
    }
    if (!onGround && vel.y <= 0.0f && !boxFree(w, pos - vec3(0.0f, 0.02f, 0.0f), hw, height))
        onGround = true;
}

void moveCreature(const Env& w, const ArchetypeDesc& a, Motion& m, Brain& b, Nav& nav,
                  std::span<const Neighbour> flockmates, f32 dt) {
    if (isSwimmerLike(a))
        steer(w, a, m, b, flockmates, dt);
    else
        walk(w, a, m, b, nav, dt);
    m.medium = w.at(m.pos + vec3(0.0f, a.height * 0.5f, 0.0f));
    m.feetMedium = w.at(m.pos + vec3(0.0f, 0.05f, 0.0f));
}

} // namespace dc::creatures::detail
