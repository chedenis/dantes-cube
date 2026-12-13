// Packed block textures (DCTA) and their runtime metadata: variants, rotation,
// tint, tint mask and cutout (docs/textures.md, "Runtime contract").
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include "atmosphere.hpp"
#include "dc/core/file.hpp"
#include "lit_scene.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"
#include "texture_pack.hpp"

using namespace dc;
using namespace dc::render;
using world::ChunkCoord;

namespace {

constexpr u32 kTex = 16;

using Texel = std::array<u8, 4>;

std::vector<u8> solidLayer(Texel c) {
    std::vector<u8> px(kTex * kTex * 4);
    for (usize i = 0; i < px.size(); i += 4)
        std::copy(c.begin(), c.end(), px.begin() + static_cast<std::ptrdiff_t>(i));
    return px;
}

// Left half a, right half b.
std::vector<u8> splitLayer(Texel a, Texel b) {
    std::vector<u8> px(kTex * kTex * 4);
    for (u32 y = 0; y < kTex; ++y)
        for (u32 x = 0; x < kTex; ++x) {
            const Texel& c = x < kTex / 2 ? a : b;
            std::copy(c.begin(), c.end(), px.begin() + static_cast<std::ptrdiff_t>((y * kTex + x) * 4));
        }
    return px;
}

TexturePack makePack(const std::vector<std::pair<std::string, std::vector<u8>>>& layers) {
    TexturePack p;
    p.width = p.height = kTex;
    p.mipCount = 1;
    for (const auto& [stem, px] : layers) {
        p.stems.push_back(stem);
        p.pixels.insert(p.pixels.end(), px.begin(), px.end());
    }
    p.layers.resize(layers.size());
    return p;
}

} // namespace

TEST(TexturePack, RoundTripsVersion2) {
    TexturePack p = makePack({{"grass", solidLayer({153, 153, 153, 255})}, {"leaf", solidLayer({1, 2, 3, 0})}});
    p.layers[0] = {kLayerTinted | kLayerRotate, 0, 2, 0};
    p.layers[1] = {kLayerCutout, 0, 0, 0};
    p.tints = {{60, 180, 60, 153}};
    p.variants = {{0, 3}, {1, 1}};
    const std::vector<u8> bytes = writeDcta(p);
    const auto q = parseDcta(bytes);
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(q->stems, p.stems);
    EXPECT_EQ(q->width, kTex);
    EXPECT_EQ(q->layers[0].flags, kLayerTinted | kLayerRotate);
    EXPECT_EQ(q->layers[0].variantCount, 2);
    EXPECT_EQ(q->layers[1].flags, kLayerCutout);
    ASSERT_EQ(q->tints.size(), 1u);
    EXPECT_EQ(q->tints[0].g, 180);
    ASSERT_EQ(q->variants.size(), 2u);
    EXPECT_EQ(q->variants[0].weight, 3);
    EXPECT_EQ(q->pixels, p.pixels);
}

TEST(TexturePack, ReadsVersion1WithoutMetadata) {
    TexturePack p = makePack({{"stone", solidLayer({90, 90, 90, 255})}});
    std::vector<u8> bytes = {'D', 'C', 'T', 'A'};
    auto put = [&](u32 v) {
        for (int i = 0; i < 4; ++i)
            bytes.push_back(static_cast<u8>(v >> (8 * i)));
    };
    for (u32 v : {1u, kTex, kTex, 1u, 1u, 1u})
        put(v);
    bytes.push_back(5);
    bytes.push_back(0);
    for (char c : std::string("stone"))
        bytes.push_back(static_cast<u8>(c));
    while (bytes.size() % 4)
        bytes.push_back(0);
    bytes.insert(bytes.end(), p.pixels.begin(), p.pixels.end());
    const auto q = parseDcta(bytes);
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(q->stems[0], "stone");
    EXPECT_EQ(q->layers[0].flags, 0);
}

