#pragma once
// Player settings (the Settings menu): graphics, audio, controls and split
// screen. Saved as "key = value" lines in saves/settings.cfg so they survive
// restarts and are easy to edit by hand; unknown keys are ignored and missing
// ones keep their defaults, so old files keep working.

#include <filesystem>
#include <string>
#include <string_view>

#include "dc/core/types.hpp"
#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"

namespace dc::game {

enum class HudSetting : u8 { Compact, Detailed, Off };

struct GameSettings {
    // Graphics
    bool fullscreen = false;
    bool vsync = true;              // takes effect at the next start
    u32 renderDistance = 8;         // chunks (32 m) kept loaded and drawn around each player, 4..16
    f32 fovDegrees = 75.0f;         // vertical field of view, 50..110
    u32 guiScale = 0;               // 0 = automatic, else 1..6 screen pixels per art pixel
    HudSetting hud = HudSetting::Compact;
    bool thirdPerson = false;       // start in third person (F5 / right stick click toggles)
    // Audio (0..1). Stored now so the sliders keep their place once sound lands.
    f32 masterVolume = 0.8f;
    f32 musicVolume = 0.6f;
    f32 effectsVolume = 0.8f;
    // Controls
    f32 mouseSensitivity = 1.0f;    // multiplier on the default, 0.1..3
    f32 stickSensitivity = 1.0f;    // multiplier on the default, 0.1..3
    f32 stickDeadZone = 0.15f;      // 0.05..0.4
    bool invertY = false;
    platform::Bindings bindings = platform::Bindings::defaults();
    // Players and split screen
    std::string playerName = "Player 1";
    u32 splitScreenPlayers = 1;     // local players in a new session, 1..4
    // Remembered between runs
    std::string lastServer = "127.0.0.1:27020";

    // The InputMapper settings these imply (sensitivities times the engine defaults).
    platform::InputMapper::Settings inputSettings() const;
    // Name of local player i (0-based): the player name, then "Name 2", "Name 3", ...
    // (the default "Player 1" is followed by "Player 2", "Player 3", ...)
    std::string localPlayerName(u32 i) const;
    // Clamps every field into its range (after loading or editing).
    void clamp();
};

// Text form, one "key = value" per line. parse() starts from `base` and
// overrides what the text names.
std::string serializeSettings(const GameSettings& s);
GameSettings parseSettings(std::string_view text, const GameSettings& base = {});

// Reads `file`, or returns defaults if it is missing or unreadable.
GameSettings loadSettings(const std::filesystem::path& file);
bool saveSettings(const GameSettings& s, const std::filesystem::path& file);

} // namespace dc::game
