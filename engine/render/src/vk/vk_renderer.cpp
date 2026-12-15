#include "vk_renderer.hpp"

#include "../hud_text.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>

#include <VkBootstrap.h>

#include "dc/core/profile.hpp"
#include "dc/platform/window.hpp"

#include "chunk_fluid_frag.spv.h"
#include "chunk_frag.spv.h"
#include "chunk_vert.spv.h"
#include "cull_comp.spv.h"
#include "hiz_reduce_comp.spv.h"
#include "entity_frag.spv.h"
#include "entity_vert.spv.h"
#include "model_frag.spv.h"
#include "model_vert.spv.h"
#include "lines_frag.spv.h"
#include "lines_vert.spv.h"
#include "sky_frag.spv.h"
#include "sky_vert.spv.h"
#include "ui_frag.spv.h"
#include "ui_vert.spv.h"
#include "world_quad_frag.spv.h"
#include "world_quad_multiply_frag.spv.h"
#include "world_quad_vert.spv.h"

namespace dc::render {

std::unique_ptr<RendererInternal> createVulkanWindowRenderer(platform::Window& window, const RendererDesc& desc) {
    return vk::VulkanRenderer::create(&window, window.framebufferSize(), desc);
}

std::unique_ptr<RendererInternal> createVulkanOffscreenRenderer(const OffscreenDesc& desc) {
    return vk::VulkanRenderer::create(nullptr, {desc.width, desc.height}, desc.renderer);
}

} // namespace dc::render

namespace dc::render::vk {
namespace {

constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
constexpr VkClearColorValue kClearColor{{0.0f, 0.0f, 0.0f, 1.0f}}; // outside every viewport; views draw their sky
constexpr VkDeviceSize kStagingBytes = 32ull << 20;
constexpr u32 kChunkBoundsLimit = 4096;

struct CullPush {
    u32 viewIndex, phase, slotCount, maxDraws, maxChunks;
};
struct HizPush {
    ivec2 srcOffset, srcSize, dstSize;
    i32 srcLod;
    u32 reverseZ;
};
struct DrawPush {
    u32 viewIndex, extra;
};

struct UiPush {
    vec2 invExtent;
    u32 layerCount, pad;
};

void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                   VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &di);
}

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage,
                  VkAccessFlags2 dstAccess, u32 baseMip = 0, u32 mipCount = VK_REMAINING_MIP_LEVELS) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, baseMip, mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &di);
}

template <usize N> VkShaderModule makeShader(VkDevice dev, const u32 (&code)[N]) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = N * sizeof(u32);
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &ci, nullptr, &m);
    return m;
}

VkDescriptorSetLayout makePushLayout(VkDevice dev, std::span<const VkDescriptorSetLayoutBinding> bindings) {
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    ci.bindingCount = static_cast<u32>(bindings.size());
    ci.pBindings = bindings.data();
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(dev, &ci, nullptr, &l);
    return l;
}

VkPipelineLayout makePipeLayout(VkDevice dev, VkDescriptorSetLayout set, u32 pushBytes, VkShaderStageFlags stages) {
    VkPushConstantRange pr{stages, 0, pushBytes};
    VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    ci.setLayoutCount = 1;
    ci.pSetLayouts = &set;
    ci.pushConstantRangeCount = 1;
    ci.pPushConstantRanges = &pr;
    VkPipelineLayout l = VK_NULL_HANDLE;
    vkCreatePipelineLayout(dev, &ci, nullptr, &l);
    return l;
}

VkPipeline makeCompute(VkDevice dev, VkPipelineLayout layout, VkShaderModule module) {
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = module;
    ci.stage.pName = "main";
    ci.layout = layout;
    VkPipeline p = VK_NULL_HANDLE;
    vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p);
    return p;
}

struct GraphicsDesc {
    VkShaderModule vert, frag;
    VkPipelineLayout layout;
    VkFormat colorFormat;
    VkPrimitiveTopology topology;
    VkCullModeFlags cull;
    bool depthWrite;
    bool vertexInput; // LineVertex
    bool blend = false;    // non-premultiplied "over" alpha blending (fluids, UI)
    bool multiply = false; // out = destination * source colour (darkening world quads)
};

VkPipeline makeGraphics(VkDevice dev, const GraphicsDesc& d) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = d.vert;
    stages[0].pName = "main";
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = d.frag;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{0, sizeof(LineVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[2] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                  {1, 0, VK_FORMAT_R8G8B8A8_UNORM, 12}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (d.vertexInput) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = 2;
        vi.pVertexAttributeDescriptions = attrs;
    }
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = d.topology;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = d.cull;
    // The client's projection already flips Y for Vulkan, which keeps
    // counter-clockwise (seen from outside) as the front face.
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = d.depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState att{};
    if (d.blend) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorBlendOp = VK_BLEND_OP_ADD;
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (d.multiply) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
        att.colorBlendOp = VK_BLEND_OP_ADD;
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                         VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &att;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                  VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = static_cast<u32>(std::size(dyn));
    dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &d.colorFormat;
    rendering.depthAttachmentFormat = kDepthFormat;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.pNext = &rendering;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = d.layout;
    VkPipeline p = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p);
    return p;
}

VkDescriptorBufferInfo bufferInfo(const Buffer& b, VkDeviceSize offset = 0, VkDeviceSize range = VK_WHOLE_SIZE) {
    return {b.buffer, offset, range};
}

VkWriteDescriptorSet writeBuffer(u32 binding, VkDescriptorType type, const VkDescriptorBufferInfo* info) {
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    w.pBufferInfo = info;
    return w;
}

VkWriteDescriptorSet writeImage(u32 binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    w.pImageInfo = info;
    return w;
}

// Merges regions that continue the previous one in both source and destination
// (consecutive uploads usually do), so a bulk load is a handful of regions.
void coalesce(std::vector<VkBufferCopy>& regions) {
    if (regions.size() < 2)
        return;
    usize out = 0;
    for (usize i = 1; i < regions.size(); ++i) {
        VkBufferCopy& last = regions[out];
        const VkBufferCopy& r = regions[i];
        if (r.srcOffset == last.srcOffset + last.size && r.dstOffset == last.dstOffset + last.size)
            last.size += r.size;
        else
            regions[++out] = r;
    }
    regions.resize(out + 1);
}

u32 prevPow2(u32 v) { return v == 0 ? 1u : std::bit_floor(v); }

f32 msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<f32, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

// ---------------------------------------------------------------------------
// Creation / destruction
// ---------------------------------------------------------------------------

VulkanRenderer::VulkanRenderer(std::unique_ptr<Device> device, const RendererDesc& desc)
    : m_device(std::move(device)), m_desc(desc),
      m_table(desc.maxChunks, static_cast<u32>(std::min<u64>(desc.meshArenaBytes / kQuadBytes, 0xFFFFFFF0ull))),
      m_bands(defaultDepthBands().begin(), defaultDepthBands().end()) {}

void VulkanRenderer::setDepthBands(std::span<const AtmosphereBand> bands) {
    if (!bands.empty())
        m_bands.assign(bands.begin(), bands.end());
}

std::unique_ptr<VulkanRenderer> VulkanRenderer::create(platform::Window* window, uvec2 offscreenSize,
                                                       const RendererDesc& desc) {
    RendererDesc d = desc;
    d.maxChunks = std::clamp(d.maxChunks, 1u, 1u << 20);
    d.framesInFlight = std::clamp(d.framesInFlight, 1u, 3u);
    d.meshArenaBytes = std::max<u64>(d.meshArenaBytes, 1ull << 20);
    auto device = Device::create(window, d.validation);
    if (!device)
        return nullptr;
    std::unique_ptr<VulkanRenderer> r(new VulkanRenderer(std::move(device), d));
    if (!r->init(window, offscreenSize))
        return nullptr;
    return r;
}

