// worldgen_slice: renders a vertical cross-section of generated terrain to a PNG.
//
//   worldgen_slice [--seed N] [--x0 X] [--width W] [--top Y] [--depth D] [--z Z] [--xray 0|1] [--out file.png]
//
// Defaults: seed 1, 512 voxels wide starting at x = -256, from y = 40 down
// 1,000 voxels, at z = 0. One pixel per voxel. A 12 px gutter on the left
// shows the stratum of each row (hell circles alternate shades); tick marks
// every 100 m. With --xray 1, ores anywhere in the 32-voxel-thick chunk slab
// behind each pixel are drawn on top, so veins show up in a thin slice.
// Chunks are produced by the real Generator::generate().

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dc/worldgen/generator.hpp"
#include "png.hpp"

using namespace dc;

namespace {

struct Rgb {
    u8 r, g, b;
};

Rgb colourFor(std::string_view name) {
    static const std::unordered_map<std::string_view, Rgb> k = {
        {"grass", {86, 160, 58}},      {"dirt", {121, 85, 58}},      {"sand", {219, 205, 140}},
        {"stone", {128, 128, 128}},    {"deepstone", {78, 80, 92}},  {"coal_ore", {55, 55, 55}},
        {"iron_ore", {214, 160, 120}}, {"gold_ore", {250, 210, 40}}, {"garnet_ore", {200, 30, 90}},
        {"obsidian", {38, 22, 56}},    {"hellrock", {120, 30, 26}},  {"ash", {92, 84, 80}},
        {"brimstone", {205, 180, 40}}, {"bone", {226, 218, 190}},    {"lava", {255, 110, 10}},
        {"hellfire_ore", {255, 40, 200}},
    };
    if (auto it = k.find(name); it != k.end())
        return it->second;
    return {255, 0, 255};
}

Rgb stratumColour(const worldgen::Generator& g, i32 y) {
    switch (g.stratumAt(y)) {
    case worldgen::Stratum::Sky: return {150, 200, 255};
    case worldgen::Stratum::Surface: return {86, 160, 58};
    case worldgen::Stratum::Stone: return {128, 128, 128};
    case worldgen::Stratum::Deep: return {78, 80, 92};
    case worldgen::Stratum::Hell: return g.hellCircle(y) % 2 ? Rgb{170, 30, 20} : Rgb{110, 15, 10};
    }
    return {0, 0, 0};
}

i64 argOr(int argc, char** argv, std::string_view name, i64 fallback) {
    for (int i = 1; i + 1 < argc; ++i)
        if (name == argv[i])
            return std::strtoll(argv[i + 1], nullptr, 10);
    return fallback;
}

std::string strArgOr(int argc, char** argv, std::string_view name, std::string fallback) {
    for (int i = 1; i + 1 < argc; ++i)
        if (name == argv[i])
            return argv[i + 1];
    return fallback;
}

} // namespace

