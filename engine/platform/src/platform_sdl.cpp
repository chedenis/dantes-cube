// SDL3 backend: OS window, event pump, keyboard, mouse and gamepads.
// Converts SDL events to the backend-agnostic InputRouter. Falls back to the
// null window when SDL has no video device (CI, ssh, dedicated hosts).

#include "dc/core/log.hpp"
#include "dc/core/time.hpp"
#include "dc/platform/window.hpp"
#include "input_router.hpp"
#include "null_window.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cstring>
#include <memory>
#include <optional>
#include <unordered_map>

namespace dc::platform {
namespace {

using detail::InputRouter;
using detail::MouseButton;
using detail::PadAxis;
using detail::PadButton;

// SDL subsystems are reference counted, so several windows (or tests) can init/quit.
constexpr SDL_InitFlags kSdlSubsystems = SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;

// Longest frame used for stick look, so a hitch does not spin the camera.
constexpr f32 kMaxLookDt = 0.1f;

std::optional<MouseButton> toMouseButton(u8 b) {
    switch (b) {
    case SDL_BUTTON_LEFT:
        return MouseButton::Left;
    case SDL_BUTTON_MIDDLE:
        return MouseButton::Middle;
    case SDL_BUTTON_RIGHT:
        return MouseButton::Right;
    case SDL_BUTTON_X1:
        return MouseButton::X1;
    case SDL_BUTTON_X2:
        return MouseButton::X2;
    default:
        return std::nullopt;
    }
}

std::optional<PadButton> toPadButton(u8 b) {
    switch (static_cast<SDL_GamepadButton>(b)) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return PadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST:
        return PadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST:
        return PadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH:
        return PadButton::North;
    case SDL_GAMEPAD_BUTTON_BACK:
        return PadButton::Back;
    case SDL_GAMEPAD_BUTTON_GUIDE:
        return PadButton::Guide;
    case SDL_GAMEPAD_BUTTON_START:
        return PadButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        return PadButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return PadButton::RightStick;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return PadButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return PadButton::RightShoulder;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return PadButton::DpadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return PadButton::DpadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return PadButton::DpadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return PadButton::DpadRight;
    default:
        return std::nullopt; // paddles, touchpad, misc
    }
}

std::optional<PadAxis> toPadAxis(u8 a) {
    switch (static_cast<SDL_GamepadAxis>(a)) {
    case SDL_GAMEPAD_AXIS_LEFTX:
        return PadAxis::LeftX;
    case SDL_GAMEPAD_AXIS_LEFTY:
        return PadAxis::LeftY;
    case SDL_GAMEPAD_AXIS_RIGHTX:
        return PadAxis::RightX;
    case SDL_GAMEPAD_AXIS_RIGHTY:
        return PadAxis::RightY;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        return PadAxis::LeftTrigger;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        return PadAxis::RightTrigger;
    default:
        return std::nullopt;
    }
}

f32 normaliseAxis(i16 v, PadAxis axis) {
    const f32 f = static_cast<f32>(v) / 32767.0f;
    if (axis == PadAxis::LeftTrigger || axis == PadAxis::RightTrigger)
        return glm::clamp(f, 0.0f, 1.0f);
    return glm::clamp(f, -1.0f, 1.0f);
}

class SdlWindow final : public Window {
public:
    ~SdlWindow() override {
        for (const auto& [id, pad] : m_gamepads)
            SDL_CloseGamepad(pad);
        if (m_window)
            SDL_DestroyWindow(m_window);
        SDL_QuitSubSystem(kSdlSubsystems);
    }

    bool init(const WindowDesc& desc) {
        SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (desc.resizable)
            flags |= SDL_WINDOW_RESIZABLE;
        if (desc.fullscreen)
            flags |= SDL_WINDOW_FULLSCREEN;

        const int w = static_cast<int>(desc.width);
        const int h = static_cast<int>(desc.height);
        if (desc.vulkan) {
            m_window = SDL_CreateWindow(desc.title.c_str(), w, h, flags | SDL_WINDOW_VULKAN);
            if (!m_window)
                DC_LOG_WARN("platform: no Vulkan-capable window ({}); opening a plain window",
                            SDL_GetError());
        }
        if (!m_window)
            m_window = SDL_CreateWindow(desc.title.c_str(), w, h, flags);
        if (!m_window) {
            DC_LOG_ERROR("platform: SDL_CreateWindow failed: {}", SDL_GetError());
            return false;
        }
        m_vulkan = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_VULKAN) != 0;
        m_router.setKeyboardPresent(SDL_HasKeyboard() || SDL_HasMouse());
        refreshSize();

