#include "vk_device.hpp"

#include <VkBootstrap.h>

#include "dc/platform/window.hpp"

namespace dc::render::vk {

const char* resultName(VkResult r) {
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return "VkResult(other)";
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL Device::debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                     VkDebugUtilsMessageTypeFlagsEXT,
                                                     const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    auto* self = static_cast<Device*>(user);
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        // Loader chatter about unrelated ICDs is not a renderer problem.
        if (data->pMessageIdName && std::string_view(data->pMessageIdName).starts_with("Loader"))
            return VK_FALSE;
        if (self)
            self->m_validationMessages.fetch_add(1);
        DC_LOG_WARN("vulkan: {}", data->pMessage ? data->pMessage : "(no message)");
    }
    return VK_FALSE;
}

std::unique_ptr<Device> Device::create(platform::Window* window, bool validation) {
    if (volkInitialize() != VK_SUCCESS) {
        DC_LOG_WARN("render: no Vulkan loader found");
        return nullptr;
    }
    std::unique_ptr<Device> d(new Device());

    vkb::InstanceBuilder ib(vkGetInstanceProcAddr);
    ib.set_app_name("Dante's Cube").set_engine_name("dc").require_api_version(1, 3, 0);
    if (validation) {
        auto sys = vkb::SystemInfo::get_system_info(vkGetInstanceProcAddr);
        if (sys && sys->validation_layers_available) {
            ib.enable_validation_layers(true)
                .add_validation_feature_enable(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT)
                .set_debug_callback(&Device::debugCallback)
                .set_debug_callback_user_data_pointer(d.get())
                .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                              VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT);
            d->m_debugUtils = true;
        } else {
            DC_LOG_WARN("render: validation requested but the layers are not installed");
        }
    }
    if (window) {
        for (const char* ext : window->requiredVulkanInstanceExtensions())
            ib.enable_extension(ext);
    } else {
        ib.set_headless(true);
    }
    auto inst = ib.build();
    if (!inst) {
        DC_LOG_WARN("render: Vulkan 1.3 instance unavailable: {}", inst.error().message());
        return nullptr;
    }
    auto* vkbInst = new vkb::Instance(inst.value());
    d->m_vkbInstance = vkbInst;
    d->m_instance = vkbInst->instance;
    d->m_messenger = vkbInst->debug_messenger;
    volkLoadInstanceOnly(d->m_instance);

    if (window) {
        u64 surface = 0;
        if (!window->createVulkanSurface(d->m_instance, &surface)) {
            DC_LOG_WARN("render: window could not create a Vulkan surface");
            return nullptr;
        }
        d->m_surface = reinterpret_cast<VkSurfaceKHR>(surface);
    }

    VkPhysicalDeviceFeatures f10{};
    f10.multiDrawIndirect = VK_TRUE;
    f10.drawIndirectFirstInstance = VK_TRUE;
    VkPhysicalDeviceVulkan11Features f11{};
    f11.shaderDrawParameters = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12{};
    f12.drawIndirectCount = VK_TRUE;
    f12.hostQueryReset = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13{};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    // Newer glslang emits discard as OpDemoteToHelperInvocation (SPIR-V 1.6); core and required in 1.3.
    f13.shaderDemoteToHelperInvocation = VK_TRUE;

    vkb::PhysicalDeviceSelector sel(*vkbInst);
    sel.set_minimum_version(1, 3)
        .set_required_features(f10)
        .set_required_features_11(f11)
        .set_required_features_12(f12)
        .set_required_features_13(f13)
        .add_required_extension(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)
        .prefer_gpu_device_type(vkb::PreferredDeviceType::discrete)
        .allow_any_gpu_device_type(true);
    if (d->m_surface)
        sel.set_surface(d->m_surface); // headless instances need neither a surface nor VK_KHR_swapchain
    auto phys = sel.select();
    if (!phys) {
        DC_LOG_WARN("render: no suitable Vulkan 1.3 GPU: {}", phys.error().message());
        return nullptr;
    }
    d->m_physical = phys->physical_device;
    vkGetPhysicalDeviceProperties(d->m_physical, &d->m_props);

    auto dev = vkb::DeviceBuilder(phys.value()).build();
    if (!dev) {
        DC_LOG_WARN("render: device creation failed: {}", dev.error().message());
        return nullptr;
    }
    auto* vkbDev = new vkb::Device(dev.value());
    d->m_vkbDevice = vkbDev;
    d->m_device = vkbDev->device;
    volkLoadDevice(d->m_device);
    auto q = vkbDev->get_queue(vkb::QueueType::graphics);
    auto qi = vkbDev->get_queue_index(vkb::QueueType::graphics);
    if (!q || !qi) {
        DC_LOG_WARN("render: no graphics queue");
        return nullptr;
    }
    d->m_queue = q.value();
    d->m_queueFamily = qi.value();

    VmaVulkanFunctions fns{};
    fns.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    fns.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo ai{};
    ai.vulkanApiVersion = VK_API_VERSION_1_3;
    ai.physicalDevice = d->m_physical;
    ai.device = d->m_device;
    ai.instance = d->m_instance;
    ai.pVulkanFunctions = &fns;
    DC_VK_TRY(vmaCreateAllocator(&ai, &d->m_allocator), nullptr);

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = d->m_queueFamily;
    DC_VK_TRY(vkCreateCommandPool(d->m_device, &pci, nullptr, &d->m_immediatePool), nullptr);
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    DC_VK_TRY(vkCreateFence(d->m_device, &fci, nullptr, &d->m_immediateFence), nullptr);

    DC_LOG_INFO("render: Vulkan device '{}' (API {}.{}.{})", d->m_props.deviceName,
                VK_API_VERSION_MAJOR(d->m_props.apiVersion), VK_API_VERSION_MINOR(d->m_props.apiVersion),
                VK_API_VERSION_PATCH(d->m_props.apiVersion));
    return d;
}

