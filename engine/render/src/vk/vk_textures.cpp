// Block texture array: one layer per BlockRegistry texture, loaded from PNG.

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
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wduplicated-branches"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG // glTF model textures (vk_models.cpp)
#define STBI_NO_STDIO_OVERRIDE
#include <stb_image.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "dc/core/file.hpp"
#include "font8x8.hpp"
#include "vk_renderer.hpp"

namespace dc::render::vk {
namespace {

// Magenta/black checkerboard, 4x4 cells: the "missing texture" pattern.
void fillMissing(u8* dst, u32 w, u32 h) {
    for (u32 y = 0; y < h; ++y) {
        for (u32 x = 0; x < w; ++x) {
            const bool on = (((x * 4) / w) + ((y * 4) / h)) % 2 == 0;
            u8* p = dst + (y * w + x) * 4;
            p[0] = on ? 255 : 0;
            p[1] = 0;
            p[2] = on ? 255 : 0;
            p[3] = 255;
        }
    }
}

struct Decoded {
    std::vector<u8> pixels;
    u32 width = 0;
    u32 height = 0;
};

Decoded decodePng(const std::filesystem::path& path) {
    Decoded d;
    auto bytes = fs::readBinary(path);
    if (!bytes || bytes->empty() || bytes->size() > static_cast<usize>(std::numeric_limits<int>::max()))
        return d;
    int w = 0, h = 0, comp = 0;
    stbi_uc* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes->data()),
                                        static_cast<int>(bytes->size()), &w, &h, &comp, 4);
    if (!px)
        return d;
    d.width = static_cast<u32>(w);
    d.height = static_cast<u32>(h);
    d.pixels.assign(px, px + static_cast<usize>(w) * static_cast<usize>(h) * 4);
    stbi_image_free(px);
    return d;
}

} // namespace

bool VulkanRenderer::createDefaultTextures() {
    std::vector<u8> px(16 * 16 * 4);
    fillMissing(px.data(), 16, 16);
    return uploadTextureArray(px, 16, 16, 1);
}

bool VulkanRenderer::loadBlockTextures(std::span<const std::string> names, const std::filesystem::path& dir) {
    const u32 maxLayers = m_device->properties().limits.maxImageArrayLayers;
    const u32 layers = std::clamp<u32>(static_cast<u32>(names.size()), 1u, maxLayers);
    if (names.size() > maxLayers)
        DC_LOG_WARN("render: {} block textures, device limit is {} layers", names.size(), maxLayers);

    std::vector<Decoded> decoded(layers);
    u32 w = 0, h = 0;
    u32 missing = 0;
    for (u32 i = 0; i < layers && i < names.size(); ++i) {
        decoded[i] = decodePng(dir / (names[i] + ".png"));
        if (decoded[i].width == 0) {
            ++missing;
            continue;
        }
        if (w == 0) {
            w = decoded[i].width;
            h = decoded[i].height;
        }
    }
    if (w == 0) {
        w = 16;
        h = 16;
    }
    std::vector<u8> all(static_cast<usize>(w) * h * 4 * layers);
    for (u32 i = 0; i < layers; ++i) {
        u8* dst = all.data() + static_cast<usize>(w) * h * 4 * i;
        const Decoded& d = decoded[i];
        if (d.width == w && d.height == h) {
            std::memcpy(dst, d.pixels.data(), d.pixels.size());
            fillSeeThroughTexels(std::span(dst, d.pixels.size()));
        } else {
            if (d.width != 0)
                DC_LOG_WARN("render: texture '{}' is {}x{}, expected {}x{}", names[i], d.width, d.height, w, h);
            fillMissing(dst, w, h);
        }
    }
    if (missing > 0)
        DC_LOG_WARN("render: {} of {} block textures missing in {}", missing, names.size(), dir.string());
    return uploadTextureArray(all, w, h, layers);
}

bool VulkanRenderer::uploadTextureArray(const std::vector<u8>& rgba, u32 width, u32 height, u32 layers) {
    Device& dev = *m_device;
    vkDeviceWaitIdle(dev.device()); // the old array may be in use by in-flight frames
    dev.destroy(m_textures);

    const u32 mips = static_cast<u32>(std::bit_width(std::max(width, height)));
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_SRGB;
    ci.extent = {width, height, 1};
    ci.mipLevels = mips;
    ci.arrayLayers = layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!dev.createImage(m_textures, ci, VK_IMAGE_ASPECT_COLOR_BIT, "block textures"))
        return false;
    // Always view as an array, even with one layer.
    vkDestroyImageView(dev.device(), m_textures.view, nullptr);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = m_textures.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = ci.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, layers};
    DC_VK_TRY(vkCreateImageView(dev.device(), &vi, nullptr, &m_textures.view), false);

    Buffer staging;
    if (!dev.createBuffer(staging, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload,
                          "texture staging"))
        return false;
    std::memcpy(staging.mapped, rgba.data(), rgba.size());
    vmaFlushAllocation(dev.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);

    const bool ok = dev.immediate([&](VkCommandBuffer cmd) {
        auto barrier = [&](u32 mip, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 srcStage,
                           VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.srcStageMask = srcStage;
            b.srcAccessMask = srcAccess;
            b.dstStageMask = dstStage;
            b.dstAccessMask = dstAccess;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = m_textures.image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, layers};
            VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            di.imageMemoryBarrierCount = 1;
            di.pImageMemoryBarriers = &b;
            vkCmdPipelineBarrier2(cmd, &di);
        };
        for (u32 m = 0; m < mips; ++m)
            barrier(m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
        region.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, m_textures.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &region);
        // Mip chain by successive linear blits.
        i32 w = static_cast<i32>(width), h = static_cast<i32>(height);
        for (u32 m = 1; m < mips; ++m) {
            barrier(m - 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT);
            const i32 nw = std::max(1, w / 2), nh = std::max(1, h / 2);
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m - 1, 0, layers};
            blit.srcOffsets[1] = {w, h, 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, layers};
            blit.dstOffsets[1] = {nw, nh, 1};
            vkCmdBlitImage(cmd, m_textures.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_textures.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            barrier(m - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            w = nw;
            h = nh;
        }
        barrier(mips - 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    });
    dev.destroy(staging);
    m_textureLayers = layers;
    return ok;
}

bool VulkanRenderer::createFontAtlas() {
    Device& dev = *m_device;
    constexpr u32 g = kFontGlyphPx, w = kFontColumns * g, h = kFontRows * g;
    std::vector<u8> px(static_cast<usize>(w) * h * 4, 0);
    for (u32 c = 0; c < 95; ++c) {
        const u32 ox = (c % kFontColumns) * g, oy = (c / kFontColumns) * g;
        for (u32 y = 0; y < g; ++y)
            for (u32 x = 0; x < g; ++x) {
                if (((kFont8x8[c][y] >> x) & 1u) == 0)
                    continue;
                u8* d = px.data() + (static_cast<usize>(oy + y) * w + ox + x) * 4;
                d[0] = d[1] = d[2] = d[3] = 255;
            }
    }
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!dev.createImage(m_font, ci, VK_IMAGE_ASPECT_COLOR_BIT, "ui font"))
        return false;
    Buffer staging;
    if (!dev.createBuffer(staging, px.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUse::Upload, "font staging"))
        return false;
    std::memcpy(staging.mapped, px.data(), px.size());
    vmaFlushAllocation(dev.allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
    const bool ok = dev.immediate([&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_font.image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.imageMemoryBarrierCount = 1;
        di.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &di);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, m_font.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier2(cmd, &di);
    });
    dev.destroy(staging);
    return ok;
}

} // namespace dc::render::vk
