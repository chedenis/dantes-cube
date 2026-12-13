#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Entity boxes: one instance per box, 36 vertices generated here (no vertex
// buffer). Layout of EntityBox: engine/render/include/dc/render/entity.hpp.

struct EntityBox {
    vec4 rotation;    // quaternion
    vec3 center;
    uint color;       // RGBA8 sRGB
    vec3 halfExtents;
    float emissive;
};

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(std430, set = 0, binding = 1) readonly buffer Boxes { EntityBox boxes[]; };

layout(push_constant) uniform Push { uint viewIndex; uint extra; } pc;

layout(location = 0) out vec3 outColor;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out float outDistance;
layout(location = 3) out float outEmissive;

// Per face: normal and two tangents with t1 x t2 = n, so the quad winds
// counter-clockwise seen from outside.
const vec3 kNormal[6] = vec3[6](vec3(1, 0, 0), vec3(-1, 0, 0), vec3(0, 1, 0), vec3(0, -1, 0), vec3(0, 0, 1), vec3(0, 0, -1));
const vec3 kT1[6] = vec3[6](vec3(0, 1, 0), vec3(0, 0, 1), vec3(0, 0, 1), vec3(1, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0));
const vec3 kT2[6] = vec3[6](vec3(0, 0, 1), vec3(0, 1, 0), vec3(1, 0, 0), vec3(0, 0, 1), vec3(0, 1, 0), vec3(1, 0, 0));
const uint kCorner[6] = uint[6](0u, 1u, 2u, 2u, 3u, 0u);
const vec2 kSt[4] = vec2[4](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, 1));

vec3 rotate(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

void main() {
    ViewData v = views[pc.viewIndex];
    EntityBox b = boxes[gl_InstanceIndex];
    uint face = uint(gl_VertexIndex) / 6u;
    vec2 st = kSt[kCorner[uint(gl_VertexIndex) % 6u]];
    vec3 local = (kNormal[face] + st.x * kT1[face] + st.y * kT2[face]) * b.halfExtents;
    vec3 rel = rotate(b.rotation, local) + b.center - vec3(v.camVoxel.xyz) - v.camFrac.xyz;
    gl_Position = v.viewProj * vec4(rel, 1.0);
    outColor = pow(unpackUnorm4x8(b.color).rgb, vec3(2.2)); // sRGB -> linear
    outNormal = rotate(b.rotation, kNormal[face]);
    outDistance = length(rel);
    outEmissive = b.emissive;
}
