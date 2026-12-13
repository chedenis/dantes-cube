// Depth-band atmosphere and voxel-light shading (renderer).
#include <gtest/gtest.h>

#include <filesystem>

#include "atmosphere.hpp"
#include "dc/meshing/vertex.hpp"
#include "dc/world/light.hpp"
#include "lit_scene.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"

using namespace dc;
using namespace dc::render;
using world::ChunkCoord;
using world::Face;

namespace {

f32 lum(vec3 c) { return luminance(c); }

} // namespace

TEST(Atmosphere, DefaultBandsAreSortedTopDown) {
    const auto bands = defaultDepthBands();
    ASSERT_GE(bands.size(), 5u);
    for (usize i = 1; i < bands.size(); ++i)
        EXPECT_LT(bands[i].y, bands[i - 1].y) << bands[i].name;
    EXPECT_GT(bands.front().y, -16.0f) << "the first band is the surface";
    EXPECT_LT(bands.back().y, -512.0f) << "the last band is in hell (below worldgen's hellStart)";
}

TEST(Atmosphere, SamplingHitsBandsAndClampsAtTheEnds) {
    const auto bands = defaultDepthBands();
    for (const AtmosphereBand& b : bands) {
        const Atmosphere a = sampleAtmosphere(bands, b.y);
        EXPECT_NEAR(a.daylight, b.daylight, 1e-5f) << b.name;
        EXPECT_NEAR(a.fogDensity, b.fogDensity, 1e-6f) << b.name;
    }
    EXPECT_EQ(sampleAtmosphere(bands, 500.0f).name, bands.front().name);
    EXPECT_EQ(sampleAtmosphere(bands, -1.0e6f).name, bands.back().name);
}

TEST(Atmosphere, GetsDarkerAndMurkierWithDepth) {
    const auto bands = defaultDepthBands();
    f32 prevDay = 2.0f, prevFogStart = 2.0f, prevSky = 2.0f;
    for (f32 y = 64.0f; y >= -1400.0f; y -= 8.0f) {
        const Atmosphere a = sampleAtmosphere(bands, y);
        EXPECT_LE(a.daylight, prevDay + 1e-6f) << "y " << y;
        EXPECT_LE(a.fogStart, prevFogStart + 1e-6f) << "y " << y;
        EXPECT_LE(a.skyVisibility, prevSky + 1e-6f) << "y " << y;
        prevDay = a.daylight;
        prevFogStart = a.fogStart;
        prevSky = a.skyVisibility;
    }
    const Atmosphere top = sampleAtmosphere(bands, 0.0f);
    const Atmosphere stone = sampleAtmosphere(bands, -160.0f);
    const Atmosphere hell = sampleAtmosphere(bands, -700.0f);
    // Surface: bright, blue sky, warm sun, full daylight.
    EXPECT_GT(top.skyZenith.b, top.skyZenith.r);
    EXPECT_GT(top.sunColor.r, top.sunColor.b);
    EXPECT_FLOAT_EQ(top.daylight, 1.0f);
    EXPECT_GT(lum(top.fogColor), 5.0f * lum(stone.fogColor));
    // Hell: red-black murk.
    EXPECT_GT(hell.fogColor.r, 3.0f * hell.fogColor.g);
    EXPECT_GT(hell.tint.r, hell.tint.b);
    EXPECT_LT(lum(hell.fogColor), 0.06f);
    EXPECT_LT(hell.daylight, 0.2f);
}

TEST(Atmosphere, BlendsSmoothlyBetweenBands) {
    const auto bands = defaultDepthBands();
    for (f32 y = 10.0f; y >= -1200.0f; y -= 0.5f) {
        const Atmosphere a = sampleAtmosphere(bands, y), b = sampleAtmosphere(bands, y - 0.5f);
        EXPECT_LT(std::abs(a.daylight - b.daylight), 0.02f) << "y " << y;
        EXPECT_LT(glm::length(a.fogColor - b.fogColor), 0.04f) << "y " << y;
    }
}

TEST(Atmosphere, LightCurveIsMonotonic) {
    EXPECT_EQ(lightLevelCurve(0), 0.0f);
    EXPECT_FLOAT_EQ(lightLevelCurve(15), 1.0f);
    for (u32 l = 1; l <= 15; ++l)
        EXPECT_GT(lightLevelCurve(l), lightLevelCurve(l - 1));
    EXPECT_LT(lightLevelCurve(1), 0.1f);
}

