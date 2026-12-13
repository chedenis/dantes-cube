#pragma once
// Vulkan includes and small helpers for the render backend. volk provides the
// function pointers (VK_NO_PROTOTYPES is defined for this target), VMA the memory.

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wparentheses"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <vk_mem_alloc.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "dc/core/log.hpp"
#include "dc/core/types.hpp"

namespace dc::render::vk {

const char* resultName(VkResult r);

} // namespace dc::render::vk

// Logs and returns `ret` from the calling function when a Vulkan call fails.
#define DC_VK_TRY(expr, ret)                                                                               \
    do {                                                                                                   \
        const VkResult dc_vk_result_ = (expr);                                                             \
        if (dc_vk_result_ != VK_SUCCESS) {                                                                 \
            DC_LOG_ERROR("render: {} failed: {}", #expr, ::dc::render::vk::resultName(dc_vk_result_));     \
            return ret;                                                                                    \
        }                                                                                                  \
    } while (false)

namespace dc::render::vk {

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void* mapped = nullptr; // persistently mapped when host visible
    VkDeviceSize size = 0;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView view = VK_NULL_HANDLE; // all mips / layers
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    u32 mips = 1;
    u32 layers = 1;
};

enum class MemoryUse { GpuOnly, Upload, Readback };

} // namespace dc::render::vk
