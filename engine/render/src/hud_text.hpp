#pragma once
// Heads-up text (View::hudText) as screen-space line segments, so it draws
// with the renderer's existing line pipeline: no font texture, no new
// pipeline. A 5x7 pixel font; each lit run of pixels in a glyph column
// becomes one vertical line per pixel of scale, with a dark shadow one
// pixel down and right so it reads on sky and snow alike.

#include <functional>
#include <string_view>

#include "dc/core/types.hpp"

namespace dc::render {

inline constexpr u32 kHudGlyphWidth = 5;
inline constexpr u32 kHudGlyphHeight = 7;
inline constexpr u32 kHudAdvance = 6;     // glyph cell width in font pixels
inline constexpr u32 kHudLineHeight = 10; // line pitch in font pixels

// Column bitmasks of a printable ASCII glyph (bit 0 = top row). Anything
// outside ' '..'~' gives '?'.
const u8* hudGlyph(char c);

// Font pixel size for a viewport this many pixels tall: 1 below 500, 2 up to
// 1000, 3 above (so the text stays the same share of a split-screen view).
u32 hudScale(u32 viewportHeight);

// Calls emit(a, b, rgba) for every line segment of `text`, in pixel
// coordinates relative to the viewport's top-left corner (x right, y down;
// a line covers the pixels from a up to, not including, b). The shadow comes
// first so the text draws over it.
using HudLineFn = std::function<void(vec2 a, vec2 b, u32 rgba)>;
void layoutHudText(std::string_view text, u32 scale, vec2 origin, const HudLineFn& emit);

} // namespace dc::render
