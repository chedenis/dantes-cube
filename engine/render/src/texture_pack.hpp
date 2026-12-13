#pragma once
// Packed block textures (DCTA v1/v2, written by tools/texgen/pack_block_textures.py;
// format in docs/textures.md) and the per-layer metadata the chunk shader uses:
// tint, tint mask, cutout, rotation and weighted per-voxel variants.

#include <array>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::render {

enum TextureLayerFlags : u8 {
    kLayerTinted = 1,
    kLayerTintMask = 2, // alpha is the tint amount; the texel is opaque
    kLayerCutout = 4,   // discard alpha < 0.5
    kLayerRotate = 8,   // may rotate by quarter turns per voxel
};

struct TextureLayerInfo {
    u8 flags = 0;
    u8 tint = 0;
    u8 variantCount = 0;
    u32 firstVariant = 0;
};

struct TextureTint {
    u8 r = 153, g = 153, b = 153, mid = 153;
};

struct TextureVariant {
    u16 layer = 0;
    u16 weight = 1;
};

struct TexturePack {
    u32 width = 0, height = 0, mipCount = 0;
    std::vector<std::string> stems;               // one per layer
    std::vector<TextureLayerInfo> layers;         // v1 files: all zero
    std::vector<TextureTint> tints;
    std::vector<TextureVariant> variants;
    std::vector<u8> pixels;                       // RGBA8 sRGB, mips largest first, each mip all layers

    u32 layerCount() const { return static_cast<u32>(stems.size()); }
};

std::optional<TexturePack> parseDcta(std::span<const u8> bytes);
std::optional<TexturePack> readDcta(const std::filesystem::path& path);
std::vector<u8> writeDcta(const TexturePack& pack); // v2; tests and tools

// Reorders a pack so layer i is names[i] (the block registry's texture ids),
// with the pack's other layers (variants, unused textures) after them; variant
// indices are remapped. nullopt when a name is missing from the pack.
std::optional<TexturePack> reorderPack(const TexturePack& pack, std::span<const std::string> names);

// GPU tables (std430). Mirrors `TextureMeta` / `TextureVariants` in shaders/chunk.frag.
inline constexpr u32 kMaxTints = 16;
// Climate field and biome colour tables (Renderer::setClimateTint); mirrors
// ClimateGpu in shaders/climate.glsl.
struct GpuClimate {
    glm::uvec4 seedsA{0};  // temperature, humidity, variety, mountains
    glm::uvec4 seedsB{0};  // x = warp seed, y = enabled, z/w = water / water_lagoon layer + 1 (0 = none)
    vec4 cellA{1.0f};
    vec4 cellB{1.0f, 0.0f, 0.0f, 0.0f}; // warp cell, warp amplitude, spawn radius
    std::array<vec4, 25> plants{};
    std::array<vec4, 25> water{};  // rgb = multiplier, a = lagoon weight
};
static_assert(sizeof(GpuClimate) == 4 * 16 + 50 * 16);

struct GpuTextureMeta {
    std::array<vec4, kMaxTints> tints{};  // linear rgb multiplier (tint / mid), w unused
    GpuClimate climate;                   // set by setClimateTint; disabled by default
    std::vector<glm::uvec4> layers;       // x = flags | tint << 8, y = first variant, z = count, w = total weight
    std::vector<glm::uvec2> variants;     // x = layer, y = weight (at least one entry, for the descriptor)
};

// Metadata for `layerCount` layers; layers beyond the pack (or with no pack) have no flags.
GpuTextureMeta buildTextureMeta(const TexturePack* pack, u32 layerCount);

// The GPU form of a ClimateTint (colours to linear multipliers).
struct ClimateTint;
// `waterLayers` = layer indices of "water" and "water_lagoon" + 1 (0 = absent).
GpuClimate gpuClimate(const ClimateTint& tint, glm::uvec2 waterLayers = glm::uvec2(0));
// waterLayers for gpuClimate, found by stem.
glm::uvec2 waterLayersOf(const TexturePack* pack);

} // namespace dc::render
