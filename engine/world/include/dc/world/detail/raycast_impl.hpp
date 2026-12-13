#pragma once
// WS0 stub: returns no hit. WS2 implements the DDA here (it is a template so
// it must live in a header).

namespace dc::world {

template <class IsHitFn, class GetIdFn>
std::optional<RayHit> raycastVoxels(const Ray& ray, f32 maxDistance, IsHitFn&& isHit, GetIdFn&& getId) {
    (void)ray;
    (void)maxDistance;
    (void)isHit;
    (void)getId;
    return std::nullopt; // TODO(WS2)
}

} // namespace dc::world
