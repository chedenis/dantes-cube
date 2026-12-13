#pragma once
// Private to dc::world: swimming, used by physics.cpp's stepMovement.

#include "dc/world/physics.hpp"

namespace dc::world::detail {

enum class SwimMode : u8 { None, Wading, Swimming };

SwimMode swimMode(const Immersion& imm, const MoveInput& input);

// Replaces walking acceleration and gravity for one step in fluid. `wish` is
// the horizontal wish direction scaled to [0, 1] (length of the move input).
void swimVelocity(MoveState& s, const MoveInput& input, const Immersion& imm, vec3 wishDir, const MoveTuning& t,
                  f32 dt);

} // namespace dc::world::detail
