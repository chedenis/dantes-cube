// Surface biomes: the climate field, how it shapes the terrain, and how a
// column's climate and height pick its biome. See docs/biomes.md.
//
// The climate field is value noise over an integer hash, written so that
// engine/render/shaders/climate.glsl can repeat it line for line (the
// renderer colours grass, leaves and water from it). Generation samples the
// field on an 8 m lattice and interpolates, so climateAt() and generate()
// agree exactly and generate() stays cheap.

#include "biome_internal.hpp"

#include <cmath>
#include <cstring>

#include "noise.hpp"

namespace dc::worldgen {

namespace detail {

namespace {

u32 hash2(i32 x, i32 z, u32 seed) {
    u32 h = static_cast<u32>(x) * 0x8da6b343u ^ static_cast<u32>(z) * 0xcb1ab31fu ^ seed * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// Lattice value in [-1, 1).
f32 lattice(i32 x, i32 z, u32 seed) {
    return static_cast<f32>(hash2(x, z, seed) >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

f32 smooth01(f32 t) { return t * t * (3.0f - 2.0f * t); }

// Smoothly interpolated value noise, one octave, about -1..1.
f32 valueNoise(f32 x, f32 z, u32 seed) {
    const i32 xi = floorToInt(x), zi = floorToInt(z);
    const f32 fx = smooth01(x - static_cast<f32>(xi)), fz = smooth01(z - static_cast<f32>(zi));
    const f32 a = lattice(xi, zi, seed), b = lattice(xi + 1, zi, seed);
    const f32 c = lattice(xi, zi + 1, seed), d = lattice(xi + 1, zi + 1, seed);
    const f32 ab = a + (b - a) * fx, cd = c + (d - c) * fx;
    return ab + (cd - ab) * fz;
}

// Three octaves; the result spreads about +-0.5 (value noise bunches at 0).
f32 fbm(f32 x, f32 z, u32 seed, f32 cell) {
    const f32 inv = 1.0f / cell;
    return 0.60f * valueNoise(x * inv, z * inv, seed) + 0.28f * valueNoise(x * inv * 2.3f, z * inv * 2.3f, seed + 1u) +
           0.12f * valueNoise(x * inv * 5.1f, z * inv * 5.1f, seed + 2u);
}

f32 clamp1(f32 v) { return std::clamp(v, -1.0f, 1.0f); }

} // namespace

f32 smoothstep(f32 e0, f32 e1, f32 x) {
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

ClimateField makeClimateField(u64 worldSeed, const GeneratorParams& p) {
    ClimateField f;
    for (u32 i = 0; i < 5; ++i)
        f.seeds[i] = static_cast<u32>(hashCombine(worldSeed, 0xB10E0000ull + i));
    const f32 s = std::max(0.05f, p.biomeScale);
    f.cellSize = {1100.0f * s, 800.0f * s, 340.0f * s, 1400.0f * s, 260.0f * s};
    f.warp = 90.0f * s;
    f.spawnRadius = static_cast<f32>(std::max(0, p.spawnMeadowRadius));
    return f;
}

// Terrain shaping by climate: mountain ranges, swamp flats, badland mesas.
i32 shapeHeight(i32 h, const Climate& c, const GeneratorParams& p) {
    const i32 sea = p.seaLevel;
    const f32 m = c.mountains;
    if (m > 0.0f)
        h += floorToInt(m * m * static_cast<f32>(p.mountainHeight));
    const f32 temperate = 1.0f - smoothstep(0.30f, 0.45f, std::abs(c.temperature));
    const f32 swamp = smoothstep(0.42f, 0.62f, c.humidity) * temperate * (1.0f - m);
    if (swamp > 0.0f)
        h = sea + floorToInt(static_cast<f32>(h - sea) * (1.0f - 0.85f * swamp));
    const f32 mesa = badlandsWeight(c);
    if (mesa > 0.0f) {
        h += floorToInt(mesa * 14.0f);
        if (mesa > 0.5f && h > sea + 2)
            h = sea + 2 + floorDivI(h - sea - 2, 7) * 7; // flat-topped steps
    }
    return h;
}

f32 badlandsWeight(const Climate& c) {
    return smoothstep(0.38f, 0.55f, c.temperature) * (1.0f - smoothstep(-0.50f, -0.30f, c.humidity)) *
           smoothstep(0.05f, 0.30f, c.variety);
}

i32 maxShapedRise(const GeneratorParams& p) { return std::max(0, p.mountainHeight) + 14; }

Biome classifyLand(const Climate& c, i32 h, const GeneratorParams& p) {
    const f32 t = c.temperature, w = c.humidity, v = c.variety;
    const i32 snowLine = p.seaLevel + 44 + floorToInt(t * 16.0f);
    if (h >= snowLine)
        return Biome::SnowyPeaks;
    if (t < -0.50f)
        return Biome::SnowyPlains;
    if (t < -0.22f)
        return Biome::Taiga;
    if (t > 0.42f) {
        if (w < -0.30f)
            return badlandsWeight(c) > 0.3f ? Biome::Badlands : Biome::Desert;
        if (w < 0.20f)
            return Biome::Savanna;
        return Biome::Jungle;
    }
    if (w > 0.55f)
        return Biome::Swamp;
    if (w > 0.22f)
        return v > 0.30f ? Biome::DarkForest : t < -0.02f ? Biome::BirchForest : Biome::Forest;
    if (w > -0.08f)
        return v > 0.42f ? Biome::CherryGrove : Biome::Forest;
    if (v < -0.32f)
        return Biome::FlowerField;
    if (v > 0.50f)
        return Biome::CherryGrove;
    return Biome::Meadow;
}

Biome classify(const Climate& c, i32 h, const GeneratorParams& p) {
    const i32 sea = p.seaLevel;
    const Biome land = classifyLand(c, h, p);
    if (land == Biome::Swamp && h >= sea - 3)
        return Biome::Swamp; // swamp pools and banks stay swamp
    if (h < sea - 2)
        return Biome::Ocean;
    if (h <= sea + 1)
        return land == Biome::Desert || land == Biome::Badlands || land == Biome::SnowyPlains ? land : Biome::Beach;
    return land;
}

SurfaceLayers surfaceLayers(Biome biome, const Climate& c, i32 h, f32 j, const GeneratorParams& p, const Palette& pal,
                            bool seaIsWater) {
    const i32 sea = p.seaLevel;
    // The grassland of before: grass on dirt, sand beaches, gravel/clay/sand sea floor.
    const bool underwater = h < sea && seaIsWater;
    const bool beach = h <= sea + 1 && h >= sea - 2 && j > 0.0f;
    SurfaceLayers L;
    L.top = underwater ? (j > 0.25f ? pal.gravel : j < -0.45f ? pal.clay : pal.sand) : beach ? pal.sand : pal.grass;
    L.sub = underwater || beach ? pal.sand : pal.dirt;
    L.soil = std::max(1, p.stoneDepth + floorToInt(j * 1.5f));
    L.sub2 = pal.stone;
    L.soil2 = L.soil;
    const bool dry = !underwater && !beach;
    switch (biome) {
    case Biome::Swamp:
        L.top = underwater ? (j > 0.0f ? pal.mud : pal.clay) : (j < -0.15f ? pal.mud : pal.grass);
        L.sub = underwater ? pal.mud : pal.dirt;
        break;
    case Biome::Desert:
        L.top = pal.sand;
        L.sub = pal.sand;
        L.soil += 1;
        L.sub2 = pal.sandstone;
        L.soil2 = L.soil + 5;
        break;
    case Biome::Badlands:
        L.top = pal.redSand;
        L.sub = pal.redSand;
        L.soil = 2;
        L.soil2 = 28; // terracotta bands show on every mesa cliff
        L.band = 1;
        break;
    case Biome::SnowyPeaks:
        L.top = pal.snow;
        L.sub = pal.snow;
        L.soil = j > 0.0f ? 2 : 1;
        L.soil2 = L.soil;
        break;
    case Biome::SnowyPlains:
        if (dry)
            L.top = pal.snowyGrass;
        break;
    case Biome::Taiga:
        if (dry && j > 0.30f)
            L.top = pal.podzol;
        break;
    case Biome::DarkForest:
        if (dry && j > 0.10f)
            L.top = pal.podzol;
        break;
    default: break;
    }
    // Bare rock on high mountainsides (below the snow).
    if (dry && biome != Biome::SnowyPeaks && c.mountains > 0.45f && h > sea + 28 && j > 0.05f) {
        L.top = pal.stone;
        L.sub = pal.stone;
    }
    return L;
}

} // namespace detail

using namespace detail;

std::string_view toString(Biome biome) {
    switch (biome) {
    case Biome::Ocean: return "ocean";
    case Biome::Beach: return "beach";
    case Biome::Meadow: return "meadow";
    case Biome::FlowerField: return "flower_field";
    case Biome::Forest: return "forest";
    case Biome::BirchForest: return "birch_forest";
    case Biome::DarkForest: return "dark_forest";
    case Biome::CherryGrove: return "cherry_grove";
    case Biome::Taiga: return "taiga";
    case Biome::SnowyPlains: return "snowy_plains";
    case Biome::SnowyPeaks: return "snowy_peaks";
    case Biome::Desert: return "desert";
    case Biome::Badlands: return "badlands";
    case Biome::Savanna: return "savanna";
    case Biome::Jungle: return "jungle";
    case Biome::Swamp: return "swamp";
    case Biome::Count: break;
    }
    return "?";
}

Climate sampleClimate(const ClimateField& f, f32 x, f32 z) {
    // Domain warp: wobbly, organic borders instead of noise-cell blobs.
    const f32 wx = x + f.warp * valueNoise(x / f.cellSize[4], z / f.cellSize[4], f.seeds[4]);
    const f32 wz = z + f.warp * valueNoise(x / f.cellSize[4] + 17.31f, z / f.cellSize[4] - 9.73f, f.seeds[4] + 7u);
    Climate c;
    c.temperature = clamp1(1.7f * fbm(wx, wz, f.seeds[0], f.cellSize[0]));
    c.humidity = clamp1(1.7f * fbm(wx, wz, f.seeds[1], f.cellSize[1]));
    c.variety = clamp1(1.7f * fbm(wx, wz, f.seeds[2], f.cellSize[2]));
    c.mountains = smoothstep(0.12f, 0.55f, fbm(wx, wz, f.seeds[3], f.cellSize[3]));
    // Around the origin (home town, spawn) the climate fades to a temperate meadow.
    if (f.spawnRadius > 0.0f) {
        const f32 d = std::sqrt(x * x + z * z);
        const f32 keep = smoothstep(0.5f * f.spawnRadius, f.spawnRadius, d);
        c.temperature = c.temperature * keep + 0.05f * (1.0f - keep);
        c.humidity = c.humidity * keep - 0.15f * (1.0f - keep);
        c.variety *= keep;
        c.mountains *= keep;
    }
    return c;
}

BiomeColors biomeColors(Biome biome) {
    // grass, foliage, water (RGB8). Meadow is the texture pack's default look.
    // Water (Ches, 2026-12-13): the Storybook cobalt (fluids option D) almost
    // everywhere, the Lagoon turquoise (option C) in hot, tropical climates.
    switch (biome) {
    case Biome::Ocean: return {0x74a83e, 0x5f9a36, 0x2458ab};
    case Biome::Beach: return {0x7fb045, 0x669e38, 0x2a62b5};
    case Biome::Meadow: return {0x74a83e, 0x5f9a36, 0x2458ab};
    case Biome::FlowerField: return {0x7cb848, 0x66a23a, 0x2458ab};
    case Biome::Forest: return {0x5f9a36, 0x4e8a2c, 0x22529f};
    case Biome::BirchForest: return {0x76a84a, 0x6a9e40, 0x2458ab};
    case Biome::DarkForest: return {0x4c7c2c, 0x3c6c24, 0x1f4a8e};
    case Biome::CherryGrove: return {0x88b85a, 0x78aa4a, 0x2a62b5};
    case Biome::Taiga: return {0x6a9a5c, 0x5a8a52, 0x204c98};
    case Biome::SnowyPlains: return {0x80a490, 0x6e9484, 0x2a5aa6};
    case Biome::SnowyPeaks: return {0x88a898, 0x76988a, 0x2e62ae};
    case Biome::Desert: return {0xb0b05a, 0xa0a04e, 0x2a93a7};
    case Biome::Badlands: return {0xa89a5a, 0x98924e, 0x2c8ea0};
    case Biome::Savanna: return {0xb0b048, 0x98a03c, 0x2a90a6};
    case Biome::Jungle: return {0x4fae2e, 0x3fa024, 0x2a93a7};
    case Biome::Swamp: return {0x6a7a3a, 0x5a6a30, 0x3a5a48};
    case Biome::Count: break;
    }
    return {0x74a83e, 0x5f9a36, 0x2458ab};
}

ClimateField climateFieldFor(Seed seed, const GeneratorParams& params) { return makeClimateField(seed.value, params); }

// ---- Generator -------------------------------------------------------------

i32 Generator::maxSurfaceHeight() const {
    return m_params.seaLevel + m_params.surfaceAmplitude + (m_params.biomes ? maxShapedRise(m_params) : 0);
}

Climate Generator::climateAt(i32 x, i32 z) const {
    if (!m_params.biomes)
        return {};
    // Same lattice and interpolation as generate() (ClimateLattice).
    const i32 x0 = floorDivI(x, kClimateStep) * kClimateStep, z0 = floorDivI(z, kClimateStep) * kClimateStep;
    const Climate c00 = cachedClimate(m_climate, x0, z0);
    const Climate c10 = cachedClimate(m_climate, x0 + kClimateStep, z0);
    const Climate c01 = cachedClimate(m_climate, x0, z0 + kClimateStep);
    const Climate c11 = cachedClimate(m_climate, x0 + kClimateStep, z0 + kClimateStep);
    return lerpClimate(c00, c10, c01, c11, x - x0, z - z0);
}

Biome Generator::biomeAt(i32 x, i32 z) const { return biomeAt(x, z, surfaceHeight(x, z)); }

Biome Generator::biomeAt(i32 x, i32 z, i32 surfaceY) const {
    if (!m_params.biomes) {
        if (surfaceY < m_params.seaLevel - 2)
            return Biome::Ocean;
        return surfaceY <= m_params.seaLevel + 1 ? Biome::Beach : Biome::Meadow;
    }
    return classify(climateAt(x, z), surfaceY, m_params);
}

namespace detail {

Climate cachedClimate(const ClimateField& f, i32 x, i32 z) {
    // Direct-mapped per-thread cache: surfaceHeight() is called a lot by
    // feature passes, and every call needs four lattice samples.
    struct Entry {
        u64 key;
        i32 x, z;
        bool valid;
        Climate c;
    };
    static thread_local std::array<Entry, 1024> cache{};
    const u32 slot = (static_cast<u32>(x / kClimateStep) * 31u + static_cast<u32>(z / kClimateStep) * 17u) & 1023u;
    Entry& e = cache[slot];
    // Key: the field's first seed, scale and spawn radius (everything a field is made from).
    u32 scale = 0, radius = 0;
    std::memcpy(&scale, &f.cellSize[0], 4);
    std::memcpy(&radius, &f.spawnRadius, 4);
    const u64 key = hashCombine(hashCombine(f.seeds[0], scale), radius);
    if (!e.valid || e.key != key || e.x != x || e.z != z)
        e = Entry{key, x, z, true, sampleClimate(f, static_cast<f32>(x), static_cast<f32>(z))};
    return e.c;
}

Climate lerpClimate(const Climate& c00, const Climate& c10, const Climate& c01, const Climate& c11, i32 dx, i32 dz) {
    const f32 tx = static_cast<f32>(dx) * (1.0f / kClimateStep), tz = static_cast<f32>(dz) * (1.0f / kClimateStep);
    auto l = [&](f32 a, f32 b, f32 c, f32 d) {
        const f32 ab = a + (b - a) * tx, cd = c + (d - c) * tx;
        return ab + (cd - ab) * tz;
    };
    return Climate{l(c00.temperature, c10.temperature, c01.temperature, c11.temperature),
                   l(c00.humidity, c10.humidity, c01.humidity, c11.humidity),
                   l(c00.variety, c10.variety, c01.variety, c11.variety),
                   l(c00.mountains, c10.mountains, c01.mountains, c11.mountains)};
}

} // namespace detail

} // namespace dc::worldgen
