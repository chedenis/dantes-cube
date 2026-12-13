#pragma once
// Renderer internals shared by the backends, the render demo, tests and
// benchmarks. Not a public header: nothing outside the render workstream
// should include it. Features here that gameplay code needs (debug lines,
// for example) get promoted to dc/render/renderer.hpp in a header PR.

#include <array>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

#include "atmosphere.hpp"
#include "dc/render/renderer.hpp"

namespace dc::render {

// Per-view culling results of the last completed frame.
struct ViewCullStats {
    u32 frustumPassed = 0; // chunks inside the frustum and view distance
    u32 drawnEarly = 0;    // visible last frame, drawn before the HiZ
    u32 drawnLate = 0;     // newly visible, drawn after the HiZ test
    u32 occluded = 0;      // in the frustum but hidden behind the HiZ
    u32 quads = 0;
    u32 drawOverflow = 0;  // chunks dropped because the draw list was full
};

struct CullStats {
    u32 viewCount = 0;
    std::array<ViewCullStats, 4> views{};
};

class RendererInternal : public Renderer {
public:
    // Debug lines (world space, RGBA8 colour 0xAABBGGRR) for the next frame only.
    virtual void debugLine(vec3 a, vec3 b, u32 rgba) = 0;
    void debugBox(vec3 bmin, vec3 bmax, u32 rgba);

    virtual void setOcclusionCulling(bool enabled) = 0;
    virtual void setDebugChunkBounds(bool enabled) = 0;

    // Replaces the depth-band table (sorted by descending y, non-empty).
    // Default: defaultDepthBands().
    virtual void setDepthBands(std::span<const AtmosphereBand> bands) = 0;

    // Waits for the GPU and copies the last rendered image (RGBA8, sRGB,
    // top row first). Offscreen renderers only; returns false otherwise.
    virtual bool readback(std::vector<u8>& rgba, uvec2& size) = 0;

    // Waits for the GPU so stats() and cullStats() describe the last frame.
    virtual void waitIdle() = 0;
    virtual CullStats cullStats() const = 0;

    // Validation-layer errors and warnings seen so far (0 if validation is off).
    virtual u32 validationMessageCount() const = 0;
};

struct OffscreenDesc {
    u32 width = 1280;
    u32 height = 720;
    RendererDesc renderer;
};

// A Vulkan renderer that draws into an offscreen image instead of a window
// (tests, benchmarks, screenshots, CI). nullptr when Vulkan is unavailable.
std::unique_ptr<RendererInternal> createOffscreenRenderer(const OffscreenDesc& desc);

// Writes an RGBA8 image as PNG. Returns false on failure or in builds without Vulkan.
bool writePng(const std::filesystem::path& path, u32 width, u32 height, std::span<const u8> rgba);

// Gives see-through texels (alpha < 128) of an RGBA8 image a dark shade of
// the image's mean opaque colour, keeping their alpha. The opaque pass ignores
// alpha, so leaf holes would otherwise show the PNG's stored RGB (usually
// black); the cutout pass still discards them.
void fillSeeThroughTexels(std::span<u8> rgba);

// Null renderer used when Vulkan is unavailable.
std::unique_ptr<Renderer> createNullRenderer();

#if defined(DC_WITH_VULKAN)
std::unique_ptr<RendererInternal> createVulkanWindowRenderer(platform::Window& window, const RendererDesc& desc);
std::unique_ptr<RendererInternal> createVulkanOffscreenRenderer(const OffscreenDesc& desc);
#endif

} // namespace dc::render
