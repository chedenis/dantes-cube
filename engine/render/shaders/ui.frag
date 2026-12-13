#version 460
#extension GL_GOOGLE_include_directive : require
#include "ui_common.glsl"

layout(set = 0, binding = 1) uniform sampler2DArray blockTextures;
layout(set = 0, binding = 2) uniform sampler2D fontAtlas;

layout(location = 0) in vec2 inUv;
layout(location = 1) flat in uvec2 inTexLayer;
layout(location = 2) in vec4 inColor;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 texel = vec4(1.0);
    if (inTexLayer.x == kUiBlock)
        texel = texture(blockTextures, vec3(inUv, float(inTexLayer.y)));
    else if (inTexLayer.x == kUiFont)
        texel = texture(fontAtlas, inUv);
    outColor = texel * inColor;
    if (outColor.a <= 0.0)
        discard;
}