bool VulkanRenderer::init(platform::Window* window, uvec2 offscreenSize) {
    Device& dev = *m_device;
    m_window = window;
    m_offscreen = window == nullptr;
    m_timestampPeriodNs = dev.properties().limits.timestampPeriod;

    const u32 maxChunks = m_desc.maxChunks;
    m_maxDraws = maxChunks * world::kFaceCount;
    const VkBufferUsageFlags storageDst = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (!dev.createBuffer(m_arena, static_cast<VkDeviceSize>(m_table.arena().capacity()) * kQuadBytes, storageDst,
                          MemoryUse::GpuOnly, "mesh arena") ||
        !dev.createBuffer(m_chunks, static_cast<VkDeviceSize>(maxChunks) * sizeof(GpuChunk), storageDst,
                          MemoryUse::GpuOnly, "chunk table") ||
        !dev.createBuffer(m_indices, static_cast<VkDeviceSize>(kMaxQuadsPerDraw) * 6 * sizeof(u32),
                          VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::GpuOnly,
                          "quad indices") ||
        !dev.createBuffer(m_visibility, static_cast<VkDeviceSize>(kMaxViews) * maxChunks * sizeof(u32), storageDst,
                          MemoryUse::GpuOnly, "visibility") ||
        !dev.createBuffer(m_draws, static_cast<VkDeviceSize>(kMaxViews) * m_maxDraws * kDrawCmdBytes,
                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, MemoryUse::GpuOnly,
                          "draw commands") ||
        !dev.createBuffer(m_counters, kMaxViews * kCountersPerView * sizeof(u32),
                          storageDst | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          MemoryUse::GpuOnly, "draw counters"))
        return false;

    // Static quad index buffer: 0,1,2, 2,3,0 per quad.
    {
        Buffer staging;
        if (!dev.createBuffer(staging, m_indices.size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
                              "index staging"))
            return false;
        auto* idx = static_cast<u32*>(staging.mapped);
        for (u32 q = 0; q < kMaxQuadsPerDraw; ++q) {
            const u32 b = q * 4;
            u32* o = idx + q * 6;
            o[0] = b;
            o[1] = b + 1;
            o[2] = b + 2;
            o[3] = b + 2;
            o[4] = b + 3;
            o[5] = b;
        }
        vmaFlushAllocation(dev.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
        const bool ok = dev.immediate([&](VkCommandBuffer cmd) {
            VkBufferCopy region{0, 0, m_indices.size};
            vkCmdCopyBuffer(cmd, staging.buffer, m_indices.buffer, 1, &region);
            vkCmdFillBuffer(cmd, m_chunks.buffer, 0, VK_WHOLE_SIZE, 0);
            vkCmdFillBuffer(cmd, m_visibility.buffer, 0, VK_WHOLE_SIZE, 0);
            vkCmdFillBuffer(cmd, m_counters.buffer, 0, VK_WHOLE_SIZE, 0);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
        });
        dev.destroy(staging);
        if (!ok)
            return false;
    }

    // Frames.
    m_frames.resize(m_desc.framesInFlight);
    for (Frame& f : m_frames) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = dev.queueFamily();
        DC_VK_TRY(vkCreateCommandPool(dev.device(), &pci, nullptr, &f.pool), false);
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        DC_VK_TRY(vkAllocateCommandBuffers(dev.device(), &ai, &f.cmd), false);
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        DC_VK_TRY(vkCreateFence(dev.device(), &fci, nullptr, &f.fence), false);
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        DC_VK_TRY(vkCreateSemaphore(dev.device(), &sci, nullptr, &f.acquired), false);
        VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qci.queryCount = 2;
        DC_VK_TRY(vkCreateQueryPool(dev.device(), &qci, nullptr, &f.timestamps), false);
        vkResetQueryPool(dev.device(), f.timestamps, 0, 2);
        if (!dev.createBuffer(f.views, sizeof(GpuView) * kMaxViews, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              MemoryUse::Upload, "views") ||
            !dev.createBuffer(f.staging, kStagingBytes + static_cast<VkDeviceSize>(maxChunks) * sizeof(GpuChunk),
                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, "staging") ||
            !dev.createBuffer(f.lines, sizeof(LineVertex) * kMaxLineVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                              MemoryUse::Upload, "debug lines") ||
            !dev.createBuffer(f.entities, sizeof(EntityBox) * std::max<VkDeviceSize>(1, m_desc.maxEntityBoxes),
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload, "entity boxes") ||
            !dev.createBuffer(f.models, sizeof(ModelInstance) * std::max<VkDeviceSize>(1, m_desc.maxModelInstances),
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUse::Upload, "model instances") ||
            !dev.createBuffer(f.counters, kMaxViews * kCountersPerView * sizeof(u32), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              MemoryUse::Readback, "counter readback") ||
            !dev.createBuffer(f.ui, sizeof(UiQuad) * kMaxUiQuads, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                              MemoryUse::Upload, "ui quads") ||
            !dev.createBuffer(f.worldQuads, sizeof(WorldQuad) * kMaxWorldQuads, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                              MemoryUse::Upload, "world quads"))
            return false;
    }

    // Pending-upload bookkeeping, sized once.
    m_vertexCopies.reserve(1024);
    m_copyScratch.reserve(1024);
    m_pendingCopyOfSlot.assign(maxChunks, kNoSlot);
    m_slotDirty.assign(maxChunks, 0);
    m_slotFaces.assign(maxChunks, {});
    m_slotFluidQuads.assign(maxChunks, 0);
    m_fluidSlots.reserve(1024);
    m_fluidDraws.reserve(1024);
    m_dirtySlots.reserve(maxChunks);
    m_lines.reserve(4096);
    m_lineScratch.reserve(kMaxLineVertices);
    m_entityBoxes.reserve(m_desc.maxEntityBoxes);
    m_modelInstances.reserve(m_desc.maxModelInstances);
    m_uiQuads.reserve(1024);
    m_worldQuads.reserve(256);

    // Samplers.
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.maxLod = VK_LOD_CLAMP_NONE;
    DC_VK_TRY(vkCreateSampler(dev.device(), &si, nullptr, &m_textureSampler), false);
    si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    DC_VK_TRY(vkCreateSampler(dev.device(), &si, nullptr, &m_pointSampler), false);

    if (!createDefaultTextures() || !createFontAtlas())
        return false;
    if (!createTarget(offscreenSize))
        return false;
    return createPipelines();
}

VulkanRenderer::~VulkanRenderer() {
    if (!m_device)
        return;
    VkDevice dev = m_device->device();
    vkDeviceWaitIdle(dev);
    destroyTarget();
    for (HiZ& h : m_hiz)
        destroyHiZ(h);
    for (Frame& f : m_frames) {
        vkDestroyCommandPool(dev, f.pool, nullptr);
        vkDestroyFence(dev, f.fence, nullptr);
        vkDestroySemaphore(dev, f.acquired, nullptr);
        vkDestroyQueryPool(dev, f.timestamps, nullptr);
        m_device->destroy(f.views);
        m_device->destroy(f.staging);
        m_device->destroy(f.lines);
        m_device->destroy(f.entities);
        m_device->destroy(f.models);
        m_device->destroy(f.counters);
        m_device->destroy(f.ui);
        m_device->destroy(f.worldQuads);
    }
    for (GpuModel& m : m_models) {
        m_device->destroy(m.vertices);
        m_device->destroy(m.indices);
        m_device->destroy(m.texture);
    }
    for (VkPipeline p : {m_chunkPipe, m_skyPipe, m_cullPipe, m_hizPipe, m_linePipe, m_entityPipe, m_modelPipe, m_fluidPipe,
                         m_uiPipe, m_worldQuadPipe, m_worldQuadMultiplyPipe})
        vkDestroyPipeline(dev, p, nullptr);
    for (VkPipelineLayout l : {m_chunkPipeLayout, m_cullPipeLayout, m_hizPipeLayout, m_linePipeLayout, m_entityPipeLayout,
                               m_modelPipeLayout, m_uiPipeLayout, m_worldQuadPipeLayout})
        vkDestroyPipelineLayout(dev, l, nullptr);
    for (VkDescriptorSetLayout l : {m_chunkLayout, m_cullLayout, m_hizLayout, m_lineLayout, m_entityLayout, m_modelLayout,
                                    m_uiLayout, m_worldQuadLayout})
        vkDestroyDescriptorSetLayout(dev, l, nullptr);
    m_device->destroy(m_font);
    vkDestroySampler(dev, m_textureSampler, nullptr);
    vkDestroySampler(dev, m_pointSampler, nullptr);
    m_device->destroy(m_textures);
    m_device->destroy(m_textureMeta);
    m_device->destroy(m_textureVariants);
    for (Buffer* b : {&m_arena, &m_chunks, &m_indices, &m_visibility, &m_draws, &m_counters})
        m_device->destroy(*b);
}

