#pragma once
// CPU-projected debug lines for the camera sandbox. The real renderer (WS1)
// draws in Vulkan; this lets the camera and input be checked on any machine
// with a 2D SDL renderer, using the same view and projection matrices.

#include "dc/core/types.hpp"

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace dc::sandbox {

struct DebugLine {
    vec3 a{0.0f};
    vec3 b{0.0f};
    u32 rgba = 0xffffffffu; // 0xRRGGBBAA
};

struct ScreenLine {
    vec2 a{0.0f};
    vec2 b{0.0f};
    u32 rgba = 0xffffffffu;
};

// Square grid on the plane y = height, a line every `spacing` metres out to
// +-halfExtent. The X axis line is red, the Z axis line blue, every 8 m brighter.
void appendGrid(std::vector<DebugLine>& out, i32 halfExtent, i32 spacing, f32 height);

// The 12 edges of an axis-aligned box.
void appendBox(std::vector<DebugLine>& out, vec3 min, vec3 max, u32 rgba);

// Clips the segment a-b to the view frustum in homogeneous clip space
// (Vulkan: -w <= x, y <= w and 0 <= z <= w) and maps it to pixels in a
// viewport of `viewportPx` with the origin at its top-left corner.
// Returns nullopt when the segment is entirely outside the frustum.
std::optional<std::pair<vec2, vec2>> projectLine(const mat4& viewProj, vec3 a, vec3 b, vec2 viewportPx);

// Projects every line into `out` (cleared first; reuse it across frames to avoid allocating).
void projectLines(const mat4& viewProj, std::span<const DebugLine> lines, vec2 viewportPx,
                  std::vector<ScreenLine>& out);

} // namespace dc::sandbox
