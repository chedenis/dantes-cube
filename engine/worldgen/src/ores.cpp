// Ore veins: per chunk, a deterministic number of random-walk veins per ore
// type, depending only on (seed, chunk coord). Veins stay inside their chunk,
// so a chunk never depends on its neighbours, and they replace host rock only
// (never air, lava, soil or another ore).
//
// Rarity follows Minecraft's ore frequencies mapped onto this game's strata
// (docs/gameplay-plan.md, "Ores"): each ore has a peak density (ore blocks
// per block of host rock at its best height) and a height profile, either
// uniform over [yMin, yMax] or a triangle peaking at yPeak. A vein is drawn at
// the peak rate everywhere and kept with probability profile(y), so the
// number of random draws per ore never depends on the chunk's height.

#include <algorithm>
#include <cmath>

#include "internal.hpp"

namespace dc::worldgen::detail {

using namespace world;

namespace {

constexpr i32 kUniform = -(1 << 30) + 1; // yPeak value: flat profile
constexpr i32 kLow = -(1 << 30);         // "forever down" (hell)

struct OreSpec {
    BlockId Palette::*block;
    i32 yMin, yMax;     // vein centre must fall in [yMin, yMax]
    i32 yPeak;          // triangle peak (kUniform = flat)
    f32 peakDensity;    // ore blocks per host block at the peak, before oreDensity
    i32 sizeMin, sizeMax;
    f32 airDiscard;     // chance a vein block touching air or lava is skipped (1 = always buried)
};

bool isHost(BlockId id, const Palette& p) {
    return id == p.stone || id == p.deepstone || id == p.hellrock || id == p.ash || id == p.brimstone || id == p.bone;
}

// Distinct cells a 3D random walk of n steps visits (measured: about n^0.92).
f32 placedPerVein(i32 sizeMin, i32 sizeMax) {
    const f32 n = 0.5f * static_cast<f32>(sizeMin + sizeMax);
    return std::max(1.0f, std::pow(n, 0.92f));
}

f32 profile(const OreSpec& s, i32 y) {
    if (y < s.yMin || y > s.yMax)
        return 0.0f;
    if (s.yPeak == kUniform)
        return 1.0f;
    if (y <= s.yPeak)
        return s.yPeak == s.yMin ? 1.0f : static_cast<f32>(y - s.yMin) / static_cast<f32>(s.yPeak - s.yMin);
    return s.yPeak == s.yMax ? 1.0f : static_cast<f32>(s.yMax - y) / static_cast<f32>(s.yMax - s.yPeak);
}

bool touchesOpen(std::span<const BlockId> blocks, ivec3 p, const Palette& pal) {
    static constexpr ivec3 kN[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const ivec3& d : kN) {
        const ivec3 q = p + d;
        if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= kChunkSize || q.y >= kChunkSize || q.z >= kChunkSize)
            continue; // the neighbour chunk is unknown: count it as rock
        const BlockId n = blocks[localIndex(q)];
        if (n == pal.air || n == pal.lava)
            return true;
    }
    return false;
}

} // namespace