bool VulkanRenderer::createTarget(uvec2 size) {
    Device& dev = *m_device;
    if (m_offscreen) {
        m_extent = glm::max(size, uvec2(1));
        m_colorFormat = VK_FORMAT_R8G8B8A8_SRGB;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = m_colorFormat;
        ci.extent = {m_extent.x, m_extent.y, 1};
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (!dev.createImage(m_color, ci, VK_IMAGE_ASPECT_COLOR_BIT, "offscreen colour"))
            return false;
    } else {
        auto* vkbDev = static_cast<vkb::Device*>(dev.vkbDevice());
        auto* old = static_cast<vkb::Swapchain*>(m_swapchain);
        vkb::SwapchainBuilder sb(*vkbDev);
        sb.set_desired_format({VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
            .add_fallback_format({VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
            .set_desired_present_mode(m_desc.vsync ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_MAILBOX_KHR)
            .add_fallback_present_mode(m_desc.vsync ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR)
            .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR)
            .set_desired_extent(size.x, size.y)
            .set_desired_min_image_count(m_desc.framesInFlight + 1)
            .set_image_usage_flags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if (old)
            sb.set_old_swapchain(*old);
        auto sc = sb.build();
        if (old) {
            for (VkImageView v : m_swapViews)
                vkDestroyImageView(dev.device(), v, nullptr);
            m_swapViews.clear();
            vkb::destroy_swapchain(*old);
            delete old;
            m_swapchain = nullptr;
        }
        if (!sc) {
            DC_LOG_ERROR("render: swapchain creation failed: {}", sc.error().message());
            return false;
        }
        auto* swap = new vkb::Swapchain(sc.value());
        m_swapchain = swap;
        m_extent = {swap->extent.width, swap->extent.height};
        const VkFormat oldFormat = m_colorFormat;
        m_colorFormat = swap->image_format;
        m_swapImages = swap->get_images().value();
        m_swapViews = swap->get_image_views().value();
        for (VkSemaphore s : m_renderDone)
            vkDestroySemaphore(dev.device(), s, nullptr);
        m_renderDone.assign(m_swapImages.size(), VK_NULL_HANDLE);
        for (VkSemaphore& s : m_renderDone) {
            VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            DC_VK_TRY(vkCreateSemaphore(dev.device(), &sci, nullptr, &s), false);
        }
        if (m_chunkPipe && oldFormat != m_colorFormat)
            DC_LOG_WARN("render: swapchain format changed; pipelines keep the old format");
    }

    VkImageCreateInfo di{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    di.imageType = VK_IMAGE_TYPE_2D;
    di.format = kDepthFormat;
    di.extent = {m_extent.x, m_extent.y, 1};
    di.mipLevels = 1;
    di.arrayLayers = 1;
    di.samples = VK_SAMPLE_COUNT_1_BIT;
    di.tiling = VK_IMAGE_TILING_OPTIMAL;
    di.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
               VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return dev.createImage(m_depth, di, VK_IMAGE_ASPECT_DEPTH_BIT, "depth");
}

void VulkanRenderer::destroyTarget() {
    Device& dev = *m_device;
    dev.destroy(m_color);
    dev.destroy(m_depth);
    for (VkImageView v : m_swapViews)
        vkDestroyImageView(dev.device(), v, nullptr);
    m_swapViews.clear();
    m_swapImages.clear();
    for (VkSemaphore s : m_renderDone)
        vkDestroySemaphore(dev.device(), s, nullptr);
    m_renderDone.clear();
    if (m_swapchain) {
        auto* sc = static_cast<vkb::Swapchain*>(m_swapchain);
        vkb::destroy_swapchain(*sc);
        delete sc;
        m_swapchain = nullptr;
    }
}

bool VulkanRenderer::createPipelines() {
    VkDevice dev = m_device->device();
    const VkShaderStageFlags vf = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkShaderStageFlags cs = VK_SHADER_STAGE_COMPUTE_BIT;

    const VkDescriptorSetLayoutBinding chunkBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, vf, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    const VkDescriptorSetLayoutBinding cullBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, cs, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs, nullptr},
        {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs, nullptr},
    };
    const VkDescriptorSetLayoutBinding hizBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs, nullptr},
    };
    const VkDescriptorSetLayoutBinding lineBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
    };
    m_chunkLayout = makePushLayout(dev, chunkBindings);
    m_cullLayout = makePushLayout(dev, cullBindings);
    m_hizLayout = makePushLayout(dev, hizBindings);
    m_lineLayout = makePushLayout(dev, lineBindings);
    const VkDescriptorSetLayoutBinding entityBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, vf, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
    };
    m_entityLayout = makePushLayout(dev, entityBindings);
    m_entityPipeLayout = makePipeLayout(dev, m_entityLayout, sizeof(DrawPush), vf);
    const VkDescriptorSetLayoutBinding modelBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, vf, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    m_modelLayout = makePushLayout(dev, modelBindings);
    m_modelPipeLayout = makePipeLayout(dev, m_modelLayout, sizeof(DrawPush), vf);
    const VkShaderStageFlags fs = VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding uiBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, nullptr},
    };
    const VkDescriptorSetLayoutBinding worldQuadBindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, vf, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fs, nullptr},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, fs, nullptr}, // texture meta: tints of greyscale layers
    };
    m_uiLayout = makePushLayout(dev, uiBindings);
    m_worldQuadLayout = makePushLayout(dev, worldQuadBindings);
    m_chunkPipeLayout = makePipeLayout(dev, m_chunkLayout, sizeof(DrawPush), vf);
    m_cullPipeLayout = makePipeLayout(dev, m_cullLayout, sizeof(CullPush), cs);
    m_hizPipeLayout = makePipeLayout(dev, m_hizLayout, sizeof(HizPush), cs);
    m_linePipeLayout = makePipeLayout(dev, m_lineLayout, sizeof(DrawPush), VK_SHADER_STAGE_VERTEX_BIT);
    m_uiPipeLayout = makePipeLayout(dev, m_uiLayout, sizeof(UiPush), VK_SHADER_STAGE_VERTEX_BIT);
    m_worldQuadPipeLayout = makePipeLayout(dev, m_worldQuadLayout, sizeof(DrawPush), vf);

    VkShaderModule chunkVert = makeShader(dev, k_chunk_vert);
    VkShaderModule chunkFrag = makeShader(dev, k_chunk_frag);
    VkShaderModule fluidFrag = makeShader(dev, k_chunk_fluid_frag);
    VkShaderModule cull = makeShader(dev, k_cull_comp);
    VkShaderModule hiz = makeShader(dev, k_hiz_reduce_comp);
    VkShaderModule lineVert = makeShader(dev, k_lines_vert);
    VkShaderModule lineFrag = makeShader(dev, k_lines_frag);
    VkShaderModule entityVert = makeShader(dev, k_entity_vert);
    VkShaderModule entityFrag = makeShader(dev, k_entity_frag);
    VkShaderModule modelVert = makeShader(dev, k_model_vert);
    VkShaderModule modelFrag = makeShader(dev, k_model_frag);
    VkShaderModule skyVert = makeShader(dev, k_sky_vert);
    VkShaderModule skyFrag = makeShader(dev, k_sky_frag);
    VkShaderModule uiVert = makeShader(dev, k_ui_vert);
    VkShaderModule uiFrag = makeShader(dev, k_ui_frag);
    VkShaderModule wqVert = makeShader(dev, k_world_quad_vert);
    VkShaderModule wqFrag = makeShader(dev, k_world_quad_frag);
    VkShaderModule wqMulFrag = makeShader(dev, k_world_quad_multiply_frag);

    m_chunkPipe = makeGraphics(dev, {chunkVert, chunkFrag, m_chunkPipeLayout, m_colorFormat,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_BACK_BIT, true, false});
    // Same layout as chunks, so the chunk pass's push descriptors serve both.
    m_skyPipe = makeGraphics(dev, {skyVert, skyFrag, m_chunkPipeLayout, m_colorFormat,
                                   VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_NONE, false, false});
    m_fluidPipe = makeGraphics(dev, {chunkVert, fluidFrag, m_chunkPipeLayout, m_colorFormat,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_NONE, false, false, true});
    m_linePipe = makeGraphics(dev, {lineVert, lineFrag, m_linePipeLayout, m_colorFormat,
                                    VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_CULL_MODE_NONE, false, true});
    m_entityPipe = makeGraphics(dev, {entityVert, entityFrag, m_entityPipeLayout, m_colorFormat,
                                      VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_BACK_BIT, true, false});
    // Models are often double-sided (Tripo, Blockbench): no culling; the
    // fragment shader flips back-face normals.
    m_modelPipe = makeGraphics(dev, {modelVert, modelFrag, m_modelPipeLayout, m_colorFormat,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_NONE, true, false});
    m_cullPipe = makeCompute(dev, m_cullPipeLayout, cull);
    m_hizPipe = makeCompute(dev, m_hizPipeLayout, hiz);

    m_uiPipe = makeGraphics(dev, {uiVert, uiFrag, m_uiPipeLayout, m_colorFormat, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                  VK_CULL_MODE_NONE, false, false, true});
    m_worldQuadPipe = makeGraphics(dev, {wqVert, wqFrag, m_worldQuadPipeLayout, m_colorFormat,
                                         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_CULL_MODE_BACK_BIT, true, false});
    m_worldQuadMultiplyPipe =
        makeGraphics(dev, {wqVert, wqMulFrag, m_worldQuadPipeLayout, m_colorFormat, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                           VK_CULL_MODE_BACK_BIT, false, false, false, true});

    for (VkShaderModule m : {chunkVert, chunkFrag, cull, hiz, lineVert, lineFrag, skyVert, skyFrag, entityVert, entityFrag,
                           modelVert, modelFrag, fluidFrag, uiVert, uiFrag, wqVert, wqFrag, wqMulFrag})
        vkDestroyShaderModule(dev, m, nullptr);
    if (!m_chunkPipe || !m_skyPipe || !m_linePipe || !m_cullPipe || !m_hizPipe || !m_entityPipe || !m_modelPipe || !m_fluidPipe ||
        !m_uiPipe || !m_worldQuadPipe || !m_worldQuadMultiplyPipe) {
        DC_LOG_ERROR("render: pipeline creation failed");
        return false;
    }
    return true;
}

