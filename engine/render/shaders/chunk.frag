#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2DArray blockTextures;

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
    vec4 albedo = texture(blockTextures, inUvLayer);
    // Cutout quads (ladders, plants): see-through texels are holes.
    if (inCutout != 0u && albedo.a < 0.5)
        discard;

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
