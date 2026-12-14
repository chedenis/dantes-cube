#pragma once
// View maths shared by the CPU and the culling/vertex shaders.
//
// Rendering is camera-relative so precision does not degrade deep in the
// world: chunk origins are integers, the camera is split into an integer
// voxel and a fraction, and the view matrix used on the GPU is rotation only.
// The culling shader (shaders/cull.comp) mirrors the functions here; the unit
// tests check the CPU versions and the GPU tests check they agree.

#include <array>

#include "dc/core/types.hpp"
#include "dc/render/view.hpp"
#include "dc/world/coords.hpp"

namespace dc::render {

inline constexpr u32 kMaxViews = 4;

// std140/std430 compatible (vec4-aligned). Mirrors `struct ViewData` in shaders/common.glsl.
struct GpuView {
    mat4 viewProj{1.0f};            // camera-relative: proj * rotation(view)
    std::array<vec4, 6> frustum{};  // camera-relative planes, xyz = inward normal, w = distance
    glm::ivec4 camVoxel{0};             // xyz = floor(camera position), w = view index
    vec4 camFrac{0.0f};             // xyz = camera - camVoxel, w = view distance (metres)
    vec4 viewportPx{0.0f};          // x, y, width, height in target pixels
    vec4 hiz{0.0f};                 // x, y = HiZ mip 0 size; z = mip count; w = 1 if reverse-Z
    // Atmosphere (see atmosphere.hpp), resolved for this camera's depth.
    mat4 invViewProj{1.0f};         // inverse of viewProj (sky directions)
    vec4 skyZenith{0.0f};           // rgb, w = sun disk brightness
    vec4 skyHorizon{0.0f};          // rgb, w = sky visibility
    vec4 sunDir{0.0f};              // xyz towards the sun, w = daylight (sky light scale)
    vec4 sunColor{0.0f};            // rgb, w = vignette
    vec4 ambient{0.0f};             // rgb, w = exposure
    vec4 blockLight{0.0f};          // rgb, w = saturation
    vec4 fogColor{0.0f};            // rgb, w = fog density per metre
    vec4 grade{0.0f};               // rgb = tint, w = contrast
    vec4 fogParams{0.0f};           // x = fog start (fraction of view distance)
    vec4 medium{0.0f};              // under water / in lava: rgb, w = full-fog distance (0 = off)
};
static_assert(sizeof(GpuView) == 64 + 96 + 16 * 4 + 64 + 16 * 10, "GpuView layout must match the shaders");

struct AtmosphereBand;
// Writes the atmosphere fields of a GPU view.
void applyAtmosphere(GpuView& g, const AtmosphereBand& a, vec3 sunDir);
// Same with the fixed afternoon sun.
void applyAtmosphere(GpuView& g, const AtmosphereBand& a);

// True when depth decreases with distance (reverse-Z projection).
bool isReverseZ(const mat4& proj);

// Builds the GPU view. targetSize is the swapchain/offscreen extent in pixels.
GpuView makeGpuView(const View& view, u32 index, uvec2 targetSize);

// Pixel rectangle of a normalised viewport, clamped to the target (at least 1x1).
struct PixelRect {
    i32 x = 0, y = 0;
    u32 width = 1, height = 1;
};
PixelRect viewportPixels(const Viewport& vp, uvec2 targetSize);

// Normalised inward frustum planes of a clip matrix (Vulkan depth 0..1).
std::array<vec4, 6> extractFrustum(const mat4& clip);

// AABB (camera-relative) against the frustum planes.
bool aabbInFrustum(const std::array<vec4, 6>& planes, vec3 bmin, vec3 bmax);

// Chunk-relative min corner = vec3(chunkOrigin - camVoxel) - camFrac.
vec3 chunkRelativeMin(world::ChunkCoord c, const GpuView& v);

// Bit f set when face group f (dc::world::Face order) of a chunk whose
// camera-relative min corner is relMin can face the camera.
u32 visibleFaceMask(vec3 relMin);

// Full CPU reference of the per-chunk frustum + distance test the GPU runs.
bool chunkPassesFrustum(world::ChunkCoord c, const GpuView& v);

} // namespace dc::render
