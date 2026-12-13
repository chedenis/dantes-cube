#pragma once
// Player movement against voxels (frozen interface). Shared by the server sim
// and by client prediction, so both run exactly the same code: it must be
// deterministic given the same inputs and world contents.

#include <functional>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::world {

class World;

struct Aabb {
    vec3 min{0.0f};
    vec3 max{0.0f};
};

// Player capsule approximated as a box: 0.6 m wide, 1.8 m tall, eyes at 1.62 m.
struct PlayerShape {
    f32 halfWidth = 0.3f;
    f32 height = 1.8f;
    f32 eyeHeight = 1.62f;
    f32 crouchHeight = 1.5f;
};

struct MoveTuning {
    f32 walkSpeed = 4.3f;   // m/s
    f32 sprintSpeed = 5.6f;
    f32 crouchSpeed = 1.3f;
    f32 jumpVelocity = 8.0f;
    f32 gravity = 28.0f;    // m/s^2
    f32 maxFallSpeed = 60.0f;
    f32 groundAccel = 60.0f;
    f32 airAccel = 12.0f;
    f32 stepHeight = 0.0f;  // auto step-up; 0 = off for Milestone 1
};

// What a player wants to do this tick (comes from a PlayerCommand).
struct MoveInput {
    vec2 move{0.0f}; // x = strafe right, y = forward, each in [-1, 1]
    f32 yaw = 0.0f;  // radians, see dc/core/types.hpp for the convention
    bool jump = false;
    bool crouch = false;
    bool sprint = false;
    bool fly = false; // debug / creative
};

struct MoveState {
    vec3 position{0.0f}; // feet, centre of the box
    vec3 velocity{0.0f};
    bool onGround = false;
    bool crouching = false;
};

// Returns true if the voxel blocks movement. Default uses World + BlockRegistry::isSolid.
using SolidQuery = std::function<bool(ivec3 voxel)>;

Aabb playerBounds(const MoveState& s, const PlayerShape& shape = {});

// Advances one fixed step (dt seconds). Pure: reads the world, never writes it.
MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid, f32 dt,
                       const PlayerShape& shape = {}, const MoveTuning& tuning = {});

MoveState stepMovement(const MoveState& state, const MoveInput& input, const World& world, f32 dt,
                       const PlayerShape& shape = {}, const MoveTuning& tuning = {});

// True if a block placed at `voxel` would overlap the box (prevents placing into yourself).
bool overlapsVoxel(const Aabb& box, ivec3 voxel);

} // namespace dc::world
