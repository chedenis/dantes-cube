// Renderer internals (WS1): arena allocator, chunk table, view maths, the
// hard-coded test scene, and the Vulkan backend drawing offscreen. The GPU
// tests skip when no Vulkan 1.3 device exists (e.g. Windows CI runners);
// Linux CI runs them on lavapipe with validation layers when installed.

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <random>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "chunk_table.hpp"
#include "dc/world/block.hpp"
#include "range_allocator.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"
#include "view_math.hpp"

using namespace dc;
using namespace dc::render;
using world::ChunkCoord;
using world::Face;

// ---------------------------------------------------------------------------
// RangeAllocator
// ---------------------------------------------------------------------------

TEST(RangeAllocator, AllocatesContiguouslyAndCoalesces) {
    RangeAllocator a(1000, 16);
    auto x = a.allocate(100);
    auto y = a.allocate(200);
    auto z = a.allocate(300);
    ASSERT_TRUE(x.valid() && y.valid() && z.valid());
    EXPECT_EQ(x.offset, 0u);
    EXPECT_EQ(y.offset, 100u);
    EXPECT_EQ(z.offset, 300u);
    EXPECT_EQ(a.used(), 600u);
    a.free(y);
    EXPECT_EQ(a.freeRangeCount(), 2u); // the hole + the tail
    a.free(x);
    EXPECT_EQ(a.freeRangeCount(), 2u); // hole grew to 300
    EXPECT_EQ(a.largestFreeRange(), 400u);
    a.free(z);
    EXPECT_EQ(a.freeRangeCount(), 1u);
    EXPECT_EQ(a.largestFreeRange(), 1000u);
    EXPECT_EQ(a.used(), 0u);
}

TEST(RangeAllocator, FailsCleanlyWhenFull) {
    RangeAllocator a(64, 4);
    EXPECT_FALSE(a.allocate(0).valid());
    EXPECT_FALSE(a.allocate(65).valid());
    auto x = a.allocate(64);
    ASSERT_TRUE(x.valid());
    EXPECT_FALSE(a.allocate(1).valid());
    a.free(x);
    EXPECT_TRUE(a.allocate(64).valid());
}

TEST(RangeAllocator, FindsAFitInTheSameSizeBin) {
    // Free ranges of 40 and 60 both live in bin [32, 64); a request for 50 must find the 60.
    RangeAllocator a(200, 8);
    auto r40 = a.allocate(40);
    auto sep1 = a.allocate(1);
    auto r60 = a.allocate(60);
    auto rest = a.allocate(99);
    ASSERT_TRUE(rest.valid());
    EXPECT_EQ(a.used(), 200u);
    a.free(r40);
    a.free(r60);
    auto fit = a.allocate(50);
    ASSERT_TRUE(fit.valid());
    EXPECT_EQ(fit.offset, 41u);
    (void)sep1;
}

TEST(RangeAllocator, RandomChurnMatchesAReferenceModel) {
    constexpr u32 kCap = 1u << 16;
    RangeAllocator a(kCap, 512);
    std::mt19937 rng(42); // 32-bit results: cast where narrowed
    std::vector<std::pair<RangeAllocator::Allocation, u32>> live;
    std::vector<u8> owner(kCap, 0);
    for (int step = 0; step < 20000; ++step) {
        const bool doAlloc = live.size() < 512 && (live.empty() || rng() % 3 != 0);
        if (doAlloc) {
            const u32 size = 1 + static_cast<u32>(rng() % 600);
            auto al = a.allocate(size);
            if (!al.valid())
                continue;
            ASSERT_LE(al.offset + size, kCap);
            for (u32 i = 0; i < size; ++i) {
                ASSERT_EQ(owner[al.offset + i], 0) << "overlapping allocation at step " << step;
                owner[al.offset + i] = 1;
            }
            live.emplace_back(al, size);
        } else {
            const usize i = rng() % live.size();
            for (u32 k = 0; k < live[i].second; ++k)
                owner[live[i].first.offset + k] = 0;
            a.free(live[i].first);
            live[i] = live.back();
            live.pop_back();
        }
    }
    u32 used = 0;
    for (auto& [al, size] : live) {
        used += size;
        a.free(al);
    }
    EXPECT_EQ(a.used(), 0u);
    EXPECT_EQ(a.freeRangeCount(), 1u);
    EXPECT_GT(used, 0u);
}

// ---------------------------------------------------------------------------
// ChunkTable
// ---------------------------------------------------------------------------

TEST(ChunkTable, PlaceReplaceRemove) {
    ChunkTable t(8, 1000);
    auto a = t.place(ChunkCoord(0, 0, 0), 10);
    auto b = t.place(ChunkCoord(1, 0, 0), 20);
    ASSERT_TRUE(a.ok() && b.ok());
    EXPECT_NE(a.slot, b.slot);
    EXPECT_EQ(t.find(ChunkCoord(1, 0, 0)), b.slot);
    EXPECT_EQ(t.residentCount(), 2u);

    auto a2 = t.place(ChunkCoord(0, 0, 0), 50); // replace keeps the slot
    ASSERT_TRUE(a2.ok());
    EXPECT_EQ(a2.slot, a.slot);
    EXPECT_EQ(t.slot(a.slot).quadCount, 50u);
    EXPECT_EQ(t.arena().used(), 70u);

    EXPECT_EQ(t.remove(ChunkCoord(0, 0, 0)), a.slot);
    EXPECT_EQ(t.remove(ChunkCoord(0, 0, 0)), kNoSlot);
    EXPECT_EQ(t.find(ChunkCoord(0, 0, 0)), kNoSlot);
    EXPECT_EQ(t.residentCount(), 1u);
    EXPECT_EQ(t.arena().used(), 20u);
}

