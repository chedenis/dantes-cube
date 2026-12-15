#include "view_math.hpp"

#include "atmosphere.hpp"

#include <algorithm>
#include <cmath>

namespace dc::render {

bool isReverseZ(const mat4& proj) {
    const vec4 nearPt = proj * vec4(0.0f, 0.0f, -1.0f, 1.0f);
    const vec4 farPt = proj * vec4(0.0f, 0.0f, -1000.0f, 1.0f);
    const f32 dn = nearPt.w != 0.0f ? nearPt.z / nearPt.w : nearPt.z;
    const f32 df = farPt.w != 0.0f ? farPt.z / farPt.w : farPt.z;
    return dn > df;
}

PixelRect viewportPixels(const Viewport& vp, uvec2 t) {
    const auto fx = static_cast<f32>(t.x);
    const auto fy = static_cast<f32>(t.y);
    PixelRect r;
    r.x = static_cast<i32>(std::lround(std::clamp(vp.x, 0.0f, 1.0f) * fx));
    r.y = static_cast<i32>(std::lround(std::clamp(vp.y, 0.0f, 1.0f) * fy));
    const i32 x1 = static_cast<i32>(std::lround(std::clamp(vp.x + vp.width, 0.0f, 1.0f) * fx));
    const i32 y1 = static_cast<i32>(std::lround(std::clamp(vp.y + vp.height, 0.0f, 1.0f) * fy));
    r.width = static_cast<u32>(std::max(1, x1 - r.x));
    r.height = static_cast<u32>(std::max(1, y1 - r.y));
    r.x = std::min(r.x, static_cast<i32>(t.x) - 1);
    r.y = std::min(r.y, static_cast<i32>(t.y) - 1);
    return r;
}

std::array<vec4, 6> extractFrustum(const mat4& m) {
    // Rows of the matrix (GLM is column-major: m[col][row]).
    auto row = [&](int r) { return vec4(m[0][r], m[1][r], m[2][r], m[3][r]); };
    const vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
    std::array<vec4, 6> p = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2};
    for (vec4& pl : p) {
        const f32 len = glm::length(vec3(pl));
        if (len > 0.0f)
            pl /= len;
    }
    return p;
}

bool aabbInFrustum(const std::array<vec4, 6>& planes, vec3 bmin, vec3 bmax) {
    for (const vec4& p : planes) {
        // Positive vertex: the corner furthest along the plane normal.
        const vec3 pv{p.x >= 0.0f ? bmax.x : bmin.x, p.y >= 0.0f ? bmax.y : bmin.y, p.z >= 0.0f ? bmax.z : bmin.z};
        if (glm::dot(vec3(p), pv) + p.w < 0.0f)
            return false;
    }
    return true;
}

GpuView makeGpuView(const View& view, u32 index, uvec2 targetSize) {
    GpuView g;
    const mat4 rotation = mat4(mat3(view.viewMatrix)); // drop the translation
    g.viewProj = view.projMatrix * rotation;
    g.frustum = extractFrustum(g.viewProj);
    const vec3 cell = glm::floor(view.position);
    g.camVoxel = glm::ivec4(ivec3(cell), static_cast<i32>(index));
    g.camFrac = vec4(view.position - cell, view.viewDistance);
    const PixelRect r = viewportPixels(view.viewport, targetSize);
    g.viewportPx = vec4(static_cast<f32>(r.x), static_cast<f32>(r.y), static_cast<f32>(r.width),
                        static_cast<f32>(r.height));
    g.hiz = vec4(0.0f, 0.0f, 0.0f, isReverseZ(view.projMatrix) ? 1.0f : 0.0f);
    g.invViewProj = glm::inverse(g.viewProj);
    g.medium = view.fogDistance > 0.0f ? vec4(view.fogColor, view.fogDistance) : vec4(0.0f);
    return g;
}

void applyAtmosphere(GpuView& g, const AtmosphereBand& a, vec3 sunDir) {
    g.skyZenith = vec4(a.skyZenith, a.sunDisk);
    g.skyHorizon = vec4(a.skyHorizon, a.skyVisibility);
    g.sunDir = vec4(sunDir, a.daylight);
    g.sunColor = vec4(a.sunColor, a.vignette);
    g.ambient = vec4(a.ambient, a.exposure);
    g.blockLight = vec4(a.blockLight, a.saturation);
    g.fogColor = vec4(a.fogColor, a.fogDensity);
    g.grade = vec4(a.tint, a.contrast);
    g.fogParams = vec4(a.fogStart, 0.0f, 0.0f, 0.0f);
}

void applyAtmosphere(GpuView& g, const AtmosphereBand& a) { applyAtmosphere(g, a, sunDirection()); }

vec3 chunkRelativeMin(world::ChunkCoord c, const GpuView& v) {
    return vec3(c.origin() - ivec3(v.camVoxel)) - vec3(v.camFrac);
}

u32 visibleFaceMask(vec3 m) {
    constexpr f32 s = static_cast<f32>(world::kChunkSize);
    u32 mask = 0;
    // +N faces of a chunk lie at coordinates in (min, max]; they face the camera
    // when the camera is on their positive side, i.e. some face coordinate < 0.
    if (m.x < 0.0f) mask |= 1u << 0;
    if (m.x + s > 0.0f) mask |= 1u << 1;
    if (m.y < 0.0f) mask |= 1u << 2;
    if (m.y + s > 0.0f) mask |= 1u << 3;
    if (m.z < 0.0f) mask |= 1u << 4;
    if (m.z + s > 0.0f) mask |= 1u << 5;
    return mask;
}

bool chunkPassesFrustum(world::ChunkCoord c, const GpuView& v) {
    constexpr f32 s = static_cast<f32>(world::kChunkSize);
    const vec3 bmin = chunkRelativeMin(c, v);
    const vec3 bmax = bmin + vec3(s);
    // Distance from the camera (origin) to the box.
    const vec3 nearest = glm::clamp(vec3(0.0f), bmin, bmax);
    if (glm::dot(nearest, nearest) > v.camFrac.w * v.camFrac.w)
        return false;
    return aabbInFrustum(v.frustum, bmin, bmax);
}

} // namespace dc::render
