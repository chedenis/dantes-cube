#pragma once
// Vulkan 1.3 renderer (WS1).
//
// Frame outline (per frame, all on one graphics queue):
//   1. uploads: staged chunk vertices -> mesh arena, dirty chunk-table entries
//   2. clear colour + depth of the whole target
//   3. per view: cull (early) -> draw -> build HiZ -> cull (late) -> draw
//      (one vkCmdDrawIndexedIndirectCount per phase; draws come from the GPU)
//   4. per view: fluid surfaces (CPU-culled, back to front, blended), then
//      world quads (item pickups, cracks), debug lines, crosshair, highlight box
//   5. game UI quads over the whole target (dc/render/ui.hpp)
//   6. copy counters for stats, present (window) or keep (offscreen)

#include <array>
#include <memory>
#include <vector>

#include "chunk_table.hpp"
#include "render_internal.hpp"
#include "texture_pack.hpp"
#include "view_math.hpp"
#include "vk_device.hpp"

namespace dc::render::vk {
using glm::ivec4;
using glm::uvec4;

struct GpuChunk {
    ivec4 origin{0}; // xyz voxels, w = 1 when resident
    uvec4 a{0};      // x = first quad, yzw = quads of faces 0..2
    uvec4 b{0};      // xyz = quads of faces 3..5, w = total
};
static_assert(sizeof(GpuChunk) == 48);

struct LineVertex {
    vec3 pos;
    u32 rgba;
};
static_assert(sizeof(LineVertex) == 16);

class VulkanRenderer final : public RendererInternal {
public:
    // window == nullptr renders offscreen at offscreenSize.
    static std::unique_ptr<VulkanRenderer> create(platform::Window* window, uvec2 offscreenSize,
                                                  const RendererDesc& desc);
    ~VulkanRenderer() override;

    // Renderer
    bool loadBlockTextures(std::span<const std::string> names, const std::filesystem::path& dir) override;
    void upload(world::ChunkCoord coord, const meshing::MeshData& mesh) override;
    void remove(world::ChunkCoord coord) override;
    void setEntityBoxes(std::span<const EntityBox> boxes) override;
    ModelId addModel(const ModelMesh& mesh) override;
    void setModelInstances(std::span<const ModelInstance> instances) override;
    void render(std::span<const View> views) override;
    void resize(u32 width, u32 height) override;
    RenderStats stats() const override;
    void setClimateTint(const ClimateTint& tint) override;
    bool isNull() const override { return false; }
    void setUiQuads(std::span<const UiQuad> quads) override;
    void setWorldQuads(std::span<const WorldQuad> quads) override;

    // RendererInternal
    void debugLine(vec3 a, vec3 b, u32 rgba) override;
    void setOcclusionCulling(bool enabled) override { m_occlusion = enabled; }
    void setDebugChunkBounds(bool enabled) override { m_chunkBounds = enabled; }
    void setDepthBands(std::span<const AtmosphereBand> bands) override;
    bool readback(std::vector<u8>& rgba, uvec2& size) override;
    void waitIdle() override;
    CullStats cullStats() const override { return m_cullStats; }
    u32 validationMessageCount() const override { return m_device->validationMessages(); }

private:
    static constexpr u32 kMaxLineVertices = 1u << 17;
    static constexpr u32 kQuadBytes = 4 * 8; // 4 PackedVertex
    static constexpr u32 kMaxQuadsPerDraw = world::kChunkVolume; // one face group can never exceed this
    static constexpr u32 kCountersPerView = 16;
    static constexpr u32 kMaxUiQuads = 16384;    // per frame; the quad index buffer covers kMaxQuadsPerDraw
    static constexpr u32 kMaxWorldQuads = 8192;
    static constexpr u32 kDrawCmdBytes = 20; // VkDrawIndexedIndirectCommand

    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        VkQueryPool timestamps = VK_NULL_HANDLE;
        Buffer views;    // GpuView[kMaxViews]
        Buffer staging;  // uploads
        Buffer lines;    // LineVertex[kMaxLineVertices]
        Buffer entities; // EntityBox[RendererDesc::maxEntityBoxes]
        Buffer models;   // ModelInstance[RendererDesc::maxModelInstances], sorted by model
        Buffer counters; // readback copy of the GPU counters
        Buffer ui;       // UiQuad[kMaxUiQuads]
        Buffer worldQuads; // WorldQuad[kMaxWorldQuads]
        u32 uiCount = 0;
        u32 worldQuadCount = 0;
        u32 worldQuadMultiplyCount = 0; // of them UiTexture::Multiply (second, darkening draw)
        VkDeviceSize stagingUsed = 0;
        bool submitted = false;
        bool waited = true;
        u32 viewCount = 0;
        f32 cpuMs = 0.0f;
    };

