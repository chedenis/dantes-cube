// Block texture pack (game/assets/textures/blocks, packed by the block_textures
// build step): the array file must cover every texture the registry names, in
// the registry's layer order, so TextureId i is layer i.

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "surface_blocks.hpp"
#include "town_blocks.hpp"

using namespace dc;

namespace {

const std::filesystem::path kTextureDir = DC_BLOCK_TEXTURE_DIR;

struct Pack {
    u32 version = 0, width = 0, height = 0, layers = 0, mips = 0, format = 0;
    std::vector<std::string> names;
    usize pixelBytes = 0;
    usize fileBytes = 0;
};

u32 readU32(const std::vector<char>& b, usize at) {
    u32 v = 0;
    std::memcpy(&v, b.data() + at, sizeof v); // little endian on every supported target
    return v;
}

Pack readPack() {
    std::ifstream in(kTextureDir / "block_textures.dcta", std::ios::binary);
    const std::vector<char> b{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    Pack p;
    p.fileBytes = b.size();
    if (b.size() < 28 || std::memcmp(b.data(), "DCTA", 4) != 0)
        return p;
    p.version = readU32(b, 4);
    p.width = readU32(b, 8);
    p.height = readU32(b, 12);
    p.layers = readU32(b, 16);
    p.mips = readU32(b, 20);
    p.format = readU32(b, 24);
    usize at = 28;
    for (u32 i = 0; i < p.layers && at + 2 <= b.size(); ++i) {
        u16 len = 0;
        std::memcpy(&len, b.data() + at, sizeof len);
        at += 2;
        p.names.emplace_back(b.data() + at, len);
        at += len;
    }
    at = (at + 3) & ~usize{3};
    p.pixelBytes = b.size() - at;
    return p;
}

} // namespace

TEST(BlockTextures, PackHeaderAndSize) {
    const Pack p = readPack();
    ASSERT_GT(p.fileBytes, 0u) << "missing " << (kTextureDir / "block_textures.dcta");
    EXPECT_EQ(p.version, 1u);
    EXPECT_EQ(p.format, 1u); // RGBA8 sRGB
    EXPECT_EQ(p.width, p.height);
    EXPECT_EQ(p.width & (p.width - 1), 0u) << "power of two";
    ASSERT_EQ(p.names.size(), p.layers);

    usize expected = 0;
    u32 levels = 0;
    for (u32 s = p.width; s >= 1; s /= 2, ++levels)
        expected += usize{s} * s * 4 * p.layers;
    EXPECT_EQ(p.mips, levels);
    EXPECT_EQ(p.pixelBytes, expected);
}

TEST(BlockTextures, CoverRegistryInLayerOrder) {
    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    game::registerSurfaceBlocks(registry);
    game::registerTownBlocks(registry);
    // TODO(textures): also call worldgen::registerWorldgenBlocks once WS5 lands on the base branch.

    const Pack p = readPack();
    const auto names = registry.textureNames();
    ASSERT_LE(names.size(), p.names.size()) << "pack has fewer layers than the registry has textures";
    for (usize i = 0; i < names.size(); ++i) {
        EXPECT_EQ(p.names[i], names[i]) << "layer " << i;
        EXPECT_TRUE(std::filesystem::exists(kTextureDir / (names[i] + ".png"))) << names[i];
    }
}

TEST(BlockTextures, SurfaceBlocksUseBarkAndEndGrain) {
    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    const auto b = game::registerSurfaceBlocks(registry);
    const auto names = registry.textureNames();
    auto stem = [&](world::BlockId id, world::Face f) { return names[registry.texture(id, f)]; };
    EXPECT_EQ(stem(b.oakLog, world::Face::PosX), "oak_log");
    EXPECT_EQ(stem(b.oakLog, world::Face::PosY), "oak_log_top");
    EXPECT_EQ(stem(b.oakLog, world::Face::NegY), "oak_log_top");
    EXPECT_EQ(stem(b.pineLog, world::Face::NegZ), "pine_log");
    // Leaves must be opaque until cutout cubes are meshed, or they render invisible.
    EXPECT_TRUE(registry.isOpaque(b.oakLeaves));
    EXPECT_TRUE(registry.isOpaque(b.pineNeedles));
    EXPECT_TRUE(registry.isSolid(b.pineNeedles));
    EXPECT_TRUE(registry.isOpaque(b.cobblestone));
}

TEST(BlockTextures, TownBlocksFacesAndLight) {
    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    game::registerSurfaceBlocks(registry);
    const auto t = game::registerTownBlocks(registry);
    const auto names = registry.textureNames();
    auto stem = [&](world::BlockId id, world::Face f) { return names[registry.texture(id, f)]; };
    EXPECT_EQ(stem(t.dirtPath, world::Face::PosY), "dirt_path_top");
    EXPECT_EQ(stem(t.dirtPath, world::Face::PosX), "dirt");
    EXPECT_EQ(stem(t.barrel, world::Face::NegY), "barrel_top");
    EXPECT_EQ(stem(t.hayBale, world::Face::PosZ), "hay_bale");
    EXPECT_FALSE(registry.isOpaque(t.glass));
    EXPECT_FALSE(registry.isSolid(t.torch));
    EXPECT_EQ(registry.info(t.lantern).lightEmission, 14);
    EXPECT_EQ(registry.info(t.soulLantern).lightEmission, 9);
    EXPECT_EQ(registry.find("timber_frame"), t.timberFrame);
}