TEST(ReferenceMesher, BakesLightFromTheAirSide) {
    world::BlockRegistry reg;
    const LitSceneBlocks b = registerLitSceneBlocks(reg);
    world::ChunkNeighborhood nb;
    nb.coord = ChunkCoord(0, 0, 0);
    nb.set(8, 8, 8, b.stone);
    nb.light.assign(world::ChunkNeighborhood::kVolume, world::packLight(0, 0));
    // Above the voxel: sky 15; on its +X side: block light 12 (the top edge row has both).
    for (i32 z = 7; z <= 9; ++z)
        for (i32 x = 7; x <= 9; ++x)
            nb.light[world::ChunkNeighborhood::index(x, 9, z)] = world::packLight(15, 0);
    for (i32 y = 7; y <= 9; ++y)
        for (i32 z = 7; z <= 9; ++z)
            nb.light[world::ChunkNeighborhood::index(9, y, z)] = world::packLight(y == 9 ? 15 : 0, 12);
    const meshing::MeshData m = meshChunkReference(nb, reg);
    ASSERT_EQ(m.quadCount(), 6u);
    usize base = 0;
    for (u32 f = 0; f < world::kFaceCount; ++f) {
        for (u32 k = 0; k < m.faceQuadCounts[f] * 4; ++k) {
            const meshing::PackedVertex v = m.vertices[base + k];
            if (static_cast<Face>(f) == Face::PosY) {
                EXPECT_EQ(v.skyLight(), 15u);
            } else if (static_cast<Face>(f) == Face::PosX) {
                EXPECT_EQ(v.blockLight(), 12u);
                EXPECT_LT(v.skyLight(), 15u);
            } else if (static_cast<Face>(f) == Face::NegY) {
                EXPECT_EQ(v.skyLight(), 0u); // nothing leaks round the voxel
            }
        }
        base += m.faceQuadCounts[f] * 4;
    }
}

// ---- GPU ------------------------------------------------------------------

namespace {

constexpr u32 kW = 256, kH = 144;

std::unique_ptr<RendererInternal> makeWhiteRenderer() {
    OffscreenDesc d;
    d.width = kW;
    d.height = kH;
    d.renderer.validation = true;
    d.renderer.maxChunks = 256;
    d.renderer.meshArenaBytes = 8ull << 20;
    auto r = createOffscreenRenderer(d);
    if (!r)
        return r;
    const auto dir = std::filesystem::temp_directory_path() / "dc_atmosphere_test";
    std::filesystem::create_directories(dir);
    std::vector<u8> white(16 * 16 * 4, 255);
    EXPECT_TRUE(writePng(dir / "white.png", 16, 16, white));
    const std::vector<std::string> names = {"white"};
    EXPECT_TRUE(r->loadBlockTextures(names, dir));
    return r;
}

#define REQUIRE_VULKAN(r)                                                                                  \
    if (!(r))                                                                                              \
    GTEST_SKIP() << "no Vulkan 1.3 device"

struct Pixels {
    std::vector<u8> px;
    uvec2 size{0};
    glm::u8vec4 at(u32 x, u32 y) const {
        const u8* p = &px[(static_cast<usize>(y) * size.x + x) * 4];
        return {p[0], p[1], p[2], p[3]};
    }
    vec3 mean() const {
        vec3 s{0.0f};
        for (u32 y = 0; y < size.y; ++y)
            for (u32 x = 0; x < size.x; ++x) {
                const auto p = at(x, y);
                s += vec3(p.r, p.g, p.b);
            }
        return s / static_cast<f32>(size.x * size.y);
    }
};

Pixels grab(RendererInternal& r) {
    Pixels p;
    EXPECT_TRUE(r.readback(p.px, p.size));
    return p;
}

// A voxel at local (8, 8, 8) whose six faces carry the given light.
meshing::MeshData litVoxel(ChunkCoord c, u32 sky, u32 block) {
    world::BlockRegistry reg;
    const world::BlockId white = reg.add(world::BlockDesc::uniform("white", "white"));
    world::ChunkNeighborhood nb;
    nb.coord = c;
    nb.set(8, 8, 8, white);
    nb.light.assign(world::ChunkNeighborhood::kVolume, world::packLight(static_cast<u8>(sky), static_cast<u8>(block)));
    return meshChunkReference(nb, reg);
}

// A 32 x 32 white floor at local y 15 under open sky (sky light 15).
meshing::MeshData litFloor(ChunkCoord c) {
    world::BlockRegistry reg;
    const world::BlockId white = reg.add(world::BlockDesc::uniform("white", "white"));
    world::ChunkNeighborhood nb;
    nb.coord = c;
    for (i32 z = -1; z <= 32; ++z)
        for (i32 x = -1; x <= 32; ++x)
            for (i32 y = -1; y < 16; ++y)
                nb.set(x, y, z, white);
    nb.light.assign(world::ChunkNeighborhood::kVolume, world::packLight(15, 0));
    return meshChunkReference(nb, reg);
}

} // namespace

