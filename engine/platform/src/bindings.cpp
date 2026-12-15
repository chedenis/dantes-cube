#include "dc/platform/bindings.hpp"

#include <format>

namespace dc::platform {
namespace {

constexpr usize idx(Action a) {
    return static_cast<usize>(a);
}

constexpr Control key(u16 hidUsage) {
    return {ControlKind::Key, hidUsage};
}
constexpr Control pad(PadControl b) {
    return {ControlKind::PadButton, static_cast<u16>(b)};
}

// USB HID usage names for the keys a player is likely to bind.
std::string keyName(u16 code) {
    if (code >= 4 && code <= 29)
        return std::string(1, static_cast<char>('A' + (code - 4)));
    if (code >= 30 && code <= 38)
        return std::string(1, static_cast<char>('1' + (code - 30)));
    if (code == 39)
        return "0";
    if (code >= 58 && code <= 69)
        return std::format("F{}", code - 57);
    if (code >= 89 && code <= 97)
        return std::format("Num {}", code - 88);
    switch (code) {
    case 40: return "Enter";
    case 41: return "Esc";
    case 42: return "Backspace";
    case 43: return "Tab";
    case 44: return "Space";
    case 45: return "-";
    case 46: return "=";
    case 47: return "[";
    case 48: return "]";
    case 49: return "\\";
    case 51: return ";";
    case 52: return "'";
    case 53: return "`";
    case 54: return ",";
    case 55: return ".";
    case 56: return "/";
    case 57: return "Caps Lock";
    case 73: return "Insert";
    case 74: return "Home";
    case 75: return "Page Up";
    case 76: return "Delete";
    case 77: return "End";
    case 78: return "Page Down";
    case 79: return "Right";
    case 80: return "Left";
    case 81: return "Down";
    case 82: return "Up";
    case 98: return "Num 0";
    case 224: return "Left Ctrl";
    case 225: return "Left Shift";
    case 226: return "Left Alt";
    case 228: return "Right Ctrl";
    case 229: return "Right Shift";
    case 230: return "Right Alt";
    default: return std::format("Key {}", code);
    }
}

} // namespace

Bindings Bindings::defaults() {
    Bindings b;
    auto& k = b.keyboardMouse;
    k[idx(Action::Jump)] = key(44);       // Space
    k[idx(Action::Crouch)] = key(225);    // Left Shift
    k[idx(Action::Sprint)] = key(224);    // Left Ctrl
    k[idx(Action::Inventory)] = key(8);   // E
    k[idx(Action::Pause)] = key(41);      // Esc
    k[idx(Action::ToggleDebugOverlay)] = key(60); // F3
    k[idx(Action::ToggleCamera)] = key(62);       // F5
    k[idx(Action::Drop)] = key(20);       // Q
    k[idx(Action::Chat)] = key(23);       // T
    k[idx(Action::Command)] = key(56);    // /
    k[idx(Action::Advancements)] = key(15); // L
    for (u16 i = 0; i < 9; ++i)
        k[idx(Action::Hotbar1) + i] = key(static_cast<u16>(30 + i)); // 1..9
    k[idx(Action::Break)] = {ControlKind::MouseButton, 0};
    k[idx(Action::Place)] = {ControlKind::MouseButton, 2};
    k[idx(Action::PickBlock)] = {ControlKind::MouseButton, 1};
    k[idx(Action::NextItem)] = {ControlKind::MouseWheel, 0};
    k[idx(Action::PrevItem)] = {ControlKind::MouseWheel, 1};

    auto& g = b.gamepad;
    g[idx(Action::Jump)] = pad(PadControl::South);
    g[idx(Action::Crouch)] = pad(PadControl::East);
    g[idx(Action::Sprint)] = pad(PadControl::LeftStick);
    g[idx(Action::PickBlock)] = pad(PadControl::West);
    g[idx(Action::Inventory)] = pad(PadControl::North);
    g[idx(Action::NextItem)] = pad(PadControl::RightShoulder);
    g[idx(Action::PrevItem)] = pad(PadControl::LeftShoulder);
    g[idx(Action::Pause)] = pad(PadControl::Start);
    g[idx(Action::ToggleDebugOverlay)] = pad(PadControl::Back);
    g[idx(Action::ToggleCamera)] = pad(PadControl::RightStick);
    g[idx(Action::Break)] = {ControlKind::PadTrigger, 0};
    g[idx(Action::Place)] = {ControlKind::PadTrigger, 1};

    b.move[static_cast<usize>(MoveKey::Forward)] = key(26); // W
    b.move[static_cast<usize>(MoveKey::Back)] = key(22);    // S
    b.move[static_cast<usize>(MoveKey::Left)] = key(4);     // A
    b.move[static_cast<usize>(MoveKey::Right)] = key(7);    // D
    return b;
}

std::string controlName(Control c) {
    switch (c.kind) {
    case ControlKind::None:
        return "None";
    case ControlKind::Key:
        return keyName(c.code);
    case ControlKind::MouseButton:
        switch (c.code) {
        case 0: return "Left Click";
        case 1: return "Middle Click";
        case 2: return "Right Click";
        case 3: return "Mouse Back";
        case 4: return "Mouse Fwd";
        default: return std::format("Mouse {}", c.code + 1);
        }
    case ControlKind::MouseWheel:
        return c.code == 0 ? "Wheel Up" : "Wheel Down";
    case ControlKind::PadTrigger:
        return c.code == 0 ? "LT" : "RT";
    case ControlKind::PadButton:
        switch (static_cast<PadControl>(c.code)) {
        case PadControl::South: return "A";
        case PadControl::East: return "B";
        case PadControl::West: return "X";
        case PadControl::North: return "Y";
        case PadControl::Back: return "View";
        case PadControl::Guide: return "Guide";
        case PadControl::Start: return "Menu";
        case PadControl::LeftStick: return "L Stick";
        case PadControl::RightStick: return "R Stick";
        case PadControl::LeftShoulder: return "LB";
        case PadControl::RightShoulder: return "RB";
        case PadControl::DpadUp: return "D-pad Up";
        case PadControl::DpadDown: return "D-pad Down";
        case PadControl::DpadLeft: return "D-pad Left";
        case PadControl::DpadRight: return "D-pad Right";
        default: return std::format("Pad {}", c.code);
        }
    }
    return "?";
}

std::string_view actionName(Action a) {
    switch (a) {
    case Action::Jump: return "Jump";
    case Action::Crouch: return "Crouch";
    case Action::Sprint: return "Sprint";
    case Action::Place: return "Place / Use";
    case Action::Break: return "Break";
    case Action::PickBlock: return "Pick Block";
    case Action::NextItem: return "Next Item";
    case Action::PrevItem: return "Previous Item";
    case Action::Inventory: return "Inventory";
    case Action::Pause: return "Pause";
    case Action::ToggleDebugOverlay: return "Coordinates HUD";
    case Action::ToggleCamera: return "Toggle Camera";
    case Action::Hotbar1: return "Hotbar 1";
    case Action::Hotbar2: return "Hotbar 2";
    case Action::Hotbar3: return "Hotbar 3";
    case Action::Hotbar4: return "Hotbar 4";
    case Action::Hotbar5: return "Hotbar 5";
    case Action::Hotbar6: return "Hotbar 6";
    case Action::Hotbar7: return "Hotbar 7";
    case Action::Hotbar8: return "Hotbar 8";
    case Action::Hotbar9: return "Hotbar 9";
    case Action::Drop: return "Drop Item";
    case Action::Chat: return "Chat";
    case Action::Command: return "Command";
    case Action::Advancements: return "Advancements";
    case Action::Count: break;
    }
    return "?";
}

} // namespace dc::platform
