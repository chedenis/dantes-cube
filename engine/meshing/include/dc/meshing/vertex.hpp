#pragma once
// 8-byte packed chunk vertex (frozen). The GLSL vertex shader decodes the same
// bit layout, so any change here is a change to the shaders too.
//
//   word0  bits  0..5   x      (0..32, voxel corner inside the chunk)
//          bits  6..11  y      (0..32)
//          bits 12..17  z      (0..32)
//          bits 18..20  face   (dc::world::Face, 0..5)
//          bits 21..22  ao     (0 = darkest .. 3 = no occlusion)
//          bits 23..26  sky shadow  (15 - sky light, so 0 = full sky: zero bits mean "unlit")
//          bits 27..30  block light (0..15, torches, lava, glowing blocks)
//          bit  31      reserved (0)
//   word1  bits  0..15  texture layer (dc::world::TextureId)
//          bits 16..21  u      (0..32, texture repeats per voxel across greedy quads)
//          bits 22..27  v      (0..32)
//          bit  28      planar: shaped-block quad on a 1/8 m grid. u/v are not
//                       stored; the shader derives them from the position on
//                       the face plane (same orientation as cube faces), and
//                       bits 16..24 hold the x/y/z eighths (3 bits each) added
//                       to the whole-voxel position; bits 25..27 are 0
//          bit  29      cutout: texels with alpha < 0.5 are discarded (plants, ladders)
//          bits 30..31  reserved (0)
//
// Positions are chunk-local; the shader adds the chunk origin from per-draw data.
// Greedy cube quads leave bits 28..29 at 0, so their encoding is unchanged.

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"

namespace dc::meshing {

struct PackedVertex {
    u32 word0 = 0;
    u32 word1 = 0;

    // Light defaults to full sky light and no block light, which encodes as zero
    // bits: meshes built without light are bit-identical to before light existed.
    static constexpr PackedVertex make(u32 px, u32 py, u32 pz, world::Face f, u32 occlusion, world::TextureId tex,
                                       u32 texU, u32 texV, u32 skyLight = 15, u32 blockLight = 0) {
        PackedVertex p;
        p.word0 = (px & 63u) | ((py & 63u) << 6) | ((pz & 63u) << 12) | ((static_cast<u32>(f) & 7u) << 18) |
                  ((occlusion & 3u) << 21) | (((15u - (skyLight & 15u)) & 15u) << 23) | ((blockLight & 15u) << 27);
        p.word1 = (static_cast<u32>(tex) & 0xFFFFu) | ((texU & 63u) << 16) | ((texV & 63u) << 22);
        return p;
    }

    static constexpr u32 kPlanar = 1u << 28;
    static constexpr u32 kCutout = 1u << 29;

    // Planar quad corner at (x8, y8, z8) eighths of a voxel (0..256 per axis).
    static constexpr PackedVertex makePlanar(u32 x8, u32 y8, u32 z8, world::Face f, u32 occlusion,
                                             world::TextureId tex, bool cutout) {
        PackedVertex p = make(x8 >> 3, y8 >> 3, z8 >> 3, f, occlusion, tex, 0, 0);
        p.word1 |= kPlanar | ((x8 & 7u) << 16) | ((y8 & 7u) << 19) | ((z8 & 7u) << 22) | (cutout ? kCutout : 0u);
        return p;
    }

    constexpr bool planar() const { return (word1 & kPlanar) != 0; }
    constexpr bool cutout() const { return (word1 & kCutout) != 0; }
    // Position in eighths of a voxel (sub-voxel part only on planar quads).
    constexpr u32 x8() const { return (x() << 3) | (planar() ? (word1 >> 16) & 7u : 0u); }
    constexpr u32 y8() const { return (y() << 3) | (planar() ? (word1 >> 19) & 7u : 0u); }
    constexpr u32 z8() const { return (z() << 3) | (planar() ? (word1 >> 22) & 7u : 0u); }

    constexpr u32 x() const { return word0 & 63u; }
    constexpr u32 y() const { return (word0 >> 6) & 63u; }
    constexpr u32 z() const { return (word0 >> 12) & 63u; }
    constexpr world::Face face() const { return static_cast<world::Face>((word0 >> 18) & 7u); }
    constexpr u32 ao() const { return (word0 >> 21) & 3u; }
    constexpr u32 skyLight() const { return 15u - ((word0 >> 23) & 15u); }
    constexpr u32 blockLight() const { return (word0 >> 27) & 15u; }
    constexpr world::TextureId texture() const { return static_cast<world::TextureId>(word1 & 0xFFFFu); }
    constexpr u32 u() const { return (word1 >> 16) & 63u; }
    constexpr u32 v() const { return (word1 >> 22) & 63u; }

    constexpr bool operator==(const PackedVertex&) const = default;
};
static_assert(sizeof(PackedVertex) == 8, "PackedVertex must stay 8 bytes");

} // namespace dc::meshing
