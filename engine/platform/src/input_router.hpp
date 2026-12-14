#pragma once
// Private to dc::platform. Backend-agnostic half of input: takes raw device
// events (already converted from SDL by platform_sdl.cpp), applies bindings,
// assigns gamepads to local player slots and builds one InputSnapshot per slot
// per frame. Kept free of SDL so it is unit-tested without a display.
//
// Per frame:  beginFrame(); <events...>; endFrame(dt); snapshots();

#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"

#include <array>
#include <bitset>
#include <optional>
#include <span>
#include <vector>

namespace dc::platform::detail {

// USB HID keyboard usage IDs (page 0x07). SDL_Scancode uses the same numbers,
// so the SDL backend passes scancodes straight through.
namespace hid {
inline constexpr u16 A = 4;
inline constexpr u16 C = 6;
inline constexpr u16 D = 7;
inline constexpr u16 E = 8;
inline constexpr u16 Q = 20;
inline constexpr u16 S = 22;
inline constexpr u16 W = 26;
inline constexpr u16 Digit1 = 30; // Digit2..Digit9 follow; Digit0 is 39
inline constexpr u16 Escape = 41;
inline constexpr u16 Tab = 43;
inline constexpr u16 Space = 44;
inline constexpr u16 F3 = 60;
inline constexpr u16 F5 = 62;
inline constexpr u16 LeftCtrl = 224;
inline constexpr u16 LeftShift = 225;
inline constexpr u16 Count = 512;
} // namespace hid

enum class MouseButton : u8 { Left, Middle, Right, X1, X2, Count };

// Positional names (SDL3 / Steam Input style): South is A on Xbox, Cross on PlayStation.
enum class PadButton : u8 {
    South,
    East,
    West,
    North,
    Back,
    Guide,
    Start,
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};
enum class PadAxis : u8 { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, Count };

inline constexpr usize kMouseButtonCount = static_cast<usize>(MouseButton::Count);
inline constexpr usize kPadButtonCount = static_cast<usize>(PadButton::Count);
inline constexpr usize kPadAxisCount = static_cast<usize>(PadAxis::Count);

// Backend gamepad instance id (SDL_JoystickID). Never reused while connected.
using GamepadId = u32;

// Which physical control drives which action. Action::Count means "unbound".
struct Bindings {
    // Everything starts unbound; defaults() fills in the standard layout.
    Bindings() {
        keys.fill(Action::Count);
        mouse.fill(Action::Count);
        pad.fill(Action::Count);
    }

    std::array<Action, hid::Count> keys;
    std::array<Action, kMouseButtonCount> mouse;
    std::array<Action, kPadButtonCount> pad;
    Action wheelUp = Action::NextItem;
    Action wheelDown = Action::PrevItem;
    Action leftTrigger = Action::Break;
    Action rightTrigger = Action::Place;
    u16 moveForward = hid::W;
    u16 moveBack = hid::S;
    u16 moveLeft = hid::A;
    u16 moveRight = hid::D;

    // WASD + mouse, and an Xbox-style pad layout. See docs/input.md.
    static Bindings defaults();
    // The router's lookup tables for the public, per-action form.
    static Bindings from(const platform::Bindings& b);
};

class InputRouter {
public:
    explicit InputRouter(const InputMapper::Settings& settings = {},
                         const Bindings& bindings = Bindings::defaults());

    const InputMapper::Settings& settings() const { return m_settings; }
    void setSettings(const InputMapper::Settings& s) { m_settings = s; }
    const Bindings& bindings() const { return m_bindings; }
    void setBindings(const Bindings& b);

    // A keyboard counts as player 0's device while present.
    void setKeyboardPresent(bool present) { m_keyboardPresent = present; }
    bool keyboardUsed() const { return m_keyboardUsed; }

    void beginFrame();

    // The control that went down most recently since beginFrame() (rebinding prompts).
    Control lastPressed() const { return m_lastPressed; }

    void key(u16 scancode, bool down); // ignore OS key repeats before calling
    void mouseButton(MouseButton button, bool down);
    void mouseMotion(f32 dx, f32 dy); // counts; call only while the mouse is captured
    void mouseWheel(f32 dy);          // positive = scrolled away from the user
    // Free pointer position in framebuffer pixels, or nullopt while captured /
    // outside the window. Goes to the keyboard+mouse player's snapshot.
    void setCursor(std::optional<vec2> cursor) { m_cursor = cursor; }

    // Returns the slot the pad joined, or nullopt if all four slots have a pad
    // (it then waits and joins the first slot that frees up).
    std::optional<LocalPlayerIndex> gamepadAdded(GamepadId id);
    void gamepadRemoved(GamepadId id);
    void gamepadButton(GamepadId id, PadButton button, bool down);
    void gamepadAxis(GamepadId id, PadAxis axis, f32 value); // sticks -1..1 (+Y down), triggers 0..1
    std::optional<LocalPlayerIndex> slotOf(GamepadId id) const;

    // Releases every held key, button and stick, e.g. when the window loses focus.
    void releaseAll();

    // Builds the snapshots for this frame. dt scales stick look (radians per second).
    void endFrame(f32 dt);

    std::span<const InputSnapshot> snapshots() const { return m_snapshots; }
    u32 connectedCount() const;

private:
    struct Pad {
        GamepadId id = 0;
        std::optional<LocalPlayerIndex> slot;
        std::bitset<kPadButtonCount> buttons;
        std::array<f32, kPadAxisCount> axes{};
        bool leftTriggerDown = false;
        bool rightTriggerDown = false;
    };
    struct SlotFrame {
        std::bitset<kActionCount> downEvents; // an input bound to the action went down this frame
        std::bitset<kActionCount> upEvents;
        std::bitset<kActionCount> prevDown;
        DeviceKind lastDevice = DeviceKind::None;
    };
    using ActionBits = std::bitset<kActionCount>;

    Pad* findPad(GamepadId id);
    const Pad* findPad(GamepadId id) const;
    const Pad* padForSlot(LocalPlayerIndex slot) const;
    std::optional<LocalPlayerIndex> freeSlotFor() const;
    void actionEdge(LocalPlayerIndex slot, Action a, bool down, DeviceKind device);
    void kbmAction(Action a, bool down);
    void updateTrigger(Pad& pad, bool& state, f32 value, Action a, u16 which);
    ActionBits padHeld(const Pad& pad) const;

    InputMapper::Settings m_settings;
    Bindings m_bindings;
    Control m_lastPressed;

    // Keyboard and mouse (always player 0).
    std::bitset<hid::Count> m_keys;
    std::bitset<kMouseButtonCount> m_mouseButtons;
    std::array<u8, kActionCount> m_kbmHeldCount{};
    vec2 m_mouseDelta{0.0f};
    f32 m_wheelAccum = 0.0f;
    std::optional<vec2> m_cursor;
    bool m_keyboardPresent = true;
    bool m_keyboardUsed = false;

    std::vector<Pad> m_pads; // connected, in connection order (waiting pads have no slot)
    std::array<SlotFrame, kMaxLocalPlayers> m_frames{};
    std::array<InputSnapshot, kMaxLocalPlayers> m_snapshots{};
};

} // namespace dc::platform::detail
