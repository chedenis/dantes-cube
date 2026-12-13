#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inUvLayer;
layout(location = 1) in float inShade;
layout(location = 2) in float inDistance;
layout(location = 3) flat in uint inCutout;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 albedo = texture(blockTextures, inUvLayer);
    // Cutout quads (ladders, plants): see-through texels are holes.
    if (inCutout != 0u && albedo.a < 0.5)
        discard;
    vec3 color = albedo.rgb * inShade;
    outColor = vec4(applyFog(color, inDistance, views[pc.viewIndex]), 1.0);
}
