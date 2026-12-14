#pragma once
// Rebindable controls (frozen). The settings menu reads the current bindings
// from the Window, lets a player press a new key or button for an action
// (Window::lastPressedControl), and hands the result back with
// Window::setBindings. Bindings are plain data, so the game saves them however
// it likes (codes are stable: USB HID usages for keys, positional pad buttons).

#include <array>
#include <string>
#include <string_view>

#include "dc/core/types.hpp"
#include "dc/platform/input.hpp"

namespace dc::platform {

enum class ControlKind : u8 {
    None,        // unbound
    Key,         // code: USB HID keyboard usage (page 0x07), the same number as an SDL scancode
    MouseButton, // code: 0 left, 1 middle, 2 right, 3 back (X1), 4 forward (X2)
    MouseWheel,  // code: 0 wheel up (away from you), 1 wheel down
    PadButton,   // code: positional pad button, see PadControl
    PadTrigger,  // code: 0 left trigger, 1 right trigger
};

// Positional gamepad buttons (SDL3 / Steam Input style): South is A on Xbox
// and Cross on PlayStation. Used as the code of a PadButton control.
enum class PadControl : u16 {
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

struct Control {
    ControlKind kind = ControlKind::None;
    u16 code = 0;
    constexpr bool operator==(const Control&) const = default;
    constexpr bool bound() const { return kind != ControlKind::None; }
};

// The four keyboard movement keys (pads always move with the left stick).
enum class MoveKey : u8 { Forward, Back, Left, Right, Count };
inline constexpr usize kMoveKeyCount = static_cast<usize>(MoveKey::Count);

// One control per action for the keyboard and mouse, and one for gamepads
// (shared by every pad). An unbound action (ControlKind::None) cannot be
// triggered from that device. Binding the same control to two actions is
// allowed but the menu should warn: both fire.
struct Bindings {
    std::array<Control, kActionCount> keyboardMouse{}; // Key, MouseButton or MouseWheel controls
    std::array<Control, kActionCount> gamepad{};       // PadButton or PadTrigger controls
    std::array<Control, kMoveKeyCount> move{};         // Key controls

    // WASD + mouse, and an Xbox-style pad layout (docs/input.md).
    static Bindings defaults();
};

// A short English name for menus: "W", "Space", "Left Shift", "Mouse 1",
// "Wheel Up", "A", "LB", "RT", "D-pad Up". "None" when unbound.
std::string controlName(Control c);

// Human name of an action for menus: "Jump", "Hotbar 1", "Toggle Camera".
std::string_view actionName(Action a);

} // namespace dc::platform
