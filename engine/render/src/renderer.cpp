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

void fillSeeThroughTexels(std::span<u8> rgba) {
    // Chunks draw without alpha (opaque pass), so give see-through texels a
    // dark shade of the texture's own colour instead of whatever RGB the PNG
    // stored (usually black). Leaves then read as dense foliage.
    u64 sum[3] = {0, 0, 0};
    u64 count = 0;
    for (usize i = 0; i + 3 < rgba.size(); i += 4) {
        if (rgba[i + 3] >= 128) {
            sum[0] += rgba[i];
            sum[1] += rgba[i + 1];
            sum[2] += rgba[i + 2];
            ++count;
        }
    }
    if (count == 0 || count * 4 == rgba.size())
        return; // fully see-through or fully opaque: leave as is
    u8 fill[3];
    for (int c = 0; c < 3; ++c)
        fill[c] = static_cast<u8>(sum[c] / count * 45 / 100);
    for (usize i = 0; i + 3 < rgba.size(); i += 4) {
        if (rgba[i + 3] < 128) {
            rgba[i] = fill[0];
            rgba[i + 1] = fill[1];
            rgba[i + 2] = fill[2]; // alpha stays: the cutout path discards these texels
        }
    }
}

} // namespace dc::render