    struct HiZ {
        Image image;
        std::vector<VkImageView> mipViews;
        uvec2 size{0};
    };

    // A textured model (addModel); ids are index + 1.
    struct GpuModel {
        Buffer vertices; // ModelVertex[], storage buffer
        Buffer indices;  // u32[]
        Image texture;   // RGBA8 sRGB with mips
        u32 indexCount = 0;
        f32 footHeight = 0.0f;
    };
    struct ModelRange {
        u32 model; // index into m_models
        u32 first;
        u32 count;
    };

    struct VertexCopy {
        VkBufferCopy region;
        u32 slot;
    };

    explicit VulkanRenderer(std::unique_ptr<Device> device, const RendererDesc& desc);
    bool init(platform::Window* window, uvec2 offscreenSize);
    bool createTarget(uvec2 size);
    void destroyTarget();
    bool createPipelines();
    bool ensureHiZ(u32 view, uvec2 size);
    void destroyHiZ(HiZ& h);
    bool createDefaultTextures();
    bool createFontAtlas();
    // providedMips > 1: rgba holds that many mips (largest first, each all layers); else mips are blitted.
    bool uploadTextureArray(const std::vector<u8>& rgba, u32 width, u32 height, u32 layers, u32 providedMips = 1);
    bool uploadTextureMeta(const TexturePack* pack, u32 layers);

    Frame& currentFrame() { return m_frames[m_frameIndex]; }
    void waitForFrame(Frame& f);
    void harvest(Frame& f);
    // Reserves staging space in the current frame; flushes (stalls) when full.
    VkDeviceSize stage(const void* data, VkDeviceSize bytes);
    void flushUploads();
    void recordUploads(VkCommandBuffer cmd);
    void cancelPendingCopy(u32 slot);
    void markDirty(u32 slot);

    std::array<u32, kMaxViews + 1> m_hudRanges{}; // line vertices of each view's heads-up text
    void buildLines(std::span<const View> views, Frame& f, std::array<u32, kMaxViews + 1>& ranges);
    void recordFrame(VkCommandBuffer cmd, Frame& f, std::span<const View> views, VkImage colorImage,
                     VkImageView colorView);
    void recordCull(VkCommandBuffer cmd, Frame& f, u32 view, u32 phase);
    void recordChunkDraw(VkCommandBuffer cmd, Frame& f, u32 view, const PixelRect& rect, bool reverseZ, bool sky);
    void recordHiZ(VkCommandBuffer cmd, u32 view, const PixelRect& rect, bool reverseZ);
    void recordEntities(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ);
    void recordModels(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ);
    bool uploadModelTexture(Image& out, std::span<const u8> rgba, u32 width, u32 height);
    // Inside an active rendering pass for the view.
    void recordFluids(VkCommandBuffer cmd, Frame& f, u32 view, const View& v);
    void recordWorldQuads(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ);
    void recordUi(VkCommandBuffer cmd, Frame& f, VkImageView colorView);

    std::unique_ptr<Device> m_device;
    RendererDesc m_desc;
    ClimateTint m_climateTint;
    glm::uvec2 m_waterLayers{0}; // "water" / "water_lagoon" layer + 1 in the loaded pack
    ChunkTable m_table;
    bool m_occlusion = true;
    std::vector<AtmosphereBand> m_bands;
    bool m_chunkBounds = false;

