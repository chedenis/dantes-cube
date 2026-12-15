#pragma once
// The chat box, one per local player inside their split-screen viewport.
//
// New lines show above the hotbar for ten seconds and fade. Chat (T) opens
// the line to type on; Command (/) opens it with '/' typed. Enter sends
// (a '/' line runs a command on the server; /help lists them), Esc closes,
// Up / Down walk through what you sent before. While it is open the player
// stands still and the full recent history shows.
//
// Typing needs a keyboard; gamepad players still see every line. Everything
// goes through ChatAccess, so tests drive it without a client.
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"
#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"

namespace dc::client {
class Client;
}

namespace dc::game {

class ChatAccess {
public:
    virtual ~ChatAccess() = default;
    virtual void sendChat(u32 local, std::string text) = 0;
    virtual std::vector<net::ChatMessage> takeChat(u32 local) = 0;
};

class ClientChatAccess final : public ChatAccess {
public:
    explicit ClientChatAccess(client::Client& c) : m_client(c) {}
    void sendChat(u32 local, std::string text) override;
    std::vector<net::ChatMessage> takeChat(u32 local) override;

private:
    client::Client& m_client;
};

// How a received line reads ("<Dante> hi", "* Dante waves") and its colour (RGBA8).
struct ChatLine {
    std::string text;
    u32 color = 0xFFFFFFFFu;
};
ChatLine formatChat(const net::ChatMessage& m);
// Splits `text` into lines of at most `columns` characters, breaking at spaces when it can.
std::vector<std::string> wrapChat(std::string_view text, usize columns);

class ChatUi {
public:
    static constexpr usize kHistory = 100;      // lines kept per player
    static constexpr f32 kShowSeconds = 10.0f;  // a new line stays this long while chat is closed
    static constexpr usize kMaxSent = 50;       // lines Up / Down can bring back

    ChatUi(ChatAccess& access, u32 localPlayers);

    // Pulls new lines for every player; call once per frame.
    void update(f32 dt);
    // Opens on Chat / Command; while open takes typed text ('\b' deletes, '\n'
    // sends), Esc (Pause) closes, Up / Down recall. Clears the snapshot's
    // actions and movement while open so the player does nothing else.
    void handleInput(u32 local, platform::InputSnapshot& in, std::string_view typed, platform::Control lastPressed);
    bool isOpen(u32 local) const;
    bool keyboardTyping() const; // any player typing (turn on the window's text input)
    std::string_view draft(u32 local) const;
    // Received lines, oldest first (for tests).
    std::vector<ChatLine> history(u32 local) const;

    void build(uvec2 framebuffer, std::vector<render::UiQuad>& out) const;

private:
    struct Entry {
        ChatLine line;
        f32 age = 0.0f;
    };
    struct PlayerChat {
        std::deque<Entry> log;
        bool open = false;
        std::string draft;
        std::vector<std::string> sent;
        usize recall = 0;         // == sent.size(): the draft being typed
        f32 caret = 0.0f;
    };
    ChatAccess& m_access;
    std::vector<PlayerChat> m_players;
};

} // namespace dc::game