TEST(TexturePack, RejectsTruncatedAndBadFiles) {
    TexturePack p = makePack({{"a", solidLayer({1, 1, 1, 255})}});
    p.variants = {{0, 1}};
    p.layers[0].variantCount = 1;
    std::vector<u8> bytes = writeDcta(p);
    EXPECT_TRUE(parseDcta(bytes).has_value());
    EXPECT_FALSE(parseDcta(std::span(bytes).first(bytes.size() - 1)).has_value());
    std::vector<u8> bad = bytes;
    bad[0] = 'X';
    EXPECT_FALSE(parseDcta(bad).has_value());
    p.variants = {{7, 1}}; // names a layer that does not exist
    EXPECT_FALSE(parseDcta(writeDcta(p)).has_value());
}

TEST(TexturePack, BuildsShaderMetadata) {
    TexturePack p = makePack({{"a", solidLayer({1, 1, 1, 255})}, {"b", solidLayer({1, 1, 1, 255})}});
    p.layers[0] = {kLayerTinted | kLayerTintMask, 1, 2, 0};
    p.tints = {{255, 255, 255, 255}, {153, 153, 153, 153}};
    p.variants = {{0, 3}, {1, 5}};
    const GpuTextureMeta m = buildTextureMeta(&p, 2);
    ASSERT_EQ(m.layers.size(), 2u);
    EXPECT_EQ(m.layers[0].x, (kLayerTinted | kLayerTintMask) | (1u << 8));
    EXPECT_EQ(m.layers[0].z, 2u);
    EXPECT_EQ(m.layers[0].w, 8u);
    EXPECT_EQ(m.layers[1], glm::uvec4(0));
    EXPECT_NEAR(m.tints[1].g, 1.0f, 1e-5f); // tint == mid: no change
    EXPECT_NEAR(m.tints[0].r, 1.0f, 1e-5f);
    const GpuTextureMeta none = buildTextureMeta(nullptr, 3);
    EXPECT_EQ(none.layers.size(), 3u);
    EXPECT_EQ(none.variants.size(), 1u); // never empty (descriptor)
}

// ---- GPU ------------------------------------------------------------------

namespace {

constexpr u32 kW = 192, kH = 192;

#define REQUIRE_VULKAN(r)                                                                                  \
    if (!(r))                                                                                              \
    GTEST_SKIP() << "no Vulkan 1.3 device"

struct Shot {
    std::vector<u8> px;
    uvec2 size{0};
    Texel at(u32 x, u32 y) const {
        const u8* p = &px[(static_cast<usize>(y) * size.x + x) * 4];
        return {p[0], p[1], p[2], p[3]};
    }
};

// Renders a 16 x 16 floor of `stem` blocks (one block per pack layer prefix)
// seen from straight above (filling the view), on black, in white light.
class PackScene {
public:
    explicit PackScene(const TexturePack& pack) {
        OffscreenDesc d;
        d.width = kW;
        d.height = kH;
        d.renderer.validation = true;
        d.renderer.maxChunks = 64;
        d.renderer.meshArenaBytes = 8ull << 20;
        r = createOffscreenRenderer(d);
        if (!r)
            return;
        const AtmosphereBand flat = neutralAtmosphere(vec3(0.0f));
        r->setDepthBands(std::span(&flat, 1));
        dir = std::filesystem::temp_directory_path() / ("dc_texture_pack_" + std::to_string(++s_dirs));
        std::filesystem::create_directories(dir);
        const auto bytes = writeDcta(pack);
        std::ofstream(dir / "block_textures.dcta", std::ios::binary)
            .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        for (usize i = 0; i < pack.stems.size(); ++i)
            ids.push_back(reg.add(world::BlockDesc::uniform("block_" + pack.stems[i], pack.stems[i])));
    }

    // Loads the textures registered so far (the pack's first layers).
    bool load() { return r->loadBlockTextures(reg.textureNames(), dir); }

