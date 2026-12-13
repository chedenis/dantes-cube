// WS0 stub. WS8 implements box-versus-voxel movement here (shared by the
// server and client prediction).

#include "dc/world/physics.hpp"

#include <cmath>

#include "dc/world/world.hpp"

namespace dc::world {

Aabb playerBounds(const MoveState& s, const PlayerShape& shape) {
    const f32 h = s.crouching ? shape.crouchHeight : shape.height;
    return {s.position - vec3(shape.halfWidth, 0.0f, shape.halfWidth),
            s.position + vec3(shape.halfWidth, h, shape.halfWidth)};
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const SolidQuery& isSolid, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    (void)input;
    (void)isSolid;
    (void)dt;
    (void)shape;
    (void)tuning;
    return state; // TODO(WS8): integrate velocity, gravity, jump, sweep against solid voxels.
}

MoveState stepMovement(const MoveState& state, const MoveInput& input, const World& world, f32 dt,
                       const PlayerShape& shape, const MoveTuning& tuning) {
    const BlockRegistry& reg = world.registry();
    return stepMovement(
        state, input, [&](ivec3 v) { return reg.isSolid(world.getBlock(v)); }, dt, shape, tuning);
}

bool overlapsVoxel(const Aabb& box, ivec3 voxel) {
    const vec3 vmin(voxel);
    const vec3 vmax = vmin + vec3(1.0f);
    return box.min.x < vmax.x && box.max.x > vmin.x && box.min.y < vmax.y && box.max.y > vmin.y &&
           box.min.z < vmax.z && box.max.z > vmin.z;
}

} // namespace dc::world
