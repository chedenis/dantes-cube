#pragma once
// Entities are drawn as coloured boxes (frozen). The client poses each
// creature's box model (dc/creatures/model.hpp) on the CPU and hands the
// renderer one flat list per frame; the renderer draws every box of every view
// with one instanced draw. The layout matches the GPU struct in entity.vert.

#include "dc/core/types.hpp"

namespace dc::render {

struct EntityBox {
    vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // unit quaternion (x, y, z, w), box space -> world
    vec3 center{0.0f};                     // world position of the box centre (metres)
    u32 color = 0xFFFFFFFFu;               // RGBA8, R in the low byte (sRGB)
    vec3 halfExtents{0.5f};                // metres, along the box's own axes
    f32 emissive = 0.0f;                   // 0 = lit like blocks, 1 = full bright (glowing eyes, lava eels)
};
static_assert(sizeof(EntityBox) == 48, "EntityBox must match the std430 layout in entity.vert");

} // namespace dc::render