    Shot floor(world::BlockId id) {
        world::ChunkNeighborhood nb;
        nb.coord = ChunkCoord(0, 0, 0);
        for (i32 z = 0; z < 16; ++z)
            for (i32 x = 0; x < 16; ++x)
                nb.set(x, 0, z, id);
        r->upload(nb.coord, meshChunkReference(nb, reg));
        View v = makeLookAtView({8.0f, 10.0f, 8.001f}, {8.0f, 0.0f, 8.0f}, {}, {kW, kH});
        v.drawCrosshair = false;
        r->render(std::span(&v, 1));
        Shot s;
        EXPECT_TRUE(r->readback(s.px, s.size));
        return s;
    }

    std::unique_ptr<RendererInternal> r;
    world::BlockRegistry reg;
    std::vector<world::BlockId> ids;
    std::filesystem::path dir;
    static inline int s_dirs = 0;
};

u32 count(const Shot& s, auto pred) {
    u32 n = 0;
    for (u32 y = 0; y < s.size.y; ++y)
        for (u32 x = 0; x < s.size.x; ++x)
            n += pred(s.at(x, y)) ? 1u : 0u;
    return n;
}

} // namespace

TEST(TexturePackGpu, TintsGreyLayersAndMasks) {
    TexturePack p = makePack({{"grey", solidLayer({153, 153, 153, 255})},
                              {"plain", solidLayer({153, 153, 153, 255})},
                              {"side", splitLayer({153, 153, 153, 255}, {153, 153, 153, 0})}});
    p.layers[0] = {kLayerTinted, 0, 0, 0};
    p.layers[2] = {kLayerTinted | kLayerTintMask, 0, 0, 0};
    p.tints = {{60, 190, 70, 153}};
    PackScene s(p);
    REQUIRE_VULKAN(s.r);
    ASSERT_TRUE(s.load());
    const Texel tinted = s.floor(s.ids[0]).at(kW / 2, kH / 2);
    EXPECT_GT(tinted[1], tinted[0] + 60) << "grey becomes the tint's green";
    EXPECT_NEAR(tinted[1], 190, 12);
    const Texel plain = s.floor(s.ids[1]).at(kW / 2, kH / 2);
    EXPECT_NEAR(plain[0], plain[1], 2) << "untinted layers keep their colour";
    // Tint mask: alpha 255 tinted, alpha 0 untinted, and nothing is discarded.
    const Shot side = s.floor(s.ids[2]);
    EXPECT_GT(count(side, [](Texel t) { return t[1] > t[0] + 60; }), 1000u);
    EXPECT_GT(count(side, [](Texel t) { return t[0] > 120 && std::abs(t[0] - t[1]) < 4; }), 1000u);
    EXPECT_EQ(count(side, [](Texel t) { return t[0] + t[1] + t[2] < 10; }), 0u) << "masked texels are opaque";
    EXPECT_EQ(s.r->validationMessageCount(), 0u);
}

TEST(TexturePackGpu, CutoutDiscardsSeeThroughTexels) {
    const auto px = splitLayer({200, 200, 200, 255}, {200, 200, 200, 0});
    TexturePack p = makePack({{"leaf", px}, {"solid", px}});
    p.layers[0] = {kLayerCutout, 0, 0, 0};
    PackScene s(p);
    REQUIRE_VULKAN(s.r);
    ASSERT_TRUE(s.load());
    const Shot cut = s.floor(s.ids[0]);
    const Shot solid = s.floor(s.ids[1]);
    auto black = [](Texel t) { return t[0] + t[1] + t[2] < 10; };
    auto bright = [](Texel t) { return t[0] > 150; };
    EXPECT_GT(count(cut, black), 12000u) << "half of every cutout voxel shows the background";
    EXPECT_GT(count(cut, bright), 12000u);
    EXPECT_EQ(count(solid, black), 0u) << "without the flag alpha is ignored";
    EXPECT_EQ(s.r->validationMessageCount(), 0u);
}

