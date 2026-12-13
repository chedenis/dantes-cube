#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Full-screen triangle over the view's viewport; the sky is drawn first
// (no depth test or write) and chunks cover it.

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) out vec3 outDir;

void main() {
    vec2 ndc = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2)) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.5, 1.0);
    // Camera-relative point on this pixel's ray (the camera is at the origin).
    vec4 p = views[pc.viewIndex].invViewProj * vec4(ndc, 0.5, 1.0);
    outDir = p.xyz / p.w;
}