Device::~Device() {
    if (m_device) {
        vkDeviceWaitIdle(m_device);
        if (m_immediateFence)
            vkDestroyFence(m_device, m_immediateFence, nullptr);
        if (m_immediatePool)
            vkDestroyCommandPool(m_device, m_immediatePool, nullptr);
        if (m_allocator)
            vmaDestroyAllocator(m_allocator);
    }
    if (m_vkbDevice) {
        auto* dev = static_cast<vkb::Device*>(m_vkbDevice);
        vkb::destroy_device(*dev);
        delete dev;
    }
    if (m_surface)
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    if (m_vkbInstance) {
        auto* inst = static_cast<vkb::Instance*>(m_vkbInstance);
        vkb::destroy_instance(*inst);
        delete inst;
    }
}

void Device::setName(VkObjectType type, u64 handle, const char* name) {
    if (!m_debugUtils || !name || !vkSetDebugUtilsObjectNameEXT)
        return;
    VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name;
    vkSetDebugUtilsObjectNameEXT(m_device, &info);
}

bool Device::createBuffer(Buffer& out, VkDeviceSize size, VkBufferUsageFlags usage, MemoryUse mem,
                          const char* name) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    if (mem == MemoryUse::Upload)
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    else if (mem == MemoryUse::Readback)
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    DC_VK_TRY(vmaCreateBuffer(m_allocator, &bi, &ai, &out.buffer, &out.allocation, &info), false);
    out.mapped = info.pMappedData;
    out.size = size;
    setName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<u64>(out.buffer), name);
    return true;
}

void Device::destroy(Buffer& b) {
    if (b.buffer)
        vmaDestroyBuffer(m_allocator, b.buffer, b.allocation);
    b = Buffer{};
}

VkImageView Device::createView(VkImage image, VkFormat format, VkImageAspectFlags aspect, u32 baseMip, u32 mipCount,
                               u32 layers) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {aspect, baseMip, mipCount, 0, layers};
    VkImageView view = VK_NULL_HANDLE;
    DC_VK_TRY(vkCreateImageView(m_device, &vi, nullptr, &view), VK_NULL_HANDLE);
    return view;
}

bool Device::createImage(Image& out, const VkImageCreateInfo& info, VkImageAspectFlags aspect, const char* name) {
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    DC_VK_TRY(vmaCreateImage(m_allocator, &info, &ai, &out.image, &out.allocation, nullptr), false);
    out.format = info.format;
    out.extent = {info.extent.width, info.extent.height};
    out.mips = info.mipLevels;
    out.layers = info.arrayLayers;
    out.view = createView(out.image, info.format, aspect, 0, info.mipLevels, info.arrayLayers);
    setName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<u64>(out.image), name);
    return out.view != VK_NULL_HANDLE;
}

void Device::destroy(Image& img) {
    if (img.view)
        vkDestroyImageView(m_device, img.view, nullptr);
    if (img.image)
        vmaDestroyImage(m_allocator, img.image, img.allocation);
    img = Image{};
}

VkCommandBuffer Device::beginImmediate() {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = m_immediatePool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    DC_VK_TRY(vkAllocateCommandBuffers(m_device, &ai, &cmd), VK_NULL_HANDLE);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    return cmd;
}

bool Device::endImmediate(VkCommandBuffer cmd) {
    vkEndCommandBuffer(cmd);
    VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cbi.commandBuffer = cmd;
    VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &cbi;
    vkResetFences(m_device, 1, &m_immediateFence);
    const VkResult r = vkQueueSubmit2(m_queue, 1, &si, m_immediateFence);
    if (r == VK_SUCCESS)
        vkWaitForFences(m_device, 1, &m_immediateFence, VK_TRUE, UINT64_MAX);
    vkFreeCommandBuffers(m_device, m_immediatePool, 1, &cmd);
    DC_VK_TRY(r, false);
    return true;
}

} // namespace dc::render::vk