bool VulkanRenderer::ensureHiZ(u32 view, uvec2 size) {
    HiZ& h = m_hiz[view];
    if (h.size == size && h.image.image)
        return true;
    vkDeviceWaitIdle(m_device->device());
    destroyHiZ(h);
    const u32 mips = static_cast<u32>(std::bit_width(std::max(size.x, size.y)));
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R32_SFLOAT;
    ci.extent = {size.x, size.y, 1};
    ci.mipLevels = mips;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!m_device->createImage(h.image, ci, VK_IMAGE_ASPECT_COLOR_BIT, "hiz"))
        return false;
    for (u32 m = 0; m < mips; ++m)
        h.mipViews.push_back(m_device->createView(h.image.image, ci.format, VK_IMAGE_ASPECT_COLOR_BIT, m, 1, 1));
    h.size = size;
    // Keep the pyramid in GENERAL for its whole life (storage writes + sampled reads).
    return m_device->immediate([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, h.image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                     VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
}

void VulkanRenderer::destroyHiZ(HiZ& h) {
    for (VkImageView v : h.mipViews)
        vkDestroyImageView(m_device->device(), v, nullptr);
    h.mipViews.clear();
    m_device->destroy(h.image);
    h.size = uvec2(0);
}

// ---------------------------------------------------------------------------
// Uploads
// ---------------------------------------------------------------------------

void VulkanRenderer::waitForFrame(Frame& f) {
    if (!f.submitted || f.waited)
        return;
    vkWaitForFences(m_device->device(), 1, &f.fence, VK_TRUE, UINT64_MAX);
    harvest(f);
    f.waited = true;
    f.stagingUsed = 0;
}

VkDeviceSize VulkanRenderer::stage(const void* data, VkDeviceSize bytes) {
    Frame& f = currentFrame();
    if (f.stagingUsed + bytes > kStagingBytes)
        flushUploads();
    std::memcpy(static_cast<u8*>(f.staging.mapped) + f.stagingUsed, data, bytes);
    const VkDeviceSize offset = f.stagingUsed;
    f.stagingUsed += (bytes + 15) & ~VkDeviceSize(15);
    return offset;
}

void VulkanRenderer::markDirty(u32 slot) {
    if (!m_slotDirty[slot]) {
        m_slotDirty[slot] = 1;
        m_dirtySlots.push_back(slot);
    }
}

void VulkanRenderer::cancelPendingCopy(u32 slot) {
    const u32 i = m_pendingCopyOfSlot[slot];
    if (i != kNoSlot) {
        m_vertexCopies[i].region.size = 0;
        m_pendingCopyOfSlot[slot] = kNoSlot;
    }
}

void VulkanRenderer::upload(world::ChunkCoord coord, const meshing::MeshData& mesh) {
    DC_PROFILE_ZONE();
    if (mesh.empty()) {
        remove(coord);
        return;
    }
    const u32 opaqueQuads = mesh.quadCount();
    const u32 fluidQuads = mesh.translucentQuadCount();
    const u32 quads = opaqueQuads + fluidQuads;
    if (quads == 0 || mesh.vertices.size() != static_cast<usize>(opaqueQuads) * 4 ||
        mesh.translucentVertices.size() != static_cast<usize>(fluidQuads) * 4) {
        DC_LOG_WARN("render: chunk ({},{},{}) mesh has {}+{} vertices for {}+{} quads; ignored", coord.v.x,
                    coord.v.y, coord.v.z, mesh.vertices.size(), mesh.translucentVertices.size(), opaqueQuads,
                    fluidQuads);
        return;
    }
    waitForFrame(currentFrame());

    const u32 previous = m_table.find(coord);
    if (previous != kNoSlot)
        cancelPendingCopy(previous);
    const ChunkTable::Placement p = m_table.place(coord, quads);
    if (!p.ok()) {
        DC_LOG_WARN("render: mesh arena or chunk table full; chunk ({},{},{}) not uploaded", coord.v.x, coord.v.y,
                    coord.v.z);
        if (previous != kNoSlot)
            markDirty(previous); // place() removed it
        return;
    }
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(quads) * kQuadBytes;
    // Opaque face groups first (the cull shader draws them), fluid quads after.
    const meshing::PackedVertex* data = mesh.vertices.data();
    if (fluidQuads > 0) {
        m_uploadScratch.assign(mesh.vertices.begin(), mesh.vertices.end());
        m_uploadScratch.insert(m_uploadScratch.end(), mesh.translucentVertices.begin(), mesh.translucentVertices.end());
        data = m_uploadScratch.data();
    }
    const VkDeviceSize src = stage(data, bytes);
    m_pendingCopyOfSlot[p.slot] = static_cast<u32>(m_vertexCopies.size());
    m_vertexCopies.push_back({{src, static_cast<VkDeviceSize>(p.firstQuad) * kQuadBytes, bytes}, p.slot});
    m_slotFaces[p.slot] = mesh.faceQuadCounts;
    if ((m_slotFluidQuads[p.slot] == 0) != (fluidQuads == 0)) {
        if (fluidQuads > 0)
            m_fluidSlots.push_back(p.slot);
        else
            std::erase(m_fluidSlots, p.slot);
    }
    m_slotFluidQuads[p.slot] = fluidQuads;
    markDirty(p.slot);
}

void VulkanRenderer::remove(world::ChunkCoord coord) {
    const u32 slot = m_table.remove(coord);
    if (slot == kNoSlot)
        return;
    if (m_slotFluidQuads[slot] > 0) {
        std::erase(m_fluidSlots, slot);
        m_slotFluidQuads[slot] = 0;
    }
    cancelPendingCopy(slot);
    markDirty(slot);
}

// Records every pending copy (vertices, then dirty chunk-table entries).
void VulkanRenderer::recordUploads(VkCommandBuffer cmd) {
    Frame& f = currentFrame();
    if (m_vertexCopies.empty() && m_dirtySlots.empty())
        return;
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    m_copyScratch.clear();
    for (u32 i = 0; i < m_vertexCopies.size(); ++i) {
        const VertexCopy& c = m_vertexCopies[i];
        if (c.region.size > 0)
            m_copyScratch.push_back(c.region);
        if (m_pendingCopyOfSlot[c.slot] == i)
            m_pendingCopyOfSlot[c.slot] = kNoSlot;
    }
    coalesce(m_copyScratch);
    if (!m_copyScratch.empty())
        vkCmdCopyBuffer(cmd, f.staging.buffer, m_arena.buffer, static_cast<u32>(m_copyScratch.size()),
                        m_copyScratch.data());
    m_vertexCopies.clear();

    // Chunk-table entries live after the vertex staging area, one per dirty slot.
    m_copyScratch.clear();
    auto* entries = reinterpret_cast<GpuChunk*>(static_cast<u8*>(f.staging.mapped) + kStagingBytes);
    for (usize i = 0; i < m_dirtySlots.size(); ++i) {
        const u32 s = m_dirtySlots[i];
        const ChunkSlot& cs = m_table.slot(s);
        GpuChunk g{};
        if (cs.live) {
            g.origin = ivec4(cs.coord.origin(), 1);
            const auto& fq = m_slotFaces[s];
            g.a = uvec4(cs.range.offset, fq[0], fq[1], fq[2]);
            g.b = uvec4(fq[3], fq[4], fq[5], cs.quadCount - m_slotFluidQuads[s]); // opaque total
        }
        entries[i] = g;
        m_copyScratch.push_back({kStagingBytes + i * sizeof(GpuChunk), s * sizeof(GpuChunk), sizeof(GpuChunk)});
        m_slotDirty[s] = 0;
    }
    m_dirtySlots.clear();
    coalesce(m_copyScratch);
    if (!m_copyScratch.empty()) {
        vkCmdCopyBuffer(cmd, f.staging.buffer, m_chunks.buffer, static_cast<u32>(m_copyScratch.size()),
                        m_copyScratch.data());
    }
    vmaFlushAllocation(m_device->allocator(), f.staging.allocation, 0, VK_WHOLE_SIZE);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

void VulkanRenderer::flushUploads() {
    Frame& f = currentFrame();
    m_device->immediate([&](VkCommandBuffer cmd) { recordUploads(cmd); });
    f.stagingUsed = 0;
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void VulkanRenderer::debugLine(vec3 a, vec3 b, u32 rgba) {
    if (m_lines.size() + 2 > kMaxLineVertices / 2)
        return;
    m_lines.push_back({a, rgba});
    m_lines.push_back({b, rgba});
}

void VulkanRenderer::setUiQuads(std::span<const UiQuad> quads) {
    m_uiQuads.assign(quads.begin(), quads.begin() + static_cast<std::ptrdiff_t>(std::min<usize>(quads.size(), kMaxUiQuads)));
}

void VulkanRenderer::setWorldQuads(std::span<const WorldQuad> quads) {
    m_worldQuads.assign(quads.begin(),
                        quads.begin() + static_cast<std::ptrdiff_t>(std::min<usize>(quads.size(), kMaxWorldQuads)));
}

void VulkanRenderer::setEntityBoxes(std::span<const EntityBox> boxes) {
    const usize n = std::min<usize>(boxes.size(), m_desc.maxEntityBoxes);
    m_entityBoxes.assign(boxes.begin(), boxes.begin() + static_cast<std::ptrdiff_t>(n));
}

void VulkanRenderer::recordEntities(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ) {
    if (m_frameEntityBoxes == 0)
        return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_entityPipe);
    VkDescriptorBufferInfo viewsInfo = bufferInfo(f.views);
    VkDescriptorBufferInfo boxesInfo = bufferInfo(f.entities);
    const VkWriteDescriptorSet writes[] = {writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &viewsInfo),
                                           writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &boxesInfo)};
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_entityPipeLayout, 0, 2, writes);
    vkCmdSetDepthCompareOp(cmd, reverseZ ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    const DrawPush push{view, 0};
    vkCmdPushConstants(cmd, m_entityPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 36, m_frameEntityBoxes, 0, 0);
}

