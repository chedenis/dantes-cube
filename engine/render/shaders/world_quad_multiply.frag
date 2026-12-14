#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "ui_common.glsl"

// Second world quad pass: UiTexture::Multiply quads darken what is already
// drawn (blend: destination * source). Other quads are skipped here; the
// opaque pass (world_quad.frag) skips these.

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) in vec2 inUv;
layout(location = 1) flat in uvec2 inTexLayer;
layout(location = 2) in vec4 inColor; // linear rgb multiplier, a = strength
layout(location = 3) in float inDistance;
layout(location = 0) out vec4 outColor;

void main() {
    if (inTexLayer.x != kUiMultiply)
        discard;
    // Distance from the line's middle: 0 in the middle, 1 at the uv.y = 0 and 1 sides.
    float d = abs(inUv.y * 2.0 - 1.0);
    float px = max(fwidth(d), 1e-5);   // one pixel, in units of d
    // Soft painted profile, darkest in the middle, plus a one-pixel anti-aliased edge.
    float cover = (1.0 - smoothstep(0.15, 1.0, d)) * clamp((1.0 - d) / px, 0.0, 1.0);
    // Lines thinner than about two pixels fade instead of breaking up into dots.
    cover *= clamp(1.0 / (px * 1.5), 0.0, 1.0);
    float dist = views[pc.viewIndex].camFrac.w;
    cover *= 1.0 - smoothstep(dist * 0.6, dist, inDistance); // gone into the fog with everything else
    outColor = vec4(mix(vec3(1.0), inColor.rgb, clamp(inColor.a * cover, 0.0, 1.0)), 1.0);
}