int main(int argc, char** argv) {
    const auto seed = static_cast<u64>(argOr(argc, argv, "--seed", 1));
    const auto x0 = static_cast<i32>(argOr(argc, argv, "--x0", -256));
    const auto width = static_cast<i32>(std::clamp<i64>(argOr(argc, argv, "--width", 512), 1, 1 << 14));
    const auto top = static_cast<i32>(argOr(argc, argv, "--top", 40));
    const auto depth = static_cast<i32>(std::clamp<i64>(argOr(argc, argv, "--depth", 1000), 1, 1 << 16));
    const auto z = static_cast<i32>(argOr(argc, argv, "--z", 0));
    const bool xray = argOr(argc, argv, "--xray", 0) != 0;
    const std::string out = strArgOr(argc, argv, "--out", "worldgen_slice.png");

    world::BlockRegistry registry;
    world::registerCoreBlocks(registry);
    worldgen::registerWorldgenBlocks(registry);
    const worldgen::Generator gen(registry, worldgen::Seed{seed});

    std::vector<Rgb> palette(registry.size());
    std::vector<bool> isOre(registry.size());
    for (usize i = 0; i < registry.size(); ++i) {
        const std::string_view name = registry.info(static_cast<world::BlockId>(i)).name;
        palette[i] = colourFor(name);
        isOre[i] = name.ends_with("_ore");
    }

    constexpr i32 kGutter = 12;
    const i32 imgW = width + kGutter;
    std::vector<u8> rgb(static_cast<usize>(imgW) * static_cast<usize>(depth) * 3, 0);
    auto put = [&](i32 px, i32 py, Rgb c) {
        const usize i = (static_cast<usize>(py) * static_cast<usize>(imgW) + static_cast<usize>(px)) * 3;
        rgb[i] = c.r;
        rgb[i + 1] = c.g;
        rgb[i + 2] = c.b;
    };

    const i32 bottom = top - depth + 1;
    std::vector<i32> surface(static_cast<usize>(width));
    for (i32 x = 0; x < width; ++x)
        surface[static_cast<usize>(x)] = gen.surfaceHeight(x0 + x, z);

    const world::ChunkCoord lo = world::chunkOf({x0, bottom, z});
    const world::ChunkCoord hi = world::chunkOf({x0 + width - 1, top, z});
    const i32 lz = z & world::kChunkMask;
    usize chunks = 0;
    // Per stratum: solid voxels and open (air or lava) voxels below the surface.
    std::array<usize, 5> solidCount{}, openCount{};
    const auto t0 = std::chrono::steady_clock::now();
    for (i32 cy = lo.v.y; cy <= hi.v.y; ++cy) {
        for (i32 cx = lo.v.x; cx <= hi.v.x; ++cx) {
            const world::ChunkData c = gen.generate({cx, cy, lo.v.z});
            ++chunks;
            for (i32 ly = 0; ly < world::kChunkSize; ++ly) {
                const i32 y = cy * world::kChunkSize + ly;
                if (y < bottom || y > top)
                    continue;
                for (i32 lx = 0; lx < world::kChunkSize; ++lx) {
                    const i32 x = cx * world::kChunkSize + lx;
                    if (x < x0 || x >= x0 + width)
                        continue;
                    const world::BlockId id = c.get(ivec3{lx, ly, lz});
                    if (y <= surface[static_cast<usize>(x - x0)]) {
                        const auto st = static_cast<usize>(gen.stratumAt(y));
                        (registry.isSolid(id) ? solidCount : openCount)[st]++;
                    }
                    Rgb col = palette[id];
                    if (id == world::kAir)
                        col = y > surface[static_cast<usize>(x - x0)] ? Rgb{150, 200, 255} : Rgb{14, 10, 22};
                    if (xray)
                        for (i32 sz = 0; sz < world::kChunkSize; ++sz)
                            if (const world::BlockId o = c.get(ivec3{lx, ly, sz}); isOre[o]) {
                                col = palette[o];
                                break;
                            }
                    put(kGutter + x - x0, top - y, col);
                }
            }
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    for (i32 py = 0; py < depth; ++py) {
        const i32 y = top - py;
        const Rgb c = (y % 100 == 0) ? Rgb{255, 255, 255} : stratumColour(gen, y);
        for (i32 px = 0; px < kGutter - 2; ++px)
            put(px, py, (y % 100 == 0 && px < 6) || y % 100 != 0 ? c : stratumColour(gen, y));
    }

    if (!tools::writePng(out, static_cast<u32>(imgW), static_cast<u32>(depth), rgb)) {
        std::fprintf(stderr, "worldgen_slice: could not write %s\n", out.c_str());
        return 1;
    }
    std::printf("worldgen_slice: seed %llu, x %d..%d, y %d..%d, z %d: %zu chunks in %.1f ms (%.1f us/chunk) -> %s\n",
                static_cast<unsigned long long>(seed), x0, x0 + width - 1, bottom, top, z, chunks, ms,
                ms * 1000.0 / static_cast<double>(chunks), out.c_str());
    for (usize s = 1; s < 5; ++s) {
        const usize total = solidCount[s] + openCount[s];
        if (total)
            std::printf("  %-8s open %5.1f%%\n", std::string(worldgen::toString(static_cast<worldgen::Stratum>(s))).c_str(),
                        100.0 * static_cast<double>(openCount[s]) / static_cast<double>(total));
    }
    return 0;
}
