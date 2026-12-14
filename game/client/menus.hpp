#pragma once
// The game's menus, built on MenuUi (menu_ui.hpp):
//
//   Title        Singleplayer, Multiplayer, Settings, Quit
//   Worlds       saved worlds (newest first): Play, Create New, Delete; from
//                Multiplayer the same list hosts the world for others instead
//   Create World name, seed, game mode, biomes, towns, creatures, trees, and
//                terrain knobs (hills, mountains, caves, ores, lakes, lava, reefs)
//   Join         server address
//   Settings     Graphics, Audio, Controls (sensitivity, rebinding), Players
//                (name, split screen)
//   Pause        Resume, Settings, Save & Quit to Title
//
// The menus never start or stop a game themselves: update() returns a
// MenuRequest and the game loop (main.cpp) acts on it.

#include <filesystem>
#include <string>
#include <vector>

#include "dc/render/ui.hpp"
#include "menu_ui.hpp"
#include "settings.hpp"
#include "worlds.hpp"

namespace dc::world {
class BlockRegistry;
}

namespace dc::game {

enum class MenuScreen : u8 { None, Title, Worlds, CreateWorld, Join, Settings, Pause, Loading, Message };

struct MenuRequest {
    enum class Kind : u8 {
        None,
        PlayWorld,   // worldDir (options from its world.dcw), host
        CreateWorld, // worldDir (a new folder), options, host
        JoinServer,  // address
        Resume,
        SaveAndQuit, // back to the title screen
        Quit,        // close the game
    };
    Kind kind = Kind::None;
    std::filesystem::path worldDir;
    WorldOptions options;
    bool host = false;
    std::string address;
};

class Menus {
public:
    Menus(const world::BlockRegistry& registry, GameSettings& settings, std::filesystem::path savesDir,
          std::filesystem::path settingsFile);

    void showTitle();
    // inGameOnline: other people share the world, so it keeps running.
    void showPause(bool inGameOnline);
    void showLoading(std::string text);
    // An error or notice with an OK button that leads to the title screen.
    void showMessage(std::string title, std::string text);
    void close() { m_screen = MenuScreen::None; }

    MenuScreen screen() const { return m_screen; }
    bool isOpen() const { return m_screen != MenuScreen::None; }
    // True while the menus need typed text (a text field is being edited).
    bool typing() const { return m_ui.typing(); }
    // Settings changed since the last call (apply them to the window and game).
    bool takeSettingsChanged() {
        const bool c = m_settingsChanged;
        m_settingsChanged = false;
        return c;
    }

    // One frame: reads `input`, draws into `out` (framebuffer pixels).
    // inGame: a world is running behind the menu (dimmed instead of the backdrop).
    MenuRequest update(const MenuInput& input, uvec2 framebuffer, f32 dt, bool inGame,
                       std::vector<render::UiQuad>& out);

    // For tests and tools.
    MenuUi& ui() { return m_ui; }
    const std::vector<WorldEntry>& worlds() const { return m_worlds; }
    WorldOptions& draftWorld() { return m_draft; }
    void openScreen(MenuScreen s);

private:
    enum class SettingsTab : u8 { Graphics, Audio, Controls, Players, Count };
    struct Confirm {
        bool open = false;
        std::string title, text, ok;
        std::filesystem::path target; // world to delete
    };
    struct Capture {
        bool active = false;
        bool pad = false;
        i32 action = -1;   // platform::Action, or -1 - MoveKey for the move keys
        f32 seconds = 0.0f;
    };

    void drawBackdrop();
    void blockTile(Rect r, std::string_view texture, u32 tint = 0xFFFFFFFFu);
    void grassTile(Rect r);
    void drawHints(bool inGame);
    void title(MenuRequest& req);
    void worlds(MenuRequest& req);
    void createWorld(MenuRequest& req);
    void join(MenuRequest& req);
    void settings();
    void settingsGraphics(Rect area, f32& y);
    void settingsAudio(Rect area, f32& y);
    void settingsControls(Rect area, f32& y);
    void settingsPlayers(Rect area, f32& y);
    void captureBinding();
    void pause(MenuRequest& req);
    void loading();
    void message();
    void confirmDialog();
    void refreshWorlds();
    void goBack();
    void saveSettingsNow();
    // Settings rows scroll: a row outside the view still takes the focus so the
    // stick can reach it, then the view follows.
    Rect row(Rect area, f32& y, f32 h);
    void followFocus(Rect area, f32 contentHeight);

    const world::BlockRegistry& m_registry;
    GameSettings& m_settings;
    std::filesystem::path m_savesDir, m_settingsFile;
    MenuUi m_ui;
    MenuScreen m_screen = MenuScreen::Title;
    MenuScreen m_settingsReturn = MenuScreen::Title;
    bool m_inGame = false;
    bool m_online = false;
    bool m_hostMode = false;
    bool m_settingsChanged = false;
    f32 m_time = 0.0f;
    f32 m_dt = 0.0f;
    std::vector<WorldEntry> m_worlds;
    i32 m_selected = 0;
    u32 m_listScroll = 0;
    WorldOptions m_draft;
    std::string m_draftSeed;
    std::string m_address;
    SettingsTab m_tab = SettingsTab::Graphics;
    f32 m_scroll = 0.0f;
    f32 m_focusTop = -1.0f, m_focusBottom = -1.0f; // focused settings row, unscrolled
    Capture m_capture;
    Confirm m_confirm;
    std::string m_loadingText, m_messageTitle, m_messageText;
    MenuScreen m_lastScreen = MenuScreen::None;
};

// "3 minutes ago", "yesterday", "12 days ago" (for the world list).
std::string agoText(i64 thenSeconds, i64 nowSeconds);

} // namespace dc::game
