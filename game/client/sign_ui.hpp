#pragma once
// The sign text editor, one per local player inside their split-screen
// viewport. It opens when the player places a sign or uses one (Place, not
// crouching), shows the board with its four lines, and sends the text when
// it closes (only if it changed).
//
//   Keyboard: type to write, Backspace deletes (on an empty line it goes up a
//   line), Enter or Down goes to the next line (Enter on the last line is
//   done), Up goes back a line, Esc is done. The mouse can click the
//   on-screen keys and Done.
//   Controller: an on-screen keyboard. Stick / d-pad picks a key, A types it,
//   X deletes, Y next line, LB / RB line up / down, B or Start done.
//
// While it is open the player's input does nothing else. Everything goes
// through SignAccess, so tests drive it without a client.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"
#include "dc/world/block.hpp"
#include "dc/world/signs.hpp"

namespace dc::client {
class Client;
}

namespace dc::game {

struct SignToEdit {
    ivec3 voxel{0};
    world::SignLines lines;
};

class SignAccess {
public:
    virtual ~SignAccess() = default;
    virtual std::optional<SignToEdit> takeSignEdit(u32 local) = 0;
    virtual void requestSignText(u32 local, ivec3 voxel, const world::SignLines& lines) = 0;
};

class ClientSignAccess final : public SignAccess {
public:
    explicit ClientSignAccess(client::Client& c) : m_client(c) {}
    std::optional<SignToEdit> takeSignEdit(u32 local) override;
    void requestSignText(u32 local, ivec3 voxel, const world::SignLines& lines) override;

private:
    client::Client& m_client;
};

class SignUi {
public:
    SignUi(SignAccess& access, u32 localPlayers);

    // Board texture (oak planks) for the editor's sign; without it a flat colour.
    void setTextures(const world::BlockRegistry& registry);

    // Before Client::frame, with each player's snapshot. `typed` is the
    // window's text input (pass it to the keyboard player only) and
    // `lastPressed` the window's last raw control (arrow keys). While open the
    // snapshot is consumed.
    void handleInput(u32 local, platform::InputSnapshot& input, std::string_view typed, platform::Control lastPressed,
                     f32 dt);

    // Open editors, laid out in render::splitScreenLayout(localPlayers).
    void build(uvec2 framebuffer, f32 dt, std::vector<render::UiQuad>& out);

    bool isOpen(u32 local) const { return local < m_players.size() && m_players[local].open; }
    // A keyboard player is writing: the game turns the window's text input on.
    bool keyboardTyping() const;

    // For tests and tools.
    const world::SignLines& lines(u32 local) const { return m_players[local].lines; }
    u32 line(u32 local) const { return m_players[local].line; }
    ivec2 key(u32 local) const { return m_players[local].key; }
    // Framebuffer-pixel centre of on-screen key (col, row) and of Done, as of the last build().
    vec2 keyCentre(u32 local, ivec2 key) const;

    // On-screen keyboard: kKeyRows rows of kKeyCols; the last row is
    // Shift, Space, Delete, Next line, Done (each spanning two columns).
    static constexpr i32 kKeyCols = 10;
    static constexpr i32 kKeyRows = 5;

private:
    enum class Special : u8 { None, Shift, Space, Delete, NextLine, Done };
    struct PlayerUi {
        bool open = false;
        bool keyboard = false;    // opened by the keyboard+mouse player
        ivec3 voxel{0};
        world::SignLines lines, original;
        u32 line = 0;
        ivec2 key{0};             // on-screen keyboard focus (col, row)
        bool shift = true;        // capitals
        ivec2 heldDir{0};
        f32 repeatIn = 0.0f;
        f32 blink = 0.0f;
        bool skipFrame = false;   // the frame it opened on: its keys were not meant for it
    };
    struct Layout;
    Layout layoutFor(u32 local) const;
    static char keyChar(ivec2 key, bool shift);
    static Special keySpecial(ivec2 key);
    void type(PlayerUi& p, char c);
    void backspace(PlayerUi& p);
    void nextLine(u32 local, PlayerUi& p, bool closeOnLast);
    void press(u32 local, PlayerUi& p, ivec2 key);
    void close(u32 local, PlayerUi& p);
    std::optional<ivec2> keyAt(u32 local, vec2 pointer) const;

    SignAccess& m_access;
    std::vector<PlayerUi> m_players;
    uvec2 m_framebuffer{0};
    u32 m_planks = ~0u;
};

} // namespace dc::game
