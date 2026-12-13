#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inUvLayer;
layout(location = 1) in float inShade;
layout(location = 2) in float inDistance;
layout(location = 0) out vec4 outColor;

const vec3 kFogColor = vec3(0.30, 0.22, 0.20); // linear; matches the clear colour

void main() {
    vec4 albedo = texture(blockTextures, inUvLayer);
    vec3 color = albedo.rgb * inShade;
    float dist = views[pc.viewIndex].camFrac.w;
    float fog = smoothstep(dist * 0.6, dist, inDistance);
    outColor = vec4(mix(color, kFogColor, fog), 1.0);
}
