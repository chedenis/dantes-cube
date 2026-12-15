#pragma once
// Per-player input, already mapped to game actions. Game code never sees raw
// keys or gamepad buttons; it reads one InputSnapshot per local player per frame.

#include <array>
#include <bitset>

#include "dc/core/types.hpp"

namespace dc::platform {

// Up to four local players share one machine (split screen).
inline constexpr u32 kMaxLocalPlayers = 4;
using LocalPlayerIndex = u32;

enum class Action : u8 {
    Jump,
    Crouch,
    Sprint,
    Place,    // right mouse / right trigger
    Break,    // left mouse / left trigger
    PickBlock,
    NextItem,
    PrevItem,
    Inventory,
    Pause,
    ToggleDebugOverlay,
    ToggleCamera, // first person <-> third person (F5 / right stick click)
    // Select hotbar slot 1..9 directly (number keys; no gamepad binding).
    Hotbar1,
    Hotbar2,
    Hotbar3,
    Hotbar4,
    Hotbar5,
    Hotbar6,
    Hotbar7,
    Hotbar8,
    Hotbar9,
    Drop, // throw one of the held item (Q; no gamepad binding: the pad drops from the inventory screen)
    Chat,    // open the chat line (T; no gamepad binding)
    Command, // open the chat line with '/' typed (/; no gamepad binding)
    Advancements, // advancements and statistics screen (L; pads open it from the pause menu)
    Count
};
inline constexpr usize kActionCount = static_cast<usize>(Action::Count);

enum class DeviceKind : u8 { None, KeyboardMouse, Gamepad };

struct InputSnapshot {
    // Movement intent in [-1, 1]: x = strafe right, y = forward. Already dead-zoned.
    vec2 move{0.0f};
    // Look delta this frame in radians: x = yaw (positive turns left), y = pitch (positive looks up).
    // Mouse and stick sensitivity are already applied.
    vec2 look{0.0f};

    std::bitset<kActionCount> down;     // held this frame
    std::bitset<kActionCount> pressed;  // went down this frame
    std::bitset<kActionCount> released; // went up this frame

    // Mouse pointer in framebuffer pixels (top-left origin) for the keyboard+
    // mouse player while the mouse is free (not captured) and over the window.
    // Menus use it; hasCursor is false otherwise and for gamepad players.
    vec2 cursor{0.0f};
    bool hasCursor = false;

    DeviceKind device = DeviceKind::None;
    bool connected = false;

    bool isDown(Action a) const { return down[static_cast<usize>(a)]; }
    bool wasPressed(Action a) const { return pressed[static_cast<usize>(a)]; }
    bool wasReleased(Action a) const { return released[static_cast<usize>(a)]; }
};

// Builds snapshots from raw device events and assigns devices to players:
// keyboard+mouse always drives player 0; each newly connected gamepad joins
// the next free player slot (or takes over player 0 if no keyboard is used).
class InputMapper {
public:
    struct Settings {
        f32 mouseSensitivity = 0.0025f; // radians per mouse count
        f32 stickSensitivity = 3.0f;    // radians per second at full deflection
        f32 stickDeadZone = 0.15f;
        bool invertY = false;
    };

    InputMapper() = default;
    explicit InputMapper(const Settings& s) : m_settings(s) {}

    const Settings& settings() const { return m_settings; }
    void setSettings(const Settings& s) { m_settings = s; }

    // Applies the radial dead zone and rescales so output starts at 0 just past the dead zone.
    static vec2 applyDeadZone(vec2 stick, f32 deadZone);

private:
    Settings m_settings{};
};

} // namespace dc::platform
