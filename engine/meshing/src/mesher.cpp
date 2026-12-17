// WS3 chunk mesher: binary-column face culling, greedy merging and per-vertex
// ambient occlusion, emitting 8-byte PackedVertex quads grouped by face.
//
// Pipeline for one ChunkNeighborhood (34^3 ids):
//  1. Opacity bit rows. Every (y, z) row of 34 voxels becomes one u64 of
//     "is opaque" bits over x (rowsX). One 64x64 bit transpose per y layer
//     gives the same data as rows over z (rowsZ).
//  2. Visible faces. Each face direction walks 32 slices along its normal; a
//     slice is 32 rows of 32 bits. Faces of slice c are row(c) & ~row(c +/- 1),
//     a whole row per instruction, so the rest of the work only touches faces
//     that exist. Y and Z faces read rowsX, X faces read rowsZ.
//  3. Per visible face: texture layer and AO. The AO of all 4 corners comes
//     from a 512-entry table indexed by the 3x3 opacity window in front of the
//     face, which is three shifted loads from the rows of the front slice.
//     With ChunkNeighborhood::light present, each corner also gets smooth sky
//     and block light: the rounded average over the open voxels of the same
//     window (see faceLight). Without it, vertices carry full sky light.
//  4. Greedy merge per slice plane. Faces merge when the texture matches and
//     the merged quad still reproduces every unit face's AO and light exactly: uniform
//     AO merges both ways, AO constant along u merges along u only, constant
//     along v merges along v only, anything else stays 1x1. This avoids the
//     usual greedy+AO interpolation artifacts.
//  5. Each quad picks the triangle diagonal that joins its brighter corner
//     pair (rotating the vertex order, which keeps CCW winding), so the shared
//     0,1,2 / 2,3,0 index buffer gives isotropic AO.
//
// Only opaque cubes go through steps 1-5. Shaped blocks (slabs, stairs,
// ladders, fences, cross plants; see dc/world/shapes.hpp) are non-opaque, so
// the greedy pass treats them as empty space; they are marked while building
// the opacity rows and meshed per voxel from their boxes (1/8 m grid, planar
// uvs, no AO), appended to each face group after its greedy quads. Cutout cubes
// (leaves) take the same per-voxel path. Fluid surfaces come from
// fluid_mesher.cpp into MeshData::translucentVertices; glass gets no geometry yet.
//
// All scratch memory lives on the stack (about 45 KB), so the function is
// pure, lock-free and safe on any worker thread. The only heap allocation is
// the output vertex buffer.

#include "dc/meshing/mesher.hpp"

#include "dc/core/profile.hpp"
#include "fluid_mesher.hpp"
#include "dc/world/light.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/shapes.hpp"

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

#include <algorithm>
#include <array>
#include <bit>

