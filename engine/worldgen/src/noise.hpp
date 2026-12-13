#pragma once
// Private: the FastNoise2 node trees behind Generator::m_noise. Node trees are
// seed independent; each field gets its own seed at sample time.

#include <algorithm>
#include <cmath>

#include <FastNoise/FastNoise.h>

#include "internal.hpp"

namespace dc::worldgen {

struct Generator::Noise {
    explicit Noise(u64 worldSeed);

    FastNoise::SmartNode<> height;  // 2D, surface hills
    FastNoise::SmartNode<> jitter;  // 2D, wobbles strata boundaries and soil depth
    FastNoise::SmartNode<> cheese;  // 3D, large caverns in stone and deep strata
    FastNoise::SmartNode<> tunnel;  // 3D, sampled twice: worm tunnels where both are near 0
    FastNoise::SmartNode<> hell;    // 3D, vast hell caverns

    int heightSeed, jitterSeed, cheeseSeed, tunnelSeedA, tunnelSeedB, hellSeed;
};

// floor() to int without a libm call (GCC at -O2 without SSE4.1 calls floorf,
// which keeps the per-column loop scalar). Exact for |v| < 2^31.
inline i32 floorToInt(f32 v) {
    const i32 i = static_cast<i32>(v);
    return i - (v < static_cast<f32>(i) ? 1 : 0);
}

// Surface height from a raw height-noise sample (shared by generate() and surfaceHeight()).
inline i32 surfaceFromNoise(f32 n, const GeneratorParams& p) {
    // Soft clamp into (-1, 1): broad hills, no flat-topped plateaus.
    const f32 k = n * 0.9f;
    const f32 t = k / std::sqrt(1.0f + k * k);
    return p.seaLevel + floorToInt(t * static_cast<f32>(p.surfaceAmplitude));
}

} // namespace dc::worldgen
