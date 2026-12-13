#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(set = 0, binding = 3) uniform sampler2D baseColor;
layout(push_constant) uniform Push { uint viewIndex; float footHeight; } pc;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inRel;
layout(location = 3) in vec4 inTint;
layout(location = 4) in float inEmissive;
layout(location = 5) flat in uint inRecolor;
layout(location = 0) out vec4 outColor;

const vec3 kHurt = vec3(0.95, 0.12, 0.10);

void main() {
    ViewData v = views[pc.viewIndex];
    // Models are opaque (alpha ignored). No discard: glslang 15+ turns it into
    // OpDemoteToHelperInvocation under vulkan1.3, which needs a device feature
    // the renderer does not enable.
    vec4 tex = texture(baseColor, inUv);
    // Skin and hair recolouring (render/model.hpp: kModelSkinAlpha,
    // kModelHairAlpha). The mark is read from the top mip so distant mips
    // that blend alpha across voxels can't misclassify a texel.
    uint a = uint(textureLod(baseColor, inUv, 0.0).a * 255.0 + 0.5);
    if (a >= 64u && a < 192u) {
        uint c = a < 128u ? (inRecolor & 0xFFFFu) : (inRecolor >> 16);
        if (c != 0u) {
            vec3 srgb = vec3(float(c >> 11), float((c >> 5) & 63u), float(c & 31u)) / vec3(31.0, 63.0, 31.0);
            tex.rgb = pow(srgb, vec3(2.2)) * (0.5 + float(a & 63u) / 63.0);
        }
    }
    vec3 n = normalize(gl_FrontFacing ? inNormal : -inNormal);
    // Lit like entity boxes (entity.frag): the camera depth band's ambient
    // plus daylight, tops brightest; a little softer so smooth normals read.
    float face = clamp(0.74 + 0.26 * n.y + 0.06 * n.z - 0.04 * abs(n.x), 0.5, 1.0);
    vec3 light = v.ambient.rgb + v.sunColor.rgb * (v.sunDir.w * face);
    vec3 albedo = mix(tex.rgb * inTint.rgb, kHurt, inTint.a * 0.6);
    float glow = clamp(inEmissive, 0.0, 1.0);
    vec3 color = mix(albedo * light, albedo * 1.3, glow);

    float dist = length(inRel);
    vec3 fogCol = skyColor(v, inRel / max(dist, 1e-4)); // same haze as terrain
    color = mix(color, fogCol, fogAmount(v, dist) * (1.0 - 0.7 * glow));
    outColor = vec4(gradeColor(v, color, gl_FragCoord.xy), 1.0);
}
