#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "ui_common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(std430, set = 0, binding = 1) readonly buffer Quads { WorldQuadGpu quads[]; };
layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) out vec2 outUv;
layout(location = 1) flat out uvec2 outTexLayer;
layout(location = 2) out vec4 outColor;
layout(location = 3) out float outDistance;

void main() {
    WorldQuadGpu q = quads[gl_VertexIndex >> 2];
    uint c = uint(gl_VertexIndex) & 3u;
    if ((q.misc.w & (1u << pc.viewIndex)) == 0u) {
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0); // outside the clip volume: the whole quad is dropped
        return;
    }
    vec3 p[4] = vec3[4](q.p0.xyz, vec3(q.p0.w, q.p1.xy), vec3(q.p1.zw, q.p2.x), q.p2.yzw);
    vec2 uv = c == 0u ? q.uv01.xy : c == 1u ? q.uv01.zw : c == 2u ? q.uv23.xy : q.uv23.zw;
    ViewData v = views[pc.viewIndex];
    vec3 rel = p[c] - vec3(v.camVoxel.xyz) - v.camFrac.xyz;
    gl_Position = v.viewProj * vec4(rel, 1.0);
    // Shade like block faces: top brightest, bottom darkest, sides in between.
    vec3 n = normalize(cross(p[1] - p[0], p[3] - p[0]));
    float shade = n.y > 0.5 ? 1.0 : n.y < -0.5 ? 0.5 : (abs(n.x) > abs(n.z) ? 0.8 : 0.7);
    if (q.misc.y == kUiMultiply)
        shade = 1.0; // a darkening factor, not a lit surface
    vec4 tint = tintToLinear(q.misc.x);
    outUv = uv;
    outTexLayer = uvec2(q.misc.y, min(q.misc.z, pc.layerCount - 1u));
    outColor = vec4(tint.rgb * shade, tint.a);
    outDistance = length(rel);
}