    // Target
    bool m_offscreen = true;
    platform::Window* m_window = nullptr;
    void* m_swapchain = nullptr; // vkb::Swapchain*
    std::vector<VkImage> m_swapImages;
    std::vector<VkImageView> m_swapViews;
    std::vector<VkSemaphore> m_renderDone; // per swapchain image
    Image m_color;                         // offscreen colour target
    Image m_depth;
    VkFormat m_colorFormat = VK_FORMAT_R8G8B8A8_SRGB;
    uvec2 m_extent{0};
    bool m_needResize = false;
    bool m_hasRendered = false;
    VkImageView m_currentColorView = VK_NULL_HANDLE;

    // GPU resources
    Buffer m_arena;
    Buffer m_chunks;
    Buffer m_indices;
    Buffer m_visibility;
    Buffer m_draws;
    Buffer m_counters;
    u32 m_maxDraws = 0; // per view
    std::array<HiZ, kMaxViews> m_hiz{};
    Image m_textures;
    Buffer m_textureMeta;     // GpuTextureMeta: tints + per-layer info
    Buffer m_textureVariants; // variant table
    u32 m_textureLayers = 1;
    VkSampler m_textureSampler = VK_NULL_HANDLE;
    VkSampler m_pointSampler = VK_NULL_HANDLE;
    Image m_font; // UI font atlas, white glyphs with alpha

    VkDescriptorSetLayout m_chunkLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_cullLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_hizLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_lineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_entityLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_modelLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_uiLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_worldQuadLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_chunkPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_cullPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_hizPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_linePipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_entityPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_modelPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_uiPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_worldQuadPipeLayout = VK_NULL_HANDLE;
    VkPipeline m_chunkPipe = VK_NULL_HANDLE;
    VkPipeline m_fluidPipe = VK_NULL_HANDLE;
    VkPipeline m_skyPipe = VK_NULL_HANDLE;
    VkPipeline m_cullPipe = VK_NULL_HANDLE;
    VkPipeline m_hizPipe = VK_NULL_HANDLE;
    VkPipeline m_linePipe = VK_NULL_HANDLE;
    VkPipeline m_entityPipe = VK_NULL_HANDLE;
    VkPipeline m_modelPipe = VK_NULL_HANDLE;
    VkPipeline m_uiPipe = VK_NULL_HANDLE;
    VkPipeline m_worldQuadPipe = VK_NULL_HANDLE;
    VkPipeline m_worldQuadMultiplyPipe = VK_NULL_HANDLE;

    // Frames
    std::vector<Frame> m_frames;
    u32 m_frameIndex = 0;

    // Pending uploads for the current frame (capacity reserved up front).
    std::vector<VertexCopy> m_vertexCopies;
    std::vector<u32> m_pendingCopyOfSlot; // index into m_vertexCopies or kNoSlot
    std::vector<u32> m_dirtySlots;
    std::vector<std::array<u32, world::kFaceCount>> m_slotFaces; // quads per face group, per slot
    std::vector<u32> m_slotFluidQuads;   // translucent quads after the opaque ones, per slot
    std::vector<u32> m_fluidSlots;       // slots with fluid quads (unordered)
    std::vector<std::pair<f32, u32>> m_fluidDraws; // scratch: (distance, slot), drawn far to near
    std::vector<meshing::PackedVertex> m_uploadScratch;
    std::vector<u8> m_slotDirty;
    std::vector<VkBufferCopy> m_copyScratch;

    std::vector<LineVertex> m_lines;     // world-space debug lines for the next frame
    std::vector<LineVertex> m_lineScratch;
    std::vector<EntityBox> m_entityBoxes; // for the next frame
    u32 m_frameEntityBoxes = 0;           // copied into the current frame's buffer

    std::vector<GpuModel> m_models;
    std::vector<ModelInstance> m_modelInstances; // for the next frame, sorted by model
    std::vector<ModelRange> m_modelRanges;       // runs of m_modelInstances per model
    u32 m_frameModelInstances = 0;
    std::vector<UiQuad> m_uiQuads;       // for the next frame
    std::vector<WorldQuad> m_worldQuads;

    RenderStats m_stats;
    CullStats m_cullStats;
    f32 m_timestampPeriodNs = 1.0f;
};

} // namespace dc::render::vk
