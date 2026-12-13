#pragma once
// Private to dc::worldgen: climate lattice, terrain shaping and biome choice,
// shared by biome.cpp and generator.cpp.

#include <algorithm>

#include "internal.hpp"

namespace dc::worldgen::detail {

// The climate field is sampled every kClimateStep metres and interpolated.
inline constexpr i32 kClimateStep = 8;

inline i32 floorDivI(i32 a, i32 b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0)) ? 1 : 0); }

f32 smoothstep(f32 e0, f32 e1, f32 x);

ClimateField makeClimateField(u64 worldSeed, const GeneratorParams& params);

// Lattice sample (x, z multiples of kClimateStep), cached per thread.
Climate cachedClimate(const ClimateField& field, i32 x, i32 z);

// Bilinear interpolation between four lattice samples; dx, dz in 0..kClimateStep.
Climate lerpClimate(const Climate& c00, const Climate& c10, const Climate& c01, const Climate& c11, i32 dx, i32 dz);

// Mountains, swamp flats and badland mesas applied to a raw hill height.
i32 shapeHeight(i32 height, const Climate& c, const GeneratorParams& params);

// How far shapeHeight() can raise a column above the hills.
i32 maxShapedRise(const GeneratorParams& params);

// 0..1: how much a climate is badlands (hot, very dry, high variety).
f32 badlandsWeight(const Climate& c);

// Biome from climate and surface height; classifyLand ignores the sea.
Biome classifyLand(const Climate& c, i32 height, const GeneratorParams& params);
Biome classify(const Climate& c, i32 height, const GeneratorParams& params);

// What a column is made of from the top down: `top` at the surface, `sub`
// for `soil` metres under it, `sub2` (or the row's mesa band when `band`)
// down to `soil2` metres, then stone.
struct SurfaceLayers {
    i32 top = 0, sub = 0, sub2 = 0;
    i32 soil = 1, soil2 = 1;
    i32 band = 0;
};

// `jitter` is the column's boundary jitter noise (about -1..1); `sea` says
// whether the sea is water (else open space below sea level is air).
SurfaceLayers surfaceLayers(Biome biome, const Climate& c, i32 height, f32 jitter, const GeneratorParams& params,
                            const Palette& pal, bool sea);

// Terracotta colour (index into Palette::terracotta) of a mesa band at height y.
inline usize mesaBand(i32 y) {
    static constexpr u8 kBands[11] = {0, 1, 0, 2, 1, 3, 0, 0, 1, 2, 0};
    const i32 m = y % 11;
    return kBands[m < 0 ? m + 11 : m];
}

} // namespace dc::worldgen::detail
