#include "debug_lines.hpp"

#include <array>
#include <cstdlib>

namespace dc::sandbox {

void appendGrid(std::vector<DebugLine>& out, i32 halfExtent, i32 spacing, f32 height) {
    if (spacing <= 0 || halfExtent <= 0)
        return;
    const f32 e = static_cast<f32>(halfExtent);
    for (i32 i = -halfExtent; i <= halfExtent; i += spacing) {
        const f32 c = static_cast<f32>(i);
        const bool major = i % 8 == 0;
        const u32 minor = major ? 0x8a8a8affu : 0x4a4a4affu;
        // Line along X (constant z = c); the one at z = 0 is the X axis.
        out.push_back({{-e, height, c}, {e, height, c}, i == 0 ? 0xe04040ffu : minor});
        // Line along Z (constant x = c); the one at x = 0 is the Z axis.
        out.push_back({{c, height, -e}, {c, height, e}, i == 0 ? 0x4080ffffu : minor});
    }
}

void appendBox(std::vector<DebugLine>& out, vec3 lo, vec3 hi, u32 rgba) {
    const std::array<vec3, 8> p{{
        {lo.x, lo.y, lo.z},
        {hi.x, lo.y, lo.z},
        {hi.x, lo.y, hi.z},
        {lo.x, lo.y, hi.z},
        {lo.x, hi.y, lo.z},
        {hi.x, hi.y, lo.z},
        {hi.x, hi.y, hi.z},
        {lo.x, hi.y, hi.z},
    }};
    for (usize i = 0; i < 4; ++i) {
        out.push_back({p[i], p[(i + 1) % 4], rgba});         // bottom
        out.push_back({p[i + 4], p[(i + 1) % 4 + 4], rgba}); // top
        out.push_back({p[i], p[i + 4], rgba});               // verticals
    }
}

std::optional<std::pair<vec2, vec2>> projectLine(const mat4& viewProj, vec3 a, vec3 b, vec2 viewportPx) {
    const vec4 ca = viewProj * vec4(a, 1.0f);
    const vec4 cb = viewProj * vec4(b, 1.0f);

    // Liang-Barsky against the six clip planes; each d >= 0 means inside.
    const auto dists = [](const vec4& c) {
        return std::array<f32, 6>{c.w + c.x, c.w - c.x, c.w + c.y, c.w - c.y, c.z, c.w - c.z};
    };
    const std::array<f32, 6> da = dists(ca);
    const std::array<f32, 6> db = dists(cb);
    f32 t0 = 0.0f;
    f32 t1 = 1.0f;
    for (usize i = 0; i < 6; ++i) {
        if (da[i] < 0.0f && db[i] < 0.0f)
            return std::nullopt;
        if (da[i] < 0.0f)
            t0 = glm::max(t0, da[i] / (da[i] - db[i]));
        else if (db[i] < 0.0f)
            t1 = glm::min(t1, da[i] / (da[i] - db[i]));
        if (t0 > t1)
            return std::nullopt;
    }

    const auto toPixels = [&](const vec4& c) {
        const vec2 ndc = vec2(c.x, c.y) / c.w; // the projection already has +Y down (Vulkan)
        return (ndc * 0.5f + 0.5f) * viewportPx;
    };
    const vec4 pa = glm::mix(ca, cb, t0);
    const vec4 pb = glm::mix(ca, cb, t1);
    if (pa.w <= 0.0f || pb.w <= 0.0f)
        return std::nullopt; // degenerate (camera exactly on the segment)
    return std::make_pair(toPixels(pa), toPixels(pb));
}

void projectLines(const mat4& viewProj, std::span<const DebugLine> lines, vec2 viewportPx,
                  std::vector<ScreenLine>& out) {
    out.clear();
    for (const DebugLine& l : lines)
        if (auto s = projectLine(viewProj, l.a, l.b, viewportPx))
            out.push_back({s->first, s->second, l.rgba});
}

} // namespace dc::sandbox
