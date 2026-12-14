#pragma once
// Game UI drawn by the renderer (frozen): the hotbar, the held block, the
// inventory and crafting screens, and item pickups lying in the world. The
// client rebuilds both lists every frame and hands them over before render().
//
//  * UiQuad: screen space, in framebuffer pixels with (0,0) at the top left.
//    Drawn after every view, in list order (later on top), alpha blended,
//    without depth. A split-screen HUD keeps its quads inside its own
//    viewport (see splitScreenLayout()).
//  * WorldQuad: world space, depth tested against the world and lit like a
//    face of a block with that normal (flat, no voxel light yet). Drawn in
//    the views its viewMask selects, after the chunks and before the UI.
//
// A quad samples nothing (a solid colour), one layer of the block texture
// array (Renderer::loadBlockTextures; a block's layer for a face is
// BlockRegistry::texture()), or the renderer's built-in 8x8 font.

#include <array>

#include "dc/core/types.hpp"

namespace dc::render {

enum class UiTexture : u32 {
    Solid = 0, // color only
    Block = 1, // `layer` of the block texture array; uv 0..1 spans one block face
    Font = 2,  // the built-in font atlas; uv from fontGlyphUv()
    // World quads only (UI quads draw it as Solid): darkens what is already
    // drawn instead of covering it, out = behind * mix(1, color.rgb, color.a * cover).
    // `cover` is 1 along the middle of the quad and falls to 0 at its uv.y = 0
    // and uv.y = 1 sides, anti-aliased, so thin quads draw soft lines (cracks,
    // shadows). Drawn after the opaque world quads; does not write depth.
    Multiply = 3,
};

struct UiQuad {
    std::array<vec2, 4> pos{}; // corners in order: top left, top right, bottom right, bottom left (any convex quad)
    std::array<vec2, 4> uv{};  // texture coordinate at each corner
    u32 color = 0xFFFFFFFFu;   // RGBA8 multiplied with the texel, R in the low byte (sRGB)
    UiTexture texture = UiTexture::Solid;
    u32 layer = 0;             // block texture layer when texture == Block
    u32 reserved = 0;
};
static_assert(sizeof(UiQuad) == 80, "UiQuad must match the std430 layout in ui.vert");

struct WorldQuad {
    std::array<vec3, 4> pos{}; // corners in metres, counter-clockwise seen from the front
    std::array<vec2, 4> uv{};
    u32 color = 0xFFFFFFFFu;   // RGBA8 tint, R in the low byte (sRGB)
    UiTexture texture = UiTexture::Block;
    u32 layer = 0;
    u32 viewMask = ~0u;        // bit i set: drawn in view i
};
static_assert(sizeof(WorldQuad) == 96, "WorldQuad must match the std430 layout in world_quad.vert");

// The built-in font: printable ASCII (32..126) in square kFontGlyphPx glyphs,
// laid out 16 to a row in the atlas. Draw a glyph at any integer multiple of
// kFontGlyphPx for crisp pixels.
inline constexpr u32 kFontGlyphPx = 8;
inline constexpr u32 kFontColumns = 16;
inline constexpr u32 kFontRows = 6;

// UV rectangle (u0, v0, u1, v1) of `c` in the font atlas; '?' outside 32..126.
inline vec4 fontGlyphUv(char c) {
    u32 code = static_cast<u8>(c);
    if (code < 32 || code > 126)
        code = '?';
    const u32 i = code - 32;
    const f32 w = 1.0f / static_cast<f32>(kFontColumns), h = 1.0f / static_cast<f32>(kFontRows);
    const f32 u = static_cast<f32>(i % kFontColumns) * w, v = static_cast<f32>(i / kFontColumns) * h;
    return {u, v, u + w, v + h};
}

} // namespace dc::render