        // Pads already plugged in arrive as SDL_EVENT_GAMEPAD_ADDED on the first poll.
        DC_LOG_INFO("platform: SDL {}.{}.{} window {}x{} px ({}), video driver '{}'", SDL_MAJOR_VERSION,
                    SDL_MINOR_VERSION, SDL_MICRO_VERSION, m_size.x, m_size.y,
                    m_vulkan ? "Vulkan" : "no Vulkan", SDL_GetCurrentVideoDriver());
        return true;
    }

    FrameEvents pollEvents() override {
        FrameEvents ev;
        const f32 dt = glm::min(static_cast<f32>(m_frameTimer.elapsedSeconds()), kMaxLookDt);
        m_frameTimer.reset();

        m_router.beginFrame();
        m_text.clear();
        SDL_Event e;
        while (SDL_PollEvent(&e))
            handle(e, ev);
        updateCursor();
        m_router.endFrame(dt);

        ev.framebufferWidth = m_size.x;
        ev.framebufferHeight = m_size.y;
        return ev;
    }

    std::span<const InputSnapshot> inputs() const override { return m_router.snapshots(); }
    u32 connectedPlayerCount() const override { return m_router.connectedCount(); }
    uvec2 framebufferSize() const override { return m_size; }

    void setMouseCaptured(bool captured) override {
        if (SDL_SetWindowRelativeMouseMode(m_window, captured))
            m_captured = captured;
        else
            DC_LOG_WARN("platform: could not {} the mouse: {}", captured ? "capture" : "release",
                        SDL_GetError());
    }
    bool isMouseCaptured() const override { return m_captured; }