TEST(TexturePackGpu, VariantsAndRotationVaryPerVoxel) {
    TexturePack p = makePack({{"base", solidLayer({220, 40, 40, 255})},
                              {"turned", splitLayer({220, 40, 40, 255}, {40, 40, 220, 255})},
                              {"alt", solidLayer({40, 40, 220, 255})}});
    p.layers[0] = {0, 0, 2, 0};
    p.layers[1] = {kLayerRotate, 0, 0, 0};
    p.variants = {{0, 1}, {2, 1}};
    PackScene s(p);
    REQUIRE_VULKAN(s.r);
    ASSERT_TRUE(s.load());
    auto red = [](Texel t) { return t[0] > 150 && t[2] < 80; };
    auto blue = [](Texel t) { return t[2] > 150 && t[0] < 80; };
    const Shot var = s.floor(s.ids[0]);
    EXPECT_GT(count(var, red), 3000u) << "base layer on some voxels";
    EXPECT_GT(count(var, blue), 3000u) << "variant layer on others";
    // Rotation: the split runs along u, so unrotated voxels only have red/blue
    // edges along one image axis. Quarter turns add edges along the other.
    auto edges = [&](const Shot& shot, u32 dx, u32 dy) {
        u32 n = 0;
        for (u32 y = 0; y + dy < shot.size.y; ++y)
            for (u32 x = 0; x + dx < shot.size.x; ++x) {
                const Texel a = shot.at(x, y), c = shot.at(x + dx, y + dy);
                n += (red(a) && blue(c)) || (blue(a) && red(c)) ? 1u : 0u;
            }
        return n;
    };
    const Shot rot = s.floor(s.ids[1]);
    const u32 h = edges(rot, 1, 0), v = edges(rot, 0, 1);
    EXPECT_GT(std::min(h, v), 60u) << "some voxels are turned a quarter (h " << h << ", v " << v << ")";
    EXPECT_EQ(s.r->validationMessageCount(), 0u);
}

TEST(TexturePack, ReordersToTheRegistryAndRemapsVariants) {
    TexturePack p = makePack({{"a", solidLayer({1, 0, 0, 255})}, {"b", solidLayer({2, 0, 0, 255})},
                              {"b2", solidLayer({3, 0, 0, 255})}, {"c", solidLayer({4, 0, 0, 255})}});
    p.layers[1] = {kLayerRotate, 0, 2, 0};
    p.variants = {{1, 1}, {2, 1}};
    const std::vector<std::string> names = {"c", "b"};
    const auto r = reorderPack(p, names);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r->stems, (std::vector<std::string>{"c", "b", "a", "b2"}));
    EXPECT_EQ(r->layers[1].flags, kLayerRotate);
    EXPECT_EQ(r->variants[0].layer, 1);
    EXPECT_EQ(r->variants[1].layer, 3);
    EXPECT_EQ(r->pixels[0], 4);                // layer 0 is "c"
    EXPECT_EQ(r->pixels[kTex * kTex * 4], 2); // layer 1 is "b"
    const std::vector<std::string> missing = {"zzz"};
    EXPECT_FALSE(reorderPack(p, missing).has_value());
}

TEST(TexturePack, LagoonWaterLayerFoundByStem) {
    render::TexturePack pack;
    pack.stems = {"stone", "water", "grass", "water_lagoon"};
    pack.layers.resize(pack.stems.size());
    const glm::uvec2 w = render::waterLayersOf(&pack);
    EXPECT_EQ(w, glm::uvec2(2, 4));
    render::ClimateTint tint;
    tint.enabled = true;
    tint.lagoon[7] = 1.0f;
    const render::GpuClimate g = render::gpuClimate(tint, w);
    EXPECT_EQ(g.seedsB.z, 2u);
    EXPECT_EQ(g.seedsB.w, 4u);
    EXPECT_EQ(g.water[7].w, 1.0f);
    EXPECT_EQ(g.water[6].w, 0.0f);
    // A pack without the lagoon layer turns the swap off.
    pack.stems[3] = "sand";
    EXPECT_EQ(render::gpuClimate(tint, render::waterLayersOf(&pack)).seedsB.w, 0u);
}
