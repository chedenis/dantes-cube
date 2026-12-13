// Textured models (avatars): mesh + texture upload. Drawing is in
// vk_renderer.cpp (recordModels), next to the entity boxes.

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <stb_image.h> // implementation (PNG + JPEG) lives in vk_textures.cpp
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "vk_renderer.hpp"

namespace dc::render::vk {

bool VulkanRenderer::uploadModelTexture(Image& out, std::span<const u8> rgba, u32 width, u32 height) {
    Device& dev = *m_device;
    const u32 mips = static_cast<u32>(std::bit_width(std::max(width, height)));
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_SRGB;
    ci.extent = {width, height, 1};
    ci.mipLevels = mips;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!dev.createImage(out, ci, VK_IMAGE_ASPECT_COLOR_BIT, "model texture"))
        return false;

    Buffer staging;
    if (!dev.createBuffer(staging, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
                          "model texture staging"))
        return false;
    std::memcpy(staging.mapped, rgba.data(), rgba.size());
    vmaFlushAllocation(dev.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);

    const VkImage image = out.image;
    const bool ok = dev.immediate([&](VkCommandBuffer cmd) {
        auto barrier = [&](u32 mip, u32 count, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
                           VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.srcStageMask = srcStage;
            b.srcAccessMask = srcAccess;
            b.dstStageMask = dstStage;
            b.dstAccessMask = dstAccess;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, count, 0, 1};
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.imageMemoryBarrierCount = 1;
            di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cmd, &di);
        };
        barrier(0, mips, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        i32 w = static_cast<i32>(width), h = static_cast<i32>(height);
        for (u32 m = 1; m < mips; ++m) {
            barrier(m - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT);
            const i32 nw = std::max(1, w / 2), nh = std::max(1, h / 2);
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m - 1, 0, 1};
            blit.srcOffsets[1] = {w, h, 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
            blit.dstOffsets[1] = {nw, nh, 1};
            vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            barrier(m - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            w = nw;
            h = nh;
        }
        barrier(mips - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    dev.destroy(staging);
    return ok;
}

ModelId VulkanRenderer::addModel(const ModelMesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3)
        return kNoModel;
    for (u32 i : mesh.indices)
        if (i >= mesh.vertices.size()) {
            DC_LOG_ERROR("render: model index {} out of range ({} vertices)", i, mesh.vertices.size());
            return kNoModel;
        }

    // Base colour: raw RGBA, else decode PNG/JPEG, else white.
    std::vector<u8> decoded;
    std::span<const u8> rgba = mesh.rgba;
    u32 w = mesh.width, h = mesh.height;
    if (rgba.empty() || rgba.size() < static_cast<usize>(w) * h * 4 || w == 0 || h == 0) {
        rgba = {};
        if (!mesh.encodedImage.empty() &&
            mesh.encodedImage.size() <= static_cast<usize>(std::numeric_limits<int>::max())) {
            int iw = 0, ih = 0, comp = 0;
            stbi_uc* px = stbi_load_from_memory(mesh.encodedImage.data(), static_cast<int>(mesh.encodedImage.size()),
                                                &iw, &ih, &comp, 4);
            if (px) {
                decoded.assign(px, px + static_cast<usize>(iw) * static_cast<usize>(ih) * 4);
                stbi_image_free(px);
                w = static_cast<u32>(iw);
                h = static_cast<u32>(ih);
                rgba = decoded;
            } else {
                DC_LOG_WARN("render: model texture could not be decoded: {}", stbi_failure_reason());
            }
        }
        if (rgba.empty()) {
            decoded.assign(4 * 4 * 4, 255);
            w = h = 4;
            rgba = decoded;
        }
    }

    Device& dev = *m_device;
    GpuModel m;
    m.indexCount = static_cast<u32>(mesh.indices.size());
    m.footHeight = std::max(mesh.footHeight, 0.0f);
    const VkDeviceSize vbytes = mesh.vertices.size_bytes(), ibytes = mesh.indices.size_bytes();
    Buffer staging;
    bool ok = dev.createBuffer(m.vertices, vbytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               MemoryUse::GpuOnly, "model vertices") &&
              dev.createBuffer(m.indices, ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               MemoryUse::GpuOnly, "model indices") &&
              dev.createBuffer(staging, vbytes + ibytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
                               "model staging");
    if (ok) {
        std::memcpy(staging.mapped, mesh.vertices.data(), vbytes);
        std::memcpy(static_cast<u8*>(staging.mapped) + vbytes, mesh.indices.data(), ibytes);
        vmaFlushAllocation(dev.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
        ok = dev.immediate([&](VkCommandBuffer cmd) {
            const VkBufferCopy vc{0, 0, vbytes}, ic{vbytes, 0, ibytes};
            vkCmdCopyBuffer(cmd, staging.buffer, m.vertices.buffer, 1, &vc);
            vkCmdCopyBuffer(cmd, staging.buffer, m.indices.buffer, 1, &ic);
            VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            b.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT;
            b.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.memoryBarrierCount = 1;
            di.pMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cmd, &di);
        });
    }
    dev.destroy(staging);
    ok = ok && uploadModelTexture(m.texture, rgba, w, h);
    if (!ok) {
        dev.destroy(m.vertices);
        dev.destroy(m.indices);
        dev.destroy(m.texture);
        DC_LOG_ERROR("render: model upload failed");
        return kNoModel;
    }
    m_models.push_back(m);
    DC_LOG_INFO("render: model {} uploaded ({} vertices, {} triangles, {}x{} texture)", m_models.size(),
                mesh.vertices.size(), mesh.indices.size() / 3, w, h);
    return static_cast<ModelId>(m_models.size());
}

} // namespace dc::render::vk
