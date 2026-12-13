#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "climate.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;
// Per-layer texture metadata (render/src/texture_pack.hpp, docs/textures.md).
layout(std430, set = 0, binding = 4) readonly buffer TextureMeta {
    vec4 tints[16];  // linear rgb multiplier (tint / mid)
    ClimateGpu climate; // biome colours (Renderer::setClimateTint)
    uvec4 layers[];  // x = flags | tint << 8, y = first variant, z = variant count, w = total weight
} texMeta;
layout(std430, set = 0, binding = 5) readonly buffer TextureVariants { uvec2 variants[]; }; // layer, weight

const uint kLayerTinted = 1u, kLayerTintMask = 2u, kLayerCutout = 4u, kLayerRotate = 8u;
const ivec3 kFaceNormal[6] = ivec3[6](ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 1, 0), ivec3(0, -1, 0),
                                      ivec3(0, 0, 1), ivec3(0, 0, -1));

uint hashCell(ivec3 c, uint face) {
    uint h = uint(c.x) * 0x8da6b343u ^ uint(c.y) * 0xd8163841u ^ uint(c.z) * 0xcb1ab31fu ^ face * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// Rotates an in-voxel UV (0..1) by k quarter turns about the centre.
vec2 rotateQuarter(vec2 f, uint k) {
    if (k == 1u) return vec2(1.0 - f.y, f.x);
    if (k == 2u) return vec2(1.0) - f;
    if (k == 3u) return vec2(f.y, 1.0 - f.x);
    return f;
}

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inUvLayer;
layout(location = 1) in float inAo;
layout(location = 2) in vec3 inRel;
layout(location = 3) in vec2 inLight;
layout(location = 4) flat in uint inFace;
layout(location = 5) flat in uint inCutout;
layout(location = 0) out vec4 outColor;

// Face order: +X, -X, +Y, -Y, +Z, -Z (dc::world::Face).
// Daylight is directional: tops brightest, bottoms darkest. Torch light is
// omnidirectional, so its faces differ less.
const float kSkyFace[6] = float[6](0.80, 0.80, 1.00, 0.50, 0.90, 0.70);
const float kBlockFace[6] = float[6](0.90, 0.90, 1.00, 0.80, 0.95, 0.85);

void main() {
    ViewData v = views[pc.viewIndex];

    // Texture: per-voxel variant and rotation, then tint and cutout.
    uint base = uint(inUvLayer.z + 0.5);
    uvec4 meta = texMeta.layers[base];
    uint flags = meta.x & 0xFFu;
    vec2 uv = inUvLayer.xy;
    vec2 dx = dFdx(uv), dy = dFdy(uv); // from the continuous UV, so mips don't break at voxel edges
    uint layer = base;
    if (meta.z > 1u || (flags & kLayerRotate) != 0u) {
        ivec3 n = kFaceNormal[inFace];
        ivec3 cell = v.camVoxel.xyz + ivec3(floor(v.camFrac.xyz + inRel - vec3(n) * 0.5));
        uint h = hashCell(cell, inFace);
        if (meta.z > 1u) {
            uint pick = h % max(meta.w, 1u);
            for (uint i = 0u; i < meta.z; ++i) {
                uvec2 var = variants[meta.y + i];
                if (pick < var.y) {
                    layer = var.x;
                    break;
                }
                pick -= var.y;
            }
        }
        if ((flags & kLayerRotate) != 0u) {
            vec2 cellUv = floor(uv);
            uv = cellUv + rotateQuarter(uv - cellUv, (h >> 8) & 3u);
        }
    }
    vec4 albedo = textureGrad(blockTextures, vec3(uv, float(min(layer, pc.layerCount - 1u))), dx, dy);
    // Cutout layers (leaves) and cutout quads (ladders, plants): see-through texels are holes.
    if (((flags & kLayerCutout) != 0u || inCutout != 0u) && albedo.a < 0.5)
        discard;
    if ((flags & kLayerTinted) != 0u) {
        vec3 tint = texMeta.tints[min(meta.x >> 8, 15u)].rgb;
        vec2 worldXZ = vec2(v.camVoxel.xz) + v.camFrac.xz + inRel.xz;
        tint *= climateTint(texMeta.climate, worldXZ, false);
        vec3 tinted = albedo.rgb * tint;
        albedo.rgb = (flags & kLayerTintMask) != 0u ? mix(albedo.rgb, tinted, albedo.a) : tinted;
    }

    vec3 skyTerm = v.sunColor.rgb * (v.sunDir.w * lightCurve(inLight.x) * kSkyFace[inFace]);
    vec3 blockTerm = v.blockLight.rgb * (lightCurve(inLight.y) * kBlockFace[inFace]);
    // Torches matter less in full daylight, so they don't wash out the surface.
    float day = clamp(dot(skyTerm, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    vec3 light = v.ambient.rgb + skyTerm + blockTerm * (1.0 - 0.5 * day);
    vec3 color = albedo.rgb * inAo * light;

    float dist = length(inRel);
    vec3 fogCol = skyColor(v, inRel / max(dist, 1e-4)); // sky-tinted haze up top, murk below
    color = mix(color, fogCol, fogAmount(v, dist));
    color = applyMedium(v, color, dist);
    outColor = vec4(gradeColor(v, color, gl_FragCoord.xy), 1.0);
}
