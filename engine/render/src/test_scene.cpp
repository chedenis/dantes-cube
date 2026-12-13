#include "test_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

#include <glm/gtc/matrix_transform.hpp>

#include "dc/core/hash.hpp"
#include "render_internal.hpp"
#include "view_math.hpp"

namespace dc::render {
namespace {

using world::Face;
using meshing::PackedVertex;

struct Cave {
    ivec3 lo, hi; // local, half-open
    ivec2 pillar; // local x,z of a 2x2 pillar
};

Cave caveOf(world::ChunkCoord c) {
    const u64 h = hashIvec3(c.v.x, c.v.y, c.v.z);
    auto pick = [&](int shift, i32 lo, i32 span) { return lo + static_cast<i32>((h >> shift) % static_cast<u64>(span)); };
    Cave cv;
    cv.lo = {pick(0, 3, 6), pick(8, 3, 5), pick(16, 3, 6)};
    cv.hi = cv.lo + ivec3(pick(24, 12, 10), pick(32, 6, 8), pick(40, 12, 10));
    cv.hi = glm::min(cv.hi, ivec3(world::kChunkSize - 2));
    cv.pillar = {(cv.lo.x + cv.hi.x) / 2 - 1, (cv.lo.z + cv.hi.z) / 2 - 1};
    return cv;
}

// Quad builder: corners are base, base+U, base+U+V, base+V with U x V along
// the face normal, which is CCW seen from outside.
class QuadSink {
public:
    explicit QuadSink(meshing::MeshData& m) : m_mesh(m) {
        for (auto& g : m_groups)
            g.reserve(64);
    }

    // Axis-aligned quad on the plane `coord` of axis normal(face), covering
    // [a0, a1) x [b0, b1) on the two other axes (in x, y, z order).
    void quad(Face f, i32 coord, i32 a0, i32 a1, i32 b0, i32 b1, world::TextureId tex, u32 ao = 3) {
        const ivec3 n = world::faceNormal(f);
        const int axis = n.x != 0 ? 0 : (n.y != 0 ? 1 : 2);
        const int ua = axis == 0 ? 1 : 0; // first other axis
        const int va = axis == 2 ? 1 : 2; // second other axis
        auto corner = [&](i32 a, i32 b) {
            ivec3 p{0};
            p[axis] = coord;
            p[ua] = a;
            p[va] = b;
            return p;
        };
        ivec3 c[4] = {corner(a0, b0), corner(a1, b0), corner(a1, b1), corner(a0, b1)};
        // e_ua x e_va is +X for X faces, -Y for Y faces (x cross z) and +Z for Z faces.
        const bool ccw = axis == 1 ? n[axis] < 0 : n[axis] > 0;
        if (!ccw)
            std::swap(c[1], c[3]);
        auto& g = m_groups[static_cast<u32>(f)];
        for (const ivec3& p : c) {
            // Texture coordinates in voxels: sides use height for v (0 at the top).
            u32 u = 0, v = 0;
            if (axis == 1) {
                u = static_cast<u32>(p.x - a0);
                v = static_cast<u32>(p.z - b0);
            } else {
                u = static_cast<u32>(p[axis == 0 ? 2 : 0] - (axis == 0 ? b0 : a0));
                v = static_cast<u32>((axis == 0 ? a1 : b1) - p.y);
            }
            g.push_back(PackedVertex::make(static_cast<u32>(p.x), static_cast<u32>(p.y), static_cast<u32>(p.z), f, ao,
                                           tex, u, v));
        }
    }

