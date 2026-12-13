#pragma once
// Voxel raycast types (frozen). Used for the crosshair pick and for edit validation.

#include <optional>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::world {

struct Ray {
    vec3 origin{0.0f};
    vec3 direction{0.0f, 0.0f, -1.0f}; // need not be normalized
};

struct RayHit {
    ivec3 block{0};    // the voxel that was hit
    ivec3 normal{0};   // face normal of the side entered; block + normal = where "place" puts a block
    f32 distance = 0;  // metres from origin to the entry point
    BlockId id = kAir;
};

// Visits voxels along the ray in order (Amanatides-Woo DDA) and returns the
// first one for which isHit(voxel) is true, within maxDistance metres.
// Generic so it works on World, ClientWorld or a test grid.
template <class IsHitFn, class GetIdFn>
std::optional<RayHit> raycastVoxels(const Ray& ray, f32 maxDistance, IsHitFn&& isHit, GetIdFn&& getId);

} // namespace dc::world

#include "dc/world/detail/raycast_impl.hpp"