    std::vector<const char*> requiredVulkanInstanceExtensions() const override {
        if (!m_vulkan)
            return {};
        Uint32 count = 0;
        const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names)
            return {};
        return std::vector<const char*>(names, names + count);
    }

    bool createVulkanSurface(void* vkInstance, u64* outSurface) const override {
        if (!m_vulkan || !vkInstance || !outSurface)
            return false;
        VkSurfaceKHR surface{};
        if (!SDL_Vulkan_CreateSurface(m_window, static_cast<VkInstance>(vkInstance), nullptr, &surface)) {
            DC_LOG_ERROR("platform: SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
            return false;
        }
        // VkSurfaceKHR is a pointer on 64-bit targets and a u64 on 32-bit ones.
        static_assert(sizeof(surface) <= sizeof(u64));
        *outSurface = 0;
        std::memcpy(outSurface, &surface, sizeof(surface));
        return true;
    }

    bool isHeadless() const override { return false; }

    InputMapper::Settings inputSettings() const override { return m_router.settings(); }
    void setInputSettings(const InputMapper::Settings& s) override { m_router.setSettings(s); }
    Bindings bindings() const override { return m_bindings; }
    void setBindings(const Bindings& b) override {
        m_bindings = b;
        m_router.setBindings(detail::Bindings::from(b));
    }
    Control lastPressedControl() const override { return m_router.lastPressed(); }

    void setTextInput(bool on) override {
        if (on == m_textInput)
            return;
        m_textInput = on;
        if (on)
            SDL_StartTextInput(m_window);
        else
            SDL_StopTextInput(m_window);
    }
    std::string_view textInput() const override { return m_text; }

    void setFullscreen(bool on) override {
        if (!SDL_SetWindowFullscreen(m_window, on))
            DC_LOG_WARN("platform: could not {} fullscreen: {}", on ? "enter" : "leave", SDL_GetError());
    }
    bool isFullscreen() const override { return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0; }

private:
    // The free pointer, in framebuffer pixels, for menus.
    void updateCursor() {
        if (m_captured || SDL_GetMouseFocus() != m_window) {
            m_router.setCursor(std::nullopt);
            return;
        }
        float x = 0.0f;
        float y = 0.0f;
        SDL_GetMouseState(&x, &y);
        int ww = 0;
        int wh = 0;
        SDL_GetWindowSize(m_window, &ww, &wh);
        const vec2 scale = (ww > 0 && wh > 0) ? vec2(m_size) / vec2(static_cast<f32>(ww), static_cast<f32>(wh)) : vec2(1.0f);
        m_router.setCursor(vec2(x, y) * scale);
    }

    void refreshSize() {
        int w = 0;
        int h = 0;
        SDL_GetWindowSizeInPixels(m_window, &w, &h);
        m_size = uvec2(static_cast<u32>(glm::max(w, 0)), static_cast<u32>(glm::max(h, 0)));
    }

    void handle(const SDL_Event& e, FrameEvents& ev) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            ev.quitRequested = true;
            break;

        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            refreshSize();
            ev.resized = true;
            break;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            ev.focusLost = true;
            m_router.releaseAll(); // no stuck keys after alt-tab
            break;

        case SDL_EVENT_TEXT_INPUT:
            if (m_textInput && e.text.text)
                m_text += e.text.text;
            break;

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (m_textInput && e.key.down) { // editing keys repeat while held
                if (e.key.scancode == SDL_SCANCODE_BACKSPACE)
                    m_text += '\b';
                else if (!e.key.repeat && (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER))
                    m_text += '\n';
            }
            if (!e.key.repeat)
                m_router.key(static_cast<u16>(e.key.scancode), e.key.down);
            break;

        case SDL_EVENT_MOUSE_MOTION:
            // Touchscreen-generated mouse events (Steam Deck screen) never turn the camera.
            if (m_captured && e.motion.which != SDL_TOUCH_MOUSEID)
                m_router.mouseMotion(e.motion.xrel, e.motion.yrel);
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.which != SDL_TOUCH_MOUSEID)
                if (auto b = toMouseButton(e.button.button))
                    m_router.mouseButton(*b, e.button.down);
            break;

        case SDL_EVENT_MOUSE_WHEEL: {
            f32 dy = e.wheel.y;
            if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
                dy = -dy;
            m_router.mouseWheel(dy);
            break;
        }

        case SDL_EVENT_GAMEPAD_ADDED: {
            const SDL_JoystickID id = e.gdevice.which;
            if (m_gamepads.contains(id))
                break;
            SDL_Gamepad* pad = SDL_OpenGamepad(id);
            if (!pad) {
                DC_LOG_WARN("platform: could not open gamepad {}: {}", id, SDL_GetError());
                break;
            }
            m_gamepads.emplace(id, pad);
            const auto slot = m_router.gamepadAdded(id);
            const char* name = SDL_GetGamepadName(pad);
            if (slot)
                DC_LOG_INFO("platform: gamepad '{}' joined as player {}", name ? name : "?", *slot + 1);
            else
                DC_LOG_INFO("platform: gamepad '{}' connected; all player slots are taken",
                            name ? name : "?");
            break;
        }

        case SDL_EVENT_GAMEPAD_REMOVED: {
            const SDL_JoystickID id = e.gdevice.which;
            const auto slot = m_router.slotOf(id);
            m_router.gamepadRemoved(id);
            if (auto it = m_gamepads.find(id); it != m_gamepads.end()) {
                SDL_CloseGamepad(it->second);
                m_gamepads.erase(it);
            }
            if (slot)
                DC_LOG_INFO("platform: player {} gamepad disconnected", *slot + 1);
            break;
        }

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (auto b = toPadButton(e.gbutton.button))
                m_router.gamepadButton(e.gbutton.which, *b, e.gbutton.down);
            break;

        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (auto a = toPadAxis(e.gaxis.axis))
                m_router.gamepadAxis(e.gaxis.which, *a, normaliseAxis(e.gaxis.value, *a));
            break;

        default:
            break;
        }
    }

    SDL_Window* m_window = nullptr;
    bool m_vulkan = false;
    bool m_captured = false;
    uvec2 m_size{0};
    InputRouter m_router;
    Bindings m_bindings = Bindings::defaults();
    bool m_textInput = false;
    std::string m_text;
    std::unordered_map<SDL_JoystickID, SDL_Gamepad*> m_gamepads;
    Stopwatch m_frameTimer;
};

} // namespace

std::unique_ptr<Window> Window::create(const WindowDesc& desc) {
    if (!SDL_InitSubSystem(kSdlSubsystems)) {
        DC_LOG_WARN("platform: SDL video unavailable ({}); using the null backend (no window)",
                    SDL_GetError());
        return detail::createNullWindow(desc);
    }
    auto window = std::make_unique<SdlWindow>();
    if (!window->init(desc))
        return nullptr;
    return window;
}

} // namespace dc::platform