void VulkanRenderer::setModelInstances(std::span<const ModelInstance> instances) {
    m_modelInstances.clear();
    for (const ModelInstance& i : instances) {
        if (m_modelInstances.size() >= m_desc.maxModelInstances)
            break;
        if (i.model != kNoModel && i.model <= m_models.size())
            m_modelInstances.push_back(i);
    }
    // One draw per model: keep each model's instances contiguous (stable, so
    // callers that already group by model pay nothing).
    std::stable_sort(m_modelInstances.begin(), m_modelInstances.end(),
                     [](const ModelInstance& a, const ModelInstance& b) { return a.model < b.model; });
    m_modelRanges.clear();
    for (u32 i = 0; i < m_modelInstances.size(); ++i) {
        const u32 model = m_modelInstances[i].model - 1;
        if (m_modelRanges.empty() || m_modelRanges.back().model != model)
            m_modelRanges.push_back({model, i, 0});
        ++m_modelRanges.back().count;
    }
}

void VulkanRenderer::recordModels(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ) {
    if (m_frameModelInstances == 0)
        return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_modelPipe);
    vkCmdSetDepthCompareOp(cmd, reverseZ ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    for (const ModelRange& r : m_modelRanges) {
        const GpuModel& m = m_models[r.model];
        VkDescriptorBufferInfo viewsInfo = bufferInfo(f.views);
        VkDescriptorBufferInfo instInfo = bufferInfo(f.models);
        VkDescriptorBufferInfo vertInfo = bufferInfo(m.vertices);
        VkDescriptorImageInfo tex{m_textureSampler, m.texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet writes[] = {writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &viewsInfo),
                                               writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &instInfo),
                                               writeBuffer(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &vertInfo),
                                               writeImage(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &tex)};
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_modelPipeLayout, 0, 4, writes);
        const DrawPush push{view, std::bit_cast<u32>(m.footHeight)};
        vkCmdPushConstants(cmd, m_modelPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), &push);
        vkCmdBindIndexBuffer(cmd, m.indices.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, m.indexCount, r.count, 0, 0, r.first);
    }
}

void VulkanRenderer::resize(u32 width, u32 height) {
    if (width == 0 || height == 0)
        return;
    m_needResize = true;
    m_extent = {width, height};
}

void VulkanRenderer::harvest(Frame& f) {
    if (!f.submitted)
        return;
    vmaInvalidateAllocation(m_device->allocator(), f.counters.allocation, 0, VK_WHOLE_SIZE);
    const auto* c = static_cast<const u32*>(f.counters.mapped);
    m_cullStats = {};
    m_cullStats.viewCount = f.viewCount;
    u32 chunks = 0;
    u64 quads = 0;
    for (u32 v = 0; v < f.viewCount; ++v) {
        const u32* vc = c + v * kCountersPerView;
        ViewCullStats& s = m_cullStats.views[v];
        s.drawnEarly = vc[1];
        s.drawnLate = vc[2];
        s.quads = vc[3];
        s.frustumPassed = vc[4];
        s.drawOverflow = vc[5];
        s.occluded = vc[6];
        chunks += s.drawnEarly + s.drawnLate;
        quads += s.quads;
    }
    m_stats.chunksDrawn = chunks;
    m_stats.quadsDrawn = quads;
    m_stats.cpuFrameMs = f.cpuMs;
    m_stats.entityBoxes = m_frameEntityBoxes;
    m_stats.modelInstances = m_frameModelInstances;
    u64 ts[2] = {0, 0};
    if (vkGetQueryPoolResults(m_device->device(), f.timestamps, 0, 2, sizeof(ts), ts, sizeof(u64),
                              VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
        ts[1] >= ts[0])
        m_stats.gpuFrameMs = static_cast<f32>(static_cast<f64>(ts[1] - ts[0]) * m_timestampPeriodNs * 1e-6);
}

void VulkanRenderer::waitIdle() {
    vkDeviceWaitIdle(m_device->device());
    // Oldest first, so the newest frame's stats win.
    for (u32 i = 0; i < m_frames.size(); ++i)
        waitForFrame(m_frames[(m_frameIndex + i) % m_frames.size()]);
}

RenderStats VulkanRenderer::stats() const {
    RenderStats s = m_stats;
    s.chunksResident = m_table.residentCount();
    s.meshArenaUsed = static_cast<u64>(m_table.arena().used()) * kQuadBytes;
    return s;
}

void VulkanRenderer::buildLines(std::span<const View> views, Frame& f, std::array<u32, kMaxViews + 1>& ranges) {
    // Layout: [shared world lines][view 0 highlight][view 1 highlight]...; crosshairs follow.
    m_lineScratch.clear();
    m_lineScratch.insert(m_lineScratch.end(), m_lines.begin(), m_lines.end());
    m_lines.clear();
    if (m_chunkBounds) {
        constexpr f32 s = static_cast<f32>(world::kChunkSize);
        u32 n = 0;
        for (u32 i = 0; i < m_table.slotHighWater() && n < kChunkBoundsLimit; ++i) {
            const ChunkSlot& cs = m_table.slot(i);
            if (!cs.live)
                continue;
            const vec3 a = vec3(cs.coord.origin());
            const vec3 b = a + vec3(s);
            const vec3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z},
                               {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
            for (int e = 0; e < 4; ++e) {
                const u32 col = 0xFF20C0FFu;
                m_lineScratch.push_back({p[e], col});
                m_lineScratch.push_back({p[(e + 1) % 4], col});
                m_lineScratch.push_back({p[e + 4], col});
                m_lineScratch.push_back({p[(e + 1) % 4 + 4], col});
                m_lineScratch.push_back({p[e], col});
                m_lineScratch.push_back({p[e + 4], col});
            }
            ++n;
        }
    }
    ranges[0] = static_cast<u32>(m_lineScratch.size());
    for (u32 v = 0; v < views.size(); ++v) {
        const View& view = views[v];
        if (view.hasHighlight) {
            const vec3 a = vec3(view.highlightVoxel) - vec3(0.003f);
            const vec3 b = vec3(view.highlightVoxel) + vec3(1.003f);
            const vec3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z},
                               {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
            const u32 col = 0xFF101010u;
            for (int e = 0; e < 4; ++e) {
                m_lineScratch.push_back({p[e], col});
                m_lineScratch.push_back({p[(e + 1) % 4], col});
                m_lineScratch.push_back({p[e + 4], col});
                m_lineScratch.push_back({p[(e + 1) % 4 + 4], col});
                m_lineScratch.push_back({p[e], col});
                m_lineScratch.push_back({p[e + 4], col});
            }
        }
        ranges[v + 1] = static_cast<u32>(m_lineScratch.size());
    }
    // Crosshairs: 2 lines per view in NDC, 8 pixels each way.
    for (u32 v = 0; v < views.size(); ++v) {
        const PixelRect r = viewportPixels(views[v].viewport, m_extent);
        const f32 dx = 8.0f / (0.5f * static_cast<f32>(r.width));
        const f32 dy = 8.0f / (0.5f * static_cast<f32>(r.height));
        const u32 col = 0xFFE0E0E0u;
        m_lineScratch.push_back({{-dx, 0.0f, 0.0f}, col});
        m_lineScratch.push_back({{dx, 0.0f, 0.0f}, col});
        m_lineScratch.push_back({{0.0f, -dy, 0.0f}, col});
        m_lineScratch.push_back({{0.0f, dy, 0.0f}, col});
    }
    // Heads-up text: screen-space lines per view, after the crosshairs.
    m_hudRanges[0] = static_cast<u32>(m_lineScratch.size());
    for (u32 v = 0; v < views.size(); ++v) {
        if (!views[v].hudText.empty()) {
            const PixelRect r = viewportPixels(views[v].viewport, m_extent);
            const vec2 px(static_cast<f32>(r.width), static_cast<f32>(r.height));
            const u32 scale = hudScale(r.height);
            const auto toNdc = [&](vec2 p) { return vec3(p / px * 2.0f - 1.0f, 0.0f); };
            layoutHudText(views[v].hudText, scale, vec2(static_cast<f32>(6 * scale)), [&](vec2 a, vec2 b, u32 rgba) {
                m_lineScratch.push_back({toNdc(a), rgba});
                m_lineScratch.push_back({toNdc(b), rgba});
            });
        }
        m_hudRanges[v + 1] = static_cast<u32>(m_lineScratch.size());
    }
    const usize n = std::min<usize>(m_lineScratch.size(), kMaxLineVertices);
    std::memcpy(f.lines.mapped, m_lineScratch.data(), n * sizeof(LineVertex));
    vmaFlushAllocation(m_device->allocator(), f.lines.allocation, 0, VK_WHOLE_SIZE);
}

void VulkanRenderer::recordCull(VkCommandBuffer cmd, Frame& f, u32 view, u32 phase) {
    // Earlier indirect draws (other views, or this view's early phase) read the draw list
    // this dispatch writes; the regions differ per view, but the binding covers them all.
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_NONE);
    VkDescriptorBufferInfo views = bufferInfo(f.views);
    VkDescriptorBufferInfo chunks = bufferInfo(m_chunks);
    VkDescriptorBufferInfo vis = bufferInfo(m_visibility);
    VkDescriptorBufferInfo draws = bufferInfo(m_draws);
    VkDescriptorBufferInfo counters = bufferInfo(m_counters);
    VkDescriptorImageInfo hiz{m_pointSampler, m_hiz[view].image.view, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet writes[] = {
        writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &views),
        writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &chunks),
        writeBuffer(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &vis),
        writeBuffer(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &draws),
        writeBuffer(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &counters),
        writeImage(5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &hiz),
    };
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_cullPipe);
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_cullPipeLayout, 0,
                              static_cast<u32>(std::size(writes)), writes);
    const CullPush push{view, phase, m_table.slotHighWater(), m_maxDraws, m_desc.maxChunks};
    vkCmdPushConstants(cmd, m_cullPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    const u32 groups = (m_table.slotHighWater() + 63) / 64;
    if (groups > 0)
        vkCmdDispatch(cmd, groups, 1, 1);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}

