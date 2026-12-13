#include "dc/meshing/mesher.hpp"
#include "dc/meshing/vertex.hpp"
#include "dc/world/light.hpp"
#include "support/meshing_fixtures.hpp"

#include <algorithm>
#include <gtest/gtest.h>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

using namespace dc;
using namespace dc::meshing;
using world::BlockId;
using world::ChunkNeighborhood;
using world::Face;

TEST(PackedVertex, PacksAndUnpacksEveryField) {
    constexpr auto v = PackedVertex::make(32, 17, 0, world::Face::NegZ, 3, 4321, 32, 5);
    static_assert(v.x() == 32 && v.y() == 17 && v.z() == 0);
    EXPECT_EQ(v.face(), world::Face::NegZ);
    EXPECT_EQ(v.ao(), 3u);
    EXPECT_EQ(v.texture(), 4321);
    EXPECT_EQ(v.u(), 32u);
    EXPECT_EQ(v.v(), 5u);
}

TEST(PackedVertex, BitLayoutIsFrozen) {
    // The shader decodes these exact bits; update chunk.vert if this test changes.
    const auto v = PackedVertex::make(1, 1, 1, world::Face::NegX, 1, 1, 1, 1);
    EXPECT_EQ(v.word0, 1u | (1u << 6) | (1u << 12) | (1u << 18) | (1u << 21));
    EXPECT_EQ(v.word1, 1u | (1u << 16) | (1u << 22));
}

TEST(Mesher, EmptyNeighborhoodGivesEmptyMesh) {
    world::BlockRegistry r;
    world::ChunkNeighborhood n;
    n.coord = world::ChunkCoord(2, -1, 0);
    const MeshData m = meshChunk(n, r);
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.coord, n.coord);
    EXPECT_EQ(m.quadCount() * 4, m.vertices.size());
}