    void finish() {
        for (u32 f = 0; f < world::kFaceCount; ++f) {
            m_mesh.faceQuadCounts[f] = static_cast<u32>(m_groups[f].size() / 4);
            m_mesh.vertices.insert(m_mesh.vertices.end(), m_groups[f].begin(), m_groups[f].end());
        }
    }

private:
    meshing::MeshData& m_mesh;
    std::array<std::vector<PackedVertex>, world::kFaceCount> m_groups;
};

} // namespace

i32 testSceneHeight(i32 x, i32 z) {
    const f64 fx = x, fz = z;
    const f64 h = 15.0 + 6.0 * std::sin(fx * 0.045) * std::cos(fz * 0.038) + 4.0 * std::sin((fx + fz) * 0.11) +
                  2.0 * std::cos(fx * 0.23 - fz * 0.17);
    return std::clamp(static_cast<i32>(std::lround(h)), 2, world::kChunkSize - 2);
}

vec3 testSceneCaveCenter(world::ChunkCoord c) {
    const Cave cv = caveOf(c);
    const vec3 lo = vec3(c.origin() + cv.lo);
    // Centre in x/z, eye height above the floor, beside the pillar.
    return {lo.x + 1.5f, lo.y + 1.6f, lo.z + 1.5f};
}

TestScene buildTestScene(const TestSceneDesc& d) {
    TestScene scene;
    const ivec3 lo{-d.chunksX / 2, -(d.chunksY - 1), -d.chunksZ / 2};
    const ivec3 hi = lo + ivec3(d.chunksX, d.chunksY, d.chunksZ) - 1;
    scene.minChunk = lo;
    scene.maxChunk = hi;
    scene.chunks.reserve(static_cast<usize>(d.chunksX * d.chunksY * d.chunksZ));
    const TestSceneTextures& t = d.textures;
    constexpr i32 S = world::kChunkSize;

    for (i32 cy = hi.y; cy >= lo.y; --cy) {
        for (i32 cz = lo.z; cz <= hi.z; ++cz) {
            for (i32 cx = lo.x; cx <= hi.x; ++cx) {
                const world::ChunkCoord cc(cx, cy, cz);
                meshing::MeshData mesh;
                mesh.coord = cc;
                QuadSink q(mesh);
                const ivec3 o = cc.origin();
                const bool edgeNX = cx == lo.x, edgePX = cx == hi.x, edgeNZ = cz == lo.z, edgePZ = cz == hi.z;

                if (cy == hi.y) {
                    // Surface chunk: heightfield, top quads merged along x.
                    for (i32 z = 0; z < S; ++z) {
                        i32 runStart = 0;
                        for (i32 x = 1; x <= S; ++x) {
                            const i32 h0 = testSceneHeight(o.x + runStart, o.z + z);
                            if (x == S || testSceneHeight(o.x + x, o.z + z) != h0) {
                                const world::TextureId top = h0 <= 10 ? t.sand : t.grassTop;
                                q.quad(Face::PosY, h0, runStart, x, z, z + 1, top);
                                runStart = x;
                            }
                        }
                    }
                    // Side walls where a neighbour column is lower (or outside the world).
                    for (i32 z = 0; z < S; ++z) {
                        for (i32 x = 0; x < S; ++x) {
                            const i32 h = testSceneHeight(o.x + x, o.z + z);
                            struct N {
                                Face f;
                                ivec2 d;
                                bool outside;
                            };
                            const N ns[4] = {{Face::PosX, {1, 0}, edgePX && x == S - 1},
                                             {Face::NegX, {-1, 0}, edgeNX && x == 0},
                                             {Face::PosZ, {0, 1}, edgePZ && z == S - 1},
                                             {Face::NegZ, {0, -1}, edgeNZ && z == 0}};
                            for (const N& n : ns) {
                                const i32 hn = n.outside ? 0 : testSceneHeight(o.x + x + n.d.x, o.z + z + n.d.y);
                                if (hn >= h)
                                    continue;
                                const bool alongX = n.f == Face::PosX || n.f == Face::NegX;
                                const i32 plane = alongX ? (n.f == Face::PosX ? x + 1 : x) : (n.f == Face::PosZ ? z + 1 : z);
                                const i32 o0 = alongX ? z : x;
                                const world::TextureId side = h <= 10 ? t.sand : t.grassSide;
                                // Top voxel gets the grass side, the rest dirt.
                                if (alongX) {
                                    q.quad(n.f, plane, h - 1, h, o0, o0 + 1, side);
                                    if (h - 1 > hn)
                                        q.quad(n.f, plane, hn, h - 1, o0, o0 + 1, t.dirt);
                                } else {
                                    q.quad(n.f, plane, o0, o0 + 1, h - 1, h, side);
                                    if (h - 1 > hn)
                                        q.quad(n.f, plane, o0, o0 + 1, hn, h - 1, t.dirt);
                                }
                            }
                        }
                    }
                } else {
                    // Underground: a sealed room seen from inside (walls face inward).
                    const Cave cv = caveOf(cc);
                    const bool deep = cy <= lo.y + 2;
                    const world::TextureId wall = deep ? t.hellrock : t.stone;
                    q.quad(Face::PosX, cv.lo.x, cv.lo.y, cv.hi.y, cv.lo.z, cv.hi.z, wall);
                    q.quad(Face::NegX, cv.hi.x, cv.lo.y, cv.hi.y, cv.lo.z, cv.hi.z, wall);
                    q.quad(Face::PosY, cv.lo.y, cv.lo.x, cv.hi.x, cv.lo.z, cv.hi.z, deep ? t.hellrock : t.dirt);
                    q.quad(Face::NegY, cv.hi.y, cv.lo.x, cv.hi.x, cv.lo.z, cv.hi.z, wall);
                    q.quad(Face::PosZ, cv.lo.z, cv.lo.x, cv.hi.x, cv.lo.y, cv.hi.y, wall);
                    q.quad(Face::NegZ, cv.hi.z, cv.lo.x, cv.hi.x, cv.lo.y, cv.hi.y, wall);
                    // 2x2 pillar from floor to ceiling.
                    const ivec2 p = cv.pillar;
                    q.quad(Face::PosX, p.x + 2, cv.lo.y, cv.hi.y, p.y, p.y + 2, t.stone);
                    q.quad(Face::NegX, p.x, cv.lo.y, cv.hi.y, p.y, p.y + 2, t.stone);
                    q.quad(Face::PosZ, p.y + 2, p.x, p.x + 2, cv.lo.y, cv.hi.y, t.stone);
                    q.quad(Face::NegZ, p.y, p.x, p.x + 2, cv.lo.y, cv.hi.y, t.stone);
                    // Outer walls of the world.
                    if (edgePX) q.quad(Face::PosX, S, 0, S, 0, S, t.stone);
                    if (edgeNX) q.quad(Face::NegX, 0, 0, S, 0, S, t.stone);
                    if (edgePZ) q.quad(Face::PosZ, S, 0, S, 0, S, t.stone);
                    if (edgeNZ) q.quad(Face::NegZ, 0, 0, S, 0, S, t.stone);
                    if (cy == lo.y) q.quad(Face::NegY, 0, 0, S, 0, S, t.hellrock);
                }
                q.finish();
                scene.quads += mesh.quadCount();
                scene.chunks.push_back(std::move(mesh));
            }
        }
    }
    return scene;
}

View makeLookAtView(vec3 eye, vec3 target, const Viewport& vp, uvec2 targetSize, f32 viewDistance) {
    const PixelRect r = viewportPixels(vp, targetSize);
    const f32 aspect = static_cast<f32>(r.width) / static_cast<f32>(r.height);
    View v;
    v.position = eye;
    v.viewMatrix = glm::lookAt(eye, target, kUp);
    v.projMatrix = glm::perspective(glm::radians(70.0f), aspect, 0.05f, 2048.0f);
    v.projMatrix[1][1] *= -1.0f;
    v.viewport = vp;
    v.viewDistance = viewDistance;
    return v;
}

namespace {

u32 rgba(u32 r, u32 g, u32 b) { return 0xFF000000u | (b << 16) | (g << 8) | r; }

u32 jitter(u32 base, u32 seed, i32 amount) {
    const auto h = static_cast<i32>(hashIvec3(static_cast<i32>(seed), 7, 13) % static_cast<u64>(2 * amount + 1)) - amount;
    auto ch = [&](u32 shift) {
        const i32 c = static_cast<i32>((base >> shift) & 0xFFu) + h;
        return static_cast<u32>(std::clamp(c, 0, 255));
    };
    return 0xFF000000u | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

} // namespace

bool writeTestTextures(const std::filesystem::path& dir, std::span<const std::string> names) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    constexpr u32 N = 16;
    for (const std::string& name : names) {
        std::vector<u32> px(N * N);
        const u32 nameSeed = static_cast<u32>(std::hash<std::string>{}(name));
        for (u32 y = 0; y < N; ++y) {
            for (u32 x = 0; x < N; ++x) {
                const u32 seed = nameSeed ^ (x * 73856093u) ^ (y * 19349663u);
                u32 c = 0;
                if (name == "grass_top")
                    c = jitter(rgba(84, 150, 52), seed, 18);
                else if (name == "grass_side")
                    c = y < 3 + (seed % 2) ? jitter(rgba(84, 150, 52), seed, 18) : jitter(rgba(121, 85, 58), seed, 14);
                else if (name == "dirt")
                    c = jitter(rgba(121, 85, 58), seed, 14);
                else if (name == "stone")
                    c = jitter(rgba(122, 122, 126), seed, 16);
                else if (name == "sand")
                    c = jitter(rgba(219, 205, 150), seed, 10);
                else if (name == "hellrock")
                    c = (seed % 11 == 0) ? jitter(rgba(255, 120, 20), seed, 20) : jitter(rgba(90, 22, 18), seed, 12);
                else
                    c = jitter(rgba(nameSeed & 0xFF, (nameSeed >> 8) & 0xFF, (nameSeed >> 16) & 0xFF), seed, 16);
                px[y * N + x] = c;
            }
        }
        std::vector<u8> bytes(N * N * 4);
        std::memcpy(bytes.data(), px.data(), bytes.size());
        if (!writePng(dir / (name + ".png"), N, N, bytes))
            return false;
    }
    return true;
}

} // namespace dc::render
