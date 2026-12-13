#pragma once
// Private to dc::world: swimming, used by physics.cpp's stepMovement.

#include "dc/world/physics.hpp"

namespace dc::world::detail {

enum class SwimMode : u8 { None, Wading, Swimming };

// Ledge climb-out works only this close to the surface (feet depth, metres).
inline constexpr f32 kClimbOutDepth = 1.8f;

// How deep the feet are below the fluid surface over them, in metres (0 when
// the feet are dry; capped a little above the float depth).
f32 submersion(const MoveState& s, const FluidQuery& fluidAt);

// Swimming once the fluid is deeper than kSwimDepth at the feet with fluid
// under them (or 1.5 m deep anyway), wading otherwise. Depth-based (not a waist sample), so floating at the surface
// never flips between modes.
bool fluidBelowFeet(const MoveState& s, const FluidQuery& fluidAt);
SwimMode swimMode(const Immersion& imm, f32 depth, bool fluidBelow, const MoveInput& input);

// Replaces walking acceleration and gravity for one step in fluid. `wish` is
// the horizontal wish direction scaled to [0, 1] (length of the move input).
// `right` and `forward` are the horizontal yaw axes, `move` the stick
// (x strafe, y forward); forward is tilted by input.pitch.
void swimVelocity(MoveState& s, const MoveInput& input, const Immersion& imm, f32 depth, vec3 right, vec3 forward,
                  vec2 move, const MoveTuning& t, f32 dt);

} // namespace dc::world::detail