TEST(AtmosphereGpu, VertexLightShadesVoxels) {
    auto r = makeWhiteRenderer();
    REQUIRE_VULKAN(r);
    const AtmosphereBand flat = neutralAtmosphere(vec3(0.0f));
    r->setDepthBands(std::span(&flat, 1));
    View v = makeLookAtView({8.5f, 8.5f, 14.0f}, {8.5f, 8.5f, 0.0f}, {}, {kW, kH});
    v.drawCrosshair = false;
    auto centre = [&](u32 sky, u32 block) {
        r->upload(ChunkCoord(0, 0, 0), litVoxel(ChunkCoord(0, 0, 0), sky, block));
        r->render(std::span(&v, 1));
        return grab(*r).at(kW / 2, kH / 2);
    };
    const auto day = centre(15, 0);
    const auto dark = centre(0, 0);
    const auto torch = centre(0, 15);
    const auto dim = centre(6, 0);
    EXPECT_GT(day.g, 200);                       // full daylight, white sun, +Z face shade 0.9
    EXPECT_LT(dark.r + dark.g + dark.b, 3);      // no light and no ambient: black
    EXPECT_GT(torch.r, 150);                     // torch light is bright...
    EXPECT_GT(dim.g, dark.g);
    EXPECT_LT(dim.g, day.g);                     // ...and levels in between fall off
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(AtmosphereGpu, DepthDarkensAndReddensTheSameScene) {
    auto r = makeWhiteRenderer();
    REQUIRE_VULKAN(r);
    auto shoot = [&](i32 chunkY) {
        const ChunkCoord c(0, chunkY, 0);
        r->upload(c, litFloor(c));
        const f32 base = static_cast<f32>(chunkY * world::kChunkSize);
        View v = makeLookAtView({16.0f, base + 24.0f, 40.0f}, {16.0f, base + 16.0f, 8.0f}, {}, {kW, kH}, 256.0f);
        v.drawCrosshair = false;
        r->render(std::span(&v, 1));
        const Pixels p = grab(*r);
        r->remove(c);
        return p;
    };
    const Pixels surface = shoot(0);
    const Pixels stone = shoot(-5);
    const Pixels hell = shoot(-22);
    const vec3 s = surface.mean(), m = stone.mean(), h = hell.mean();
    EXPECT_GT(lum(s), lum(m));
    EXPECT_GT(lum(m), lum(h));
    EXPECT_GT(lum(s), 3.0f * lum(h));
    EXPECT_GT(h.r, 2.0f * h.g) << "hell reads red";
    // The surface sky above the floor is blue.
    const auto skyPx = surface.at(kW / 2, 2);
    EXPECT_GT(skyPx.b, skyPx.r);
    EXPECT_GT(skyPx.b, 150);
    EXPECT_EQ(r->validationMessageCount(), 0u);
}

TEST(BlockTextureLoad, SeeThroughTexelsBecomeDarkFoliage) {
    // 2x2: two green opaque texels, two fully transparent black ones.
    std::vector<u8> px = {40, 200, 60, 255, 60, 180, 40, 255, 0, 0, 0, 0, 0, 0, 0, 0};
    fillSeeThroughTexels(px);
    EXPECT_EQ(px[0], 40); // opaque texels untouched
    for (usize i = 8; i < 16; i += 4) {
        EXPECT_EQ(px[i + 3], 0); // still a hole for alpha-tested (cutout) drawing
        EXPECT_GT(px[i + 1], px[i]);     // still green
        EXPECT_LT(px[i + 1], 190 * 6 / 10); // and darker than the leaves
        EXPECT_GT(px[i + 1], 0);
    }
    std::vector<u8> opaque = {1, 2, 3, 255};
    fillSeeThroughTexels(opaque);
    EXPECT_EQ(opaque, (std::vector<u8>{1, 2, 3, 255}));
}
