#pragma once
// Renderer (frozen interface). Vulkan 1.3 in WS1; the WS0 build is a null
// renderer that accepts every call and draws nothing.
//
// Chunk meshes live in one GPU arena shared by every view. Each frame the
// renderer culls (frustum, and occlusion underground) per view on the GPU and
// draws each view with one multi-draw-indirect call.

#include <array>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

#include "dc/core/types.hpp"
#include "dc/meshing/mesh.hpp"
#include "dc/render/entity.hpp"
#include "dc/render/model.hpp"
#include "dc/platform/window.hpp"
#include "dc/render/ui.hpp"
#include "dc/render/view.hpp"
#include "dc/world/coords.hpp"

namespace dc::render {

struct RendererDesc {
    bool validation = false;          // Vulkan validation layers (debug builds)
    bool vsync = true;
    u32 framesInFlight = 2;
    u64 meshArenaBytes = 512ull << 20; // GPU memory for chunk vertices
    u32 maxChunks = 65536;
    u32 maxEntityBoxes = 16384;        // per frame, all views share them
    u32 maxModelInstances = 1024;      // per frame, all views share them
};

// Biome colours for tinted block layers (grass, leaves, water). The fragment
// shader evaluates the world's climate field per texel (the same pure
// function as dc::worldgen::sampleClimate, see shaders/climate.glsl) and
// multiplies each tinted layer's default tint by a colour looked up from these
// tables over temperature (columns, cold to hot) and humidity (rows, dry to
// wet). 1.0 leaves the pack's default; the tables' centre is the meadow.
// Translucent tinted layers (water) use `water`, other tinted layers `plants`.
// Disabled (the default) = the pack's default tints everywhere.
struct ClimateTint {
    bool enabled = false;
    std::array<u32, 5> seeds{};    // temperature, humidity, variety, mountains, warp
    std::array<f32, 5> cellSize{}; // metres per lowest-octave cell, same order
    f32 warp = 0.0f;
    f32 spawnRadius = 0.0f;
    std::array<vec3, 25> plants{};  // 5x5 multipliers, index = humidity * 5 + temperature
    std::array<vec3, 25> water{};
    // 0..1: how much the "water_lagoon" layer replaces "water" (tropical seas).
    // Ignored when the texture pack has no water_lagoon layer.
    std::array<f32, 25> lagoon{};
};

struct RenderStats {
    u32 chunksResident = 0;
    u32 chunksDrawn = 0;      // summed over views
    u64 quadsDrawn = 0;
    u32 entityBoxes = 0;      // boxes drawn per view last frame
    u32 modelInstances = 0;   // model instances submitted last frame (before per-view hiding)
    u64 meshArenaUsed = 0;
    f32 gpuFrameMs = 0.0f;
    f32 cpuFrameMs = 0.0f;
};

class Renderer : NonCopyable {
public:
    // Returns a null renderer if Vulkan is unavailable, the window is headless,
    // or the build has DC_WITH_VULKAN off.
    static std::unique_ptr<Renderer> create(platform::Window& window, const RendererDesc& desc = {});
    virtual ~Renderer() = default;

    // Loads "<dir>/<name>.png" for each name, in order, into the block texture
    // array (layer i = TextureId i). Pass BlockRegistry::textureNames().
    // Missing files get a magenta checkerboard.
    virtual bool loadBlockTextures(std::span<const std::string> names, const std::filesystem::path& dir) = 0;

    // Uploads or replaces a chunk mesh. An empty mesh removes the chunk.
    virtual void upload(world::ChunkCoord coord, const meshing::MeshData& mesh) = 0;
    virtual void remove(world::ChunkCoord coord) = 0;

    // Boxes to draw in every view on the next render() (creatures, other
    // players). Copied; call once per frame before render(). Boxes beyond the
    // renderer's capacity (RendererDesc::maxEntityBoxes) are dropped.
    virtual void setEntityBoxes(std::span<const EntityBox> boxes) = 0;

    // Uploads a textured model (dc/render/model.hpp) and returns its id, or
    // kNoModel on failure. The mesh data is copied. Models live as long as
    // the renderer.
    virtual ModelId addModel(const ModelMesh& mesh) = 0;

    // Model instances to draw in every view (minus each instance's
    // hiddenInViews) on the next render(). Copied; call once per frame before
    // render(). Unknown model ids are skipped; instances beyond
    // RendererDesc::maxModelInstances are dropped.
    virtual void setModelInstances(std::span<const ModelInstance> instances) = 0;

    // Biome colouring of tinted block layers (see ClimateTint). Takes effect
    // on the next render(); call when joining a world.
    virtual void setClimateTint(const ClimateTint& tint) = 0;

    // Game UI for the next render() (dc/render/ui.hpp). Copied; call once per
    // frame before render(), with an empty span to clear. Renderers without a
    // UI pass (the null renderer) ignore them.
    virtual void setUiQuads(std::span<const UiQuad> quads) { (void)quads; }
    virtual void setWorldQuads(std::span<const WorldQuad> quads) { (void)quads; }

    // Draws every view into its viewport and presents.
    virtual void render(std::span<const View> views) = 0;

    // Call when the window reports a resize.
    virtual void resize(u32 width, u32 height) = 0;

    virtual RenderStats stats() const = 0;
    virtual bool isNull() const = 0;
};

} // namespace dc::render
