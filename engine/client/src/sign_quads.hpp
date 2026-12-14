#pragma once
// Sign text drawn on sign boards as world quads in the built-in font.
#include <span>
#include <vector>

#include "dc/render/ui.hpp"
#include "dc/world/signs.hpp"
#include "dc/world/world.hpp"

namespace dc::client {

inline constexpr f32 kSignTextDistance = 24.0f; // metres; farther text is unreadable anyway
inline constexpr u32 kSignInk = 0xFF182438u;    // dark brown ink (RGBA8, R low)

// Appends the glyphs of one sign at `voxel` (block `info`), centred line by line.
// Returns the glyph count.
u32 appendSignText(std::vector<render::WorldQuad>& out, const world::BlockInfo& info, ivec3 voxel,
                   const world::SignLines& lines, u32 viewMask = ~0u);

// Every sign in `signs` within kSignTextDistance of one of `eyes` (bit i of
// the view mask = eyes[i]) whose block is still a sign.
void appendSignTexts(std::vector<render::WorldQuad>& out, const world::World& world, const world::SignStore& signs,
                     std::span<const vec3> eyes);

} // namespace dc::client
