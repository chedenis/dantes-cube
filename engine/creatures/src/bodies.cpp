// Body-body collision: creatures (and players, as immovable bodies) are upright
// cylinders that push each other apart instead of walking through one another.
// One spatial hash per tick, so the cost is linear in the number of bodies.

#include <algorithm>
#include <cmath>

#include "dc/core/hash.hpp"
#include "internal.hpp"

namespace dc::creatures::detail {
namespace {

constexpr f32 kRelax = 0.6f;     // share of an overlap resolved per tick (smooth, no jitter)
constexpr f32 kMaxPush = 0.25f;  // metres per body per tick
constexpr f32 kSidestep = 0.5f;  // how strongly walkers that meet head-on veer to their right

u64 cellKey(i32 x, i32 y, i32 z) { return hashIvec3(x, y, z); }

} // namespace

void resolveOverlaps(std::span<const Body> bodies, std::vector<vec2>& push, BodyScratch& scratch) {
    push.assign(bodies.size(), vec2(0.0f));
    if (bodies.size() < 2)
        return;

    // Cells big enough that any two touching bodies are in neighbouring cells.
    f32 maxRadius = 0.0f, maxHeight = 0.0f;
    for (const Body& b : bodies) {
        maxRadius = std::max(maxRadius, b.radius);
        maxHeight = std::max(maxHeight, b.height);
    }
    const f32 cellXZ = std::max(0.5f, 2.0f * maxRadius);
    const f32 cellY = std::max(0.5f, maxHeight);
    auto cellOf = [&](vec3 p) {
        return ivec3(static_cast<i32>(std::floor(p.x / cellXZ)), static_cast<i32>(std::floor(p.y / cellY)),
                     static_cast<i32>(std::floor(p.z / cellXZ)));
    };

    scratch.grid.clear();
    for (u32 i = 0; i < bodies.size(); ++i) {
        const ivec3 c = cellOf(bodies[i].pos);
        scratch.grid.emplace_back(cellKey(c.x, c.y, c.z), i);
    }
    std::sort(scratch.grid.begin(), scratch.grid.end());

    for (u32 i = 0; i < bodies.size(); ++i) {
        const Body& a = bodies[i];
        const ivec3 c = cellOf(a.pos);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dy = -1; dy <= 1; ++dy)
                for (i32 dx = -1; dx <= 1; ++dx) {
                    const u64 key = cellKey(c.x + dx, c.y + dy, c.z + dz);
                    auto it = std::lower_bound(scratch.grid.begin(), scratch.grid.end(),
                                               std::pair<u64, u32>(key, 0u));
                    for (; it != scratch.grid.end() && it->first == key; ++it) {
                        const u32 j = it->second;
                        if (j <= i) // each pair once
                            continue;
                        const Body& b = bodies[j];
                        if (a.mass <= 0.0f && b.mass <= 0.0f)
                            continue; // two immovable bodies (players)
                        // Vertical overlap: a bat over a villager's head does not push it.
                        if (a.pos.y + a.height <= b.pos.y || b.pos.y + b.height <= a.pos.y)
                            continue;
                        const f32 minDist = a.radius + b.radius;
                        vec2 d(a.pos.x - b.pos.x, a.pos.z - b.pos.z); // from b to a
                        const f32 dist2 = glm::dot(d, d);
                        if (dist2 >= minDist * minDist)
                            continue;
                        const f32 dist = std::sqrt(dist2);
                        vec2 n;
                        if (dist > 1e-4f) {
                            n = d / dist;
                        } else { // same spot: a direction fixed by the pair
                            const f32 angle =
                                static_cast<f32>(mix64((u64(i) << 32) | j) & 0xFFFF) * (6.2831853f / 65536.0f);
                            n = vec2(std::cos(angle), std::sin(angle));
                        }
                        const f32 overlap = (minDist - dist) * kRelax;
                        // Shares by mass; an immovable body (mass 0) does not move.
                        f32 wa = 0.5f, wb = 0.5f;
                        if (a.mass <= 0.0f) {
                            wa = 0.0f;
                            wb = 1.0f;
                        } else if (b.mass <= 0.0f) {
                            wa = 1.0f;
                            wb = 0.0f;
                        } else {
                            wa = b.mass / (a.mass + b.mass);
                            wb = 1.0f - wa;
                        }
                        push[i] += n * (overlap * wa);
                        push[j] -= n * (overlap * wb);
                        // Walking into someone: step to your right as well, so two
                        // walkers that meet head-on slide past instead of stalling.
                        auto sidestep = [&](u32 k, const Body& body, vec2 towardOther, f32 share) {
                            const f32 into = glm::dot(body.heading, towardOther);
                            if (share > 0.0f && into > 0.3f)
                                push[k] += vec2(-body.heading.y, body.heading.x) * (overlap * share * kSidestep * into);
                        };
                        sidestep(i, a, -n, wa);
                        sidestep(j, b, n, wb);
                    }
                }
    }
    for (vec2& p : push) {
        const f32 len = glm::length(p);
        if (len > kMaxPush)
            p *= kMaxPush / len;
    }
}

} // namespace dc::creatures::detail
