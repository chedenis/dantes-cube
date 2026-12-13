#pragma once
// Amanatides-Woo voxel traversal (WS2). A template, so it lives in a header;
// the declaration and types in raycast.hpp are the frozen interface.

#include <algorithm>
#include <cmath>
#include <limits>

namespace dc::world {

template <class IsHitFn, class GetIdFn>
std::optional<RayHit> raycastVoxels(const Ray& ray, f32 maxDistance, IsHitFn&& isHit, GetIdFn&& getId) {
    const f32 len = glm::length(ray.direction);
    if (!(len > 0.0f) || !(maxDistance >= 0.0f) || !std::isfinite(len))
        return std::nullopt;
    const vec3 d = ray.direction / len;
    constexpr f32 kInf = std::numeric_limits<f32>::infinity();

    ivec3 voxel = voxelAt(ray.origin);
    ivec3 step{0};
    vec3 tMax{kInf};   // distance along the ray to the next boundary on each axis
    vec3 tDelta{kInf}; // distance between boundaries on each axis
    for (int a = 0; a < 3; ++a) {
        if (d[a] > 0.0f) {
            step[a] = 1;
            tDelta[a] = 1.0f / d[a];
            tMax[a] = (static_cast<f32>(voxel[a]) + 1.0f - ray.origin[a]) * tDelta[a];
        } else if (d[a] < 0.0f) {
            step[a] = -1;
            tDelta[a] = -1.0f / d[a];
            tMax[a] = (ray.origin[a] - static_cast<f32>(voxel[a])) * tDelta[a];
        }
    }

    // The starting voxel counts (normal 0, distance 0): placing is then refused by callers.
    ivec3 normal{0};
    f32 t = 0.0f;
    // Each step crosses one boundary; a ray of length L crosses at most ~3L + 3 of them.
    // (Capped so an infinite maxDistance still terminates.)
    const i64 maxSteps = static_cast<i64>(std::min(maxDistance, 1.0e6f) * 3.0f) + 4;
    for (i64 n = 0; n <= maxSteps; ++n) {
        if (isHit(voxel))
            return RayHit{voxel, normal, t, static_cast<BlockId>(getId(voxel))};
        // Smallest tMax wins; ties go x, then y, then z (deterministic for server and client).
        int axis = 0;
        if (tMax.y < tMax[axis])
            axis = 1;
        if (tMax.z < tMax[axis])
            axis = 2;
        t = tMax[axis];
        if (t > maxDistance)
            break;
        voxel[axis] += step[axis];
        tMax[axis] += tDelta[axis];
        normal = ivec3(0);
        normal[axis] = -step[axis];
    }
    return std::nullopt;
}

} // namespace dc::world
