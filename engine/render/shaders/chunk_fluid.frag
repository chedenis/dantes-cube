#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Water and lava surfaces (MeshData::translucentVertices): alpha-blended over
// the opaque scene, no depth writes, both sides visible.

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inUvLayer;
layout(location = 1) in float inShade;
layout(location = 2) in float inDistance;
layout(location = 3) flat in uint inCutout; // unused: fluids are never cutout
layout(location = 0) out vec4 outColor;

void main() {
    vec4 albedo = texture(blockTextures, inUvLayer);
    // Lava (opaque texture) glows: ignore most of the face shading.
    float shade = albedo.a > 0.99 ? mix(inShade, 1.0, 0.7) : inShade;
    vec3 color = albedo.rgb * shade;
    outColor = vec4(applyFog(color, inDistance, views[pc.viewIndex]), albedo.a);
}
