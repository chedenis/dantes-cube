#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint extra; } pc;

layout(location = 0) in vec3 inColor;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inRel;
layout(location = 3) in float inEmissive;
layout(location = 0) out vec4 outColor;

void main() {
    ViewData v = views[pc.viewIndex];
    vec3 n = normalize(inNormal);
    // Entities carry no voxel light, so they take the camera depth band's
    // light: ambient plus daylight, tops brightest like the block faces.
    float face = clamp(0.72 + 0.28 * n.y + 0.06 * n.z - 0.04 * abs(n.x), 0.45, 1.0);
    vec3 light = v.ambient.rgb + v.sunColor.rgb * (v.sunDir.w * face);
    float glow = clamp(inEmissive, 0.0, 1.0);
    vec3 color = mix(inColor * light, inColor * 1.4, glow);

    float dist = length(inRel);
    vec3 fogCol = skyColor(v, inRel / max(dist, 1e-4)); // same haze as terrain
    color = mix(color, fogCol, fogAmount(v, dist) * (1.0 - 0.7 * glow));
    color = applyMedium(v, color, dist);
    outColor = vec4(gradeColor(v, color, gl_FragCoord.xy), 1.0);
}
