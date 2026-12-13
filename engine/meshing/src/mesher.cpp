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
// Only opaque blocks produce geometry here. Non-opaque blocks (glass, leaves,
// water) are empty space to this pass; fluid surfaces come from
// fluid_mesher.cpp into MeshData::translucentVertices.
//
// All scratch memory lives on the stack (about 45 KB), so the function is
// pure, lock-free and safe on any worker thread. The only heap allocation is
// the output vertex buffer.

#include "dc/meshing/mesher.hpp"

#include "dc/core/profile.hpp"
#include "fluid_mesher.hpp"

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

struct Context {
    const ChunkNeighborhood& n;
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
    std::array<u8, kSmall> smallOpaque{};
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
    for (usize i = 0; i < idCount; ++i) {
        const auto id = static_cast<BlockId>(i);
        opaqueOf[i] = registry.isOpaque(id) ? 1 : 0;
        for (u32 f = 0; f < world::kFaceCount; ++f)
            faceTex[i * world::kFaceCount + f] = registry.texture(id, static_cast<Face>(f));
    }
    opaqueOf[idCount] = 0;
    for (u32 f = 0; f < world::kFaceCount; ++f)
        faceTex[idCount * world::kFaceCount + f] = 0;
    const u32 maxId = static_cast<u32>(idCount);

    // 1. Opacity bit matrices.
    BitMatrix rowsX; // [y+1][z+1] bits over x
    BitMatrix rowsZ; // [y+1][x+1] bits over z
    {
        const BlockId* ids = neighborhood.blocks.data();
        u64 innerOpaque = 0;
        u64 allOpaque = ~u64{0};
        for (i32 y = 0; y < kS; ++y) {
            auto& layer = rowsX[static_cast<usize>(y)];
            for (i32 z = 0; z < kS; ++z) {
                const BlockId* row = ids + (y * kS * kS + z * kS);
                // Uniform rows (all air, all stone) are common: test with a
                // vectorisable compare before doing 34 table lookups.
                u32 diff = 0;
                for (i32 x = 1; x < kS; ++x)
                    diff |= static_cast<u32>(row[x] ^ row[0]);
                u64 bits = 0;
                if (diff == 0) {
                    bits = opaqueOf[std::min<u32>(row[0], maxId)] ? (u64{1} << kS) - 1 : 0;
                } else {
                    for (i32 x = 0; x < kS; ++x)
                        bits |= static_cast<u64>(opaqueOf[std::min<u32>(row[x], maxId)]) << x;
                }
                layer[static_cast<usize>(z)] = bits;
                allOpaque &= bits;
                if (y >= 1 && y <= kN && z >= 1 && z <= kN)
                    innerOpaque |= bits & kInnerBits;
            }
            std::fill(layer.begin() + kS, layer.end(), u64{0});
        }
        if (!innerOpaque)
            return mesh; // nothing opaque in the chunk itself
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
    const Context cx{neighborhood, faceTex, maxId, options, rowsX, rowsZ, light, mesh};
    auto& counts = mesh.faceQuadCounts;
    counts[0] = meshFaceGroup<Face::PosX>(cx);
    counts[1] = meshFaceGroup<Face::NegX>(cx);
    counts[2] = meshFaceGroup<Face::PosY>(cx);
    counts[3] = meshFaceGroup<Face::NegY>(cx);
    counts[4] = meshFaceGroup<Face::PosZ>(cx);
    counts[5] = meshFaceGroup<Face::NegZ>(cx);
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
