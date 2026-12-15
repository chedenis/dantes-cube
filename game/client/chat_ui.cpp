#include "chat_ui.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/client/client.hpp"
#include "dc/render/view.hpp"
#include "inventory_ui.hpp" // appendText, InventoryUi::scaleFor

namespace dc::game {
namespace {

using render::UiQuad;

constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }
constexpr u32 kWhite = rgba(255, 250, 240);
constexpr u32 kEmote = rgba(214, 190, 255);
constexpr u32 kWhisper = rgba(190, 200, 210);
constexpr u32 kSystem = rgba(255, 222, 120);
constexpr u32 kFeedback = rgba(200, 220, 200);
constexpr u32 kError = rgba(255, 140, 120);

constexpr u16 kKeyUp = 82, kKeyDown = 81; // USB HID usages

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {lo, vec2(hi.x, lo.y), hi, vec2(lo.x, hi.y)};
    q.color = color;
    return q;
}

u32 withAlpha(u32 color, f32 a) {
    const u32 alpha = static_cast<u32>(std::clamp(a, 0.0f, 1.0f) * static_cast<f32>(color >> 24) + 0.5f);
    return (color & 0x00FFFFFFu) | (alpha << 24);
}

} // namespace

void ClientChatAccess::sendChat(u32 local, std::string text) { m_client.sendChat(local, std::move(text)); }
std::vector<net::ChatMessage> ClientChatAccess::takeChat(u32 local) { return m_client.takeChat(local); }

ChatLine formatChat(const net::ChatMessage& m) {
    const std::string who = m.fromName.empty() ? std::string("Server") : m.fromName;
    switch (m.kind) {
    case net::ChatKind::Chat: return {std::format("<{}> {}", who, m.text), kWhite};
    case net::ChatKind::Emote: return {std::format("* {} {}", who, m.text), kEmote};
    case net::ChatKind::Whisper: return {std::format("{} whispers: {}", who, m.text), kWhisper};
    case net::ChatKind::System: return {m.text, kSystem};
    case net::ChatKind::Feedback: return {m.text, kFeedback};
    case net::ChatKind::Error: return {m.text, kError};
    }
    return {m.text, kWhite};
}

std::vector<std::string> wrapChat(std::string_view text, usize columns) {
    std::vector<std::string> out;
    columns = std::max<usize>(columns, 8);
    while (text.size() > columns) {
        usize cut = text.rfind(' ', columns);
        if (cut == std::string_view::npos || cut < columns / 3)
            cut = columns;
        out.emplace_back(text.substr(0, cut));
        text.remove_prefix(cut);
        while (!text.empty() && text.front() == ' ')
            text.remove_prefix(1);
    }
    out.emplace_back(text);
    return out;
}

ChatUi::ChatUi(ChatAccess& access, u32 localPlayers) : m_access(access), m_players(localPlayers) {}

void ChatUi::update(f32 dt) {
    for (u32 i = 0; i < m_players.size(); ++i) {
        PlayerChat& p = m_players[i];
        for (Entry& e : p.log)
            e.age += dt;
        p.caret += dt;
        for (const net::ChatMessage& m : m_access.takeChat(i)) {
            p.log.push_back({formatChat(m), 0.0f});
            if (p.log.size() > kHistory)
                p.log.pop_front();
        }
    }
}

void ChatUi::handleInput(u32 local, platform::InputSnapshot& in, std::string_view typed, platform::Control lastPressed) {
    if (local >= m_players.size())
        return;
    PlayerChat& p = m_players[local];
    const bool keyboard = in.device == platform::DeviceKind::KeyboardMouse;
    if (!p.open) {
        if (!keyboard)
            return;
        const bool chat = in.wasPressed(platform::Action::Chat);
        const bool command = in.wasPressed(platform::Action::Command);
        if (!chat && !command)
            return;
        p.open = true; // typed text this frame is ignored: the opening key is not typed too
        p.draft = command ? "/" : "";
        p.recall = p.sent.size();
        p.caret = 0.0f;
    } else if (in.wasPressed(platform::Action::Pause)) {
        p.open = false;
        p.draft.clear();
    } else {
        for (char c : typed) {
            if (c == '\b') {
                if (!p.draft.empty())
                    p.draft.pop_back();
            } else if (c == '\n' || c == '\r') {
                const std::string line = net::sanitizeChat(p.draft);
                if (!line.empty()) {
                    m_access.sendChat(local, line);
                    if (p.sent.empty() || p.sent.back() != line)
                        p.sent.push_back(line);
                    if (p.sent.size() > kMaxSent)
                        p.sent.erase(p.sent.begin());
                }
                p.open = false;
                p.draft.clear();
                break;
            } else if (c >= 32 && c <= 126 && p.draft.size() < net::kMaxChatChars) {
                p.draft.push_back(c);
            }
            p.caret = 0.0f;
        }
        if (p.open && lastPressed.kind == platform::ControlKind::Key && !p.sent.empty()) {
            if (lastPressed.code == kKeyUp && p.recall > 0) {
                p.draft = p.sent[--p.recall];
            } else if (lastPressed.code == kKeyDown && p.recall < p.sent.size()) {
                ++p.recall;
                p.draft = p.recall < p.sent.size() ? p.sent[p.recall] : std::string();
            }
        }
    }
    // Open (or closing this frame): nothing else happens for this player.
    platform::InputSnapshot idle;
    idle.connected = in.connected;
    idle.device = in.device;
    idle.cursor = in.cursor;
    idle.hasCursor = in.hasCursor;
    in = idle;
}

