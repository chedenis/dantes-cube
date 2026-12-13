#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Textured models (avatars): vertices pulled from a storage buffer, one draw
// per model with its instances contiguous (gl_InstanceIndex includes the
// draw's firstInstance). Layouts: engine/render/include/dc/render/model.hpp.

struct ModelVertex {
    vec3 position;
    float u;
    vec3 normal;
    float v;
};

struct ModelInstance {
    vec4 rotation;    // quaternion
    vec3 position;
    float scale;
    uint model;
    uint tint;        // RGBA8 sRGB
    uint hiddenInViews;
    float hurt;
    float walkPhase;
    float stepHeight;
    float emissive;
    uint recolor;     // skin rgb565 | hair rgb565 << 16 (sRGB); 0 halves = keep
};

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(std430, set = 0, binding = 1) readonly buffer Instances { ModelInstance instances[]; };
layout(std430, set = 0, binding = 2) readonly buffer Vertices { ModelVertex vertices[]; };

layout(push_constant) uniform Push { uint viewIndex; float footHeight; } pc;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec3 outRel;       // camera-relative position
layout(location = 3) out vec4 outTint;     // rgb linear tint, a = hurt
layout(location = 4) out float outEmissive;
layout(location = 5) flat out uint outRecolor;

vec3 rotate(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

void main() {
    ModelInstance inst = instances[gl_InstanceIndex];
    if (((inst.hiddenInViews >> pc.viewIndex) & 1u) != 0u) {
        gl_Position = vec4(0.0, 0.0, 2.0, 1.0); // outside the depth range: clipped
        return;
    }
    ViewData view = views[pc.viewIndex];
    ModelVertex mv = vertices[gl_VertexIndex];
    vec3 p = mv.position;

    // Foot steps: vertices below footHeight swing forward/back (model -Z is
    // forward) and lift, left and right feet in opposite phase. The weight
    // fades towards the top of the foot so the ankle seam stays attached.
    if (pc.footHeight > 0.0 && inst.stepHeight > 0.0 && p.y < pc.footHeight) {
        float w = 1.0 - clamp(p.y / pc.footHeight, 0.0, 1.0) * 0.6;
        float side = p.x < 0.0 ? 0.0 : 3.14159265;
        float s = sin(inst.walkPhase + side);
        float c = cos(inst.walkPhase + side);
        p.z -= s * inst.stepHeight * 1.6 * w / max(inst.scale, 1e-4);
        p.y += max(c, 0.0) * inst.stepHeight * w / max(inst.scale, 1e-4);
    }

    vec3 world = rotate(inst.rotation, p * inst.scale) + inst.position;
    vec3 rel = world - vec3(view.camVoxel.xyz) - view.camFrac.xyz;
    gl_Position = view.viewProj * vec4(rel, 1.0);
    outUv = vec2(mv.u, mv.v);
    outNormal = rotate(inst.rotation, mv.normal);
    outRel = rel;
    outTint = vec4(pow(unpackUnorm4x8(inst.tint).rgb, vec3(2.2)), clamp(inst.hurt, 0.0, 1.0));
    outEmissive = inst.emissive;
    outRecolor = inst.recolor;
}