TEST(ChunkTable, FullTableAndFullArenaFail) {
    ChunkTable t(2, 100);
    EXPECT_TRUE(t.place(ChunkCoord(0, 0, 0), 10).ok());
    EXPECT_TRUE(t.place(ChunkCoord(0, 1, 0), 10).ok());
    EXPECT_FALSE(t.place(ChunkCoord(0, 2, 0), 10).ok()); // no slots
    EXPECT_FALSE(t.place(ChunkCoord(0, 1, 0), 95).ok()); // arena too small: the chunk is dropped
    EXPECT_EQ(t.find(ChunkCoord(0, 1, 0)), kNoSlot);
    EXPECT_EQ(t.residentCount(), 1u);
}

TEST(ChunkTable, ManyInsertsAndRemovesKeepLookupsCorrect) {
    ChunkTable t(4096, 1u << 20);
    std::mt19937 rng(7);
    std::map<std::tuple<int, int, int>, bool> model;
    for (int i = 0; i < 30000; ++i) {
        const ChunkCoord c(static_cast<int>(rng() % 40) - 20, static_cast<int>(rng() % 8) - 4,
                           static_cast<int>(rng() % 40) - 20);
        const auto key = std::make_tuple(c.v.x, c.v.y, c.v.z);
        if (rng() % 2 == 0) {
            if (t.residentCount() < 4096 || model.count(key)) {
                ASSERT_TRUE(t.place(c, 1 + static_cast<u32>(rng() % 30)).ok());
                model[key] = true;
            }
        } else {
            const bool had = model.erase(key) > 0;
            EXPECT_EQ(t.remove(c) != kNoSlot, had);
        }
    }
    EXPECT_EQ(t.residentCount(), model.size());
    for (const auto& [k, v] : model) {
        const ChunkCoord c(std::get<0>(k), std::get<1>(k), std::get<2>(k));
        const u32 s = t.find(c);
        ASSERT_NE(s, kNoSlot);
        EXPECT_EQ(t.slot(s).coord, c);
    }
}

// ---------------------------------------------------------------------------
// View maths
// ---------------------------------------------------------------------------

namespace {
View testView(vec3 eye, vec3 target, uvec2 size = {1280, 720}) {
    return makeLookAtView(eye, target, Viewport{}, size);
}
} // namespace

TEST(ViewMath, DetectsReverseZ) {
    const mat4 normal = glm::perspective(1.2f, 1.5f, 0.1f, 100.0f);
    EXPECT_FALSE(isReverseZ(normal));
    mat4 reverse = normal;
    // Swap near and far: z' = w - z.
    const mat4 flip(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 1, 1);
    reverse = flip * normal;
    EXPECT_TRUE(isReverseZ(reverse));
}

TEST(ViewMath, FrustumContainsWhatIsInFront) {
    const View v = testView({0, 0, 0}, {0, 0, -1});
    const GpuView g = makeGpuView(v, 0, {1280, 720});
    EXPECT_TRUE(aabbInFrustum(g.frustum, {-1, -1, -11}, {1, 1, -9}));
    EXPECT_FALSE(aabbInFrustum(g.frustum, {-1, -1, 9}, {1, 1, 11}));   // behind
    EXPECT_FALSE(aabbInFrustum(g.frustum, {50, -1, -11}, {52, 1, -9})); // far right
    EXPECT_TRUE(aabbInFrustum(g.frustum, {-1, -1, -1}, {1, 1, 1}));     // contains the camera
}

TEST(ViewMath, ChunkCullingIsCameraRelativeAndPreciseFarFromOrigin) {
    // 10 km down and 1000 km out: the camera-relative test must still be exact.
    const vec3 eye{1.0e6f + 0.5f, -10000.5f, 3.25f};
    const View v = testView(eye, eye + vec3(0, 0, -1));
    const GpuView g = makeGpuView(v, 0, {1280, 720});
    const ivec3 camVoxel = ivec3(glm::floor(eye));
    const ChunkCoord inFront = world::chunkOf(camVoxel + ivec3(0, 0, -40));
    const ChunkCoord behind = world::chunkOf(camVoxel + ivec3(0, 0, 70));
    EXPECT_TRUE(chunkPassesFrustum(inFront, g));
    EXPECT_FALSE(chunkPassesFrustum(behind, g));
    const ChunkCoord tooFar = world::chunkOf(camVoxel + ivec3(0, 0, -600));
    EXPECT_FALSE(chunkPassesFrustum(tooFar, g)); // beyond the 512 m view distance
}