namespace {

constexpr i32 kN = world::kChunkSize;

struct Fixture {
    world::BlockRegistry reg;
    world::CoreBlocks b = world::registerCoreBlocks(reg);
    BlockId glass = reg.add([] {
        auto d = world::BlockDesc::uniform("glass", "glass");
        d.opaque = false;
        return d;
    }());
};

ivec3 icross(ivec3 a, ivec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
i32 idot(ivec3 a, ivec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

ivec3 pos(const PackedVertex& v) {
    return {static_cast<i32>(v.x()), static_cast<i32>(v.y()), static_cast<i32>(v.z())};
}

i32 normalAxis(Face f) {
    return static_cast<i32>(f) / 2;
}

// Reference AO for the corner of the unit face of `voxel` (facing f) at world-plane
// vertex `corner`, straight from the definition: look at the 3 voxels in the layer in
// front of the face that touch the vertex, besides the one directly in front.
u32 referenceAo(const ChunkNeighborhood& n, const world::BlockRegistry& r, ivec3 voxel, Face f,
                ivec3 corner) {
    const ivec3 front = voxel + world::faceNormal(f);
    const i32 d = normalAxis(f);
    const i32 t1 = (d + 1) % 3, t2 = (d + 2) % 3;
    ivec3 s1 = front, s2 = front;
    // Step towards the corner along each tangent axis.
    s1[t1] += corner[t1] > voxel[t1] ? 1 : -1;
    s2[t2] += corner[t2] > voxel[t2] ? 1 : -1;
    ivec3 c = s1;
    c[t2] = s2[t2];
    auto op = [&](ivec3 p) { return r.isOpaque(n.at(p.x, p.y, p.z)); };
    const bool a = op(s1), b = op(s2), cc = op(c);
    if (a && b)
        return 0;
    return 3u - static_cast<u32>(a) - static_cast<u32>(b) - static_cast<u32>(cc);
}

// Reference smooth light at a face corner: average (rounded, per channel) of the
// voxel in front of the face and of the open ones among the two side voxels and,
// if a side is open, the diagonal voxel, all in the front layer.
std::pair<u32, u32> referenceLight(const ChunkNeighborhood& n, const world::BlockRegistry& r, ivec3 voxel,
                                   Face f, ivec3 corner) {
    const ivec3 front = voxel + world::faceNormal(f);
    const i32 d = static_cast<i32>(f) / 2;
    const i32 t1 = (d + 1) % 3, t2 = (d + 2) % 3;
    ivec3 s1 = front, s2 = front;
    s1[t1] += corner[t1] > voxel[t1] ? 1 : -1;
    s2[t2] += corner[t2] > voxel[t2] ? 1 : -1;
    ivec3 c = s1;
    c[t2] = s2[t2];
    auto open = [&](ivec3 p) { return !r.isOpaque(n.at(p.x, p.y, p.z)); };
    u32 sky = 0, blk = 0, cnt = 0;
    auto add = [&](ivec3 p) {
        const u8 l = n.lightAt(p.x, p.y, p.z);
        sky += world::skyLightOf(l);
        blk += world::blockLightOf(l);
        ++cnt;
    };
    add(front);
    if (open(s1))
        add(s1);
    if (open(s2))
        add(s2);
    if ((open(s1) || open(s2)) && open(c))
        add(c);
    return {(2 * sky + cnt) / (2 * cnt), (2 * blk + cnt) / (2 * cnt)};
}

struct UnitFace {
    world::TextureId tex;
    std::array<u32, 4> ao; // at the 4 corners, keyed by cornerKey order
    std::array<u32, 4> sky{};
    std::array<u32, 4> block{};
};

using FaceKey = std::tuple<int, int, int, int>; // face, x, y, z (voxel)

// Every face the mesh must contain, with its texture, computed voxel by voxel.
std::map<FaceKey, UnitFace> referenceFaces(const ChunkNeighborhood& n, const world::BlockRegistry& r,
                                           bool ao) {
    std::map<FaceKey, UnitFace> out;
    for (i32 y = 0; y < kN; ++y)
        for (i32 z = 0; z < kN; ++z)
            for (i32 x = 0; x < kN; ++x) {
                const BlockId id = n.at(x, y, z);
                if (!r.isOpaque(id))
                    continue;
                for (u32 fi = 0; fi < world::kFaceCount; ++fi) {
                    const Face f = static_cast<Face>(fi);
                    const ivec3 nb = ivec3(x, y, z) + world::faceNormal(f);
                    if (r.isOpaque(n.at(nb.x, nb.y, nb.z)))
                        continue;
                    UnitFace uf{r.texture(id, f), {}, {}, {}};
                    const i32 d = normalAxis(f);
                    const i32 t1 = (d + 1) % 3, t2 = (d + 2) % 3;
                    for (u32 k = 0; k < 4; ++k) {
                        ivec3 corner(x, y, z);
                        corner[t1] += (k & 1u) ? 1 : 0;
                        corner[t2] += (k & 2u) ? 1 : 0;
                        uf.ao[k] = ao ? referenceAo(n, r, {x, y, z}, f, corner) : 3u;
                        std::tie(uf.sky[k], uf.block[k]) = referenceLight(n, r, {x, y, z}, f, corner);
                    }
                    out.emplace(FaceKey{static_cast<int>(fi), x, y, z}, uf);
                }
            }
    return out;
}

// Rasterises every quad back into unit faces and checks it against the
// reference: exact coverage, no overlap, matching texture, and AO that the
// quad's bilinear interpolation reproduces exactly at every unit corner.
void expectMatchesReference(const MeshData& m, const ChunkNeighborhood& n, const world::BlockRegistry& r,
                            bool ao) {
    ASSERT_EQ(m.quadCount() * 4, m.vertices.size());
    auto ref = referenceFaces(n, r, ao);
    const usize expected = ref.size();
    usize covered = 0;
    for (u32 q = 0; q < m.quadCount(); ++q) {
        const PackedVertex* v = &m.vertices[q * 4];
        const Face f = v[0].face();
        // Face groups are in Face order.
        u32 group = 0;
        while (q >= m.faceFirstQuad(static_cast<Face>(group)) + m.faceQuadCounts[group])
            ++group;
        ASSERT_EQ(static_cast<u32>(f), group) << "quad " << q << " is outside its face group";

        ivec3 lo = pos(v[0]), hi = pos(v[0]);
        for (int k = 0; k < 4; ++k) {
            ASSERT_EQ(v[k].face(), f);
            ASSERT_EQ(v[k].texture(), v[0].texture());
            lo = glm::min(lo, pos(v[k]));
            hi = glm::max(hi, pos(v[k]));
        }
        const i32 d = normalAxis(f);
        const i32 t1 = (d + 1) % 3, t2 = (d + 2) % 3;
        ASSERT_EQ(lo[d], hi[d]);
        ASSERT_LT(lo[t1], hi[t1]);
        ASSERT_LT(lo[t2], hi[t2]);

        // Winding: both triangles of (0,1,2) and (2,3,0) face along the normal.
        const ivec3 nrm = world::faceNormal(f);
        const ivec3 c1 = icross(pos(v[1]) - pos(v[0]), pos(v[2]) - pos(v[0]));
        const ivec3 c2 = icross(pos(v[3]) - pos(v[2]), pos(v[0]) - pos(v[2]));
        EXPECT_GT(idot(c1, nrm), 0) << "quad " << q;
        EXPECT_GT(idot(c2, nrm), 0) << "quad " << q;
        // Diagonal 0-2 joins the brighter corner pair.
        EXPECT_GE(v[0].ao() + v[2].ao(), v[1].ao() + v[3].ao()) << "quad " << q;

        // A per-vertex value at the quad corners (axis-plane lo/hi), bilinearly
        // interpolated at (a, b).
        auto interpOf = [&](auto field) {
            auto at = [&](i32 a, i32 b) -> f32 {
                for (int k = 0; k < 4; ++k) {
                    const ivec3 p = pos(v[k]);
                    if (p[t1] == a && p[t2] == b)
                        return static_cast<f32>(field(v[k]));
                }
                ADD_FAILURE() << "missing corner";
                return 0.0f;
            };
            const f32 a00 = at(lo[t1], lo[t2]), a10 = at(hi[t1], lo[t2]);
            const f32 a01 = at(lo[t1], hi[t2]), a11 = at(hi[t1], hi[t2]);
            return [=, lo = lo, hi = hi](i32 a, i32 b) {
                const f32 s = static_cast<f32>(a - lo[t1]) / static_cast<f32>(hi[t1] - lo[t1]);
                const f32 t = static_cast<f32>(b - lo[t2]) / static_cast<f32>(hi[t2] - lo[t2]);
                return (a00 * (1 - s) + a10 * s) * (1 - t) + (a01 * (1 - s) + a11 * s) * t;
            };
        };
        const auto interp = interpOf([](const PackedVertex& x) { return x.ao(); });
        const auto interpSky = interpOf([](const PackedVertex& x) { return x.skyLight(); });
        const auto interpBlock = interpOf([](const PackedVertex& x) { return x.blockLight(); });

        const bool positive = (static_cast<u32>(f) & 1u) == 0;
        for (i32 a = lo[t1]; a < hi[t1]; ++a)
            for (i32 b = lo[t2]; b < hi[t2]; ++b) {
                ivec3 voxel(0);
                voxel[d] = positive ? lo[d] - 1 : lo[d];
                voxel[t1] = a;
                voxel[t2] = b;
                auto it = ref.find(FaceKey{static_cast<int>(f), voxel.x, voxel.y, voxel.z});
                ASSERT_NE(it, ref.end())
                    << "quad " << q << " covers a face that should not exist at " << voxel.x << "," << voxel.y
                    << "," << voxel.z << " face " << static_cast<int>(f);
                EXPECT_EQ(it->second.tex, v[0].texture());
                for (u32 k = 0; k < 4; ++k) {
                    const i32 ca = a + ((k & 1u) ? 1 : 0), cb = b + ((k & 2u) ? 1 : 0);
                    EXPECT_FLOAT_EQ(interp(ca, cb), static_cast<f32>(it->second.ao[k]))
                        << "AO mismatch at voxel " << voxel.x << "," << voxel.y << "," << voxel.z << " face "
                        << static_cast<int>(f) << " corner " << k;
                    EXPECT_FLOAT_EQ(interpSky(ca, cb), static_cast<f32>(it->second.sky[k]))
                        << "sky light mismatch at voxel " << voxel.x << "," << voxel.y << "," << voxel.z;
                    EXPECT_FLOAT_EQ(interpBlock(ca, cb), static_cast<f32>(it->second.block[k]))
                        << "block light mismatch at voxel " << voxel.x << "," << voxel.y << "," << voxel.z;
                }
                ref.erase(it); // second cover of the same face fails ASSERT_NE above
                ++covered;
            }
    }
    EXPECT_EQ(covered, expected);
    EXPECT_TRUE(ref.empty()) << ref.size() << " visible faces missing from the mesh";
}

MeshData meshOne(const Fixture& fx, const ChunkNeighborhood& n, bool greedy = true, bool ao = true) {
    return meshChunk(n, fx.reg, MeshOptions{greedy, ao});
}

} // namespace

TEST(Mesher, SingleBlockHasSixUnitQuads) {
    Fixture fx;
    ChunkNeighborhood n;
    n.set(5, 6, 7, fx.b.grass);
    const MeshData m = meshOne(fx, n);
    ASSERT_EQ(m.quadCount(), 6u);
    for (u32 c : m.faceQuadCounts)
        EXPECT_EQ(c, 1u);
    for (const auto& v : m.vertices)
        EXPECT_EQ(v.ao(), 3u);
    // Grass: top uses grass_top, bottom dirt, sides grass_side.
    EXPECT_EQ(m.vertices[m.faceFirstQuad(Face::PosY) * 4].texture(), fx.reg.texture(fx.b.grass, Face::PosY));
    EXPECT_EQ(m.vertices[m.faceFirstQuad(Face::NegY) * 4].texture(), fx.reg.texture(fx.b.grass, Face::NegY));
    EXPECT_NE(fx.reg.texture(fx.b.grass, Face::PosY), fx.reg.texture(fx.b.grass, Face::PosX));
    expectMatchesReference(m, n, fx.reg, true);
}

TEST(Mesher, CopiesCoordAndRevision) {
    Fixture fx;
    ChunkNeighborhood n;
    n.coord = world::ChunkCoord(-3, 4, 9);
    n.centerRevision = 77;
    n.set(0, 0, 0, fx.b.stone);
    const MeshData m = meshOne(fx, n);
    EXPECT_EQ(m.coord, n.coord);
    EXPECT_EQ(m.sourceRevision, 77u);
}

TEST(Mesher, GreedyMergesARowIntoOneQuadPerFace) {
    Fixture fx;
    ChunkNeighborhood n;
    for (i32 x = 0; x < kN; ++x)
        n.set(x, 10, 10, fx.b.stone);
    const MeshData m = meshOne(fx, n);
    EXPECT_EQ(m.quadCount(), 6u);
    expectMatchesReference(m, n, fx.reg, true);
    const MeshData naive = meshOne(fx, n, false);
    EXPECT_EQ(naive.quadCount(), 4u * 32u + 2u);
    expectMatchesReference(naive, n, fx.reg, true);
}

TEST(Mesher, SolidChunkInAirIsSixFullQuads) {
    Fixture fx;
    ChunkNeighborhood n;
    for (i32 y = 0; y < kN; ++y)
        for (i32 z = 0; z < kN; ++z)
            for (i32 x = 0; x < kN; ++x)
                n.set(x, y, z, fx.b.stone);
    const MeshData m = meshOne(fx, n);
    ASSERT_EQ(m.quadCount(), 6u);
    for (const auto& v : m.vertices) {
        EXPECT_TRUE(v.x() == 0 || v.x() == 32);
        EXPECT_TRUE(v.u() == 0 || v.u() == 32);
        EXPECT_TRUE(v.v() == 0 || v.v() == 32);
    }
    expectMatchesReference(m, n, fx.reg, true);
}

TEST(Mesher, BuriedChunkIsEmpty) {
    Fixture fx;
    ChunkNeighborhood n;
    std::fill(n.blocks.begin(), n.blocks.end(), fx.b.stone);
    EXPECT_TRUE(meshOne(fx, n).empty());
}

TEST(Mesher, BorderNeighboursCullFaces) {
    Fixture fx;
    ChunkNeighborhood n;
    n.set(31, 0, 0, fx.b.stone);
    n.set(32, 0, 0, fx.b.stone); // neighbour chunk's border voxel
    n.set(-1, 5, 5, fx.b.stone); // border-only voxels never produce faces themselves
    const MeshData m = meshOne(fx, n);
    EXPECT_EQ(m.faceQuadCounts[static_cast<usize>(Face::PosX)], 0u);
    EXPECT_EQ(m.quadCount(), 5u);
    expectMatchesReference(m, n, fx.reg, true);
}

TEST(Mesher, NonOpaqueBlocksDoNotCullAndAreNotMeshed) {
    Fixture fx;
    ChunkNeighborhood n;
    n.set(4, 4, 4, fx.b.stone);
    n.set(5, 4, 4, fx.glass);
    const MeshData m = meshOne(fx, n);
    EXPECT_EQ(m.quadCount(), 6u); // stone's +X face is visible through glass
    expectMatchesReference(m, n, fx.reg, true);
}

TEST(Mesher, UnknownIdsCountAsAir) {
    Fixture fx;
    ChunkNeighborhood n;
    n.set(3, 3, 3, fx.b.stone);
    n.set(4, 3, 3, static_cast<BlockId>(60000));
    EXPECT_EQ(meshOne(fx, n).quadCount(), 6u);
}

TEST(Mesher, AmbientOcclusionDarkensInsideCorner) {
    // Floor with a wall on it: floor faces next to the wall get AO < 3 on the wall side.
    Fixture fx;
    ChunkNeighborhood n;
    for (i32 z = 0; z < 4; ++z)
        for (i32 x = 0; x < 4; ++x)
            n.set(x, 0, z, fx.b.stone);
    n.set(1, 1, 1, fx.b.stone);
    const MeshData m = meshOne(fx, n);
    expectMatchesReference(m, n, fx.reg, true);
    bool sawDark = false;
    for (u32 q = m.faceFirstQuad(Face::PosY); q < m.faceFirstQuad(Face::PosY) + m.faceQuadCounts[2]; ++q)
        for (int k = 0; k < 4; ++k)
            sawDark |= m.vertices[q * 4 + k].ao() < 3 && m.vertices[q * 4 + k].y() == 1;
    EXPECT_TRUE(sawDark);

    // Same scene without AO: every vertex fully lit and the floor top merges into fewer quads.
    const MeshData flat = meshOne(fx, n, true, false);
    for (const auto& v : flat.vertices)
        EXPECT_EQ(v.ao(), 3u);
    expectMatchesReference(flat, n, fx.reg, false);
    EXPECT_LT(flat.quadCount(), m.quadCount());
}

TEST(Mesher, TextureCoordinatesSpanQuadAndAreUpright) {
    Fixture fx;
    ChunkNeighborhood n;
    for (i32 y = 2; y < 5; ++y)
        for (i32 x = 0; x < 7; ++x)
            n.set(x, y, 3, fx.b.stone); // 7 wide, 3 tall wall
    const MeshData m = meshOne(fx, n);
    expectMatchesReference(m, n, fx.reg, true);
    for (u32 q = 0; q < m.quadCount(); ++q) {
        const PackedVertex* v = &m.vertices[q * 4];
        const Face f = v[0].face();
        u32 maxU = 0, maxV = 0, minU = 64, minV = 64;
        u32 maxY = 0;
        for (int k = 0; k < 4; ++k) {
            maxU = std::max(maxU, v[k].u());
            minU = std::min(minU, v[k].u());
            maxV = std::max(maxV, v[k].v());
            minV = std::min(minV, v[k].v());
            maxY = std::max(maxY, v[k].y());
        }
        EXPECT_EQ(minU, 0u);
        EXPECT_EQ(minV, 0u);
        if (f == Face::PosZ || f == Face::NegZ) {
            EXPECT_EQ(maxU, 7u);
            EXPECT_EQ(maxV, 3u);
        }
        if (f != Face::PosY && f != Face::NegY) {
            for (int k = 0; k < 4; ++k) // v = 0 along the top edge
                EXPECT_EQ(v[k].v() == 0, v[k].y() == maxY);
        }
    }
    // Seen from outside, u grows to the viewer's right: on +Z the right is +X.
    const u32 qz = m.faceFirstQuad(Face::PosZ);
    for (int k = 0; k < 4; ++k) {
        const PackedVertex& v = m.vertices[qz * 4 + k];
        EXPECT_EQ(v.u(), v.x());
    }
}

TEST(Mesher, OneDarkCornerFlipsTheDiagonal) {
    Fixture fx;
    ChunkNeighborhood n;
    n.set(5, 5, 5, fx.b.stone);
    n.set(4, 6, 4, fx.b.stone); // touches only the (4..5, 4..5) corner of the top face
    const MeshData m = meshOne(fx, n);
    expectMatchesReference(m, n, fx.reg, true);
    const u32 q = m.faceFirstQuad(Face::PosY);
    bool found = false;
    for (u32 i = q; i < q + m.faceQuadCounts[2]; ++i) {
        const PackedVertex* v = &m.vertices[i * 4];
        if (v[0].y() != 6)
            continue;
        found = true;
        // The dark vertex is not on the 0-2 diagonal.
        EXPECT_EQ(v[0].ao(), 3u);
        EXPECT_EQ(v[2].ao(), 3u);
    }
    EXPECT_TRUE(found);
}

class MesherRandom : public ::testing::TestWithParam<std::tuple<u32, f32>> {};

TEST_P(MesherRandom, MatchesReferenceGreedyAndNaive) {
    Fixture fx;
    const auto [seed, density] = GetParam();
    const BlockId ids[] = {world::kAir, fx.b.stone, fx.b.dirt, fx.b.grass, fx.glass};
    const ChunkNeighborhood n = fixtures::randomNeighborhood(seed, density, ids, 5);
    const MeshData greedy = meshOne(fx, n);
    expectMatchesReference(greedy, n, fx.reg, true);
    const MeshData naive = meshOne(fx, n, false);
    expectMatchesReference(naive, n, fx.reg, true);
    EXPECT_LE(greedy.quadCount(), naive.quadCount());
    expectMatchesReference(meshOne(fx, n, true, false), n, fx.reg, false);
}

INSTANTIATE_TEST_SUITE_P(Densities, MesherRandom,
                         ::testing::Values(std::tuple<u32, f32>{1u, 0.05f}, std::tuple<u32, f32>{2u, 0.5f},
                                           std::tuple<u32, f32>{3u, 0.95f}));

TEST(Mesher, TerrainMatchesReferenceAndMergesWell) {
    Fixture fx;
    for (const auto coord :
         {world::ChunkCoord(0, 0, 0), world::ChunkCoord(3, 0, -2), world::ChunkCoord(0, -2, 0)}) {
        const ChunkNeighborhood n = fixtures::terrainNeighborhood(fx.b, coord);
        const MeshData greedy = meshOne(fx, n);
        expectMatchesReference(greedy, n, fx.reg, true);
        const MeshData naive = meshOne(fx, n, false);
        ASSERT_GT(naive.quadCount(), 0u);
        // Exact AO keeps fewer merges than flat shading, but both must cut quads clearly.
        EXPECT_LT(greedy.quadCount() * 5, naive.quadCount() * 4) << "chunk y=" << coord.v.y;
        const MeshData flat = meshOne(fx, n, true, false);
        expectMatchesReference(flat, n, fx.reg, false);
        EXPECT_LT(flat.quadCount() * 2, naive.quadCount()) << "chunk y=" << coord.v.y;
    }
}

TEST(Mesher, IsDeterministic) {
    Fixture fx;
    const ChunkNeighborhood n = fixtures::terrainNeighborhood(fx.b, world::ChunkCoord(1, 0, 1));
    const MeshData a = meshOne(fx, n), b = meshOne(fx, n);
    EXPECT_EQ(a.vertices, b.vertices);
    EXPECT_EQ(a.faceQuadCounts, b.faceQuadCounts);
}

TEST(MesherLight, WithoutLightEveryVertexIsFullSky) {
    Fixture fx;
    const ChunkNeighborhood n = fixtures::terrainNeighborhood(fx.b, world::ChunkCoord(0, 0, 0));
    for (const auto& v : meshOne(fx, n).vertices) {
        EXPECT_EQ(v.skyLight(), 15u);
        EXPECT_EQ(v.blockLight(), 0u);
    }
}

TEST(MesherLight, TorchLightsNearbyFloorSmoothly) {
    Fixture fx;
    ChunkNeighborhood n;
    for (i32 z = 0; z < 8; ++z)
        for (i32 x = 0; x < 8; ++x)
            n.set(x, 0, z, fx.b.stone);
    n.light.assign(ChunkNeighborhood::kVolume, world::packLight(0, 0)); // dark cave
    // A light level falling off by distance from (3, 1, 3), like a torch of 14.
    for (i32 y = 1; y < 6; ++y)
        for (i32 z = -1; z <= kN; ++z)
            for (i32 x = -1; x <= kN; ++x) {
                const i32 dist = std::abs(x - 3) + std::abs(y - 1) + std::abs(z - 3);
                n.light[ChunkNeighborhood::index(x, y, z)] =
                    world::packLight(0, static_cast<u32>(std::max(0, 14 - dist)));
            }
    const MeshData m = meshOne(fx, n);
    expectMatchesReference(m, n, fx.reg, true);
    u32 brightest = 0;
    for (u32 q = m.faceFirstQuad(Face::PosY); q < m.faceFirstQuad(Face::PosY) + m.faceQuadCounts[2]; ++q)
        for (int k = 0; k < 4; ++k) {
            const PackedVertex& v = m.vertices[q * 4 + k];
            EXPECT_EQ(v.skyLight(), 0u);
            brightest = std::max(brightest, v.blockLight());
        }
    EXPECT_GE(brightest, 13u); // corners next to the torch, averaged with neighbours
}

class MesherLightRandom : public ::testing::TestWithParam<u32> {};

TEST_P(MesherLightRandom, MatchesReference) {
    Fixture fx;
    const u32 seed = GetParam();
    const BlockId ids[] = {world::kAir, fx.b.stone, fx.b.dirt, fx.glass};
    ChunkNeighborhood n = fixtures::randomNeighborhood(seed, 0.4f, ids, 4);
    n.light.resize(ChunkNeighborhood::kVolume);
    for (u32 i = 0; i < ChunkNeighborhood::kVolume; ++i) {
        // Smooth-ish fields so merges still happen, with noise to stress rounding.
        const u32 h = fixtures::hash3(static_cast<i32>(i), 0, 0, seed);
        n.light[i] = world::packLight((h >> 4) & 15u, (h >> 12) % 3 == 0 ? h & 15u : 0u);
    }
    expectMatchesReference(meshOne(fx, n), n, fx.reg, true);
    expectMatchesReference(meshOne(fx, n, true, false), n, fx.reg, false);
    // Uniform light merges exactly like no light.
    std::fill(n.light.begin(), n.light.end(), world::packLight(15, 0));
    ChunkNeighborhood noLight = n;
    noLight.light.clear();
    EXPECT_EQ(meshOne(fx, n).vertices, meshOne(fx, noLight).vertices);
}

INSTANTIATE_TEST_SUITE_P(Seeds, MesherLightRandom, ::testing::Values(11u, 12u, 13u));

TEST(MesherLight, TerrainWithLightMatchesReference) {
    Fixture fx;
    ChunkNeighborhood n = fixtures::terrainNeighborhood(fx.b, world::ChunkCoord(0, 0, 0));
    n.light.resize(ChunkNeighborhood::kVolume);
    for (i32 y = -1; y <= kN; ++y)
        for (i32 z = -1; z <= kN; ++z)
            for (i32 x = -1; x <= kN; ++x)
                n.light[ChunkNeighborhood::index(x, y, z)] =
                    world::packLight(static_cast<u32>(std::clamp(y - 4, 0, 15)),
                                     static_cast<u32>((x * 7 + z) % 5 == 0 ? 9 : 0));
    expectMatchesReference(meshOne(fx, n), n, fx.reg, true);
}
