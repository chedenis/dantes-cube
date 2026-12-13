#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "climate.glsl"

// Water and lava surfaces (MeshData::translucentVertices): alpha-blended over
// the opaque scene, no depth writes, both sides visible. Lit like chunk.frag.

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;
// Same table as chunk.frag: greyscale water takes its tint and the biome colour.
layout(std430, set = 0, binding = 4) readonly buffer TextureMeta {
    vec4 tints[16];
    ClimateGpu climate;
    uvec4 layers[];
} texMeta;

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inUvLayer;
layout(location = 1) in float inAo;
layout(location = 2) in vec3 inRel;
layout(location = 3) in vec2 inLight;
layout(location = 4) flat in uint inFace;
layout(location = 5) flat in uint inCutout; // unused: fluids are never cutout
layout(location = 0) out vec4 outColor;

const float kSkyFace[6] = float[6](0.80, 0.80, 1.00, 0.50, 0.90, 0.70);
const float kBlockFace[6] = float[6](0.90, 0.90, 1.00, 0.80, 0.95, 0.85);

void main() {
    ViewData v = views[pc.viewIndex];
    vec4 albedo = texture(blockTextures, inUvLayer);
    uint layer = uint(inUvLayer.z + 0.5);
    uvec4 meta = texMeta.layers[layer];
    vec2 worldXZ = vec2(v.camVoxel.xz) + v.camFrac.xz + inRel.xz;
    // Tropical seas: blend in the painted lagoon water (its own layer, untinted).
    if (texMeta.climate.seedsB.w != 0u && layer + 1u == texMeta.climate.seedsB.z) {
        float lagoon = climateLagoon(texMeta.climate, worldXZ);
        if (lagoon > 0.0)
            albedo = mix(albedo, texture(blockTextures, vec3(inUvLayer.xy, float(texMeta.climate.seedsB.w - 1u))), lagoon);
    }
    if ((meta.x & 1u) != 0u) { // tinted (water): default tint times the climate's water colour
        albedo.rgb *= texMeta.tints[min((meta.x >> 8) & 0xFFu, 15u)].rgb * climateTint(texMeta.climate, worldXZ, true);
    }

    vec3 skyTerm = v.sunColor.rgb * (v.sunDir.w * lightCurve(inLight.x) * kSkyFace[inFace]);
    vec3 blockTerm = v.blockLight.rgb * (lightCurve(inLight.y) * kBlockFace[inFace]);
    float day = clamp(dot(skyTerm, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    vec3 light = v.ambient.rgb + skyTerm + blockTerm * (1.0 - 0.5 * day);
    // Lava (opaque texture) glows: mostly ignores lighting.
    if (albedo.a > 0.99)
        light = mix(light, vec3(1.0), 0.8);
    vec3 color = albedo.rgb * inAo * light;

    float dist = length(inRel);
    vec3 fogCol = skyColor(v, inRel / max(dist, 1e-4));
    color = mix(color, fogCol, fogAmount(v, dist));
    color = applyMedium(v, color, dist);
    outColor = vec4(gradeColor(v, color, gl_FragCoord.xy), albedo.a);
}
