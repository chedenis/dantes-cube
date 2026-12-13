#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint extra; } pc;

layout(location = 0) in vec3 inColor;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in float inDistance;
layout(location = 3) in float inEmissive;
layout(location = 0) out vec4 outColor;

const vec3 kFogColor = vec3(0.30, 0.22, 0.20); // matches chunk.frag

void main() {
    vec3 n = normalize(inNormal);
    // Same feel as the block faces: tops brightest, bottoms darkest.
    float shade = clamp(0.72 + 0.28 * n.y + 0.06 * n.z - 0.04 * abs(n.x), 0.45, 1.0);
    vec3 color = mix(inColor * shade, inColor * 1.4, clamp(inEmissive, 0.0, 1.0));
    float dist = views[pc.viewIndex].camFrac.w;
    float fog = smoothstep(dist * 0.6, dist, inDistance) * (1.0 - 0.7 * clamp(inEmissive, 0.0, 1.0));
    outColor = vec4(mix(color, kFogColor, fog), 1.0);
}