TEST(ViewMath, FaceMaskSkipsFacesPointingAway) {
    // Chunk entirely in +X of the camera: its +X faces point away.
    const u32 m = visibleFaceMask({10.0f, -16.0f, -16.0f});
    EXPECT_FALSE(m & (1u << static_cast<u32>(Face::PosX)));
    EXPECT_TRUE(m & (1u << static_cast<u32>(Face::NegX)));
    // Camera inside the chunk's y and z slabs: both faces of those axes are possible.
    EXPECT_TRUE(m & (1u << static_cast<u32>(Face::PosY)));
    EXPECT_TRUE(m & (1u << static_cast<u32>(Face::NegY)));
    EXPECT_TRUE(m & (1u << static_cast<u32>(Face::PosZ)));
    EXPECT_TRUE(m & (1u << static_cast<u32>(Face::NegZ)));
    EXPECT_EQ(visibleFaceMask({-40.0f, -40.0f, -40.0f}), 0b010101u); // only +X, +Y, +Z
}

TEST(ViewMath, SplitScreenPixelRectsTileTheTarget) {
    for (const uvec2 size : {uvec2(1280, 720), uvec2(1281, 801), uvec2(1, 1)}) {
        for (u32 n = 1; n <= 4; ++n) {
            u64 area = 0;
            for (const Viewport& vp : splitScreenLayout(n)) {
                const PixelRect r = viewportPixels(vp, size);
                EXPECT_LE(static_cast<u32>(r.x) + r.width, size.x);
                EXPECT_LE(static_cast<u32>(r.y) + r.height, size.y);
                area += static_cast<u64>(r.width) * r.height;
            }
            if (size.x > 1) {
                EXPECT_EQ(area, static_cast<u64>(size.x) * size.y) << n << " views at " << size.x;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Test scene
// ---------------------------------------------------------------------------

TEST(TestScene, HasTenThousandNonEmptyChunksWithValidMeshes) {
    const TestScene scene = buildTestScene({});
    ASSERT_EQ(scene.chunks.size(), 10000u);
    u64 quads = 0;
    for (const meshing::MeshData& m : scene.chunks) {
        ASSERT_FALSE(m.empty());
        ASSERT_EQ(m.vertices.size(), static_cast<usize>(m.quadCount()) * 4);
        quads += m.quadCount();
        // Every quad: right face group, CCW seen from outside, inside the chunk.
        for (u32 f = 0; f < world::kFaceCount; ++f) {
            const u32 first = m.faceFirstQuad(static_cast<Face>(f));
            for (u32 q = first; q < first + m.faceQuadCounts[f]; ++q) {
                const auto* v = &m.vertices[q * 4];
                auto pos = [&](int i) { return ivec3(v[i].x(), v[i].y(), v[i].z()); };
                for (int i = 0; i < 4; ++i) {
                    ASSERT_EQ(static_cast<u32>(v[i].face()), f);
                    ASSERT_LE(glm::max(pos(i).x, glm::max(pos(i).y, pos(i).z)), world::kChunkSize);
                }
                const vec3 n = glm::cross(vec3(pos(1) - pos(0)), vec3(pos(3) - pos(0)));
                const ivec3 expected = world::faceNormal(static_cast<Face>(f));
                ASSERT_GT(glm::dot(n, vec3(expected)), 0.0f) << "face " << f << " winding";
            }
        }
    }
    EXPECT_EQ(quads, scene.quads);
}

// ---------------------------------------------------------------------------
// Vulkan backend (offscreen)
// ---------------------------------------------------------------------------

namespace {

constexpr u32 kW = 320, kH = 180;

std::unique_ptr<RendererInternal> makeRenderer(u32 w = kW, u32 h = kH) {
    OffscreenDesc d;
    d.width = w;
    d.height = h;
    d.renderer.validation = true; // used when the layers are installed
    d.renderer.maxChunks = 16384;
    d.renderer.meshArenaBytes = 64ull << 20;
    auto r = createOffscreenRenderer(d);
    if (r) { // predictable shading; the atmosphere has its own tests
        const AtmosphereBand flat = neutralAtmosphere(vec3(0.30f, 0.22f, 0.20f));
        r->setDepthBands(std::span(&flat, 1));
    }
    return r;
}

#define REQUIRE_VULKAN(r)                                                                                  \
    if (!(r))                                                                                              \
    GTEST_SKIP() << "no Vulkan 1.3 device"

struct Image {
    std::vector<u8> px;
    uvec2 size{0};
    glm::u8vec4 at(u32 x, u32 y) const {
        const u8* p = &px[(static_cast<usize>(y) * size.x + x) * 4];
        return {p[0], p[1], p[2], p[3]};
    }
    bool isClear(u32 x, u32 y) const { return at(x, y) == clear(); }
    glm::u8vec4 clear() const { return at(0, 0); }
};

Image grab(RendererInternal& r) {
    Image img;
    EXPECT_TRUE(r.readback(img.px, img.size));
    return img;
}

// One chunk holding a single voxel at local (8, 8, 8) with all six faces, texture layer `tex`.
meshing::MeshData singleVoxel(ChunkCoord c, world::TextureId tex = 0) {
    meshing::MeshData m;
    m.coord = c;
    const ivec3 p{8, 8, 8};
    auto add = [&](Face f, std::array<ivec3, 4> corners) {
        for (const ivec3& q : corners)
            m.vertices.push_back(meshing::PackedVertex::make(static_cast<u32>(q.x), static_cast<u32>(q.y),
                                                             static_cast<u32>(q.z), f, 3, tex, 0, 0));
        ++m.faceQuadCounts[static_cast<u32>(f)];
    };
    const ivec3 o = p, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    add(Face::PosX, {o + x, o + x + y, o + x + y + z, o + x + z});
    add(Face::NegX, {o, o + z, o + y + z, o + y});
    add(Face::PosY, {o + y, o + y + z, o + y + z + x, o + y + x});
    add(Face::NegY, {o, o + x, o + x + z, o + z});
    add(Face::PosZ, {o + z, o + z + x, o + z + x + y, o + z + y});
    add(Face::NegZ, {o, o + y, o + y + x, o + x});
    return m;
}

TestSceneTextures coreTextureLayers(const world::BlockRegistry& blocks) {
    const auto names = blocks.textureNames();
    auto layer = [&](std::string_view n) {
        for (usize i = 0; i < names.size(); ++i)
            if (names[i] == n)
                return static_cast<world::TextureId>(i);
        return world::TextureId{0};
    };
    return {layer("grass_top"), layer("grass_side"), layer("dirt"), layer("stone"), layer("hellrock"), layer("sand")};
}

} // namespace

TEST(VulkanRenderer, ClearsWithNothingResident) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    EXPECT_FALSE(r->isNull());
    View v = testView({0, 0, 0}, {0, 0, -1}, {kW, kH});
    v.drawCrosshair = false;
    r->render(std::span(&v, 1));
    const Image img = grab(*r);
    ASSERT_EQ(img.size, uvec2(kW, kH));
    for (u32 y = 0; y < kH; y += 7)
        for (u32 x = 0; x < kW; x += 7)
            ASSERT_TRUE(img.isClear(x, y));
    EXPECT_EQ(r->stats().chunksDrawn, 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, DrawsAVoxelUprightAndCullsBackFaces) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    r->upload(ChunkCoord(0, 0, 0), singleVoxel(ChunkCoord(0, 0, 0)));
    // Camera outside the chunk, below and in front of the voxel, looking straight
    // ahead (-Z): the voxel must appear above the centre.
    View v = testView({8.5f, -2.0f, 60.0f}, {8.5f, -2.0f, 0.0f}, {kW, kH});
    v.drawCrosshair = false;
    for (int i = 0; i < 2; ++i)
        r->render(std::span(&v, 1));
    const Image img = grab(*r);
    u32 top = 0, bottom = 0;
    for (u32 y = 0; y < kH; ++y)
        for (u32 x = 0; x < kW; ++x)
            if (!img.isClear(x, y))
                (y < kH / 2 ? top : bottom)++;
    EXPECT_GT(top, 4u) << "the voxel should appear in the top half (+Y is up)";
    EXPECT_EQ(bottom, 0u);
    // Seen from +Z and below the chunk: +Y and -Z face groups point away and are
    // skipped; both X groups stay because the camera is inside the chunk's x slab.
    const RenderStats s = r->stats();
    EXPECT_EQ(s.chunksResident, 1u);
    EXPECT_EQ(s.chunksDrawn, 1u);
    EXPECT_EQ(s.quadsDrawn, 4u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, RemoveAndReplaceChunks) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    const ChunkCoord c(0, 0, 0);
    View v = testView({8.5f, 8.5f, 14.0f}, {8.5f, 8.5f, 0.0f}, {kW, kH});
    v.drawCrosshair = false;
    r->upload(c, singleVoxel(c));
    r->upload(c, singleVoxel(c)); // replace before it was ever drawn
    r->render(std::span(&v, 1));
    EXPECT_FALSE(grab(*r).isClear(kW / 2, kH / 2));
    r->remove(c);
    r->render(std::span(&v, 1));
    EXPECT_TRUE(grab(*r).isClear(kW / 2, kH / 2));
    EXPECT_EQ(r->stats().chunksResident, 0u);
    r->upload(c, singleVoxel(c));
    r->upload(c, meshing::MeshData{}); // an empty mesh removes
    EXPECT_EQ(r->stats().chunksResident, 0u);
    EXPECT_EQ(r->stats().meshArenaUsed, 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, LoadsBlockTexturesFromPng) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    const auto dir = std::filesystem::temp_directory_path() / "dc_render_test_textures";
    std::filesystem::create_directories(dir);
    const std::vector<u8> red(16 * 16 * 4, 0), green = [] {
        std::vector<u8> g(16 * 16 * 4, 0);
        for (usize i = 0; i < g.size(); i += 4) {
            g[i + 1] = 255;
            g[i + 3] = 255;
        }
        return g;
    }();
    std::vector<u8> redPx = red;
    for (usize i = 0; i < redPx.size(); i += 4) {
        redPx[i] = 255;
        redPx[i + 3] = 255;
    }
    ASSERT_TRUE(writePng(dir / "t_red.png", 16, 16, redPx));
    ASSERT_TRUE(writePng(dir / "t_green.png", 16, 16, green));
    const std::vector<std::string> names = {"t_red", "t_green", "t_missing"};
    ASSERT_TRUE(r->loadBlockTextures(names, dir));

    View v = testView({8.5f, 8.5f, 14.0f}, {8.5f, 8.5f, 0.0f}, {kW, kH});
    v.drawCrosshair = false;
    auto centre = [&](world::TextureId layer) {
        r->upload(ChunkCoord(0, 0, 0), singleVoxel(ChunkCoord(0, 0, 0), layer));
        r->render(std::span(&v, 1));
        return grab(*r).at(kW / 2, kH / 2);
    };
    const auto g = centre(1);
    EXPECT_GT(g.g, 150);
    EXPECT_LT(g.r, 30);
    const auto rd = centre(0);
    EXPECT_GT(rd.r, 150);
    EXPECT_LT(rd.g, 30);
    // A missing file becomes a magenta/black checkerboard; layers past the end clamp to the last.
    const auto m = centre(2);
    EXPECT_EQ(m.r, m.b);
    EXPECT_LT(m.g, 30);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, TenThousandChunksWithOcclusionCullingMatchesNoCulling) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    world::BlockRegistry blocks;
    world::registerCoreBlocks(blocks);
    TestSceneDesc sd;
    sd.textures = coreTextureLayers(blocks);
    const TestScene scene = buildTestScene(sd);
    for (const meshing::MeshData& m : scene.chunks)
        r->upload(m.coord, m);
    EXPECT_EQ(r->stats().chunksResident, 10000u);

    struct Case {
        const char* name;
        View view;
        u32 maxDrawn;
    };
    const vec3 cave = testSceneCaveCenter(ChunkCoord(1, -2, 0));
    Case cases[] = {
        {"overview", testView({-60, 110, 260}, {40, 0, 0}, {kW, kH}), 2000},
        {"cave", testView(cave, cave + vec3(10, -0.5f, 8), {kW, kH}), 30},
    };
    for (Case& c : cases) {
        c.view.drawCrosshair = false;
        r->setOcclusionCulling(false);
        r->render(std::span(&c.view, 1));
        const Image reference = grab(*r);
        const ViewCullStats all = r->cullStats().views[0];

        r->setOcclusionCulling(true);
        for (int i = 0; i < 3; ++i)
            r->render(std::span(&c.view, 1)); // visibility settles after one frame
        const Image culled = grab(*r);
        const ViewCullStats oc = r->cullStats().views[0];

        EXPECT_EQ(oc.frustumPassed, all.frustumPassed) << c.name;
        EXPECT_GT(oc.occluded, 0u) << c.name;
        EXPECT_LE(oc.drawnEarly + oc.drawnLate, c.maxDrawn) << c.name;
        EXPECT_LT(oc.drawnEarly + oc.drawnLate, all.drawnEarly) << c.name;
        EXPECT_EQ(oc.drawOverflow, 0u) << c.name;
        // Occlusion culling must never change the picture.
        EXPECT_EQ(culled.px, reference.px) << c.name << ": occlusion culling removed something visible";
    }
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, SplitScreenDrawsEveryView) {
    auto r = makeRenderer(kW, kH);
    REQUIRE_VULKAN(r);
    world::BlockRegistry blocks;
    world::registerCoreBlocks(blocks);
    TestSceneDesc sd;
    sd.chunksX = 6;
    sd.chunksY = 3;
    sd.chunksZ = 6;
    sd.textures = coreTextureLayers(blocks);
    for (const meshing::MeshData& m : buildTestScene(sd).chunks)
        r->upload(m.coord, m);

    for (u32 n = 2; n <= 4; ++n) {
        const auto layout = splitScreenLayout(n);
        std::vector<View> views;
        for (u32 i = 0; i < n; ++i) {
            // Every view looks down at the terrain from a different side.
            const f32 a = static_cast<f32>(i) * 1.7f;
            View v = makeLookAtView({60.0f * std::cos(a), 70.0f, 60.0f * std::sin(a)}, {0, 10, 0}, layout[i],
                                    {kW, kH}, 320.0f);
            v.drawCrosshair = false;
            views.push_back(v);
        }
        r->render(views);
        const Image img = grab(*r);
        EXPECT_EQ(r->cullStats().viewCount, n);
        for (u32 i = 0; i < n; ++i) {
            const PixelRect pr = viewportPixels(layout[i], {kW, kH});
            // The lower-middle of each viewport sees terrain.
            const u32 x = static_cast<u32>(pr.x) + pr.width / 2;
            const u32 y = static_cast<u32>(pr.y) + pr.height * 3 / 4;
            EXPECT_FALSE(img.isClear(x, y)) << n << " views, view " << i;
            EXPECT_GT(r->cullStats().views[i].drawnEarly + r->cullStats().views[i].drawnLate, 0u);
        }
    }
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, ResizeOffscreenTarget) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    r->resize(200, 100);
    View v = testView({0, 0, 0}, {0, 0, -1}, {200, 100});
    r->render(std::span(&v, 1));
    const Image img = grab(*r);
    EXPECT_EQ(img.size, uvec2(200, 100));
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, DebugLinesAndHighlightDraw) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    View v = testView({0, 0, 5}, {0, 0, 0}, {kW, kH});
    v.drawCrosshair = true;
    v.hasHighlight = true;
    v.highlightVoxel = ivec3(2, 0, 0);
    r->debugLine({-1, 0, 0}, {-1, 1.5f, 0}, 0xFF0000FFu); // red
    r->render(std::span(&v, 1));
    const Image img = grab(*r);
    u32 red = 0, nonClear = 0;
    for (u32 y = 0; y < kH; ++y)
        for (u32 x = 0; x < kW; ++x) {
            const auto p = img.at(x, y);
            red += p.r > 200 && p.g < 50 && p.b < 50;
            nonClear += !img.isClear(x, y);
        }
    EXPECT_GT(red, 5u);
    EXPECT_GT(nonClear, red + 20); // crosshair and highlight box
    // Lines last one frame.
    r->render(std::span(&v, 1));
    const Image next = grab(*r);
    u32 redNext = 0;
    for (u32 y = 0; y < kH; ++y)
        for (u32 x = 0; x < kW; ++x) {
            const auto p = next.at(x, y);
            redNext += p.r > 200 && p.g < 50 && p.b < 50;
        }
    EXPECT_EQ(redNext, 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

namespace {

render::UiQuad rectQuad(vec2 lo, vec2 hi, u32 color, render::UiTexture tex = render::UiTexture::Solid,
                        vec4 uv = {0, 0, 1, 1}) {
    render::UiQuad q;
    q.pos = {vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(hi.x, hi.y), vec2(lo.x, hi.y)};
    q.uv = {vec2(uv.x, uv.y), vec2(uv.z, uv.y), vec2(uv.z, uv.w), vec2(uv.x, uv.w)};
    q.color = color;
    q.texture = tex;
    return q;
}

} // namespace

// The game UI pass: solid and font quads land at their pixel rectangles, on
// top of the world, blended, in list order.
TEST(VulkanRenderer, UiQuadsDrawInScreenPixels) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    View v = testView({0, 0, 0}, {0, 0, -1}, {kW, kH});
    v.drawCrosshair = false;
    const render::UiQuad quads[] = {
        rectQuad({10, 20}, {50, 60}, 0xFF0000FFu),                        // opaque red
        rectQuad({30, 40}, {70, 80}, 0xFFFF0000u),                        // blue on top, overlapping
        rectQuad({100, 100}, {140, 140}, 0x80FFFFFFu),                    // half-transparent white
        rectQuad({200, 50}, {264, 114}, 0xFFFFFFFFu, render::UiTexture::Font, render::fontGlyphUv('#')),
    };
    r->setUiQuads(quads);
    r->render(std::span(&v, 1));
    const Image img = grab(*r);
    EXPECT_EQ(img.at(15, 25), glm::u8vec4(255, 0, 0, 255));
    EXPECT_EQ(img.at(45, 55), glm::u8vec4(0, 0, 255, 255)) << "later quads draw on top";
    EXPECT_EQ(img.at(65, 75), glm::u8vec4(0, 0, 255, 255));
    EXPECT_TRUE(img.isClear(5, 25));
    EXPECT_TRUE(img.isClear(75, 85));
    const glm::u8vec4 half = img.at(120, 120);
    EXPECT_GT(half.r, img.clear().r);
    EXPECT_LT(half.r, 255);
    // '#': 8x8 glyph scaled 8x; some cells lit, some not.
    u32 lit = 0, unlit = 0;
    for (u32 y = 50; y < 114; y += 8)
        for (u32 x = 200; x < 264; x += 8)
            (img.at(x + 4, y + 4) == glm::u8vec4(255, 255, 255, 255) ? lit : unlit)++;
    EXPECT_GT(lit, 10u);
    EXPECT_GT(unlit, 10u);
    // Cleared again: nothing drawn.
    r->setUiQuads({});
    r->render(std::span(&v, 1));
    EXPECT_TRUE(grab(*r).isClear(15, 25));
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

// World quads are depth tested in world space and only drawn in the views
// their mask selects.
TEST(VulkanRenderer, WorldQuadsRespectViewMaskAndDepth) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    // A red square facing +Z, 5 m in front of a camera looking down -Z.
    render::WorldQuad q;
    q.pos = {vec3(-1, -1, -5), vec3(1, -1, -5), vec3(1, 1, -5), vec3(-1, 1, -5)};
    q.uv = {vec2(0, 1), vec2(1, 1), vec2(1, 0), vec2(0, 0)};
    q.texture = render::UiTexture::Solid;
    q.color = 0xFF0000FFu;
    View v = testView({0, 0, 0}, {0, 0, -1}, {kW, kH});
    v.drawCrosshair = false;
    r->setWorldQuads(std::span(&q, 1));
    r->render(std::span(&v, 1));
    Image img = grab(*r);
    const glm::u8vec4 c = img.at(kW / 2, kH / 2);
    EXPECT_GT(c.r, 100);
    EXPECT_LT(c.g, 30);
    EXPECT_TRUE(img.isClear(2, 2));
    // Masked out of view 0.
    q.viewMask = 0b10;
    r->setWorldQuads(std::span(&q, 1));
    r->render(std::span(&v, 1));
    EXPECT_TRUE(grab(*r).isClear(kW / 2, kH / 2));
    // Behind a voxel: hidden by depth. The voxel fills (8..9, 8..9, 8..9); a
    // smaller quad sits just behind it, seen from outside the chunk.
    q.viewMask = ~0u;
    q.pos = {vec3(8.2f, 8.2f, 7.5f), vec3(8.8f, 8.2f, 7.5f), vec3(8.8f, 8.8f, 7.5f), vec3(8.2f, 8.8f, 7.5f)};
    r->upload(ChunkCoord(0, 0, 0), singleVoxel(ChunkCoord(0, 0, 0)));
    View v2 = testView({8.5f, 8.5f, 34.0f}, {8.5f, 8.5f, 0.0f}, {kW, kH});
    v2.drawCrosshair = false;
    q.color = 0xFF00FF00u; // green: the voxel shows the magenta "missing texture"
    auto greenPixels = [&](const Image& im) {
        u32 n = 0;
        for (u32 y = 0; y < kH; ++y)
            for (u32 x = 0; x < kW; ++x)
                n += im.at(x, y).g > 100 && im.at(x, y).r < 30 ? 1u : 0u;
        return n;
    };
    r->setWorldQuads(std::span(&q, 1));
    for (int i = 0; i < 2; ++i)
        r->render(std::span(&v2, 1));
    img = grab(*r);
    EXPECT_FALSE(img.isClear(kW / 2, kH / 2)) << "the voxel is drawn";
    EXPECT_EQ(greenPixels(img), 0u) << "the quad behind the voxel is hidden";
    // Move the quad in front of the voxel: now it shows.
    for (vec3& p : q.pos)
        p.z = 9.5f;
    r->setWorldQuads(std::span(&q, 1));
    r->render(std::span(&v2, 1));
    EXPECT_GT(greenPixels(grab(*r)), 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(VulkanRenderer, DrawsRotatedEntityBoxesUpright) {
    auto r = makeRenderer();
    REQUIRE_VULKAN(r);
    View v = testView({0, 0, 5}, {0, 0, 0}, {kW, kH});
    v.drawCrosshair = false;
    // A tilted green box above the centre, and a red one far away below it.
    EntityBox green;
    green.center = vec3(0.0f, 1.0f, 0.0f);
    green.halfExtents = vec3(0.4f);
    green.color = 0xFF20D020u;
    const glm::quat q = glm::angleAxis(0.6f, glm::normalize(vec3(1, 1, 0)));
    green.rotation = vec4(q.x, q.y, q.z, q.w);
    EntityBox red = green;
    red.center = vec3(0.0f, -1.0f, -40.0f);
    red.color = 0xFF2020F0u;
    red.rotation = vec4(0, 0, 0, 1);
    const EntityBox boxes[] = {green, red};
    r->setEntityBoxes(boxes);
    r->render(std::span(&v, 1));
    const Image img = grab(*r);
    u32 greenTop = 0, greenBottom = 0, redPx = 0;
    for (u32 y = 0; y < kH; ++y)
        for (u32 x = 0; x < kW; ++x) {
            const auto p = img.at(x, y);
            if (p.g > 120 && p.r < 90 && p.b < 90)
                (y < kH / 2 ? greenTop : greenBottom)++;
            if (p.r > 120 && p.g < 90 && p.b < 90)
                ++redPx;
        }
    EXPECT_GT(greenTop, 50u) << "+Y is up: the box above the camera shows in the top half";
    EXPECT_EQ(greenBottom, 0u);
    EXPECT_GT(redPx, 0u) << "the far box is visible with nothing in front";
    EXPECT_EQ(r->stats().entityBoxes, 2u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
    // Boxes last until replaced.
    r->setEntityBoxes({});
    r->render(std::span(&v, 1));
    const Image next = grab(*r);
    u32 any = 0;
    for (u32 y = 0; y < kH; ++y)
        for (u32 x = 0; x < kW; ++x)
            any += !next.isClear(x, y);
    EXPECT_EQ(any, 0u);
}

namespace {
// A unit cube (feet at y = 0) as a textured model: 24 vertices, 12 triangles.
// Texture: 2x2 RGBA, all one colour.
struct CubeModel {
    std::vector<ModelVertex> vertices;
    std::vector<u32> indices;
    std::vector<u8> rgba;
};
CubeModel cubeModel(u8 r, u8 g, u8 b, u8 a = 255) {
    CubeModel m;
    const vec3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const vec3& nn : n) {
        // Two tangents with t1 x t2 = n (counter-clockwise from outside).
        const vec3 t1 = std::abs(nn.y) > 0.5f ? vec3(0, 0, nn.y) : vec3(0, 1, 0);
        const vec3 t2 = glm::cross(nn, t1);
        const u32 base = static_cast<u32>(m.vertices.size());
        const vec2 st[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const vec2& s : st) {
            ModelVertex v;
            v.position = (nn + s.x * t2 + s.y * t1) * 0.5f + vec3(0, 0.5f, 0);
            v.normal = nn;
            v.u = s.x * 0.5f + 0.5f;
            v.v = s.y * 0.5f + 0.5f;
            m.vertices.push_back(v);
        }
        for (u32 i : {0u, 1u, 2u, 2u, 3u, 0u})
            m.indices.push_back(base + i);
    }
    for (int i = 0; i < 4; ++i)
        m.rgba.insert(m.rgba.end(), {r, g, b, a});
    return m;
}
} // namespace

TEST(VulkanRenderer, DrawsTexturedModelsAndHidesThemPerView) {
    auto r = makeRenderer(kW, kH);
    REQUIRE_VULKAN(r);
    const CubeModel cube = cubeModel(30, 200, 40);
    ModelMesh mesh;
    mesh.vertices = cube.vertices;
    mesh.indices = cube.indices;
    mesh.rgba = cube.rgba;
    mesh.width = mesh.height = 2;
    const ModelId id = r->addModel(mesh);
    ASSERT_NE(id, kNoModel);

    // Two side-by-side-ish views (top/bottom split) both looking at the cube.
    const auto layout = splitScreenLayout(2);
    std::vector<View> views;
    for (u32 i = 0; i < 2; ++i) {
        View v = makeLookAtView({0, 1.5f, 4}, {0, 0.5f, 0}, layout[i], {kW, kH}, 64.0f);
        v.drawCrosshair = false;
        views.push_back(v);
    }
    auto countGreen = [&](const Image& img, u32 view) {
        const PixelRect pr = viewportPixels(layout[view], {kW, kH});
        u32 n = 0;
        for (u32 y = static_cast<u32>(pr.y); y < static_cast<u32>(pr.y) + pr.height; ++y)
            for (u32 x = static_cast<u32>(pr.x); x < static_cast<u32>(pr.x) + pr.width; ++x) {
                const auto p = img.at(x, y);
                n += p.g > 100 && p.r < 90 && p.b < 90;
            }
        return n;
    };

    ModelInstance inst;
    inst.model = id;
    const glm::quat q = glm::angleAxis(0.5f, vec3(0, 1, 0));
    inst.rotation = vec4(q.x, q.y, q.z, q.w);
    inst.hiddenInViews = 0b01u; // not in view 0
    ModelInstance unknown = inst;
    unknown.model = 99; // skipped
    const ModelInstance both[] = {inst, unknown};
    r->setModelInstances(both);
    r->render(views);
    Image img = grab(*r);
    EXPECT_EQ(countGreen(img, 0), 0u) << "hidden in view 0";
    EXPECT_GT(countGreen(img, 1), 200u) << "drawn in view 1";
    EXPECT_EQ(r->stats().modelInstances, 1u);

    // With the foot animation on, still drawn in both views once unhidden.
    inst.hiddenInViews = 0;
    inst.walkPhase = 1.0f;
    inst.stepHeight = 0.1f;
    r->setModelInstances(std::span(&inst, 1));
    r->render(views);
    img = grab(*r);
    EXPECT_GT(countGreen(img, 0), 200u);
    EXPECT_GT(countGreen(img, 1), 200u);

    r->setModelInstances({});
    r->render(views);
    img = grab(*r);
    EXPECT_EQ(countGreen(img, 0) + countGreen(img, 1), 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}


TEST(VulkanRenderer, RecoloursSkinAndHairTexelsPerInstance) {
    auto r = makeRenderer(kW, kH);
    REQUIRE_VULKAN(r);
    // A red cube whose texels are all marked as skin at shade 1.0.
    const CubeModel cube = cubeModel(200, 30, 30, static_cast<u8>(kModelSkinAlpha + 32));
    ModelMesh mesh;
    mesh.vertices = cube.vertices;
    mesh.indices = cube.indices;
    mesh.rgba = cube.rgba;
    mesh.width = mesh.height = 2;
    const ModelId id = r->addModel(mesh);
    View v = makeLookAtView({0, 1.5f, 4}, {0, 0.5f, 0}, {}, {kW, kH}, 64.0f);
    v.drawCrosshair = false;
    auto count = [&](bool green) {
        const Image img = grab(*r);
        u32 n = 0;
        for (u32 y = 0; y < kH; ++y)
            for (u32 x = 0; x < kW; ++x) {
                const auto p = img.at(x, y);
                n += green ? (p.g > 90 && p.r < 70 && p.b < 70) : (p.r > 90 && p.g < 70 && p.b < 70);
            }
        return n;
    };
    ModelInstance inst;
    inst.model = id;
    r->setModelInstances(std::span(&inst, 1));
    r->render(std::span(&v, 1));
    EXPECT_GT(count(false), 200u) << "recolor 0 keeps the texture's own colour";
    inst.recolor = packRgb565(30, 200, 30) | (packRgb565(30, 30, 200) << 16); // green skin, blue hair
    r->setModelInstances(std::span(&inst, 1));
    r->render(std::span(&v, 1));
    EXPECT_GT(count(true), 200u) << "skin texels take the instance's skin colour";
    EXPECT_EQ(count(false), 0u);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}
TEST(VulkanRenderer, LoadsThePlayerModelWithItsJpegTexture) {
    auto r = makeRenderer(kW, kH);
    REQUIRE_VULKAN(r);
    // The real avatar GLB's JPEG, through the encodedImage path, on a plain mesh.
    std::FILE* f = std::fopen(DC_AVATAR_GLB, "rb");
    ASSERT_NE(f, nullptr);
    std::vector<u8> glb(2u << 20);
    glb.resize(std::fread(glb.data(), 1, glb.size(), f));
    std::fclose(f);
    // Find the embedded JPEG (SOI marker followed by JFIF APP0).
    usize jpeg = 0;
    for (usize i = 0; i + 4 < glb.size(); ++i)
        if (glb[i] == 0xFF && glb[i + 1] == 0xD8 && glb[i + 2] == 0xFF && glb[i + 3] == 0xE0) {
            jpeg = i;
            break;
        }
    ASSERT_GT(jpeg, 0u);
    const CubeModel cube = cubeModel(255, 255, 255);
    ModelMesh mesh;
    mesh.vertices = cube.vertices;
    mesh.indices = cube.indices;
    mesh.encodedImage = std::span(glb).subspan(jpeg);
    EXPECT_NE(r->addModel(mesh), kNoModel);
    ModelMesh broken = mesh;
    const u32 badIndex[] = {0, 1, 999};
    broken.indices = badIndex;
    EXPECT_EQ(r->addModel(broken), kNoModel);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}
