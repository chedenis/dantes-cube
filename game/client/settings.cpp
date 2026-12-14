#include "settings.hpp"

#include <algorithm>
#include <charconv>
#include <format>

#include "dc/core/file.hpp"
#include "dc/core/log.hpp"

namespace dc::game {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

bool parseF32(std::string_view s, f32& out) {
    f32 v = 0.0f;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return false;
    out = v;
    return true;
}

bool parseU32(std::string_view s, u32& out) {
    u32 v = 0;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return false;
    out = v;
    return true;
}

bool parseBool(std::string_view s, bool& out) {
    if (s == "true" || s == "1" || s == "on") {
        out = true;
        return true;
    }
    if (s == "false" || s == "0" || s == "off") {
        out = false;
        return true;
    }
    return false;
}

std::string_view kindName(platform::ControlKind k) {
    using platform::ControlKind;
    switch (k) {
    case ControlKind::Key: return "key";
    case ControlKind::MouseButton: return "mouse";
    case ControlKind::MouseWheel: return "wheel";
    case ControlKind::PadButton: return "pad";
    case ControlKind::PadTrigger: return "trigger";
    case ControlKind::None: break;
    }
    return "none";
}

std::string controlText(platform::Control c) {
    if (!c.bound())
        return "none";
    return std::format("{}:{}", kindName(c.kind), c.code);
}

bool parseControl(std::string_view s, platform::Control& out) {
    using platform::ControlKind;
    if (s == "none") {
        out = {};
        return true;
    }
    const usize colon = s.find(':');
    if (colon == std::string_view::npos)
        return false;
    const std::string_view kind = s.substr(0, colon);
    u32 code = 0;
    if (!parseU32(s.substr(colon + 1), code) || code > 0xFFFF)
        return false;
    ControlKind k = ControlKind::None;
    for (ControlKind c : {ControlKind::Key, ControlKind::MouseButton, ControlKind::MouseWheel, ControlKind::PadButton,
                          ControlKind::PadTrigger})
        if (kindName(c) == kind)
            k = c;
    if (k == ControlKind::None)
        return false;
    out = {k, static_cast<u16>(code)};
    return true;
}

// Stable key for an action in the file: its menu name, lower case, spaces to '_'.
std::string actionKey(platform::Action a) {
    std::string s;
    for (char c : platform::actionName(a)) {
        if (c == ' ')
            s += '_';
        else if (c == '/')
            continue;
        else
            s += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    while (s.find("__") != std::string::npos)
        s.erase(s.find("__"), 1);
    return s;
}

constexpr std::string_view kMoveNames[platform::kMoveKeyCount] = {"forward", "back", "left", "right"};

} // namespace

platform::InputMapper::Settings GameSettings::inputSettings() const {
    platform::InputMapper::Settings s;
    s.mouseSensitivity *= mouseSensitivity;
    s.stickSensitivity *= stickSensitivity;
    s.stickDeadZone = stickDeadZone;
    s.invertY = invertY;
    return s;
}

std::string GameSettings::localPlayerName(u32 i) const {
    const std::string base = playerName.empty() ? std::string("Player 1") : playerName;
    if (i == 0)
        return base;
    if (base == "Player 1") // the default name numbers its split-screen partners
        return std::format("Player {}", i + 1);
    return std::format("{} {}", base, i + 1);
}

void GameSettings::clamp() {
    renderDistance = std::clamp(renderDistance, 4u, 16u);
    fovDegrees = std::clamp(fovDegrees, 50.0f, 110.0f);
    guiScale = std::min(guiScale, 6u);
    if (static_cast<u8>(hud) > 2)
        hud = HudSetting::Compact;
    masterVolume = std::clamp(masterVolume, 0.0f, 1.0f);
    musicVolume = std::clamp(musicVolume, 0.0f, 1.0f);
    effectsVolume = std::clamp(effectsVolume, 0.0f, 1.0f);
    mouseSensitivity = std::clamp(mouseSensitivity, 0.1f, 3.0f);
    stickSensitivity = std::clamp(stickSensitivity, 0.1f, 3.0f);
    stickDeadZone = std::clamp(stickDeadZone, 0.05f, 0.4f);
    splitScreenPlayers = std::clamp(splitScreenPlayers, 1u, platform::kMaxLocalPlayers);
    if (playerName.size() > 24)
        playerName.resize(24);
}

std::string serializeSettings(const GameSettings& s) {
    std::string out = "# Dante's Cube settings. Edit with the game closed; delete a line to reset it.\n";
    auto line = [&](std::string_view k, const std::string& v) { out += std::format("{} = {}\n", k, v); };
    auto b = [](bool v) { return std::string(v ? "true" : "false"); };
    line("fullscreen", b(s.fullscreen));
    line("vsync", b(s.vsync));
    line("render_distance", std::to_string(s.renderDistance));
    line("fov", std::format("{}", s.fovDegrees));
    line("gui_scale", std::to_string(s.guiScale));
    line("hud", s.hud == HudSetting::Compact ? "compact" : s.hud == HudSetting::Detailed ? "detailed" : "off");
    line("third_person", b(s.thirdPerson));
    line("volume_master", std::format("{}", s.masterVolume));
    line("volume_music", std::format("{}", s.musicVolume));
    line("volume_effects", std::format("{}", s.effectsVolume));
    line("mouse_sensitivity", std::format("{}", s.mouseSensitivity));
    line("stick_sensitivity", std::format("{}", s.stickSensitivity));
    line("stick_dead_zone", std::format("{}", s.stickDeadZone));
    line("invert_y", b(s.invertY));
    line("player_name", s.playerName);
    line("split_screen_players", std::to_string(s.splitScreenPlayers));
    line("last_server", s.lastServer);
    for (usize i = 0; i < platform::kMoveKeyCount; ++i)
        line(std::format("move_{}", kMoveNames[i]), controlText(s.bindings.move[i]));
    for (usize a = 0; a < platform::kActionCount; ++a) {
        const std::string k = actionKey(static_cast<platform::Action>(a));
        line("bind_" + k, controlText(s.bindings.keyboardMouse[a]));
        line("pad_" + k, controlText(s.bindings.gamepad[a]));
    }
    return out;
}

GameSettings parseSettings(std::string_view text, const GameSettings& base) {
    GameSettings s = base;
    usize pos = 0;
    while (pos < text.size()) {
        usize end = text.find('\n', pos);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view raw = trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (raw.empty() || raw.front() == '#')
            continue;
        const usize eq = raw.find('=');
        if (eq == std::string_view::npos)
            continue;
        const std::string_view k = trim(raw.substr(0, eq));
        const std::string_view v = trim(raw.substr(eq + 1));
        bool ok = true;
        if (k == "fullscreen") ok = parseBool(v, s.fullscreen);
        else if (k == "vsync") ok = parseBool(v, s.vsync);
        else if (k == "render_distance") ok = parseU32(v, s.renderDistance);
        else if (k == "fov") ok = parseF32(v, s.fovDegrees);
        else if (k == "gui_scale") ok = parseU32(v, s.guiScale);
        else if (k == "hud") {
            if (v == "compact") s.hud = HudSetting::Compact;
            else if (v == "detailed") s.hud = HudSetting::Detailed;
            else if (v == "off") s.hud = HudSetting::Off;
            else ok = false;
        }
        else if (k == "third_person") ok = parseBool(v, s.thirdPerson);
        else if (k == "volume_master") ok = parseF32(v, s.masterVolume);
        else if (k == "volume_music") ok = parseF32(v, s.musicVolume);
        else if (k == "volume_effects") ok = parseF32(v, s.effectsVolume);
        else if (k == "mouse_sensitivity") ok = parseF32(v, s.mouseSensitivity);
        else if (k == "stick_sensitivity") ok = parseF32(v, s.stickSensitivity);
        else if (k == "stick_dead_zone") ok = parseF32(v, s.stickDeadZone);
        else if (k == "invert_y") ok = parseBool(v, s.invertY);
        else if (k == "player_name") s.playerName = std::string(v);
        else if (k == "split_screen_players") ok = parseU32(v, s.splitScreenPlayers);
        else if (k == "last_server") s.lastServer = std::string(v);
        else if (k.starts_with("move_")) {
            for (usize i = 0; i < platform::kMoveKeyCount; ++i)
                if (k.substr(5) == kMoveNames[i])
                    ok = parseControl(v, s.bindings.move[i]);
        } else if (k.starts_with("bind_") || k.starts_with("pad_")) {
            const bool pad = k.starts_with("pad_");
            const std::string_view name = k.substr(pad ? 4 : 5);
            for (usize a = 0; a < platform::kActionCount; ++a)
                if (actionKey(static_cast<platform::Action>(a)) == name)
                    ok = parseControl(v, pad ? s.bindings.gamepad[a] : s.bindings.keyboardMouse[a]);
        }
        if (!ok)
            DC_LOG_WARN("settings: ignoring bad value '{}' for '{}'", v, k);
    }
    s.clamp();
    return s;
}

GameSettings loadSettings(const std::filesystem::path& file) {
    const std::optional<std::string> text = fs::readText(file);
    if (!text)
        return {};
    return parseSettings(*text);
}

bool saveSettings(const GameSettings& s, const std::filesystem::path& file) {
    std::error_code ec;
    if (file.has_parent_path())
        std::filesystem::create_directories(file.parent_path(), ec);
    const bool ok = fs::writeTextAtomic(file, serializeSettings(s));
    if (!ok)
        DC_LOG_WARN("settings: could not write {}", file.string());
    return ok;
}

} // namespace dc::game
