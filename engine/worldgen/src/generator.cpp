// WS5 terrain: FastNoise2 hills, depth strata with jittered boundaries, cheese
// caverns, worm tunnels, hell circles with lava lakes, then ore veins and the
// feature passes (quest sites later). Everything is a pure function of
// (seed, params, coord); see docs/worldgen.md.

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <string>

#include "dc/core/profile.hpp"
#include "biome_internal.hpp"
#include "noise.hpp"

namespace dc::worldgen {

using namespace world;
using detail::Palette;

namespace {

constexpr i32 kStep = 4;                         // coarse 3D sample spacing (voxels)
constexpr i32 kCoarse = kChunkSize / kStep + 1;  // 9 samples per axis
constexpr i32 kCoarseVolume = kCoarse * kCoarse * kCoarse;
constexpr f32 kCaveSquash = 1.6f;                // caverns are wider than tall
constexpr i32 kSoilFade = 12;                    // no caverns this close under the surface

constexpr i32 coarseIndex(i32 x, i32 y, i32 z) { return (z * kCoarse + y) * kCoarse + x; }

i32 floorDiv(i32 a, i32 b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0)) ? 1 : 0); }

// A coarse 9^3 noise field and its XZ upsampling: knot planes holding the
// bilinear value for every one of the 32x32 columns at each of the 9 coarse Y
// levels. The main loop then only lerps in Y, in localIndex order.
struct Field {
    std::array<f32, kCoarseVolume> v;
    std::array<f32, kCoarse * kChunkArea> planes;

    void upsampleXZ() {
        constexpr f32 inv = 1.0f / static_cast<f32>(kStep);
        std::array<f32, kCoarse * kChunkSize> rows; // [kz][lx]
        for (i32 ky = 0; ky < kCoarse; ++ky) {
            for (i32 kz = 0; kz < kCoarse; ++kz)
                for (i32 lx = 0; lx < kChunkSize; ++lx) {
                    const i32 i = lx / kStep;
                    const f32 t = static_cast<f32>(lx % kStep) * inv;
                    const f32 a = v[coarseIndex(i, ky, kz)], b = v[coarseIndex(i + 1, ky, kz)];
                    rows[kz * kChunkSize + lx] = a + (b - a) * t;
                }
            f32* plane = &planes[static_cast<usize>(ky * kChunkArea)];
            for (i32 lz = 0; lz < kChunkSize; ++lz) {
                const i32 kz = lz / kStep;
                const f32 t = static_cast<f32>(lz % kStep) * inv;
                const f32* r0 = &rows[kz * kChunkSize];
                const f32* r1 = r0 + kChunkSize;
                for (i32 lx = 0; lx < kChunkSize; ++lx)
                    plane[lz * kChunkSize + lx] = r0[lx] + (r1[lx] - r0[lx]) * t;
            }
        }
    }
    const f32* plane(i32 ky) const { return &planes[static_cast<usize>(ky * kChunkArea)]; }
};

// Base rock for circle k of hell (1-based), cycling without limit.
BlockId hellBase(i32 circle, const Palette& p) {
    switch (circle % 5) {
    case 1: return p.ash;
    case 2: return p.hellrock;
    case 3: return p.brimstone;
    case 4: return p.bone;
    default: return p.hellrock;
    }
}

} // namespace

