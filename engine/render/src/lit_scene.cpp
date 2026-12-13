#include "lit_scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

#include "dc/meshing/vertex.hpp"
#include "dc/world/light.hpp"
#include "dc/world/world.hpp"

namespace dc::render {

using meshing::PackedVertex;
using world::BlockId;
using world::ChunkCoord;
using world::Face;
using world::kChunkSize;

// ---- Reference mesher -----------------------------------------------------

meshing::MeshData meshChunkReference(const world::ChunkNeighborhood& nb, const world::BlockRegistry& reg) {
    meshing::MeshData mesh;
    mesh.coord = nb.coord;
    std::array<std::vector<PackedVertex>, world::kFaceCount> groups;
    auto opaqueAt = [&](ivec3 p) {
        const BlockId b = nb.at(p.x, p.y, p.z);
        return b < reg.size() && reg.isOpaque(b);
    };
    for (i32 y = 0; y < kChunkSize; ++y) {
        for (i32 z = 0; z < kChunkSize; ++z) {
            for (i32 x = 0; x < kChunkSize; ++x) {
                const BlockId b = nb.at(x, y, z);
                if (b == world::kAir || b >= reg.size() || !reg.isOpaque(b))
                    continue;
                const ivec3 p{x, y, z};
                for (u32 fi = 0; fi < world::kFaceCount; ++fi) {
                    const Face f = static_cast<Face>(fi);
                    const ivec3 n = world::faceNormal(f);
                    const ivec3 q = p + n; // air side
                    if (opaqueAt(q))
                        continue;
                    const int axis = n.x != 0 ? 0 : (n.y != 0 ? 1 : 2);
                    const int ua = axis == 0 ? 1 : 0;
                    const int va = axis == 2 ? 1 : 2;
                    const i32 plane = p[axis] + (n[axis] > 0 ? 1 : 0);
                    auto corner = [&](i32 a, i32 bb) {
                        ivec3 c{0};
                        c[axis] = plane;
                        c[ua] = p[ua] + a;
                        c[va] = p[va] + bb;
                        return c;
                    };
                    ivec3 c[4] = {corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1)};
                    const bool ccw = axis == 1 ? n[axis] < 0 : n[axis] > 0;
                    if (!ccw)
                        std::swap(c[1], c[3]);
                    const world::TextureId tex = reg.texture(b, f);
                    for (const ivec3& v : c) {
                        // Sample the 4 air-side voxels around this corner.
                        ivec3 du{0}, dv{0};
                        du[ua] = v[ua] > p[ua] ? 1 : -1;
                        dv[va] = v[va] > p[va] ? 1 : -1;
                        const bool s1 = opaqueAt(q + du), s2 = opaqueAt(q + dv), cr = opaqueAt(q + du + dv);
                        const u32 ao = (s1 && s2) ? 0u : 3u - static_cast<u32>(s1) - static_cast<u32>(s2) -
                                                              static_cast<u32>(cr);
                        u32 sky = 0, blk = 0, count = 0;
                        auto sample = [&](ivec3 s, bool opaque) {
                            if (opaque)
                                return;
                            const u8 l = nb.lightAt(s.x, s.y, s.z);
                            sky += world::skyLightOf(l);
                            blk += world::blockLightOf(l);
                            ++count;
                        };
                        sample(q, false);
                        sample(q + du, s1);
                        sample(q + dv, s2);
                        if (!(s1 && s2))
                            sample(q + du + dv, cr);
                        // Texture coordinates in voxels: tops use x/z, sides use height (v = 0 at the top).
                        u32 u = 0, tv = 0;
                        if (axis == 1) {
                            u = static_cast<u32>(v.x - p.x);
                            tv = static_cast<u32>(v.z - p.z);
                        } else {
                            u = static_cast<u32>(axis == 0 ? v.z - p.z : v.x - p.x);
                            tv = static_cast<u32>(p.y + 1 - v.y);
                        }
                        groups[fi].push_back(PackedVertex::make(
                            static_cast<u32>(v.x), static_cast<u32>(v.y), static_cast<u32>(v.z), f, ao, tex, u, tv,
                            (sky + count / 2) / count, (blk + count / 2) / count));
                    }
                }
            }
        }
    }
    for (u32 f = 0; f < world::kFaceCount; ++f) {
        mesh.faceQuadCounts[f] = static_cast<u32>(groups[f].size() / 4);
        mesh.vertices.insert(mesh.vertices.end(), groups[f].begin(), groups[f].end());
    }
    return mesh;
}

