#include "dc/creatures/steering.hpp"

#include <cmath>

namespace dc::creatures {

vec3 seek(vec3 position, vec3 velocity, vec3 target, f32 speed, f32 slowRadius) {
    const vec3 to = target - position;
    const f32 dist = glm::length(to);
    if (dist < 1e-4f)
        return -velocity;
    const f32 s = dist < slowRadius ? speed * dist / slowRadius : speed;
    return to / dist * s - velocity;
}

vec3 flock(vec3 position, vec3 velocity, std::span<const Neighbour> neighbours, const FlockParams& p) {
    vec3 separation(0.0f), alignment(0.0f), centre(0.0f);
    u32 n = 0;
    const f32 r2 = p.neighbourRadius * p.neighbourRadius;
    for (const Neighbour& o : neighbours) {
        const vec3 d = position - o.position;
        const f32 d2 = glm::dot(d, d);
        if (d2 > r2 || d2 < 1e-8f)
            continue;
        const f32 dist = std::sqrt(d2);
        if (dist < p.separationRadius)
            separation += d / dist * (p.separationRadius - dist) / p.separationRadius;
        alignment += o.velocity;
        centre += o.position;
        ++n;
    }
    if (n == 0)
        return vec3(0.0f);
    const f32 inv = 1.0f / static_cast<f32>(n);
    return separation * p.separation + (alignment * inv - velocity) * p.alignment +
           (centre * inv - position) * p.cohesion;
}

vec3 turnToward(vec3 velocity, vec3 desired, f32 maxTurn) {
    const f32 lv = glm::length(velocity);
    const f32 ld = glm::length(desired);
    if (lv < 1e-4f || ld < 1e-4f)
        return desired;
    const vec3 a = velocity / lv;
    const vec3 b = desired / ld;
    const f32 cosang = glm::clamp(glm::dot(a, b), -1.0f, 1.0f);
    const f32 ang = std::acos(cosang);
    if (ang <= maxTurn)
        return desired;
    // Slerp from a toward b by maxTurn.
    vec3 perp = b - a * cosang;
    const f32 lp = glm::length(perp);
    if (lp < 1e-5f) { // opposite: turn around any horizontal axis
        perp = glm::normalize(glm::cross(a, std::abs(a.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0)));
    } else {
        perp /= lp;
    }
    return (a * std::cos(maxTurn) + perp * std::sin(maxTurn)) * ld;
}

f32 yawOf(vec3 d) {
    // forward = (-sin(yaw), 0, -cos(yaw))
    return std::atan2(-d.x, -d.z);
}

vec3 forwardOf(f32 yaw) { return vec3(-std::sin(yaw), 0.0f, -std::cos(yaw)); }

} // namespace dc::creatures