Generator::Generator(const BlockRegistry& registry, Seed seed, const GeneratorParams& params)
    : m_seed(seed), m_params(params), m_noise(std::make_shared<const Noise>(seed.value)),
      m_climate(detail::makeClimateField(seed.value, params)) {
    auto id = [&](std::string_view n) { return registry.find(n).value_or(kInvalidBlock); };
    m_blocks.stone = id("stone");
    m_blocks.dirt = id("dirt");
    m_blocks.grass = id("grass");
    m_blocks.sand = id("sand");
    m_blocks.hellrock = id("hellrock");
    m_extra.deepstone = id("deepstone");
    m_extra.coalOre = id("coal_ore");
    m_extra.ironOre = id("iron_ore");
    m_extra.goldOre = id("gold_ore");
    m_extra.garnetOre = id("garnet_ore");
    m_extra.obsidian = id("obsidian");
    m_extra.ash = id("ash");
    m_extra.brimstone = id("brimstone");
    m_extra.bone = id("bone");
    m_extra.lava = id("lava");
    m_extra.hellfireOre = id("hellfire_ore");
    m_extra.water = id("water");
    m_extra.seaweed = id("seaweed");
    m_extra.gravel = id("gravel");
    m_extra.clay = id("clay");
    static constexpr const char* kCoral[4] = {"red", "yellow", "blue", "pink"};
    for (usize i = 0; i < 4; ++i) {
        m_extra.coralBlock[i] = id(std::string("coral_block_") + kCoral[i]);
        m_extra.coralFan[i] = id(std::string("coral_fan_") + kCoral[i]);
    }
    m_extra.snow = id("snow");
    m_extra.snowyGrass = id("snowy_grass");
    m_extra.podzol = id("podzol");
    m_extra.mud = id("mud");
    m_extra.sandstone = id("sandstone");
    m_extra.redSand = id("red_sand");
    static constexpr const char* kTerracotta[4] = {"terracotta", "orange_terracotta", "white_terracotta",
                                                   "brown_terracotta"};
    for (usize i = 0; i < 4; ++i)
        m_extra.terracotta[i] = id(kTerracotta[i]);
    m_extra.copperOre = id("copper_ore");
    m_extra.azuriteOre = id("azurite_ore");
    m_extra.jadeOre = id("jade_ore");
}

Stratum Generator::stratumAt(i32 y) const {
    if (y >= m_params.seaLevel + m_params.surfaceAmplitude)
        return Stratum::Sky;
    if (y >= m_params.seaLevel - m_params.surfaceAmplitude)
        return Stratum::Surface;
    if (y >= m_params.deepStart)
        return Stratum::Stone;
    if (y >= m_params.hellStart)
        return Stratum::Deep;
    return Stratum::Hell;
}

i32 Generator::hellCircle(i32 y) const {
    if (y >= m_params.hellStart)
        return 0;
    return 1 + floorDiv(m_params.hellStart - 1 - y, std::max(1, m_params.hellCircleThickness));
}

i32 Generator::surfaceHeight(i32 x, i32 z) const {
    const f32 n = m_noise->height->GenSingle2D(static_cast<f32>(x), static_cast<f32>(z), m_noise->heightSeed);
    const i32 h = surfaceFromNoise(n, m_params);
    return m_params.biomes ? detail::shapeHeight(h, climateAt(x, z), m_params) : h;
}

u64 Generator::hashAt(ivec3 p, u64 salt) const { return hashCombine(hashCombine(m_seed.value, salt), hashIvec3(p.x, p.y, p.z)); }

void Generator::addFeaturePass(std::shared_ptr<const FeaturePass> pass) {
    if (pass)
        m_features.push_back(std::move(pass));
}

