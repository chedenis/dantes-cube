// WS0 null backend: no window, no input. Lets the app and tests run headless.
// WS4 adds platform_sdl.cpp and makes Window::create pick SDL when DC_WITH_SDL is on.

#include <array>

#include "dc/core/log.hpp"
#include "dc/platform/window.hpp"

namespace dc::platform {
namespace {

class NullWindow final : public Window {
public:
    explicit NullWindow(const WindowDesc& d) : m_size(d.width, d.height) {}

    FrameEvents pollEvents() override {
        FrameEvents e;
        e.framebufferWidth = m_size.x;
        e.framebufferHeight = m_size.y;
        return e;
    }
    std::span<const InputSnapshot> inputs() const override { return m_inputs; }
    u32 connectedPlayerCount() const override { return 0; }
    uvec2 framebufferSize() const override { return m_size; }
    void setMouseCaptured(bool c) override { m_captured = c; }
    bool isMouseCaptured() const override { return m_captured; }
    std::vector<const char*> requiredVulkanInstanceExtensions() const override { return {}; }
    bool createVulkanSurface(void*, u64*) const override { return false; }
    bool isHeadless() const override { return true; }

private:
    uvec2 m_size;
    std::array<InputSnapshot, kMaxLocalPlayers> m_inputs{};
    bool m_captured = false;
};

} // namespace

std::unique_ptr<Window> Window::create(const WindowDesc& desc) {
    DC_LOG_INFO("platform: null backend (no window); build with DC_WITH_SDL for a real window");
    return std::make_unique<NullWindow>(desc);
}

} // namespace dc::platform