void VulkanRenderer::recordChunkDraw(VkCommandBuffer cmd, Frame& f, u32 view, const PixelRect& rect, bool reverseZ,
                                     bool sky) {
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = m_currentColorView;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = m_depth.view;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{rect.x, rect.y}, {rect.width, rect.height}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &color;
    ri.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &ri);

    const VkViewport vp{static_cast<f32>(rect.x), static_cast<f32>(rect.y), static_cast<f32>(rect.width),
                        static_cast<f32>(rect.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_chunkPipe);

    VkDescriptorBufferInfo views = bufferInfo(f.views);
    VkDescriptorBufferInfo chunks = bufferInfo(m_chunks);
    VkDescriptorBufferInfo arena = bufferInfo(m_arena);
    VkDescriptorImageInfo tex{m_textureSampler, m_textures.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo texMeta = bufferInfo(m_textureMeta);
    VkDescriptorBufferInfo texVariants = bufferInfo(m_textureVariants);
    const VkWriteDescriptorSet writes[] = {
        writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &views),
        writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &chunks),
        writeBuffer(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &arena),
        writeImage(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &tex),
        writeBuffer(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &texMeta),
        writeBuffer(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &texVariants),
    };
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_chunkPipeLayout, 0,
                              static_cast<u32>(std::size(writes)), writes);
    const DrawPush push{view, m_textureLayers};
    vkCmdPushConstants(cmd, m_chunkPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    if (sky) { // first pass of the view: sky behind everything
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyPipe);
        vkCmdSetDepthTestEnable(cmd, VK_FALSE);
        vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_chunkPipe);
    }
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    vkCmdSetDepthCompareOp(cmd, reverseZ ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdBindIndexBuffer(cmd, m_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexedIndirectCount(cmd, m_draws.buffer, static_cast<VkDeviceSize>(view) * m_maxDraws * kDrawCmdBytes,
                                  m_counters.buffer, static_cast<VkDeviceSize>(view) * kCountersPerView * sizeof(u32),
                                  m_maxDraws, kDrawCmdBytes);
    vkCmdEndRendering(cmd);
}

void VulkanRenderer::recordFluids(VkCommandBuffer cmd, Frame& f, u32 view, const View& v) {
    if (m_fluidSlots.empty())
        return;
    // CPU culling: few chunks hold fluid, and they must be sorted for blending.
    const GpuView g = makeGpuView(v, view, m_extent);
    m_fluidDraws.clear();
    const vec3 half(static_cast<f32>(world::kChunkSize) * 0.5f);
    for (u32 s : m_fluidSlots) {
        const ChunkSlot& cs = m_table.slot(s);
        if (!cs.live || m_pendingCopyOfSlot[s] != kNoSlot || !chunkPassesFrustum(cs.coord, g))
            continue;
        const vec3 c = chunkRelativeMin(cs.coord, g) + half;
        m_fluidDraws.emplace_back(glm::dot(c, c), s);
    }
    if (m_fluidDraws.empty())
        return;
    std::sort(m_fluidDraws.begin(), m_fluidDraws.end(),
              [](const auto& a, const auto& b) { return a.first > b.first || (a.first == b.first && a.second < b.second); });

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_fluidPipe);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    vkCmdSetDepthCompareOp(cmd, isReverseZ(v.projMatrix) ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
    VkDescriptorBufferInfo viewsInfo = bufferInfo(f.views);
    VkDescriptorBufferInfo chunks = bufferInfo(m_chunks);
    VkDescriptorBufferInfo arena = bufferInfo(m_arena);
    VkDescriptorImageInfo tex{m_textureSampler, m_textures.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    // chunk_fluid.frag reads the texture meta (water tint) like chunk.frag does.
    VkDescriptorBufferInfo texMeta = bufferInfo(m_textureMeta);
    VkDescriptorBufferInfo variants = bufferInfo(m_textureVariants);
    const VkWriteDescriptorSet writes[] = {
        writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &viewsInfo),
        writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &chunks),
        writeBuffer(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &arena),
        writeImage(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &tex),
        writeBuffer(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &texMeta),
        writeBuffer(5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &variants),
    };
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_chunkPipeLayout, 0,
                              static_cast<u32>(std::size(writes)), writes);
    const DrawPush push{view, m_textureLayers};
    vkCmdPushConstants(cmd, m_chunkPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, m_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    for (const auto& [dist, s] : m_fluidDraws) {
        const ChunkSlot& cs = m_table.slot(s);
        u32 first = cs.range.offset + (cs.quadCount - m_slotFluidQuads[s]);
        u32 left = m_slotFluidQuads[s];
        while (left > 0) {
            const u32 n = std::min(left, kMaxQuadsPerDraw);
            vkCmdDrawIndexed(cmd, n * 6, 1, 0, static_cast<i32>(first * 4), s);
            first += n;
            left -= n;
        }
        m_stats.quadsDrawn += m_slotFluidQuads[s];
    }
}

