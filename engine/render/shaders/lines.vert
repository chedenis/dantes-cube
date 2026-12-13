#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint screenSpace; } pc;

layout(location = 0) in vec3 inPos;   // world position, or NDC xy for screen-space lines
layout(location = 1) in vec4 inColor; // R8G8B8A8_UNORM
layout(location = 0) out vec4 outColor;

void main() {
    if (pc.screenSpace != 0u) {
        gl_Position = vec4(inPos.xy, 0.0, 1.0);
    } else {
        ViewData v = views[pc.viewIndex];
        // Debug lines are float world positions; precision is fine near the camera.
        vec3 rel = inPos - vec3(v.camVoxel.xyz) - v.camFrac.xyz;
        gl_Position = v.viewProj * vec4(rel, 1.0);
    }
    outColor = inColor;
}
