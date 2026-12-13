#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "ui_common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 2) uniform sampler2DArray blockTextures;
layout(set = 0, binding = 3) uniform sampler2D fontAtlas;
layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec2 inUv;
layout(location = 1) flat in uvec2 inTexLayer;
layout(location = 2) in vec4 inColor;
layout(location = 3) in float inDistance;
layout(location = 0) out vec4 outColor;

const vec3 kFogColor = vec3(0.30, 0.22, 0.20); // matches chunk.frag

void main() {
    vec4 texel = vec4(1.0);
    if (inTexLayer.x == kUiBlock)
        texel = texture(blockTextures, vec3(inUv, float(inTexLayer.y)));
    else if (inTexLayer.x == kUiFont)
        texel = texture(fontAtlas, inUv);
    vec4 c = texel * inColor;
    if (c.a < 0.5)
        discard; // cutout, like leaves; world quads write depth
    float dist = views[pc.viewIndex].camFrac.w;
    float fog = smoothstep(dist * 0.6, dist, inDistance);
    outColor = vec4(mix(c.rgb, kFogColor, fog), 1.0);
}