void VulkanRenderer::recordHiZ(VkCommandBuffer cmd, u32 view, const PixelRect& rect, bool reverseZ) {
    HiZ& h = m_hiz[view];
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_hizPipe);
    // The previous frame's cull reads are done before we overwrite the pyramid.
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    uvec2 srcSize{rect.width, rect.height};
    for (u32 m = 0; m < h.mipViews.size(); ++m) {
        const uvec2 dstSize = glm::max(h.size >> m, uvec2(1));
        VkDescriptorImageInfo src{};
        src.sampler = m_pointSampler;
        if (m == 0) {
            src.imageView = m_depth.view;
            src.imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
        } else {
            src.imageView = h.mipViews[m - 1];
            src.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        VkDescriptorImageInfo dst{VK_NULL_HANDLE, h.mipViews[m], VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet writes[] = {
            writeImage(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &src),
            writeImage(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dst),
        };
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_hizPipeLayout, 0, 2, writes);
        const HizPush push{m == 0 ? ivec2(rect.x, rect.y) : ivec2(0), ivec2(srcSize), ivec2(dstSize), 0,
                           reverseZ ? 1u : 0u};
        vkCmdPushConstants(cmd, m_hizPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, (dstSize.x + 7) / 8, (dstSize.y + 7) / 8, 1);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        srcSize = dstSize;
    }
}

void VulkanRenderer::render(std::span<const View> allViews) {
    DC_PROFILE_ZONE();
    VkDevice dev = m_device->device();
    const std::span<const View> views = allViews.first(std::min<usize>(allViews.size(), kMaxViews));

    if (m_needResize) {
        vkDeviceWaitIdle(dev);
        for (Frame& fr : m_frames)
            waitForFrame(fr);
        const uvec2 size = m_extent;
        if (m_offscreen) {
            m_device->destroy(m_color);
            m_device->destroy(m_depth);
        } else {
            m_device->destroy(m_depth);
        }
        if (!createTarget(size)) {
            DC_LOG_ERROR("render: could not recreate the render target");
            return;
        }
        m_needResize = false;
        m_hasRendered = false;
    }
    if (!m_offscreen && m_window) {
        const uvec2 fb = m_window->framebufferSize();
        if (fb.x == 0 || fb.y == 0)
            return; // minimised
    }

    Frame& f = currentFrame();
    waitForFrame(f);
    const auto cpuStart = std::chrono::steady_clock::now(); // excludes waiting for the GPU

    // Acquire the target image.
    u32 imageIndex = 0;
    VkImage colorImage = m_color.image;
    m_currentColorView = m_color.view;
    if (!m_offscreen) {
        auto* sc = static_cast<vkb::Swapchain*>(m_swapchain);
        const VkResult r = vkAcquireNextImageKHR(dev, sc->swapchain, UINT64_MAX, f.acquired, VK_NULL_HANDLE,
                                                 &imageIndex);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            m_needResize = true;
            m_extent = m_window->framebufferSize();
            return;
        }
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            DC_LOG_ERROR("render: vkAcquireNextImageKHR failed: {}", resultName(r));
            return;
        }
        colorImage = m_swapImages[imageIndex];
        m_currentColorView = m_swapViews[imageIndex];
    }

    // Per-view constants and pyramids.
    auto* gpuViews = static_cast<GpuView*>(f.views.mapped);
    for (u32 v = 0; v < views.size(); ++v) {
        GpuView g = makeGpuView(views[v], v, m_extent);
        const f32 camY = views[v].position.y;
        applyAtmosphere(g,
                        applyNightVision(applyTimeOfDay(sampleAtmosphere(m_bands, camY), camY, views[v].timeOfDay),
                                         views[v].nightVision),
                        sunDirectionFor(views[v].timeOfDay));
        const PixelRect rect = viewportPixels(views[v].viewport, m_extent);
        const uvec2 hizSize{prevPow2(rect.width), prevPow2(rect.height)};
        if (!ensureHiZ(v, hizSize))
            return;
        g.hiz.x = static_cast<f32>(hizSize.x);
        g.hiz.y = static_cast<f32>(hizSize.y);
        g.hiz.z = static_cast<f32>(m_hiz[v].mipViews.size());
        gpuViews[v] = g;
    }
    for (u32 v = static_cast<u32>(views.size()); v < kMaxViews; ++v)
        if (!m_hiz[v].image.image && !ensureHiZ(v, uvec2(1)))
            return; // descriptors need a valid pyramid even for unused views
    vmaFlushAllocation(m_device->allocator(), f.views.allocation, 0, VK_WHOLE_SIZE);
    f.uiCount = static_cast<u32>(m_uiQuads.size());
    f.worldQuadCount = static_cast<u32>(m_worldQuads.size());
    f.worldQuadMultiplyCount = static_cast<u32>(std::count_if(m_worldQuads.begin(), m_worldQuads.end(), [](const WorldQuad& q) {
        return q.texture == UiTexture::Multiply;
    }));
    if (f.uiCount > 0) {
        std::memcpy(f.ui.mapped, m_uiQuads.data(), m_uiQuads.size() * sizeof(UiQuad));
        vmaFlushAllocation(m_device->allocator(), f.ui.allocation, 0, VK_WHOLE_SIZE);
    }
    if (f.worldQuadCount > 0) {
        std::memcpy(f.worldQuads.mapped, m_worldQuads.data(), m_worldQuads.size() * sizeof(WorldQuad));
        vmaFlushAllocation(m_device->allocator(), f.worldQuads.allocation, 0, VK_WHOLE_SIZE);
    }

    // Record.
    vkResetCommandPool(dev, f.pool, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    vkCmdResetQueryPool(f.cmd, f.timestamps, 0, 2);
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.timestamps, 0);
    recordUploads(f.cmd);
    recordFrame(f.cmd, f, views, colorImage, m_currentColorView);
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.timestamps, 1);
    vkEndCommandBuffer(f.cmd);

    // Submit.
    VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cbi.commandBuffer = f.cmd;
    VkSemaphoreSubmitInfo waitInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    waitInfo.semaphore = f.acquired;
    waitInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSemaphoreSubmitInfo signalInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signalInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &cbi;
    if (!m_offscreen) {
        signalInfo.semaphore = m_renderDone[imageIndex];
        si.waitSemaphoreInfoCount = 1;
        si.pWaitSemaphoreInfos = &waitInfo;
        si.signalSemaphoreInfoCount = 1;
        si.pSignalSemaphoreInfos = &signalInfo;
    }
    vkResetFences(dev, 1, &f.fence);
    const VkResult submit = vkQueueSubmit2(m_device->queue(), 1, &si, f.fence);
    if (submit != VK_SUCCESS) {
        DC_LOG_ERROR("render: vkQueueSubmit2 failed: {}", resultName(submit));
        return;
    }
    f.submitted = true;
    f.waited = false;
    f.viewCount = static_cast<u32>(views.size());
    m_hasRendered = true;

    if (!m_offscreen) {
        auto* sc = static_cast<vkb::Swapchain*>(m_swapchain);
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m_renderDone[imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &sc->swapchain;
        pi.pImageIndices = &imageIndex;
        const VkResult r = vkQueuePresentKHR(m_device->queue(), &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
            m_needResize = true;
            m_extent = m_window->framebufferSize();
        }
    }

    f.cpuMs = msSince(cpuStart);
    m_frameIndex = (m_frameIndex + 1) % static_cast<u32>(m_frames.size());
}