// ---- Showcase -------------------------------------------------------------

LitSceneBlocks registerLitSceneBlocks(world::BlockRegistry& reg) {
    const world::CoreBlocks core = world::registerCoreBlocks(reg);
    auto add = [&](std::string name, std::string tex, u8 emission = 0) {
        if (auto id = reg.find(name))
            return *id;
        world::BlockDesc d = world::BlockDesc::uniform(std::move(name), std::move(tex));
        d.lightEmission = emission;
        return reg.add(d);
    };
    LitSceneBlocks b{};
    b.stone = core.stone;
    b.dirt = core.dirt;
    b.grass = core.grass;
    b.sand = core.sand;
    b.hellrock = core.hellrock;
    b.planks = add("oak_planks", "oak_planks");
    b.deepstone = add("deepstone", "deepstone");
    b.obsidian = add("obsidian", "obsidian");
    b.lava = add("lava", "lava", 15);
    b.lamp = add("lamp", "hellfire_ore", 14); // a glowing ore stands in for a torch
    world::BlockDesc log;
    log.name = "oak_log";
    log.faceTextures = {"oak_log", "oak_log", "oak_log_top", "oak_log_top", "oak_log", "oak_log"};
    const auto existingLog = reg.find("oak_log");
    b.log = existingLog ? *existingLog : reg.add(log);
    b.leaves = add("oak_leaves", "oak_leaves");
    return b;
}

namespace {

using VoxelFn = std::function<BlockId(ivec3)>;

f32 n3(ivec3 p, f32 s, f32 seed) {
    const f32 x = static_cast<f32>(p.x) * s, y = static_cast<f32>(p.y) * s, z = static_cast<f32>(p.z) * s;
    return (std::sin(x + seed) * std::cos(z * 1.3f - seed) + std::sin(y * 1.7f + seed * 2.0f) * 0.6f +
            std::sin((x + z) * 0.7f + y * 0.9f) * 0.5f) /
           2.1f;
}

// Fills chunks lo..hi (inclusive) from fn and surrounds them with a one-chunk
// shell of `shell` (so no light leaks in from unloaded space); returns the
// inner chunks to mesh.
std::vector<ChunkCoord> addSite(world::World& w, ivec3 lo, ivec3 hi, BlockId shell, bool openTop,
                                const VoxelFn& fn) {
    std::vector<ChunkCoord> inner;
    for (i32 cy = lo.y - 1; cy <= hi.y + 1; ++cy)
        for (i32 cz = lo.z - 1; cz <= hi.z + 1; ++cz)
            for (i32 cx = lo.x - 1; cx <= hi.x + 1; ++cx) {
                const ivec3 c{cx, cy, cz};
                const bool in = glm::all(glm::greaterThanEqual(c, lo)) && glm::all(glm::lessThanEqual(c, hi));
                if (!in) {
                    if (cy > hi.y && openTop)
                        continue;
                    w.insertChunk(ChunkCoord(c), world::ChunkData(shell));
                    continue;
                }
                world::ChunkData d;
                const ivec3 o = c * kChunkSize;
                for (i32 y = 0; y < kChunkSize; ++y)
                    for (i32 z = 0; z < kChunkSize; ++z)
                        for (i32 x = 0; x < kChunkSize; ++x) {
                            const BlockId b = fn(o + ivec3(x, y, z));
                            if (b != world::kAir)
                                d.set(ivec3(x, y, z), b);
                        }
                w.insertChunk(ChunkCoord(c), std::move(d));
                inner.emplace_back(c);
            }
    return inner;
}

f32 surfaceHeight(i32 x, i32 z) {
    return 6.0f + 5.0f * std::sin(static_cast<f32>(x) * 0.06f) * std::cos(static_cast<f32>(z) * 0.05f) +
           2.5f * std::sin(static_cast<f32>(x + z) * 0.13f);
}

} // namespace

