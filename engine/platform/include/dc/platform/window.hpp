#pragma once
// OS window, event pump and per-player input. Backed by SDL3 (WS4); the WS0
// build uses a null backend that opens no window, so headless CI can run apps.
//
// Vulkan types are passed as opaque values so this header does not pull in
// <vulkan/vulkan.h>: VkInstance as void*, VkSurfaceKHR as u64.

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"

namespace dc::platform {

struct WindowDesc {
    std::string title = "Dante's Cube";
    u32 width = 1600;
    u32 height = 900;
    bool fullscreen = false;
    bool resizable = true;
    bool vulkan = true;
};

struct FrameEvents {
    bool quitRequested = false;
    bool resized = false;
    bool focusLost = false;
    u32 framebufferWidth = 0;
    u32 framebufferHeight = 0;
};

class Window : NonCopyable {
public:
    // Returns nullptr if the window (or the backend) cannot be created.
    static std::unique_ptr<Window> create(const WindowDesc& desc);
    virtual ~Window() = default;

    // Pumps OS events. Call once per frame before reading input.
    virtual FrameEvents pollEvents() = 0;

    // One snapshot per local player slot; unused slots have connected == false.
    virtual std::span<const InputSnapshot> inputs() const = 0;
    virtual u32 connectedPlayerCount() const = 0;

    virtual uvec2 framebufferSize() const = 0;
    virtual void setMouseCaptured(bool captured) = 0;
    virtual bool isMouseCaptured() const = 0;

    // Vulkan integration for the renderer.
    virtual std::vector<const char*> requiredVulkanInstanceExtensions() const = 0;
    // vkInstance is a VkInstance; on success writes a VkSurfaceKHR into *outSurface.
    virtual bool createVulkanSurface(void* vkInstance, u64* outSurface) const = 0;

    // True for the null backend (no real window, e.g. CI or a dedicated server).
    virtual bool isHeadless() const = 0;

    // Settings menus. Every one has a do-nothing default, so the null window
    // and test windows need not care.
    //
    // Look sensitivity, stick dead zone and invert-Y for every player.
    virtual InputMapper::Settings inputSettings() const { return {}; }
    virtual void setInputSettings(const InputMapper::Settings& settings) { (void)settings; }
    // Which control triggers which action (dc/platform/bindings.hpp). Changing
    // them releases everything held.
    virtual Bindings bindings() const { return Bindings::defaults(); }
    virtual void setBindings(const Bindings& bindings) { (void)bindings; }
    // The key, mouse button, wheel step, pad button or trigger that went down
    // most recently during the last pollEvents(), whatever it is bound to (for
    // "press a key" rebinding prompts); kind None when nothing went down.
    virtual Control lastPressedControl() const { return {}; }
    // Text entry (world names, seeds, server addresses). While on, the OS may
    // show an on-screen keyboard (Steam Deck), and textInput() returns what was
    // typed during the last pollEvents() as UTF-8, with '\b' for each Backspace
    // and '\n' for Enter. Keys still reach the bindings as usual.
    virtual void setTextInput(bool on) { (void)on; }
    virtual std::string_view textInput() const { return {}; }
    // Borderless fullscreen on the window's display, or back to a window.
    virtual void setFullscreen(bool on) { (void)on; }
    virtual bool isFullscreen() const { return false; }
};

} // namespace dc::platform
