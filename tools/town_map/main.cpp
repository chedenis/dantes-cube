// Top-down map of a generated town (headless, writes a PNG).
//
//   town_map [--seed N] [--town I] [--size M] [--scale S] [--out file.png] [--list 1]
//
// --town picks the I-th town nearest the origin (0 = the home town). Each pixel
// block is the colour of the highest block in that column, shaded by height,
// so roofs, roads, gardens and the terraformed disc are easy to read.

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>

#include "../worldgen_slice/png.hpp"
#include "blocks.hpp"
#include "dc/worldgen/generator.hpp"
#include "towns.hpp"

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

struct Rgb {
    u8 r, g, b;
};

Rgb colourOf(std::string_view name) {
    static const std::unordered_map<std::string_view, Rgb> k = {
        {"grass", {98, 160, 70}},          {"dirt", {125, 90, 60}},           {"sand", {220, 205, 150}},
        {"stone", {125, 125, 125}},        {"cobblestone", {110, 110, 110}},  {"mossy_cobblestone", {95, 120, 90}},
        {"oak_planks", {180, 140, 85}},    {"oak_log", {105, 80, 50}},        {"oak_leaves", {60, 130, 50}},
        {"pine_planks", {150, 110, 65}},   {"pine_log", {85, 65, 40}},        {"pine_needles", {40, 90, 55}},
        {"gravel", {140, 130, 125}},       {"clay", {160, 165, 180}},         {"plaster", {235, 228, 210}},
        {"timber_frame", {200, 180, 150}}, {"timber_frame_cross", {190, 170, 140}}, {"thatch", {215, 180, 90}},
        {"stone_bricks", {150, 150, 155}}, {"mossy_stone_bricks", {120, 140, 110}}, {"clay_tiles", {190, 85, 60}},
        {"wood_shingles", {140, 95, 60}},  {"slate_tiles", {70, 75, 90}},     {"blackwood_planks", {60, 45, 45}},
        {"blackwood_log", {45, 35, 35}},   {"dirt_path", {175, 145, 95}},     {"cobbled_road", {135, 130, 125}},
        {"flagstones", {165, 160, 150}},   {"lantern", {255, 220, 120}},      {"soul_lantern", {120, 220, 200}},
        {"cloth_red", {200, 50, 50}},      {"cloth_blue", {60, 90, 190}},     {"cloth_white", {240, 240, 240}},
        {"hay_bale", {225, 195, 80}},      {"barrel", {140, 100, 60}},        {"crate", {170, 130, 80}},
        {"flower_red", {230, 60, 70}},     {"flower_gold", {245, 200, 60}},   {"obsidian", {30, 20, 45}},
        {"hellrock", {130, 40, 35}},       {"bone", {230, 225, 205}},         {"glass", {190, 220, 235}},
    };
    if (const auto it = k.find(name); it != k.end())
        return it->second;
    const u64 h = mix64(std::hash<std::string_view>{}(name));
    return {static_cast<u8>(80 + h % 120), static_cast<u8>(80 + (h >> 8) % 120), static_cast<u8>(80 + (h >> 16) % 120)};
}

} // namespace

int main(int argc, char** argv) {
    const u64 seed = static_cast<u64>(argOr(argc, argv, "--seed", 1));
    const i64 townIndex = argOr(argc, argv, "--town", 0);
    const i32 size = static_cast<i32>(argOr(argc, argv, "--size", 150));
    const i32 scale = static_cast<i32>(argOr(argc, argv, "--scale", 4));
    const std::string out = strArg(argc, argv, "--out", "town_map.png");

    world::BlockRegistry registry;
    game::registerGameBlocks(registry);
    auto towns = std::make_shared<game::TownPass>(registry);
    worldgen::Generator gen(registry, worldgen::Seed{seed});
    gen.addFeaturePass(towns);

    const auto list = towns->townsNear(gen, {0, 0}, 8000);
    if (argOr(argc, argv, "--list", 0) != 0) {
        for (usize i = 0; i < list.size(); ++i)
            std::printf("%zu: %s at (%d, %d, %d) radius %d, cellar (%d, %d, %d)\n", i, game::toString(list[i].style),
                        list[i].centre.x, list[i].centre.y, list[i].centre.z, list[i].radius, list[i].cellarEntrance.x,
                        list[i].cellarEntrance.y, list[i].cellarEntrance.z);
    }
    if (townIndex < 0 || static_cast<usize>(townIndex) >= list.size()) {
        std::fprintf(stderr, "no town %lld (found %zu)\n", static_cast<long long>(townIndex), list.size());
        return EXIT_FAILURE;
    }
    const game::TownInfo& town = list[static_cast<usize>(townIndex)];
    const ivec3 c = town.centre;
    const i32 x0 = c.x - size / 2, z0 = c.z - size / 2;
    const i32 yTop = c.y + 40, yBottom = c.y - 30;

    std::unordered_map<u64, world::ChunkData> chunks;
    auto blockAt = [&](ivec3 v) {
        const world::ChunkCoord cc = world::chunkOf(v);
        const u64 key = hashIvec3(cc.v.x, cc.v.y, cc.v.z);
        auto it = chunks.find(key);
        if (it == chunks.end())
            it = chunks.emplace(key, gen.generate(cc)).first;
        return it->second.get(world::localOf(v));
    };

    const u32 W = static_cast<u32>(size * scale);
    std::vector<u8> rgb(static_cast<usize>(W) * W * 3, 0);
    std::vector<i32> height(static_cast<usize>(size * size), yBottom);
    std::vector<Rgb> colour(static_cast<usize>(size * size), Rgb{0, 0, 0});
    for (i32 z = 0; z < size; ++z)
        for (i32 x = 0; x < size; ++x)
            for (i32 y = yTop; y >= yBottom; --y) {
                const world::BlockId id = blockAt({x0 + x, y, z0 + z});
                if (id == world::kAir)
                    continue;
                height[static_cast<usize>(z * size + x)] = y;
                colour[static_cast<usize>(z * size + x)] = colourOf(registry.info(id).name);
                break;
            }
    for (i32 z = 0; z < size; ++z)
        for (i32 x = 0; x < size; ++x) {
            const i32 h = height[static_cast<usize>(z * size + x)];
            const i32 hn = z > 0 ? height[static_cast<usize>((z - 1) * size + x)] : h;
            const i32 hw = x > 0 ? height[static_cast<usize>(z * size + x - 1)] : h;
            const f32 shade = std::clamp(1.0f + 0.012f * static_cast<f32>(h - c.y) + 0.08f * static_cast<f32>((h - hn) + (h - hw)), 0.45f, 1.35f);
            const Rgb col = colour[static_cast<usize>(z * size + x)];
            for (i32 py = 0; py < scale; ++py)
                for (i32 px = 0; px < scale; ++px) {
                    const usize o = (static_cast<usize>(z * scale + py) * W + static_cast<usize>(x * scale + px)) * 3;
                    rgb[o + 0] = static_cast<u8>(std::min(255.0f, static_cast<f32>(col.r) * shade));
                    rgb[o + 1] = static_cast<u8>(std::min(255.0f, static_cast<f32>(col.g) * shade));
                    rgb[o + 2] = static_cast<u8>(std::min(255.0f, static_cast<f32>(col.b) * shade));
                }
        }
    if (!tools::writePng(out, W, W, rgb)) {
        std::fprintf(stderr, "could not write %s\n", out.c_str());
        return EXIT_FAILURE;
    }
    std::printf("%s town at (%d, %d, %d) -> %s\n", game::toString(town.style), c.x, c.y, c.z, out.c_str());
    return EXIT_SUCCESS;
}
