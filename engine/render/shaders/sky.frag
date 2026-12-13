#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec3 inDir;
layout(location = 0) out vec4 outColor;

void main() {
    ViewData v = views[pc.viewIndex];
    vec3 c = skyColor(v, normalize(inDir));
    c = applyMedium(v, c, 1e9); // under water / in lava the sky is the fog
    outColor = vec4(gradeColor(v, c, gl_FragCoord.xy), 1.0);
}