namespace dc::meshing {

namespace {

using world::BlockId;
using world::ChunkNeighborhood;
using world::Face;

constexpr i32 kN = world::kChunkSize;                 // 32
constexpr i32 kS = ChunkNeighborhood::kSize;          // 34
constexpr u64 kInnerBits = ((u64{1} << kN) - 1) << 1; // bits 1..32 = local 0..31
constexpr u32 kAoNone = 0xFFu;                        // all four corners = 3

// Opacity bit matrices, 34 x 34 rows of 34 bits (bit i+1 = coordinate i in
// [-1, 32]):
//   rowsX[y+1][z+1] bits over x
//   rowsZ[y+1][x+1] bits over z (transpose of each y layer of rowsX)
using BitMatrix = std::array<std::array<u64, 64>, kS>;
using Plane = std::array<u32, kN>; // row v, bit u

// In-place 64x64 bit matrix transpose: afterwards bit j of row i is the old
// bit i of row j (Hacker's Delight, recursive block swap).
template <u32 J, u64 Mask> inline void transposeRound(std::array<u64, 64>& a) {
    for (u32 k = 0; k < 64; k = ((k | J) + 1) & ~J) {
        const u64 t = ((a[k] >> J) ^ a[k | J]) & Mask;
        a[k | J] ^= t;
        a[k] ^= t << J;
    }
}
inline void transpose64(std::array<u64, 64>& a) {
    transposeRound<32, 0x00000000FFFFFFFFull>(a);
    transposeRound<16, 0x0000FFFF0000FFFFull>(a);
    transposeRound<8, 0x00FF00FF00FF00FFull>(a);
    transposeRound<4, 0x0F0F0F0F0F0F0F0Full>(a);
    transposeRound<2, 0x3333333333333333ull>(a);
    transposeRound<1, 0x5555555555555555ull>(a);
}

// AO byte: 2 bits per corner, corner k at bits 2k. Corners in (du, dv):
// 0 = (0,0), 1 = (1,0), 2 = (1,1), 3 = (0,1). Indexed by the 3x3 opacity
// window of the layer in front of the face: bit (r*3 + i) = voxel at
// (u - 1 + i, v - 1 + r).
constexpr std::array<u8, 512> makeAoTable() {
    std::array<u8, 512> t{};
    for (u32 w = 0; w < 512; ++w) {
        auto o = [&](i32 du, i32 dv) { return ((w >> ((dv + 1) * 3 + (du + 1))) & 1u) != 0; };
        auto corner = [](bool s1, bool s2, bool c) -> u32 {
            return (s1 && s2) ? 0u : 3u - (static_cast<u32>(s1) + static_cast<u32>(s2) + static_cast<u32>(c));
        };
        const bool l = o(-1, 0), r = o(1, 0), b = o(0, -1), tp = o(0, 1);
        const u32 a0 = corner(l, b, o(-1, -1)), a1 = corner(r, b, o(1, -1));
        const u32 a2 = corner(r, tp, o(1, 1)), a3 = corner(l, tp, o(-1, 1));
        t[w] = static_cast<u8>(a0 | (a1 << 2) | (a2 << 4) | (a3 << 6));
    }
    return t;
}
constexpr std::array<u8, 512> kAoTable = makeAoTable();

// Index of the lowest set bit (x != 0). MSVC's std::countr_zero checks the
// CPU for tzcnt on every call; BitScanForward needs no check.
inline i32 lowestBit(u32 x) {
#if defined(_MSC_VER) && !defined(__clang__)
    unsigned long i;
    _BitScanForward(&i, x);
    return static_cast<i32>(i);
#else
    return std::countr_zero(x);
#endif
}

constexpr u32 aoCorner(u32 ao, u32 k) {
    return (ao >> (2 * k)) & 3u;
}
// Merging along an axis is exact only if the AO does not change along it.
constexpr bool mergesAlongU(u32 ao) {
    return aoCorner(ao, 0) == aoCorner(ao, 1) && aoCorner(ao, 3) == aoCorner(ao, 2);
}
constexpr bool mergesAlongV(u32 ao) {
    return aoCorner(ao, 0) == aoCorner(ao, 3) && aoCorner(ao, 1) == aoCorner(ao, 2);
}

// Per-corner light word: corner k in bits 8k..8k+7, packed (sky << 4) | block.
constexpr u32 kLightNone = 0xF0F0F0F0u; // full sky, no block light, all corners
constexpr u32 lightCorner(u32 lw, u32 k) {
    return (lw >> (8 * k)) & 0xFFu;
}
constexpr bool lightMergesAlongU(u32 lw) {
    return lightCorner(lw, 0) == lightCorner(lw, 1) && lightCorner(lw, 3) == lightCorner(lw, 2);
}
constexpr bool lightMergesAlongV(u32 lw) {
    return lightCorner(lw, 0) == lightCorner(lw, 3) && lightCorner(lw, 1) == lightCorner(lw, 2);
}

// word0 light bits for each packed light value, taken from PackedVertex::make
// so the mesher follows whatever bit layout vertex.hpp defines.
constexpr std::array<u32, 256> makeLightBits() {
    std::array<u32, 256> t{};
    for (u32 l = 0; l < 256; ++l)
        t[l] = PackedVertex::make(0, 0, 0, Face::PosX, 0, 0, 0, 0, l >> 4, l & 15u).word0;
    return t;
}
constexpr std::array<u32, 256> kLightBits = makeLightBits();

// Smooth light at the 4 corners of a face: each corner averages, per channel
// and rounded, the voxel in front of the face and those of its two side and
// one diagonal neighbours (in the front layer) that are not opaque. The
// diagonal counts only if a side is open, so light never leaks through a
// solid corner. `win` is the 3x3 opacity window (see kAoTable); `light` holds
// the same 3x3 voxels' packed light, row-major from (u-1, v-1).
// kRoundAvg[n - 1][sum] = round-half-up(sum / n) for 1..4 samples of 0..15.
constexpr std::array<std::array<u8, 61>, 4> makeRoundAvg() {
    std::array<std::array<u8, 61>, 4> t{};
    for (u32 n = 1; n <= 4; ++n)
        for (u32 sum = 0; sum <= 60; ++sum)
            t[n - 1][sum] = static_cast<u8>((2 * sum + n) / (2 * n));
    return t;
}
constexpr std::array<std::array<u8, 61>, 4> kRoundAvg = makeRoundAvg();

inline u32 faceLight(u32 win, const u8 (&light)[9]) {
    // Both channels summed at once: sky in bits 8..15, block in bits 0..7.
    u32 spread[9];
    for (u32 i = 0; i < 9; ++i)
        spread[i] = (u32{light[i] & 0xF0u} << 4) | (light[i] & 15u);
    const u32 opaque = win;
    // Window indices of (side1, side2, diagonal) per corner.
    static constexpr u32 kN3[4][3] = {{3, 1, 0}, {5, 1, 2}, {5, 7, 8}, {3, 7, 6}};
    u32 out = 0;
    for (u32 k = 0; k < 4; ++k) {
        const u32 o1 = ((opaque >> kN3[k][0]) & 1u) ^ 1u;
        const u32 o2 = ((opaque >> kN3[k][1]) & 1u) ^ 1u;
        const u32 oc = (((opaque >> kN3[k][2]) & 1u) ^ 1u) & (o1 | o2);
        const u32 sum = spread[4] + (spread[kN3[k][0]] & (0u - o1)) + (spread[kN3[k][1]] & (0u - o2)) +
                        (spread[kN3[k][2]] & (0u - oc));
        const auto& avg = kRoundAvg[o1 + o2 + oc];
        out |= ((u32{avg[sum >> 8]} << 4) | avg[sum & 0xFFu]) << (8 * k);
    }
    return out;
}

constexpr u32 spanMask(i32 u, i32 w) {
    return (w >= 32 ? ~0u : ((1u << w) - 1u)) << u;
}

// Everything that depends on the face direction, resolved at compile time.
// Each face group works on 32 slices along its normal axis D; a slice is a
// 32 x 32 plane with rows along axis kV and bits along axis kU:
//   +-X: u = Z, v = Y, from rowsZ   +-Y: u = X, v = Z, from rowsX
//   +-Z: u = X, v = Y, from rowsX
template <Face F> struct FaceTraits {
    static constexpr i32 D = static_cast<i32>(F) / 2;
    static constexpr bool kPos = (static_cast<i32>(F) & 1) == 0;
    static constexpr i32 kU = D == 0 ? 2 : 0;
    static constexpr i32 kV = D == 1 ? 2 : 1;
    static constexpr u32 kShift[3] = {0, 6, 12};
    // (u, v, n) is right-handed for Z only; X and Y planes are mirrored, so
    // their CCW corner order is the reverse of the +Z one.
    static constexpr bool kUvRightHanded = D == 2;
    static constexpr bool kReverse = kPos != kUvRightHanded;

    // Opacity row (bits over u) at slice coordinate c and row coordinate v,
    // both in [-1, 32].
    static u64 row(const BitMatrix& rowsX, const BitMatrix& rowsZ, i32 c, i32 v) {
        if constexpr (D == 0)
            return rowsZ[static_cast<usize>(v + 1)][static_cast<usize>(c + 1)]; // [y][x]
        else if constexpr (D == 1)
            return rowsX[static_cast<usize>(c + 1)][static_cast<usize>(v + 1)]; // [y][z]
        else
            return rowsX[static_cast<usize>(v + 1)][static_cast<usize>(c + 1)]; // [y][z]
    }

    // Neighbourhood index steps along the plane's u and v axes.
    static constexpr i32 kAxisStride[3] = {1, kS* kS, kS};
    static constexpr i32 kStrideU = kAxisStride[kU];
    static constexpr i32 kStrideV = kAxisStride[kV];

    // Neighbourhood index of local voxel (c, u, v), each in [-1, 32].
    static constexpr u32 voxelIndex(i32 c, i32 u, i32 v) {
        i32 p[3] = {0, 0, 0};
        p[D] = c;
        p[kU] = u;
        p[kV] = v;
        return ChunkNeighborhood::index(p[0], p[1], p[2]);
    }

    // Texture u/v in voxels relative to the quad for corner (du, dv). Side
    // faces are upright (v = 0 at the top) and not mirrored seen from outside;
    // top and bottom faces map u = +X, v = +Z.
    static constexpr void texCoord(u32 du, u32 dv, u32 w, u32 h, u32& tu, u32& tv) {
        u32 off[3] = {0, 0, 0}, ext[3] = {0, 0, 0};
        off[kU] = du * w;
        ext[kU] = w;
        off[kV] = dv * h;
        ext[kV] = h;
        if constexpr (D == 1) {
            tu = off[0];
            tv = off[2];
        } else if constexpr (D == 0) {
            tu = kPos ? ext[2] - off[2] : off[2];
            tv = ext[1] - off[1];
        } else {
            tu = kPos ? off[0] : ext[0] - off[0];
            tv = ext[1] - off[1];
        }
    }

    // Writes the quad covering [u0, u0+w) x [v0, v0+h) of slice c.
    // One corner of the quad, K = AO corner index: 0 = (0,0), 1 = (1,0),
    // 2 = (1,1), 3 = (0,1) in (du, dv). Fully resolved at compile time so
    // every compiler emits straight-line code.
    template <u32 K>
    static PackedVertex corner(u32 base0, u32 u0, u32 v0, u32 w, u32 h, u32 tex, u32 ao, u32 lw) {
        constexpr u32 du = (K == 1 || K == 2) ? 1u : 0u;
        constexpr u32 dv = K >= 2 ? 1u : 0u;
        u32 tu = 0, tv = 0;
        texCoord(du, dv, w, h, tu, tv);
        PackedVertex p;
        p.word0 = base0 | ((u0 + du * w) << kShift[kU]) | ((v0 + dv * h) << kShift[kV]) |
                  (aoCorner(ao, K) << 21) | kLightBits[lightCorner(lw, K)];
        p.word1 = tex | (tu << 16) | (tv << 22);
        return p;
    }

    // Writes the quad covering [u0, u0+w) x [v0, v0+h) of slice c.
    static void emit(PackedVertex* out, i32 c, i32 u0, i32 v0, i32 w, i32 h, u32 tex, u32 ao, u32 lw) {
        const u32 plane = static_cast<u32>(kPos ? c + 1 : c);
        const u32 base0 = (plane << kShift[D]) | (static_cast<u32>(F) << 18);
        const u32 uu = static_cast<u32>(u0), vv = static_cast<u32>(v0), uw = static_cast<u32>(w),
                  vh = static_cast<u32>(h);
        const PackedVertex c0 = corner<0>(base0, uu, vv, uw, vh, tex, ao, lw);
        const PackedVertex c1 = corner<1>(base0, uu, vv, uw, vh, tex, ao, lw);
        const PackedVertex c2 = corner<2>(base0, uu, vv, uw, vh, tex, ao, lw);
        const PackedVertex c3 = corner<3>(base0, uu, vv, uw, vh, tex, ao, lw);
        // CCW seen from outside: 0,1,2,3 or, for mirrored planes, 0,3,2,1.
        const PackedVertex e1 = kReverse ? c3 : c1;
        const PackedVertex e3 = kReverse ? c1 : c3;
        // Split along the diagonal that joins the brighter corner pair: the
        // index buffer cuts along e0-e2, so rotate by one when e1-e3 is brighter.
        if (aoCorner(ao, 0) + aoCorner(ao, 2) < aoCorner(ao, 1) + aoCorner(ao, 3)) {
            out[0] = e1;
            out[1] = c2;
            out[2] = e3;
            out[3] = c0;
        } else {
            out[0] = c0;
            out[1] = e1;
            out[2] = c2;
            out[3] = e3;
        }
    }
};

using ShapedRows = std::array<std::array<u32, kN>, kN>; // [y][z] bits over x, local voxels

struct Context {
    const ChunkNeighborhood& n;
    const world::BlockRegistry& registry;
    const u16* faceTex; // faceTex[id * 6 + face]; ids >= idCount were clamped to idCount
    u32 maxId;
    const MeshOptions& options;
    const BitMatrix& rowsX;
    const BitMatrix& rowsZ;
    const u8* light; // packed light per neighbourhood voxel, or null (full sky)
    MeshData& mesh;
};

// Meshes every face of one direction. Returns the quad count.
template <Face F> u32 meshFaceGroup(const Context& cx) {
    using T = FaceTraits<F>;
    const BlockId* ids = cx.n.blocks.data();
    const bool useAo = cx.options.ambientOcclusion;
    const u8* light = cx.light;
    const bool needWindow = useAo || light != nullptr;
    const bool greedy = cx.options.greedy;
    constexpr i32 kStep = T::kPos ? 1 : -1;

    Plane rows;
    // keys[v][u] = tex | ao << 16 | light word << 32, valid where visible.
    std::array<std::array<u64, kN>, kN> keys;
    u32 quads = 0;

    for (i32 c = 0; c < kN; ++c) {
        // 2. Visible faces of slice c: opaque here, not opaque in front.
        u32 any = 0;
        for (i32 v = 0; v < kN; ++v) {
            const u64 vis = T::row(cx.rowsX, cx.rowsZ, c, v) & ~T::row(cx.rowsX, cx.rowsZ, c + kStep, v);
            const u32 r = static_cast<u32>(vis >> 1);
            rows[static_cast<usize>(v)] = r;
            any |= r;
        }
        if (!any)
            continue;

        // 3. Texture + AO of each visible face. The 3x3 window in front of
        // face (u, v) is bits u..u+2 of the front rows v-1, v, v+1.
        const i32 front = c + kStep;
        for (i32 v = 0; v < kN; ++v) {
            u32 bits = rows[static_cast<usize>(v)];
            if (!bits)
                continue;
            u64 r0 = 0, r1 = 0, r2 = 0;
            if (needWindow) {
                r0 = T::row(cx.rowsX, cx.rowsZ, front, v - 1);
                r1 = T::row(cx.rowsX, cx.rowsZ, front, v);
                r2 = T::row(cx.rowsX, cx.rowsZ, front, v + 1);
            }
            auto& keyRow = keys[static_cast<usize>(v)];
            while (bits) {
                const i32 u = lowestBit(bits);
                bits &= bits - 1;
                const BlockId id = ids[T::voxelIndex(c, u, v)];
                const u32 tex =
                    cx.faceTex[std::min<u32>(id, cx.maxId) * world::kFaceCount + static_cast<u32>(F)];
                u32 ao = kAoNone;
                u32 lw = kLightNone;
                if (needWindow) {
                    const u32 win = static_cast<u32>((r0 >> u) & 7u) |
                                    static_cast<u32>(((r1 >> u) & 7u) << 3) |
                                    static_cast<u32>(((r2 >> u) & 7u) << 6);
                    if (useAo)
                        ao = kAoTable[win];
                    if (light) {
                        const u8* l = light + T::voxelIndex(front, u, v);
                        constexpr i32 su = T::kStrideU, sv = T::kStrideV;
                        const u8 l9[9] = {l[-su - sv], l[-sv],     l[su - sv], l[-su],    l[0],
                                          l[su],       l[sv - su], l[sv],      l[su + sv]};
                        lw = faceLight(win, l9);
                    }
                }
                keyRow[static_cast<usize>(u)] = u64{tex | (ao << 16)} | (u64{lw} << 32);
            }
        }

        // 4. Greedy merge (or 1x1 quads). Grow the output once per slice by
        // the face count (an upper bound on quads), then trim.
        u32 faceCount = 0;
        for (u32 r : rows)
            faceCount += static_cast<u32>(std::popcount(r));
        auto& verts = cx.mesh.vertices;
        const usize start = verts.size();
        verts.resize(start + usize{faceCount} * 4);
        PackedVertex* dst = verts.data() + start;
        for (i32 v = 0; v < kN; ++v) {
            u32& row = rows[static_cast<usize>(v)];
            while (row) {
                const i32 u = lowestBit(row);
                const u64 key = keys[static_cast<usize>(v)][static_cast<usize>(u)];
                const u32 ao = static_cast<u32>(key >> 16) & 0xFFu;
                const u32 lw = static_cast<u32>(key >> 32);
                i32 w = 1, h = 1;
                if (greedy) {
                    if (mergesAlongU(ao) && lightMergesAlongU(lw)) {
                        const auto& keyRow = keys[static_cast<usize>(v)];
                        while (u + w < kN && ((row >> (u + w)) & 1u) &&
                               keyRow[static_cast<usize>(u + w)] == key)
                            ++w;
                    }
                    if (mergesAlongV(ao) && lightMergesAlongV(lw)) {
                        const u32 span = spanMask(u, w);
                        while (v + h < kN) {
                            u32& next = rows[static_cast<usize>(v + h)];
                            if ((next & span) != span)
                                break;
                            const auto& krow = keys[static_cast<usize>(v + h)];
                            bool same = true;
                            for (i32 k = 0; k < w && same; ++k)
                                same = krow[static_cast<usize>(u + k)] == key;
                            if (!same)
                                break;
                            next &= ~span;
                            ++h;
                        }
                    }
                }
                row &= ~spanMask(u, w);
                T::emit(dst, c, u, v, w, h, static_cast<u32>(key & 0xFFFFu), ao, lw);
                dst += 4;
            }
        }
        const usize written = static_cast<usize>(dst - (verts.data() + start));
        verts.resize(start + written);
        quads += static_cast<u32>(written / 4);
    }
    return quads;
}


// ---- Shaped blocks -----------------------------------------------------------

// Sets a vertex's light bits from a packed light byte (sky << 4 | block), the
// same encoding PackedVertex::make uses.
constexpr PackedVertex withLight(PackedVertex v, u8 light) {
    v.word0 = (v.word0 & ~(0xFFu << 23)) | (((15u - world::skyLightOf(light)) & 15u) << 23) |
              ((world::blockLightOf(light) & 15u) << 27);
    return v;
}

// Emits one quad of a box face, corners given in eighths. CCW seen from the
// face's outside, like the greedy quads. Shaped blocks are not opaque, so light
// reaches into their voxel: every corner takes that voxel's light.
template <Face F>
void emitShapedQuad(std::vector<PackedVertex>& out, const u32 lo[3], const u32 hi[3], u32 tex, bool cutout,
                    u8 light) {
    using T = FaceTraits<F>;
    const u32 plane = T::kPos ? hi[T::D] : lo[T::D];
    auto corner = [&](bool du, bool dv) {
        u32 p[3];
        p[T::D] = plane;
        p[T::kU] = du ? hi[T::kU] : lo[T::kU];
        p[T::kV] = dv ? hi[T::kV] : lo[T::kV];
        return withLight(PackedVertex::makePlanar(p[0], p[1], p[2], F, 3u, static_cast<world::TextureId>(tex), cutout),
                         light);
    };
    const PackedVertex c0 = corner(false, false), c1 = corner(true, false), c2 = corner(true, true),
                       c3 = corner(false, true);
    out.push_back(c0);
    out.push_back(T::kReverse ? c3 : c1);
    out.push_back(c2);
    out.push_back(T::kReverse ? c1 : c3);
}

// Two crossed, double-sided quads across the voxel diagonals (PosY group,
// explicit 0..1 uvs, cutout). Corners are whole voxels. Returns the quad count.
u32 emitCross(std::vector<PackedVertex>& out, u32 x, u32 y, u32 z, u32 tex, u8 light) {
    struct P {
        u32 x, z;
    };
    static constexpr P kDiag[2][2] = {{{0, 0}, {1, 1}}, {{1, 0}, {0, 1}}};
    for (const auto& d : kDiag) {
        auto v = [&](P p, u32 dy, u32 tu, u32 tv) {
            PackedVertex pv = PackedVertex::make(x + p.x, y + dy, z + p.z, Face::PosY, 3u,
                                                 static_cast<world::TextureId>(tex), tu, tv,
                                                 world::skyLightOf(light), world::blockLightOf(light));
            pv.word1 |= PackedVertex::kCutout;
            return pv;
        };
        const PackedVertex a0 = v(d[0], 0, 0, 1), a1 = v(d[1], 0, 1, 1), a2 = v(d[1], 1, 1, 0), a3 = v(d[0], 1, 0, 0);
        out.insert(out.end(), {a0, a1, a2, a3}); // one side
        out.insert(out.end(), {a0, a3, a2, a1}); // the other
    }
    return 4;
}

// One shaped voxel, resolved once and then emitted per face group.
struct ShapedVoxel {
    u8 x, y, z;
    u8 boxCount;  // 0 for cross plants
    bool cross;
    bool cutout;
    u8 hiddenFaces; // bit f: an opaque neighbour hides box faces on that voxel side
    u8 light;       // packed sky << 4 | block light of this voxel
    std::array<u16, world::kFaceCount> tex;
    std::array<std::array<u8, 6>, world::kMaxShapeBoxes> box; // lo xyz, hi xyz in eighths of this voxel
};

// Circuit lookups for wire links, built once per registry and thread.
const world::CircuitTable& circuitTableFor(const world::BlockRegistry& reg) {
    thread_local const world::BlockRegistry* cached = nullptr;
    thread_local usize cachedSize = 0;
    thread_local world::CircuitTable table;
    if (cached != &reg || cachedSize != reg.size()) {
        table = world::CircuitTable(reg);
        cached = &reg;
        cachedSize = reg.size();
    }
    return table;
}

void gatherShaped(const Context& cx, const ShapedRows& shaped, std::vector<ShapedVoxel>& out) {
    const auto& n = cx.n;
    const auto& reg = cx.registry;
    auto opaque = [&](BlockId id) { return id < cx.maxId && reg.isOpaque(id); };
    for (i32 y = 0; y < kN; ++y)
        for (i32 z = 0; z < kN; ++z) {
            u32 bits = shaped[static_cast<usize>(y)][static_cast<usize>(z)];
            while (bits) {
                const i32 x = lowestBit(bits);
                bits &= bits - 1;
                const BlockId id = n.at(x, y, z);
                const world::BlockInfo& info = reg.info(id);
                ShapedVoxel v{};
                v.x = static_cast<u8>(x);
                v.y = static_cast<u8>(y);
                v.z = static_cast<u8>(z);
                v.cutout = info.cutout;
                v.cross = info.shape == world::BlockShape::Cross;
                v.light = n.lightAt(x, y, z);
                for (u32 f = 0; f < world::kFaceCount; ++f)
                    v.tex[f] = cx.faceTex[std::min<u32>(id, cx.maxId) * world::kFaceCount + f];
                if (!v.cross) {
                    u8 links = 0;
                    if (info.shape == world::BlockShape::Wire) {
                        const world::CircuitTable& table = circuitTableFor(reg);
                        links = world::wireLinks(table, [&](i32 dx, i32 dy, i32 dz) {
                            return n.at(x + dx, y + dy, z + dz);
                        });
                    } else if (info.shape == world::BlockShape::Fence)
                        links = static_cast<u8>((world::fenceLinksTo(reg, n.at(x + 1, y, z)) ? world::kLinkPosX : 0) |
                                                (world::fenceLinksTo(reg, n.at(x - 1, y, z)) ? world::kLinkNegX : 0) |
                                                (world::fenceLinksTo(reg, n.at(x, y, z + 1)) ? world::kLinkPosZ : 0) |
                                                (world::fenceLinksTo(reg, n.at(x, y, z - 1)) ? world::kLinkNegZ : 0));
                    const world::ShapeBoxes boxes = world::shapeBoxes(info, links);
                    v.boxCount = static_cast<u8>(boxes.count);
                    for (u32 b = 0; b < boxes.count; ++b)
                        for (int k = 0; k < 3; ++k) {
                            v.box[b][static_cast<usize>(k)] = static_cast<u8>(boxes.boxes[b].min[k] * 8.0f + 0.5f);
                            v.box[b][static_cast<usize>(k + 3)] = static_cast<u8>(boxes.boxes[b].max[k] * 8.0f + 0.5f);
                        }
                    // Cutout cubes (leaves) also hide faces against the same block, so a
                    // tree draws its outer shell rather than every inner face.
                    const bool cube = info.shape == world::BlockShape::Cube;
                    auto hides = [&](BlockId nb) { return opaque(nb) || (cube && nb == id); };
                    v.hiddenFaces = static_cast<u8>(
                        (hides(n.at(x + 1, y, z)) ? 1 : 0) | (hides(n.at(x - 1, y, z)) ? 2 : 0) |
                        (hides(n.at(x, y + 1, z)) ? 4 : 0) | (hides(n.at(x, y - 1, z)) ? 8 : 0) |
                        (hides(n.at(x, y, z + 1)) ? 16 : 0) | (hides(n.at(x, y, z - 1)) ? 32 : 0));
                }
                out.push_back(v);
            }
        }
}

// Appends the face-F quads of every shaped voxel. Returns the quad count.
template <Face F> u32 meshShapedFaces(const Context& cx, const std::vector<ShapedVoxel>& voxels) {
    using T = FaceTraits<F>;
    auto& out = cx.mesh.vertices;
    constexpr u32 fi = static_cast<u32>(F);
    u32 quads = 0;
    for (const ShapedVoxel& v : voxels) {
        if (v.cross) {
            if constexpr (F == Face::PosY)
                quads += emitCross(out, v.x, v.y, v.z, v.tex[fi], v.light);
            continue;
        }
        const bool hidden = (v.hiddenFaces >> fi) & 1u;
        const u32 base[3] = {u32{v.x} * 8, u32{v.y} * 8, u32{v.z} * 8};
        for (u32 b = 0; b < v.boxCount; ++b) {
            const auto& bx = v.box[b];
            // Box faces on the voxel boundary behind an opaque neighbour are hidden.
            if (hidden && (T::kPos ? bx[T::D + 3] == 8 : bx[T::D] == 0))
                continue;
            const u32 lo[3] = {base[0] + bx[0], base[1] + bx[1], base[2] + bx[2]};
            const u32 hi[3] = {base[0] + bx[3], base[1] + bx[4], base[2] + bx[5]};
            emitShapedQuad<F>(out, lo, hi, v.tex[fi], v.cutout, v.light);
            ++quads;
        }
    }
    return quads;
}

} // namespace

namespace {

MeshData meshOpaque(const world::ChunkNeighborhood& neighborhood, const world::BlockRegistry& registry,
                    const MeshOptions& options) {
    MeshData mesh;
    mesh.coord = neighborhood.coord;
    mesh.sourceRevision = neighborhood.centerRevision;
    if (neighborhood.blocks.size() != ChunkNeighborhood::kVolume)
        return mesh;

    // Per-id opacity and face textures, with one extra entry (air, texture 0)
    // that every id outside the registry maps to.
    const usize idCount = registry.size();
    constexpr usize kSmall = 256;
    std::array<u8, kSmall> smallOpaque{}; // bit 0 opaque, bit 1 shaped
    std::array<u16, kSmall * world::kFaceCount> smallTex{};
    std::vector<u8> bigOpaque;
    std::vector<u16> bigTex;
    u8* opaqueOf = smallOpaque.data();
    u16* faceTex = smallTex.data();
    if (idCount + 1 > kSmall) {
        bigOpaque.resize(idCount + 1);
        bigTex.resize((idCount + 1) * world::kFaceCount);
        opaqueOf = bigOpaque.data();
        faceTex = bigTex.data();
    }
    // Shaped ids are usually registered last, so a row whose largest id is
    // below the first shaped id (all natural terrain) skips the shape lookups.
    u32 minShapedId = 0xFFFFFFFFu;
    for (usize i = 0; i < idCount; ++i) {
        const auto id = static_cast<BlockId>(i);
        // Shapes, plus cutout cubes (leaves): both are non-opaque and meshed per voxel.
        const bool shaped = registry.shape(id) != world::BlockShape::Cube ||
                            (registry.info(id).cutout && !registry.isOpaque(id));
        if (shaped && minShapedId == 0xFFFFFFFFu)
            minShapedId = static_cast<u32>(i);
        opaqueOf[i] = static_cast<u8>((registry.isOpaque(id) ? 1 : 0) | (shaped ? 2 : 0));
        for (u32 f = 0; f < world::kFaceCount; ++f)
            faceTex[i * world::kFaceCount + f] = registry.texture(id, static_cast<Face>(f));
    }
    opaqueOf[idCount] = 0;
    const bool anyShapedId = minShapedId != 0xFFFFFFFFu;
    for (u32 f = 0; f < world::kFaceCount; ++f)
        faceTex[idCount * world::kFaceCount + f] = 0;
    const u32 maxId = static_cast<u32>(idCount);

    // 1. Opacity bit matrices.
    BitMatrix rowsX; // [y+1][z+1] bits over x
    BitMatrix rowsZ; // [y+1][x+1] bits over z
    ShapedRows shaped; // only written when anyShaped
    bool anyShaped = false;
    u64 innerOpaque = 0;
    {
        const BlockId* ids = neighborhood.blocks.data();
        u64 allOpaque = ~u64{0};
        for (i32 y = 0; y < kS; ++y) {
            auto& layer = rowsX[static_cast<usize>(y)];
            for (i32 z = 0; z < kS; ++z) {
                const BlockId* row = ids + (y * kS * kS + z * kS);
                // Uniform rows (all air, all stone) are common: test with a
                // vectorisable compare before doing 34 table lookups.
                u32 diff = 0;
                u32 rowMax = row[0];
                for (i32 x = 1; x < kS; ++x) {
                    diff |= static_cast<u32>(row[x] ^ row[0]);
                    rowMax = std::max<u32>(rowMax, row[x]);
                }
                u64 bits = 0;
                u64 shapedBits = 0;
                if (diff == 0) {
                    const u8 f = opaqueOf[std::min<u32>(row[0], maxId)];
                    bits = (f & 1) ? (u64{1} << kS) - 1 : 0;
                    shapedBits = (f & 2) ? (u64{1} << kS) - 1 : 0;
                } else if (rowMax < minShapedId) {
                    for (i32 x = 0; x < kS; ++x)
                        bits |= static_cast<u64>(opaqueOf[std::min<u32>(row[x], maxId)]) << x;
                } else {
                    for (i32 x = 0; x < kS; ++x) {
                        const u8 f = opaqueOf[std::min<u32>(row[x], maxId)];
                        bits |= static_cast<u64>(f & 1) << x;
                        shapedBits |= static_cast<u64>(f >> 1) << x;
                    }
                }
                if (anyShapedId && y >= 1 && y <= kN && z >= 1 && z <= kN) {
                    const u32 inner = static_cast<u32>((shapedBits & kInnerBits) >> 1);
                    shaped[static_cast<usize>(y - 1)][static_cast<usize>(z - 1)] = inner;
                    anyShaped = anyShaped || inner != 0;
                }
                layer[static_cast<usize>(z)] = bits;
                allOpaque &= bits;
                if (y >= 1 && y <= kN && z >= 1 && z <= kN)
                    innerOpaque |= bits & kInnerBits;
            }
            std::fill(layer.begin() + kS, layer.end(), u64{0});
        }
        if (!innerOpaque && !anyShaped)
            return mesh; // nothing to draw in the chunk itself
        if (allOpaque == (u64{1} << kS) - 1)
            return mesh; // buried: every voxel and its border is opaque

        // rowsZ: transpose each y layer (rows z, bits x) -> rows x, bits z.
        for (i32 y = 0; y < kS; ++y) {
            auto& m = rowsZ[static_cast<usize>(y)];
            m = rowsX[static_cast<usize>(y)];
            transpose64(m);
        }
    }

    mesh.vertices.reserve(8192);
    const u8* light =
        neighborhood.light.size() == ChunkNeighborhood::kVolume ? neighborhood.light.data() : nullptr;
    const Context cx{neighborhood, registry, faceTex, maxId, options, rowsX, rowsZ, light, mesh};
    auto& counts = mesh.faceQuadCounts;
    std::vector<ShapedVoxel> shapedVoxels; // heap only for chunks that have shapes
    if (anyShaped) {
        gatherShaped(cx, shaped, shapedVoxels);
        usize faces = 0; // upper bound on shaped quads
        for (const ShapedVoxel& v : shapedVoxels)
            faces += v.cross ? 4u : usize{v.boxCount} * world::kFaceCount;
        mesh.vertices.reserve(mesh.vertices.size() + faces * 4 + 8192);
    }
    auto group = [&]<Face F>() {
        u32 q = innerOpaque ? meshFaceGroup<F>(cx) : 0u;
        if (anyShaped)
            q += meshShapedFaces<F>(cx, shapedVoxels);
        counts[static_cast<usize>(F)] = q;
    };
    group.template operator()<Face::PosX>();
    group.template operator()<Face::NegX>();
    group.template operator()<Face::PosY>();
    group.template operator()<Face::NegY>();
    group.template operator()<Face::PosZ>();
    group.template operator()<Face::NegZ>();
    return mesh;
}

} // namespace

MeshData meshChunk(const world::ChunkNeighborhood& neighborhood, const world::BlockRegistry& registry,
                   const MeshOptions& options) {
    DC_PROFILE_ZONE();
    MeshData mesh = meshOpaque(neighborhood, registry, options);
    if (neighborhood.blocks.size() == ChunkNeighborhood::kVolume)
        detail::meshFluids(neighborhood, registry, mesh.translucentVertices);
    return mesh;
}

} // namespace dc::meshing
