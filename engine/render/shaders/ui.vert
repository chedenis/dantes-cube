#version 460
#extension GL_GOOGLE_include_directive : require
#include "ui_common.glsl"

layout(std430, set = 0, binding = 0) readonly buffer Quads { UiQuadGpu quads[]; };
layout(push_constant) uniform Push { vec2 invExtent; uint layerCount; uint pad; } pc;

layout(location = 0) out vec2 outUv;
layout(location = 1) flat out uvec2 outTexLayer;
layout(location = 2) out vec4 outColor;

void main() {
    UiQuadGpu q = quads[gl_VertexIndex >> 2];
    uint c = uint(gl_VertexIndex) & 3u;
    vec2 p = c == 0u ? q.pos01.xy : c == 1u ? q.pos01.zw : c == 2u ? q.pos23.xy : q.pos23.zw;
    vec2 uv = c == 0u ? q.uv01.xy : c == 1u ? q.uv01.zw : c == 2u ? q.uv23.xy : q.uv23.zw;
    gl_Position = vec4(p * pc.invExtent * 2.0 - 1.0, 0.0, 1.0);
    outUv = uv;
    outTexLayer = uvec2(q.misc.y, min(q.misc.z, pc.layerCount - 1u));
    outColor = tintToLinear(q.misc.x);
}
