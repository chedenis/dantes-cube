#pragma once
// Player movement against voxels (frozen interface). Shared by the server sim
// and by client prediction, so both run exactly the same code: it must be
// deterministic given the same inputs and world contents.

#include <array>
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
    f32 stepHeight = 0.6f;  // auto step-up onto slabs and stairs while on the ground; 0 = off
    f32 climbSpeed = 3.0f;  // m/s up or down a ladder

    // Swimming (water). Players are slightly buoyant: with no input they rise
    // until their chest is at the surface; crouch dives, jump swims up.
    f32 swimSpeed = 2.6f;        // m/s horizontal, sprint x1.4
    f32 swimAccel = 16.0f;       // m/s^2 toward the wish velocity, every axis
    f32 swimUpSpeed = 3.2f;      // m/s while holding jump
    f32 swimDownSpeed = 3.2f;    // m/s while holding crouch
    f32 floatSpeed = 1.2f;       // m/s upward drift when submerged and idle
    f32 fluidExitVelocity = 8.5f; // vertical boost when swimming into a ledge with jump held
    f32 lavaSpeedScale = 0.45f;  // every swim speed in lava (no buoyancy)
};

// What a player wants to do this tick (comes from a PlayerCommand).
struct MoveInput {
    vec2 move{0.0f}; // x = strafe right, y = forward, each in [-1, 1]
    f32 yaw = 0.0f;  // radians, see dc/core/types.hpp for the convention
    // Look pitch, radians, positive = up. Only swimming uses it: forward swims
    // where the camera looks. Not on the wire: the server copies
    // PlayerCommand::pitch into it, and client prediction does the same.
    f32 pitch = 0.0f;
    bool jump = false;
    bool crouch = false;
    bool sprint = false;
    bool fly = false; // debug / creative
    // Spectators: fly straight through blocks and fluids (no collision, no
    // swimming). Not on the wire: the server sets it (and fly) from the
    // player's game mode, and client prediction does the same.
    bool noclip = false;
};

struct MoveState {
    vec3 position{0.0f}; // feet, centre of the box
    vec3 velocity{0.0f};
    bool onGround = false;
    bool crouching = false;
    bool onLadder = false; // overlapping a climbable voxel this step
    // Set by the server from status effects and a raised shield; carried in
    // CommandAck so client prediction replays with the same values.
    f32 speedScale = 1.0f;    // every walk, sprint, crouch and swim speed
    f32 jumpScale = 1.0f;     // jump velocity
    bool slowFalling = false; // falls at most kSlowFallSpeed (no fall damage)
};

inline constexpr f32 kSlowFallSpeed = 2.0f; // m/s

// Fluid in a voxel (waterlogged plants count as water). Unloaded chunks: None.
using FluidQuery = std::function<Fluid(ivec3 voxel)>;

// Which parts of a player box are in fluid. `fluid` is the fluid around the
// waist if any, otherwise around the feet (water wins over lava on a tie).
struct Immersion {
    Fluid fluid = Fluid::None;
    bool feet = false;  // 0.1 m above the bottom of the box
    bool waist = false; // 0.8 m
    bool eyes = false;  // eye height (drowning, underwater fog)
};
Immersion playerImmersion(const MoveState& s, const FluidQuery& fluidAt, const PlayerShape& shape = {});

// Returns true if the voxel blocks movement as a full cube.
using SolidQuery = std::function<bool(ivec3 voxel)>;

// What one voxel contributes to collision: up to 5 boxes in voxel-local
// metres (see dc/world/shapes.hpp) and whether players can climb it.
struct VoxelCollision {
    std::array<Aabb, 5> boxes{};
    u32 count = 0;
    bool climbable = false;
};
using CollisionQuery = std::function<VoxelCollision(ivec3 voxel)>;

// Collision of the block at `voxel`, from the registry shape (fence rails from
// its neighbours). Unloaded chunks read as air, like World::getBlock; the sim
// and client prediction wrap this to make them solid.
VoxelCollision voxelCollision(const World& world, ivec3 voxel);

Aabb playerBounds(const MoveState& s, const PlayerShape& shape = {});

// Advances one fixed step (dt seconds). Pure: reads the world, never writes it.
MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid, f32 dt,
                       const PlayerShape& shape = {}, const MoveTuning& tuning = {});

// Same, with swimming: in water or lava the player swims (see MoveTuning)
// instead of walking. Without a FluidQuery this is exactly the overload above.
MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid,
                       const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape = {},
                       const MoveTuning& tuning = {});

// Same, against shaped blocks: slabs, stairs, fences and ladders. Ladders:
// while the box overlaps a climbable voxel, gravity is replaced by climbing
// (jump or forward = up, crouch = hold, otherwise slide down).
MoveState stepMovement(const MoveState& state, const MoveInput& input, const CollisionQuery& collision, f32 dt,
                       const PlayerShape& shape = {}, const MoveTuning& tuning = {});

// Shaped collision and swimming together (what the sim and client prediction use).
MoveState stepMovement(const MoveState& state, const MoveInput& input, const CollisionQuery& collision,
                       const FluidQuery& fluidAt, f32 dt, const PlayerShape& shape = {},
                       const MoveTuning& tuning = {});

// Uses voxelCollision(world, v), so shaped blocks collide by their boxes, and
// fluidAt(world, v) for swimming.
MoveState stepMovement(const MoveState& state, const MoveInput& input, const World& world, f32 dt,
                       const PlayerShape& shape = {}, const MoveTuning& tuning = {});

// True if a block placed at `voxel` would overlap the box (prevents placing into yourself).
bool overlapsVoxel(const Aabb& box, ivec3 voxel);

} // namespace dc::world
