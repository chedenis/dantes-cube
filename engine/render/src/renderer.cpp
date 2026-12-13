// Backend selection for Renderer::create.

#include "dc/core/log.hpp"
#include "render_internal.hpp"

namespace dc::render {

void RendererInternal::debugBox(vec3 a, vec3 b, u32 c) {
    const vec3 p[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z},
                       {a.x, b.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
    for (int i = 0; i < 4; ++i) {
        debugLine(p[i], p[(i + 1) % 4], c);
        debugLine(p[i + 4], p[(i + 1) % 4 + 4], c);
        debugLine(p[i], p[i + 4], c);
    }
}

std::unique_ptr<Renderer> Renderer::create(platform::Window& window, const RendererDesc& desc) {
#if defined(DC_WITH_VULKAN)
    if (!window.isHeadless()) {
        if (auto r = createVulkanWindowRenderer(window, desc))
            return r;
        DC_LOG_WARN("render: Vulkan unavailable, falling back to the null renderer");
    }
#else
    (void)window;
    (void)desc;
    DC_LOG_INFO("render: null renderer (build with DC_WITH_VULKAN for the Vulkan backend)");
#endif
    return createNullRenderer();
}

#if !defined(DC_WITH_VULKAN)
bool writePng(const std::filesystem::path&, u32, u32, std::span<const u8>) { return false; }
#endif

std::unique_ptr<RendererInternal> createOffscreenRenderer(const OffscreenDesc& desc) {
#if defined(DC_WITH_VULKAN)
    return createVulkanOffscreenRenderer(desc);
#else
    (void)desc;
    return nullptr;
#endif
}

} // namespace dc::render