LitScene buildLitScene(const world::BlockRegistry& reg, const LitSceneBlocks& b) {
    world::World w(reg);
    std::vector<ChunkCoord> mesh;
    auto append = [&](std::vector<ChunkCoord> v) { mesh.insert(mesh.end(), v.begin(), v.end()); };
    LitScene scene;

    // 1. Surface: rolling grass hills, a plank hut with lamps, a tree.
    append(addSite(w, {0, -1, 0}, {4, 0, 4}, b.stone, true, [&](ivec3 p) -> BlockId {
        const i32 h = static_cast<i32>(surfaceHeight(p.x, p.z));
        const ivec3 hut = p - ivec3(70, 0, 60);
        const i32 floor = static_cast<i32>(surfaceHeight(70, 60));
        if (hut.x >= 0 && hut.x < 7 && hut.z >= 0 && hut.z < 6 && p.y >= floor && p.y < floor + 5) {
            const bool wall = hut.x == 0 || hut.x == 6 || hut.z == 0 || hut.z == 5;
            const bool door = hut.z == 0 && hut.x == 3 && p.y < floor + 3;
            if (p.y == floor + 4)
                return b.planks; // roof
            if (wall && !door)
                return (hut.x == 0 || hut.x == 6) && (hut.z == 0 || hut.z == 5) ? b.log : b.planks;
            if (hut.x == 1 && hut.z == 4 && p.y == floor + 1)
                return b.lamp;
            return world::kAir;
        }
        if (p.x == 90 && p.z == 40 && p.y >= h && p.y < h + 6)
            return b.log;
        if (glm::length(vec3(p - ivec3(90, h + 6, 40))) < 3.2f && p.y >= h + 4)
            return b.leaves;
        if (p.x == 74 && p.z == 55 && p.y == h)
            return b.lamp; // lamp post by the door
        if (p.y < h - 4)
            return b.stone;
        if (p.y < h - 1)
            return b.dirt;
        if (p.y < h)
            return b.grass;
        return world::kAir;
    }));
    const f32 sh = surfaceHeight(40, 30);
    scene.sites.push_back({"surface", {40.5f, sh + 4.0f, 20.5f}, {80.0f, sh + 1.0f, 64.0f}});

    // 2. Shallows: a cave 50 m down with a daylight shaft and wall lamps.
    const ivec3 s2{848, -56, 48};
    append(addSite(w, {25, -3, 0}, {27, 0, 2}, b.stone, true, [&](ivec3 p) -> BlockId {
        const i32 h = static_cast<i32>(surfaceHeight(p.x, p.z));
        const ivec3 d = p - s2;
        const bool room = std::abs(d.x) < 18 && std::abs(d.z) < 14 && d.y >= 0 && d.y < 9 + (d.x + 18) / 8 &&
                          n3(p, 0.25f, 1.0f) > -0.6f;
        const bool shaft = std::abs(d.x - 6) < 2 && std::abs(d.z) < 2 && d.y >= 0;
        if ((room || shaft) && p.y < h)
            return (std::abs(d.x) == 17 && d.y == 3 && (d.z % 6) == 0) ? b.lamp : world::kAir;
        if (p.y < h - 4)
            return b.stone;
        if (p.y < h - 1)
            return b.dirt;
        if (p.y < h)
            return b.grass;
        return world::kAir;
    }));
    scene.sites.push_back({"shallows", vec3(s2) + vec3(-12.0f, 2.6f, 9.0f), vec3(s2) + vec3(6.0f, 5.0f, 0.0f)});

    // 3. Stone caves around y = -170, sealed, lamps only.
    const ivec3 s3{368, -176, 48};
    append(addSite(w, {10, -7, 0}, {12, -5, 2}, b.stone, false, [&](ivec3 p) -> BlockId {
        const ivec3 d = p - s3;
        const f32 tube = glm::length(vec2(static_cast<f32>(d.y) * 1.4f, static_cast<f32>(d.z) + 6.0f *
                                          std::sin(static_cast<f32>(d.x) * 0.08f)));
        if (tube < 7.0f + 2.5f * n3(p, 0.2f, 3.0f) && std::abs(d.x) < 36) {
            if (d.y == -3 && (d.x % 12) == 0 && d.z > 4)
                return b.lamp;
            return world::kAir;
        }
        return n3(p, 0.11f, 7.0f) > 0.55f ? b.dirt : b.stone;
    }));
    // The tube's centre line wanders in z: z = -6 sin(0.08 x).
    auto tubeZ = [](f32 x) { return -6.0f * std::sin(x * 0.08f); };
    scene.sites.push_back({"stone", vec3(s3) + vec3(-24.0f, 0.5f, tubeZ(-24.0f)),
                           vec3(s3) + vec3(10.0f, -1.0f, tubeZ(10.0f))});

    // 4. The deep, around y = -400: deepstone cavern with a lava pool.
    const ivec3 s4{500, -410, 48};
    append(addSite(w, {15, -14, 0}, {17, -12, 2}, b.deepstone, false, [&](ivec3 p) -> BlockId {
        const ivec3 d = p - s4;
        const f32 r = glm::length(vec3(d) * vec3(1.0f, 1.8f, 1.0f));
        if (r < 22.0f + 4.0f * n3(p, 0.15f, 5.0f)) {
            if (d.y < -6)
                return glm::length(vec2(d.x - 4, d.z + 2)) < 11.0f ? b.lava : b.deepstone;
            if (d.y == 2 && (std::abs(d.x) + std::abs(d.z)) % 13 == 0 && r > 18.0f)
                return b.lamp; // a few glowing veins in the walls
            return world::kAir;
        }
        return n3(p, 0.2f, 2.0f) > 0.6f ? b.obsidian : b.deepstone;
    }));
    scene.sites.push_back({"deep", vec3(s4) + vec3(-16.0f, -3.0f, 10.0f), vec3(s4) + vec3(6.0f, -8.0f, -2.0f)});

    // 5. Hell, around y = -700: a huge hellrock cavern with lava rivers.
    const ivec3 s5{660, -700, 64};
    append(addSite(w, {20, -23, 0}, {23, -21, 3}, b.hellrock, false, [&](ivec3 p) -> BlockId {
        const ivec3 d = p - s5;
        const f32 floorY = -10.0f + 4.0f * n3(p * ivec3(1, 0, 1), 0.07f, 9.0f);
        const f32 ceil = 26.0f + 6.0f * n3(p * ivec3(1, 0, 1), 0.05f, 4.0f);
        const f32 fd = static_cast<f32>(d.y);
        if (fd > floorY && fd < ceil && std::abs(d.x) < 60 && std::abs(d.z) < 60) {
            const bool pillar = n3(p * ivec3(1, 0, 1), 0.12f, 6.0f) > 0.62f;
            return pillar ? b.obsidian : world::kAir;
        }
        const f32 river = std::abs(static_cast<f32>(d.z) - 14.0f * std::sin(static_cast<f32>(d.x) * 0.05f));
        const f32 river2 = std::abs(static_cast<f32>(d.x) + 20.0f - 10.0f * std::sin(static_cast<f32>(d.z) * 0.07f));
        if (fd <= floorY && fd > floorY - 2.0f && (river < 4.0f || river2 < 3.0f))
            return b.lava;
        // Lava falls pouring down the cavern walls.
        if (fd >= floorY && std::abs(d.z + 58) < 2 && (d.x + 60) % 24 < 3 && std::abs(d.x) < 58)
            return b.lava;
        return n3(p, 0.18f, 8.0f) > 0.7f ? b.obsidian : b.hellrock;
    }));
    scene.sites.push_back({"hell", vec3(s5) + vec3(-40.0f, 2.0f, 30.0f), vec3(s5) + vec3(20.0f, -6.0f, -10.0f)});

    // Light and mesh.
    for (const ChunkCoord c : mesh) {
        world::ChunkNeighborhood nb = w.gatherNeighborhood(c);
        const world::LightRegion region = world::gatherLightRegion(w, c);
        world::computeNeighborhoodLight(region, reg, nb.light);
        meshing::MeshData m = meshChunkReference(nb, reg);
        if (m.quadCount() == 0)
            continue;
        scene.quads += m.quadCount();
        scene.chunks.push_back(std::move(m));
    }
    return scene;
}

} // namespace dc::render