ChunkData Generator::generate(ChunkCoord coord) const {
    DC_PROFILE_ZONE();
    const GeneratorParams& P = m_params;
    const ivec3 o = coord.origin();
    const Palette pal = detail::makePalette(m_blocks, m_extra);

    auto finish = [&](ChunkData&& c) {
        for (const auto& f : m_features)
            f->apply(*this, coord, c);
        return std::move(c);
    };

    // Entirely above the highest possible hill: sky.
    if (o.y > maxSurfaceHeight())
        return finish(ChunkData(kAir));

    // ---- Climate: an 8 m lattice over the chunk, interpolated per column -----
    // Chunks far below the surface skip it: every row there is buried rock
    // whatever the surface shape (shaping never lowers a column below the
    // lower of its hill height and sea level), and the deepest soil band
    // (badlands terracotta, 28 m) ends above it.
    constexpr i32 kLat = kChunkSize / detail::kClimateStep + 1;
    const bool biomes = P.biomes && o.y + kChunkSize > P.seaLevel - P.surfaceAmplitude - 40;
    std::array<Climate, kLat * kLat> lattice{};
    if (biomes)
        for (i32 j = 0; j < kLat; ++j)
            for (i32 i = 0; i < kLat; ++i)
                lattice[static_cast<usize>(j * kLat + i)] = detail::cachedClimate(
                    m_climate, o.x + i * detail::kClimateStep, o.z + j * detail::kClimateStep);

    // Above the hills, the chunk's own mountain strength bounds its surface
    // (the interpolated value never exceeds the lattice's largest).
    if (biomes && o.y > P.seaLevel + P.surfaceAmplitude) {
        f32 mMax = 0.0f;
        for (const Climate& c : lattice)
            mMax = std::max(mMax, c.mountains);
        const i32 top = P.seaLevel + P.surfaceAmplitude + floorToInt(mMax * mMax * static_cast<f32>(P.mountainHeight)) + 14;
        if (o.y > top)
            return finish(ChunkData(kAir));
    }


    const Noise& N = *m_noise;
    const auto fx = static_cast<f32>(o.x), fy = static_cast<f32>(o.y), fz = static_cast<f32>(o.z);

    // ---- 2D: surface height and boundary jitter per column ------------------
    std::array<f32, kChunkArea> heightN, jitterN;
    N.height->GenUniformGrid2D(heightN.data(), fx, fz, kChunkSize, kChunkSize, 1.0f, 1.0f, N.heightSeed);
    N.jitter->GenUniformGrid2D(jitterN.data(), fx, fz, kChunkSize, kChunkSize, 1.0f, 1.0f, N.jitterSeed);

    // ---- 3D: coarse fields, trilinearly interpolated per voxel ----------------
    // FastNoise2 grid order is X fastest, then Y, then Z: matches coarseIndex().
    static thread_local Field cheese, tunA, tunB, hell;
    const auto st = static_cast<f32>(kStep);
    N.cheese->GenUniformGrid3D(cheese.v.data(), fx, fy * kCaveSquash, fz, kCoarse, kCoarse, kCoarse, st,
                               st * kCaveSquash, st, N.cheeseSeed);
    N.tunnel->GenUniformGrid3D(tunA.v.data(), fx, fy, fz, kCoarse, kCoarse, kCoarse, st, st, st, N.tunnelSeedA);
    N.tunnel->GenUniformGrid3D(tunB.v.data(), fx, fy, fz, kCoarse, kCoarse, kCoarse, st, st, st, N.tunnelSeedB);
    const bool anyHell = o.y < P.hellStart + 8;
    if (anyHell)
        N.hell->GenUniformGrid3D(hell.v.data(), fx, fy * kCaveSquash, fz, kCoarse, kCoarse, kCoarse, st,
                                 st * kCaveSquash, st, N.hellSeed);
    cheese.upsampleXZ();
    tunA.upsampleXZ();
    tunB.upsampleXZ();
    if (anyHell)
        hell.upsampleXZ();

    // Cave openness scales with caveDensity (0.08 = default look).
    const f32 density = P.caveDensity / 0.08f;
    const f32 tunnelR2[3] = {0.010f * density, 0.016f * density, 0.024f * density}; // stone, deep, hell
    const f32 cheeseThr[2] = {0.68f / std::sqrt(density), 0.56f / std::sqrt(density)}; // stone, deep
    const f32 hellThr = 0.20f / std::sqrt(density);
    const i32 T = std::max(1, P.hellCircleThickness);

    // Per-column terrain values (structure of arrays so the row loops vectorize).
    // Each array is padded by one cache line: twelve 4 KiB arrays read in lockstep
    // would otherwise all map to the same L1 sets and evict each other.
    using ColArray = std::array<i32, kChunkArea + 16>;
    // Surface layers are packed so the surface row loop streams four arrays:
    //   colBlocks  = top | sub << 16          (surface block, soil under it)
    //   colBlocks2 = sub2 | band << 16        (second soil band; band 1 = row's mesa terracotta)
    //   colSoils   = soil | soil2 << 8 | wet << 16 (band depths; wet 1 = keep shallow rock by the sea)
    ColArray colH, colDeepY, colHellY, colFloor, colLava, colDry;
    ColArray colBlocks, colBlocks2, colSoils;
    const i32 sea = P.seaLevel;
    const BlockId seaFill = pal.water;          // what open space at or below sea level holds
    i32 minH = INT32_MAX, maxH = INT32_MIN, minDeepY = INT32_MAX, maxDeepY = INT32_MIN;
    i32 minHellY = INT32_MAX, maxHellY = INT32_MIN, minBuried = INT32_MAX;
    for (u32 i = 0; i < kChunkArea; ++i) {
        const f32 j = jitterN[i];
        i32 h = surfaceFromNoise(heightN[i], P);
        Climate c{};
        if (biomes) {
            const i32 lx = static_cast<i32>(i) & (kChunkSize - 1), lz = static_cast<i32>(i) / kChunkSize;
            const i32 ci = (lz / detail::kClimateStep) * kLat + lx / detail::kClimateStep;
            c = detail::lerpClimate(lattice[static_cast<usize>(ci)], lattice[static_cast<usize>(ci + 1)],
                                    lattice[static_cast<usize>(ci + kLat)], lattice[static_cast<usize>(ci + kLat + 1)],
                                    lx % detail::kClimateStep, lz % detail::kClimateStep);
            h = detail::shapeHeight(h, c, P);
        }
        colH[i] = h;
        colDeepY[i] = P.deepStart + floorToInt(j * 6.0f);
        colHellY[i] = P.hellStart + floorToInt(j * 4.0f);
        // Deep chunks of a biome world never reach a column's soil: plain stone layers.
        const detail::SurfaceLayers L =
            P.biomes && !biomes
                ? detail::SurfaceLayers{pal.stone, pal.stone, pal.stone, 1, 1, 0}
                : detail::surfaceLayers(biomes ? detail::classify(c, h, P) : Biome::Meadow, c, h, j, P, pal,
                                        seaFill != kAir);
        const i32 wet = seaFill != kAir && h < sea + 3 ? 1 : 0;
        colBlocks[i] = L.top | (L.sub << 16);
        colBlocks2[i] = L.sub2 | (L.band << 16);
        colSoils[i] = std::min(L.soil, 255) | (std::min(L.soil2, 255) << 8) | (wet << 16);
        colFloor[i] = T - (2 + (j > 0.3f ? 1 : 0));                        // obsidian floor between circles
        colLava[i] = T - T / 5 + floorToInt(j * 3.0f);  // lava in each circle's lowest fifth
        colDry[i] = detail::inDryShaft(o.x + (static_cast<i32>(i) & (kChunkSize - 1)), o.z + static_cast<i32>(i) / kChunkSize) ? 1 : 0;
        minH = std::min(minH, h);
        maxH = std::max(maxH, h);
        minBuried = std::min(minBuried, h - std::max(kSoilFade, L.soil2 + 1));
        minDeepY = std::min(minDeepY, colDeepY[i]);
        maxDeepY = std::max(maxDeepY, colDeepY[i]);
        minHellY = std::min(minHellY, colHellY[i]);
        maxHellY = std::max(maxHellY, colHellY[i]);
    }

    static thread_local std::array<BlockId, kChunkVolume> out;
    constexpr f32 inv = 1.0f / static_cast<f32>(kStep);
    for (i32 ly = 0; ly < kChunkSize; ++ly) {
        const i32 y = o.y + ly;
        const i32 ky = ly / kStep;
        const f32 ty = static_cast<f32>(ly % kStep);
        const f32 *c0 = cheese.plane(ky), *c1 = cheese.plane(ky + 1);
        const f32 *a0 = tunA.plane(ky), *a1 = tunA.plane(ky + 1);
        const f32 *b0 = tunB.plane(ky), *b1 = tunB.plane(ky + 1);
        const f32 *h0 = hell.plane(ky), *h1 = hell.plane(ky + 1);
        auto lerpY = [&](const f32* p0, const f32* p1, u32 i) { return p0[i] + ((p1[i] - p0[i]) * inv) * ty; };

        // Hell rows: base rock and depth into the circle (0 at its top).
        const i32 below = std::max(0, P.hellStart - 1 - y);
        const i32 circle = 1 + floorDiv(below, T);
        const BlockId hellRock = hellBase(circle, pal);
        const i32 intoCircle = below - (circle - 1) * T;

        BlockId* row = &out[static_cast<usize>(ly) * kChunkArea];
        const bool buried = y <= minBuried; // every column is past the soil fade and its soil bands
        const i32 rowBand = pal.terracotta[detail::mesaBand(y)];

        // Fast paths: the whole row is one zone (the common case away from boundaries).
        if (y > maxH) {
            std::fill(row, row + kChunkArea, y <= sea ? seaFill : kAir);
            continue;
        }
        if (buried && y >= maxDeepY) {
            for (u32 i = 0; i < kChunkArea; ++i) {
                const f32 a = lerpY(a0, a1, i), b = lerpY(b0, b1, i);
                const bool open = (a * a + b * b < tunnelR2[0]) | (lerpY(c0, c1, i) > cheeseThr[0]);
                row[i] = open ? kAir : pal.stone;
            }
            continue;
        }
        if (buried && y < minDeepY && y >= maxHellY + 3) {
            for (u32 i = 0; i < kChunkArea; ++i) {
                const f32 a = lerpY(a0, a1, i), b = lerpY(b0, b1, i);
                const bool open = (a * a + b * b < tunnelR2[1]) | (lerpY(c0, c1, i) > cheeseThr[1]);
                row[i] = open ? kAir : pal.deepstone;
            }
            continue;
        }
        if (buried && y < minHellY) {
            for (u32 i = 0; i < kChunkArea; ++i) {
                const f32 a = lerpY(a0, a1, i), b = lerpY(b0, b1, i);
                const bool lavaZone = intoCircle >= colLava[i];
                const bool open = ((a * a + b * b < tunnelR2[2]) | (lerpY(h0, h1, i) > hellThr)) && !(lavaZone && colDry[i]);
                const BlockId fluid = lavaZone ? pal.lava : kAir;
                const BlockId rock = intoCircle >= colFloor[i] ? pal.obsidian : hellRock;
                row[i] = open ? fluid : rock;
            }
            continue;
        }

        if (y >= maxDeepY) {
            // Surface rows: sky, grass/sand, soil and stone, branch-free so it vectorizes.
            // Locals, not pal.* or tunnelR2[] reads: GCC cannot prove those do not
            // alias row[] and would otherwise leave this loop scalar (2x slower).
            const i32 stone = pal.stone;
            const i32 band = rowBand;
            const i32 above = y <= sea ? seaFill : kAir;
            const f32 r2 = tunnelR2[0], thr = cheeseThr[0];
            for (u32 i = 0; i < kChunkArea; ++i) {
                const i32 depth = colH[i] - y;
                // Flat selects (no nested ?:) so GCC if-converts and vectorizes.
                const i32 blocks = colBlocks[i], blocks2 = colBlocks2[i], soils = colSoils[i];
                const i32 top = blocks & 0xFFFF;
                const i32 sub = blocks >> 16;
                const i32 ownSub2 = blocks2 & 0xFFFF;
                const i32 sub2 = ownSub2 + (blocks2 >> 16) * (band - ownSub2);
                const i32 isTop = depth == 0;
                const i32 isSoil = depth <= (soils & 0xFF);
                const i32 isSoil2 = depth <= ((soils >> 8) & 0xFF);
                const i32 m = stone + isSoil2 * (sub2 - stone) + isSoil * (sub - sub2) + isTop * (top - sub);
                const f32 a = lerpY(a0, a1, i), b = lerpY(b0, b1, i);
                const i32 fadeSteps = kSoilFade - depth;
                const f32 fade = static_cast<f32>(fadeSteps > 0 ? fadeSteps : 0) * 0.06f;
                const i32 tunnel = a * a + b * b < r2;
                const i32 cavern = (depth > 2) & (lerpY(c0, c1, i) > thr + fade);
                const i32 keep = (soils >> 16) & (depth < kSoilFade); // no shallow caves under or beside the sea
                const i32 carved = (tunnel | cavern) & (1 - keep);
                const i32 isAbove = depth < 0;
                const i32 solidOrCave = carved ? 0 : m;
                row[i] = static_cast<BlockId>(isAbove * above + (1 - isAbove) * solidOrCave);
            }
            continue;
        }

        // General row: strata boundaries.
        for (u32 i = 0; i < kChunkArea; ++i) {
            const i32 h = colH[i];
            if (y > h) {
                row[i] = y <= sea ? seaFill : kAir;
                continue;
            }
            const i32 depth = h - y;

            // Material before carving; zone 0 stone/surface, 1 deep, 2 hell.
            BlockId m;
            i32 zone;
            if (y >= colDeepY[i]) {
                zone = 0;
                const i32 soils = colSoils[i];
                m = static_cast<BlockId>(depth == 0                       ? colBlocks[i] & 0xFFFF
                                         : depth <= (soils & 0xFF)         ? colBlocks[i] >> 16
                                         : depth <= ((soils >> 8) & 0xFF)  ? ((colBlocks2[i] >> 16) ? rowBand : colBlocks2[i] & 0xFFFF)
                                                                : pal.stone);
            } else if (y >= colHellY[i]) {
                zone = 1;
                m = y < colHellY[i] + 3 ? pal.obsidian : pal.deepstone; // crust over hell
            } else {
                zone = 2;
                m = intoCircle >= colFloor[i] ? pal.obsidian : hellRock;
            }

            // Carving: worm tunnels anywhere, caverns below the soil fade.
            const f32 a = lerpY(a0, a1, i), b = lerpY(b0, b1, i);
            bool open = a * a + b * b < tunnelR2[zone] && !(zone == 0 && (colSoils[i] >> 16) != 0 && depth < kSoilFade);
            if (!open && depth > 2 && !(zone == 0 && (colSoils[i] >> 16) != 0 && depth < kSoilFade)) {
                if (zone == 2) {
                    open = depth >= kSoilFade && lerpY(h0, h1, i) > hellThr;
                } else {
                    // Caverns fade in over the top kSoilFade metres so hills are not hollow shells.
                    const f32 fade = depth >= kSoilFade ? 0.0f : static_cast<f32>(kSoilFade - depth) * 0.06f;
                    open = lerpY(c0, c1, i) > cheeseThr[zone] + fade;
                }
            }
            if (open && zone == 2 && intoCircle >= colLava[i] && colDry[i])
                open = false; // a dry shaft's pillar through the lava sea
            if (open)
                m = zone == 2 && intoCircle >= colLava[i] ? pal.lava : kAir;
            row[i] = m;
        }
    }

    detail::placeOres(out, coord, m_seed.value, P, pal);
    detail::placeWaterFeatures(out, coord, *this, pal, detail::Columns{colH.data(), jitterN.data()});

    ChunkData c;
    c.copyFrom(out);
    return finish(std::move(c));
}

std::string_view toString(Stratum s) {
    switch (s) {
    case Stratum::Sky: return "sky";
    case Stratum::Surface: return "surface";
    case Stratum::Stone: return "stone";
    case Stratum::Deep: return "deep";
    case Stratum::Hell: return "hell";
    }
    return "?";
}

} // namespace dc::worldgen