bool ChatUi::isOpen(u32 local) const { return local < m_players.size() && m_players[local].open; }

bool ChatUi::keyboardTyping() const {
    return std::any_of(m_players.begin(), m_players.end(), [](const PlayerChat& p) { return p.open; });
}

std::string_view ChatUi::draft(u32 local) const {
    return local < m_players.size() ? std::string_view(m_players[local].draft) : std::string_view{};
}

std::vector<ChatLine> ChatUi::history(u32 local) const {
    std::vector<ChatLine> out;
    if (local < m_players.size())
        for (const Entry& e : m_players[local].log)
            out.push_back(e.line);
    return out;
}

void ChatUi::build(uvec2 framebuffer, std::vector<UiQuad>& out) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    const vec2 fb(framebuffer);
    for (u32 i = 0; i < m_players.size() && i < vps.size(); ++i) {
        const PlayerChat& p = m_players[i];
        const render::Viewport& v = vps[i];
        const vec2 lo = glm::floor(vec2(v.x, v.y) * fb);
        const vec2 size = glm::floor(vec2(v.width, v.height) * fb);
        const f32 u = static_cast<f32>(InventoryUi::scaleFor(uvec2(glm::max(size, vec2(1.0f)))));
        const f32 ts = u;                                    // font pixels -> screen pixels
        const f32 glyph = static_cast<f32>(render::kFontGlyphPx) * ts;
        const f32 lineH = std::round(glyph * 1.25f);
        const f32 pad = 2.0f * u;
        const f32 boxW = std::min(size.x - 8.0f * u, 320.0f * u);
        const usize columns = static_cast<usize>(std::max(8.0f, (boxW - 2.0f * pad) / glyph));
        const f32 left = lo.x + 4.0f * u;
        f32 bottom = lo.y + size.y - 44.0f * u; // above the hotbar and hearts

        if (p.open) {
            // The line being typed, with a blinking caret, scrolled to its end.
            const f32 inputTop = bottom - lineH - pad;
            out.push_back(rect(vec2(left, inputTop - pad), vec2(left + boxW, bottom), rgba(0, 0, 0, 150)));
            std::string shown = p.draft;
            if (std::fmod(p.caret, 1.0f) < 0.55f)
                shown += '_';
            if (shown.size() > columns)
                shown.erase(0, shown.size() - columns);
            appendText(out, vec2(left + pad, inputTop), shown, ts, kWhite);
            bottom = inputTop - pad - 2.0f * u;
        }

        // Lines, newest at the bottom: all recent ones while open, only fresh ones when closed.
        const usize maxLines = p.open ? 14u : 8u;
        const f32 maxH = std::max(lineH, bottom - lo.y - 30.0f * u);
        std::vector<std::pair<std::string, u32>> rows;
        for (auto it = p.log.rbegin(); it != p.log.rend() && rows.size() < maxLines; ++it) {
            f32 alpha = 1.0f;
            if (!p.open) {
                if (it->age >= kShowSeconds)
                    break;
                alpha = std::min(1.0f, kShowSeconds - it->age); // fades over the last second
            }
            const std::vector<std::string> wrapped = wrapChat(it->line.text, columns);
            for (auto w = wrapped.rbegin(); w != wrapped.rend() && rows.size() < maxLines; ++w)
                rows.emplace_back(*w, withAlpha(it->line.color, alpha));
        }
        const usize fit = std::min(rows.size(), static_cast<usize>(maxH / lineH));
        if (fit == 0)
            continue;
        const f32 top = bottom - static_cast<f32>(fit) * lineH - pad;
        f32 bgAlpha = 0.0f;
        for (usize r = 0; r < fit; ++r)
            bgAlpha = std::max(bgAlpha, static_cast<f32>(rows[r].second >> 24) / 255.0f);
        out.push_back(rect(vec2(left, top), vec2(left + boxW, bottom), withAlpha(rgba(0, 0, 0, 110), bgAlpha)));
        for (usize r = 0; r < fit; ++r) {
            const f32 y = bottom - static_cast<f32>(r + 1) * lineH;
            appendText(out, vec2(left + pad, y + (lineH - glyph) * 0.5f), rows[r].first, ts, rows[r].second);
        }
    }
}

} // namespace dc::game
