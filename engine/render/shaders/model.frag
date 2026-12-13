#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2D baseColor;
layout(push_constant) uniform Push { uint viewIndex; float footHeight; } pc;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in float inDistance;
layout(location = 3) in vec4 inTint;
layout(location = 4) in float inEmissive;
layout(location = 0) out vec4 outColor;

const vec3 kFogColor = vec3(0.30, 0.22, 0.20); // matches entity.frag and chunk.frag
const vec3 kHurt = vec3(0.95, 0.12, 0.10);

void main() {
    vec4 tex = texture(baseColor, inUv);
    if (tex.a < 0.5)
        discard;
    vec3 n = normalize(gl_FrontFacing ? inNormal : -inNormal);
    // Same feel as entity boxes: tops brightest, bottoms darkest, a little
    // softer so smooth model normals do not look flat.
    float shade = clamp(0.74 + 0.26 * n.y + 0.06 * n.z - 0.04 * abs(n.x), 0.5, 1.0);
    vec3 albedo = tex.rgb * inTint.rgb;
    albedo = mix(albedo, kHurt, inTint.a * 0.6);
    vec3 color = mix(albedo * shade, albedo * 1.3, clamp(inEmissive, 0.0, 1.0));
    float dist = views[pc.viewIndex].camFrac.w;
    float fog = smoothstep(dist * 0.6, dist, inDistance) * (1.0 - 0.7 * clamp(inEmissive, 0.0, 1.0));
    outColor = vec4(mix(color, kFogColor, fog), 1.0);
}
