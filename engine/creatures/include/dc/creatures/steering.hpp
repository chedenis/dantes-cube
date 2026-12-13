#pragma once
// 3D steering for swimmers and fliers (Reynolds-style): seek a target, flock
// with neighbours of the same kind (separation, alignment, cohesion) and stay
// inside the medium by probing ahead. Pure functions; the creature system
// sums them, clamps to the creature's speed and integrates.

#include <span>

#include "dc/core/types.hpp"

namespace dc::creatures {

struct Neighbour {
    vec3 position{0.0f};
    vec3 velocity{0.0f};
};

struct FlockParams {
    f32 separationRadius = 0.8f;
    f32 neighbourRadius = 4.0f;
    f32 separation = 2.0f;
    f32 alignment = 0.8f;
    f32 cohesion = 0.5f;
};

// Desired velocity change toward `target` at `speed`, slowing within `slowRadius`.
vec3 seek(vec3 position, vec3 velocity, vec3 target, f32 speed, f32 slowRadius = 1.0f);

// Steering from neighbours (excluding self). Returns an acceleration.
vec3 flock(vec3 position, vec3 velocity, std::span<const Neighbour> neighbours, const FlockParams& params);

// Rotates a velocity toward `desired` by at most maxTurn radians, keeping
// desired's length. Used to give swimmers a smooth, fish-like turn.
vec3 turnToward(vec3 velocity, vec3 desired, f32 maxTurn);

// Yaw (radians, engine convention: 0 looks down -Z, positive toward -X) facing a direction.
f32 yawOf(vec3 direction);
// Forward unit vector for a yaw.
vec3 forwardOf(f32 yaw);

} // namespace dc::creatures
