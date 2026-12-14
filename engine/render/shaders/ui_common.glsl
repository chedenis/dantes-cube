// Game UI quads (engine/render/include/dc/render/ui.hpp).

const uint kUiSolid = 0u;
const uint kUiBlock = 1u;
const uint kUiFont = 2u;
const uint kUiMultiply = 3u; // world quads only: world_quad_multiply.frag

struct UiQuadGpu {      // UiQuad, 80 bytes
    vec4 pos01;         // corner 0 xy, corner 1 xy
    vec4 pos23;
    vec4 uv01;
    vec4 uv23;
    uvec4 misc;         // color, texture, layer, reserved
};

struct WorldQuadGpu {   // WorldQuad, 96 bytes (vec3 arrays are packed: 12 floats)
    vec4 p0;            // corner 0 xyz, corner 1 x
    vec4 p1;            // corner 1 yz, corner 2 xy
    vec4 p2;            // corner 2 z, corner 3 xyz
    vec4 uv01;
    vec4 uv23;
    uvec4 misc;         // color, texture, layer, viewMask
};

vec4 unpackColor(uint c) {
    return vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;
}

// sRGB-encoded tint -> linear (the target is an sRGB format).
vec4 tintToLinear(uint c) {
    vec4 t = unpackColor(c);
    return vec4(pow(t.rgb, vec3(2.2)), t.a);
}
