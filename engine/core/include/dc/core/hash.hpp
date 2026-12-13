#pragma once
// Small deterministic hashes. Worldgen relies on these being identical on every
// platform and compiler, so never replace them with std::hash.

#include "dc/core/types.hpp"

namespace dc {

// SplitMix64 finaliser: good avalanche, used for seeds and coordinate hashing.
constexpr u64 mix64(u64 x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

constexpr u64 hashCombine(u64 seed, u64 value) { return mix64(seed ^ (value + 0x9E3779B97F4A7C15ull + (seed << 6) + (seed >> 2))); }

constexpr u64 hashIvec3(i32 x, i32 y, i32 z) {
    u64 h = mix64(static_cast<u64>(static_cast<u32>(x)));
    h = hashCombine(h, static_cast<u64>(static_cast<u32>(y)));
    return hashCombine(h, static_cast<u64>(static_cast<u32>(z)));
}

} // namespace dc
