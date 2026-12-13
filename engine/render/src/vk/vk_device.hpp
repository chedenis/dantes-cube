#pragma once
// Vulkan 1.3 instance + device + VMA allocator, created with vk-bootstrap.

#include <atomic>
#include <memory>
#include <vector>

#include "vk_common.hpp"

namespace dc::platform {
class Window;
}

namespace dc::render::vk {

class Device : NonCopyable {
public:
    // window == nullptr creates a headless device (offscreen rendering).
    static std::unique_ptr<Device> create(platform::Window* window, bool validation);
    ~Device();

    VkInstance instance() const { return m_instance; }
    VkPhysicalDevice physical() const { return m_physical; }
    VkDevice device() const { return m_device; }
    VkQueue queue() const { return m_queue; }
    u32 queueFamily() const { return m_queueFamily; }
    VkSurfaceKHR surface() const { return m_surface; }
    VmaAllocator allocator() const { return m_allocator; }
    const VkPhysicalDeviceProperties& properties() const { return m_props; }
    void* vkbDevice() const { return m_vkbDevice; } // vkb::Device*, for the swapchain builder

    u32 validationMessages() const { return m_validationMessages.load(); }

    // Resource helpers. Host-visible buffers are persistently mapped.
    bool createBuffer(Buffer& out, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse mem, const char* name);
    void destroy(Buffer& b);
    bool createImage(Image& out, const VkImageCreateInfo& info, VkImageAspectFlags aspect, const char* name);
    void destroy(Image& img);
    VkImageView createView(VkImage image, VkFormat format, VkImageAspectFlags aspect, u32 baseMip, u32 mipCount,
                           u32 layers);
    void setName(VkObjectType type, u64 handle, const char* name);

    // Records and submits a one-off command buffer, then waits for it.
    template <class F> bool immediate(F&& record) {
        VkCommandBuffer cmd = beginImmediate();
        if (!cmd)
            return false;
        record(cmd);
        return endImmediate(cmd);
    }

private:
    Device() = default;
    VkCommandBuffer beginImmediate();
    bool endImmediate(VkCommandBuffer cmd);
    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                        VkDebugUtilsMessageTypeFlagsEXT type,
                                                        const VkDebugUtilsMessengerCallbackDataEXT* data, void* user);

    void* m_vkbInstance = nullptr; // vkb::Instance*
    void* m_vkbDevice = nullptr;   // vkb::Device*
    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_props{};
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    u32 m_queueFamily = 0;
    VmaAllocator m_allocator = nullptr;
    VkCommandPool m_immediatePool = VK_NULL_HANDLE;
    VkFence m_immediateFence = VK_NULL_HANDLE;
    bool m_debugUtils = false;
    std::atomic<u32> m_validationMessages{0};
};

} // namespace dc::render::vk