void placeOres(std::span<BlockId> blocks, ChunkCoord coord, u64 worldSeed, const GeneratorParams& P, const Palette& pal) {
    const ivec3 o = coord.origin();
    const i32 top = P.seaLevel + P.surfaceAmplitude + P.mountainHeight;
    if (o.y > top)
        return;

    const i32 deep = P.deepStart, hell = P.hellStart, sea = P.seaLevel;
    // Minecraft mapping: MC y 64 (sea) = our seaLevel, MC y 0 (deepslate) =
    // deepStart, MC y -64 (bedrock) = hellStart. Above sea level 1 MC block =
    // 1 m, sea to deepStart 2 m, the deep stratum 6 m.
    const OreSpec specs[] = {
        // Coal: everywhere in stone, best in the hills and just under them (MC 0..192, peak 96).
        {&Palette::coalOre, deep, top, sea + 16, 0.008f, 8, 17, 0.0f},
        // Iron: main band (MC -24..56, peak 16), small veins throughout, mountain bands (MC 80..384).
        {&Palette::ironOre, deep - 144, sea - 16, deep + 32, 0.005f, 4, 10, 0.0f},
        {&Palette::ironOre, hell, sea + 40, kUniform, 0.0009f, 2, 5, 0.0f},
        {&Palette::ironOre, sea + 24, top, sea + 64, 0.006f, 4, 10, 0.0f},
        // Gold: deep (MC -64..32, peak -16) and scattered through hell like nether gold.
        {&Palette::goldOre, hell, deep + 64, deep - 96, 0.0016f, 4, 10, 0.0f},
        {&Palette::goldOre, kLow, hell - 8, kUniform, 0.0015f, 4, 10, 0.0f},
        // Garnet (the diamond): deep only, richest just above hell; half of exposed blocks skipped.
        {&Palette::garnetOre, hell, deep + 32, hell, 0.001f, 2, 6, 0.5f},
        // Brimstone pockets (like nether quartz) and hellfire ore (like ancient debris, never exposed).
        {&Palette::brimstone, kLow, hell, kUniform, 0.004f, 8, 18, 0.0f},
        {&Palette::hellfireOre, kLow, hell - 8, kUniform, 0.0002f, 2, 4, 1.0f},
        // Later ores go last, so the ores above keep exactly the veins they had.
        // Copper: shallow and common (MC -16..112, peak 48), big veins.
        {&Palette::copperOre, deep, sea + 48, sea - 32, 0.005f, 5, 12, 0.0f},
        // Azurite (the lapis): deep stone around -160 m, a quarter of exposed blocks skipped.
        {&Palette::azuriteOre, deep - 192, sea - 32, deep - 32, 0.001f, 3, 7, 0.25f},
        // Jade (the emerald): single blocks in mountain stone above +40 m only.
        {&Palette::jadeOre, sea + 40, top, kUniform, 0.0006f, 1, 1, 0.0f},
    };

    constexpr f32 kChunkBlocks = static_cast<f32>(kChunkSize * kChunkSize * kChunkSize);
    Rng rng{hashCombine(hashCombine(worldSeed, 0x0E5u), hashIvec3(coord.v.x, coord.v.y, coord.v.z))};
    for (const OreSpec& s : specs) {
        const BlockId ore = pal.*s.block;
        // Each ore draws the same number of random values whatever the chunk
        // holds, so adding an ore type never reshuffles the others.
        const f32 rate = s.peakDensity * P.oreDensity * kChunkBlocks / placedPerVein(s.sizeMin, s.sizeMax);
        const f32 whole = std::floor(rate);
        const i32 count = static_cast<i32>(whole) + (rng.unit() < rate - whole ? 1 : 0);
        for (i32 v = 0; v < count; ++v) {
            ivec3 p{rng.range(1, kChunkSize - 2), rng.range(1, kChunkSize - 2), rng.range(1, kChunkSize - 2)};
            const i32 size = rng.range(s.sizeMin, s.sizeMax);
            const u64 walk = rng.next();
            const f32 keep = rng.unit();
            const i32 y = o.y + p.y;
            if (keep >= profile(s, y) || ore == pal.stone || ore == pal.deepstone || ore == pal.hellrock)
                continue; // outside its height profile, or the ore block is missing (fell back to host rock)
            Rng w{walk};
            for (i32 i = 0; i < size; ++i) {
                const u32 idx = localIndex(p);
                const u64 r = w.next();
                if (isHost(blocks[idx], pal) && blocks[idx] != ore) {
                    const bool skip = s.airDiscard > 0.0f && touchesOpen(blocks, p, pal) &&
                                      static_cast<f32>(r >> 40) * (1.0f / 16777216.0f) < s.airDiscard;
                    if (!skip)
                        blocks[idx] = ore;
                }
                const i32 axis = static_cast<i32>(r % 3);
                const i32 dir = (r >> 8) & 1 ? 1 : -1;
                p[axis] = std::clamp(p[axis] + dir, 0, kChunkSize - 1);
            }
        }
    }
}

} // namespace dc::worldgen::detail
