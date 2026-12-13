// Top-down biome map of a world (headless, writes a PNG).
//
//   biome_map [--seed N] [--size PIXELS] [--scale METRES_PER_PIXEL] [--x X --z Z] [--out file.png]
//
// Each pixel is its column's biome colour, hill-shaded by the surface height,
// with water below sea level and a dot at the origin (spawn). Prints how much
// of the map each biome covers.

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "../worldgen_slice/png.hpp"
#include "blocks.hpp"
#include "dc/worldgen/generator.hpp"

using namespace dc;

namespace {

i64 argOr(int argc, char** argv, std::string_view name, i64 fallback) {
    for (int i = 1; i + 1 < argc; ++i)
        if (name == argv[i])
            return std::strtoll(argv[i + 1], nullptr, 10);
    return fallback;
}

std::string strArg(int argc, char** argv, std::string_view name, std::string fallback) {
    for (int i = 1; i + 1 < argc; ++i)
        if (name == argv[i])
            return argv[i + 1];
    return fallback;
}

constexpr std::array<u32, static_cast<usize>(worldgen::Biome::Count)> kColour = {
    0x2f6fb0, // ocean
    0xe8d9a0, // beach
    0x8cc65a, // meadow
    0xd88ad0, // flower field
    0x3f8a32, // forest
    0xb8d890, // birch forest
    0x24502a, // dark forest
    0xf4b8cc, // cherry grove
    0x4f7f6a, // taiga
    0xe6eef2, // snowy plains
    0xffffff, // snowy peaks
    0xf0d070, // desert
    0xc8643a, // badlands
    0xc0b050, // savanna
    0x1fa040, // jungle
    0x5a6a3a, // swamp
};

} // namespace

int main(int argc, char** argv) {
    const u64 seed = static_cast<u64>(argOr(argc, argv, "--seed", 1));
    const i32 size = static_cast<i32>(argOr(argc, argv, "--size", 768));
    const i32 scale = static_cast<i32>(argOr(argc, argv, "--scale", 8));
    const i32 cx = static_cast<i32>(argOr(argc, argv, "--x", 0));
    const i32 cz = static_cast<i32>(argOr(argc, argv, "--z", 0));
    const std::string out = strArg(argc, argv, "--out", "biome_map.png");

    world::BlockRegistry registry;
    game::registerGameBlocks(registry);
    const worldgen::Generator gen(registry, worldgen::Seed{seed});
    const i32 sea = gen.params().seaLevel;

    std::vector<i32> height(static_cast<usize>(size * size));
    std::vector<worldgen::Biome> biome(height.size());
    for (i32 py = 0; py < size; ++py)
        for (i32 px = 0; px < size; ++px) {
            const i32 x = cx + (px - size / 2) * scale, z = cz + (py - size / 2) * scale;
            const usize i = static_cast<usize>(py * size + px);
            height[i] = gen.surfaceHeight(x, z);
            biome[i] = gen.biomeAt(x, z, height[i]);
        }

    std::vector<u8> rgb(height.size() * 3);
    std::array<u64, static_cast<usize>(worldgen::Biome::Count)> count{};
    for (i32 py = 0; py < size; ++py)
        for (i32 px = 0; px < size; ++px) {
            const usize i = static_cast<usize>(py * size + px);
            ++count[static_cast<usize>(biome[i])];
            const u32 c = kColour[static_cast<usize>(biome[i])];
            // Hill shade from the north-west, plus a little height brightness.
            const i32 hw = height[py * size + std::max(0, px - 1)], hn = height[std::max(0, py - 1) * size + px];
            f32 shade = 1.0f + 0.06f * static_cast<f32>((height[i] - hw) + (height[i] - hn)) / static_cast<f32>(scale) * 4.0f;
            shade += 0.004f * static_cast<f32>(height[i] - sea);
            if (height[i] < sea)
                shade = 0.75f + 0.01f * static_cast<f32>(height[i] - sea);
            shade = std::clamp(shade, 0.45f, 1.3f);
            for (int k = 0; k < 3; ++k) {
                const f32 v = static_cast<f32>((c >> (16 - 8 * k)) & 0xFFu) * shade;
                rgb[i * 3 + static_cast<usize>(k)] = static_cast<u8>(std::clamp(v, 0.0f, 255.0f));
            }
        }
    // Spawn marker.
    const i32 ox = size / 2 - cx / scale, oz = size / 2 - cz / scale;
    for (i32 dy = -2; dy <= 2; ++dy)
        for (i32 dx = -2; dx <= 2; ++dx)
            if (ox + dx >= 0 && ox + dx < size && oz + dy >= 0 && oz + dy < size)
                for (int k = 0; k < 3; ++k)
                    rgb[static_cast<usize>((oz + dy) * size + ox + dx) * 3 + static_cast<usize>(k)] = k == 0 ? 255 : 0;

    if (!tools::writePng(out, static_cast<u32>(size), static_cast<u32>(size), rgb)) {
        std::fprintf(stderr, "biome_map: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("biome_map: seed %llu, %d m wide -> %s\n", static_cast<unsigned long long>(seed), size * scale,
                out.c_str());
    for (usize b = 0; b < count.size(); ++b)
        std::printf("  %-13s %5.1f%%\n", std::string(worldgen::toString(static_cast<worldgen::Biome>(b))).c_str(),
                    100.0 * static_cast<double>(count[b]) / static_cast<double>(height.size()));
    return 0;
}