void VulkanRenderer::recordFrame(VkCommandBuffer cmd, Frame& f, std::span<const View> views, VkImage colorImage,
                                 VkImageView colorView) {
    std::array<u32, kMaxViews + 1> lineRanges{};
    buildLines(views, f, lineRanges);
    m_frameEntityBoxes = static_cast<u32>(std::min<usize>(m_entityBoxes.size(), m_desc.maxEntityBoxes));
    if (m_frameEntityBoxes > 0) {
        std::memcpy(f.entities.mapped, m_entityBoxes.data(), m_frameEntityBoxes * sizeof(EntityBox));
        vmaFlushAllocation(m_device->allocator(), f.entities.allocation, 0, VK_WHOLE_SIZE);
    }
    m_frameModelInstances = static_cast<u32>(m_modelInstances.size());
    if (m_frameModelInstances > 0) {
        std::memcpy(f.models.mapped, m_modelInstances.data(), m_frameModelInstances * sizeof(ModelInstance));
        vmaFlushAllocation(m_device->allocator(), f.models.allocation, 0, VK_WHOLE_SIZE);
    }
    const bool reverseZ0 = !views.empty() && isReverseZ(views[0].projMatrix);

    // Earlier work (previous frames, uploads) is done with every buffer we overwrite below.
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    // Clear the whole target, reset the per-view counters.
    imageBarrier(cmd, colorImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkImageSubresourceRange depthRange{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, colorImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &kClearColor, 1, &colorRange);
    const VkClearDepthStencilValue depthClear{reverseZ0 ? 0.0f : 1.0f, 0};
    vkCmdClearDepthStencilImage(cmd, m_depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &depthClear, 1,
                                &depthRange);
    vkCmdFillBuffer(cmd, m_counters.buffer, 0, VK_WHOLE_SIZE, 0);
    imageBarrier(cmd, colorImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    for (u32 v = 0; v < views.size(); ++v) {
        const PixelRect rect = viewportPixels(views[v].viewport, m_extent);
        const bool reverseZ = isReverseZ(views[v].projMatrix);
        if (!m_occlusion) {
            recordCull(cmd, f, v, 2);
            recordChunkDraw(cmd, f, v, rect, reverseZ, true);
            continue;
        }
        // Phase 0: what was visible last frame.
        recordCull(cmd, f, v, 0);
        recordChunkDraw(cmd, f, v, rect, reverseZ, true);
        // Depth pyramid from this view's depth.
        imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL, depthStages,
                     VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        recordHiZ(cmd, v, rect, reverseZ);
        // Reset this view's draw count; the early draws must have consumed the list first.
        memoryBarrier(cmd, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                      VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdFillBuffer(cmd, m_counters.buffer, static_cast<VkDeviceSize>(v) * kCountersPerView * sizeof(u32),
                        sizeof(u32), 0);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
                      VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        // Phase 1: test everything in the frustum against the pyramid.
        recordCull(cmd, f, v, 1);
        imageBarrier(cmd, m_depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                     VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, depthStages,
                     VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        recordChunkDraw(cmd, f, v, rect, reverseZ, false);
    }

    // Debug lines, highlight boxes and crosshairs.
    for (u32 v = 0; v < views.size(); ++v) {
        const PixelRect rect = viewportPixels(views[v].viewport, m_extent);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = colorView;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = m_depth.view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{rect.x, rect.y}, {rect.width, rect.height}};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &color;
        ri.pDepthAttachment = &depth;
        vkCmdBeginRendering(cmd, &ri);
        const VkViewport vp{static_cast<f32>(rect.x), static_cast<f32>(rect.y), static_cast<f32>(rect.width),
                            static_cast<f32>(rect.height), 0.0f, 1.0f};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
        recordWorldQuads(cmd, f, v, isReverseZ(views[v].projMatrix));
        recordEntities(cmd, f, v, isReverseZ(views[v].projMatrix));
        recordModels(cmd, f, v, isReverseZ(views[v].projMatrix));
        recordFluids(cmd, f, v, views[v]);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipe);
        VkDescriptorBufferInfo viewsInfo = bufferInfo(f.views);
        const VkWriteDescriptorSet w = writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &viewsInfo);
        vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_linePipeLayout, 0, 1, &w);
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &f.lines.buffer, &zero);
        vkCmdSetDepthCompareOp(cmd, isReverseZ(views[v].projMatrix) ? VK_COMPARE_OP_GREATER_OR_EQUAL
                                                                    : VK_COMPARE_OP_LESS_OR_EQUAL);
        vkCmdSetDepthTestEnable(cmd, VK_TRUE);
        DrawPush push{v, 0};
        vkCmdPushConstants(cmd, m_linePipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
        auto drawRange = [&](u32 first, u32 end) {
            end = std::min(end, kMaxLineVertices);
            if (end > first)
                vkCmdDraw(cmd, end - first, 1, first, 0);
        };
        drawRange(0, lineRanges[0]);
        drawRange(lineRanges[v], lineRanges[v + 1]);
        if (views[v].drawCrosshair) {
            vkCmdSetDepthTestEnable(cmd, VK_FALSE);
            push.extra = 1;
            vkCmdPushConstants(cmd, m_linePipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
            const u32 first = lineRanges[views.size()] + v * 4;
            drawRange(first, first + 4);
        }
        if (m_hudRanges[v + 1] > m_hudRanges[v]) {
            vkCmdSetDepthTestEnable(cmd, VK_FALSE);
            push.extra = 1;
            vkCmdPushConstants(cmd, m_linePipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
            drawRange(m_hudRanges[v], m_hudRanges[v + 1]);
        }
        vkCmdEndRendering(cmd);
    }
    recordUi(cmd, f, colorView);

    // Hand the image over and copy the counters out for stats().
    if (m_offscreen)
        imageBarrier(cmd, colorImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_READ_BIT);
    else
        imageBarrier(cmd, colorImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    const VkBufferCopy counters{0, 0, m_counters.size};
    vkCmdCopyBuffer(cmd, m_counters.buffer, f.counters.buffer, 1, &counters);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                  VK_ACCESS_2_HOST_READ_BIT);
}

void VulkanRenderer::recordWorldQuads(VkCommandBuffer cmd, Frame& f, u32 view, bool reverseZ) {
    if (f.worldQuadCount == 0)
        return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_worldQuadPipe);
    const VkDescriptorBufferInfo viewsInfo = bufferInfo(f.views);
    const VkDescriptorBufferInfo quadsInfo = bufferInfo(f.worldQuads);
    const VkDescriptorBufferInfo metaInfo = bufferInfo(m_textureMeta);
    const VkDescriptorImageInfo blocks{m_pointSampler, m_textures.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo font{m_pointSampler, m_font.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet w[] = {
        writeBuffer(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &viewsInfo),
        writeBuffer(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &quadsInfo),
        writeImage(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &blocks),
        writeImage(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &font),
        writeBuffer(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &metaInfo),
    };
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_worldQuadPipeLayout, 0,
                              static_cast<u32>(std::size(w)), w);
    vkCmdSetDepthCompareOp(cmd, reverseZ ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    const DrawPush push{view, m_textureLayers};
    vkCmdPushConstants(cmd, m_worldQuadPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, m_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, f.worldQuadCount * 6, 1, 0, 0, 0);
    // Darkening quads (UiTexture::Multiply) over everything opaque, same descriptors.
    if (f.worldQuadMultiplyCount > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_worldQuadMultiplyPipe);
        vkCmdSetDepthCompareOp(cmd, reverseZ ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL);
        vkCmdSetDepthTestEnable(cmd, VK_TRUE);
        vkCmdDrawIndexed(cmd, f.worldQuadCount * 6, 1, 0, 0, 0);
    }
}

void VulkanRenderer::recordUi(VkCommandBuffer cmd, Frame& f, VkImageView colorView) {
    if (f.uiCount == 0)
        return;
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = colorView;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = m_depth.view;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {m_extent.x, m_extent.y}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &color;
    ri.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &ri);
    const VkViewport vp{0.0f, 0.0f, static_cast<f32>(m_extent.x), static_cast<f32>(m_extent.y), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_uiPipe);
    vkCmdSetDepthTestEnable(cmd, VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
    const VkDescriptorBufferInfo quadsInfo = bufferInfo(f.ui);
    const VkDescriptorImageInfo blocks{m_pointSampler, m_textures.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo font{m_pointSampler, m_font.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet w[] = {
        writeBuffer(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &quadsInfo),
        writeImage(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &blocks),
        writeImage(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &font),
    };
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_uiPipeLayout, 0, static_cast<u32>(std::size(w)),
                              w);
    const UiPush push{vec2(1.0f / static_cast<f32>(m_extent.x), 1.0f / static_cast<f32>(m_extent.y)),
                      m_textureLayers, 0};
    vkCmdPushConstants(cmd, m_uiPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    vkCmdBindIndexBuffer(cmd, m_indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, f.uiCount * 6, 1, 0, 0, 0);
    vkCmdEndRendering(cmd);
}

bool VulkanRenderer::readback(std::vector<u8>& rgba, uvec2& size) {
    if (!m_offscreen || !m_hasRendered)
        return false;
    waitIdle();
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(m_extent.x) * m_extent.y * 4;
    Buffer buf;
    if (!m_device->createBuffer(buf, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, MemoryUse::Readback, "readback"))
        return false;
    const bool ok = m_device->immediate([&](VkCommandBuffer cmd) {
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {m_extent.x, m_extent.y, 1};
        vkCmdCopyImageToBuffer(cmd, m_color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf.buffer, 1, &region);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                      VK_ACCESS_2_HOST_READ_BIT);
    });
    if (ok) {
        vmaInvalidateAllocation(m_device->allocator(), buf.allocation, 0, VK_WHOLE_SIZE);
        rgba.resize(bytes);
        std::memcpy(rgba.data(), buf.mapped, bytes);
        size = m_extent;
    }
    m_device->destroy(buf);
    return ok;
}

} // namespace dc::render::vk
