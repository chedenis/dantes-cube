#include "sign_ui.hpp"

#include <algorithm>
#include <cmath>

#include "dc/client/client.hpp"
#include "dc/render/view.hpp"

#include "inventory_ui.hpp" // appendText, textWidth, InventoryUi::scaleFor

namespace dc::game {

using platform::Action;
using render::UiQuad;

namespace {

constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }
constexpr u32 kShade = rgba(0, 0, 0, 120);
constexpr u32 kBoardFrame = rgba(92, 60, 40);
constexpr u32 kBoardFlat = rgba(196, 150, 98);
constexpr u32 kInk = rgba(48, 30, 20);
constexpr u32 kKey = rgba(250, 238, 208);
constexpr u32 kKeyDark = rgba(232, 214, 176);
constexpr u32 kKeyInk = rgba(78, 52, 38);
constexpr u32 kGold = rgba(255, 206, 96);
constexpr u32 kFocusKey = rgba(255, 232, 160);
constexpr u32 kCream = rgba(255, 246, 222);
constexpr f32 kRepeatDelay = 0.35f, kRepeatEvery = 0.09f;

// Raw key codes (SDL scancodes) the window reports in lastPressedControl().
constexpr u32 kKeyDown = 81, kKeyUp = 82;

constexpr const char* kRows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL!", "ZXCVBNM,.?"};

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(hi.x, hi.y), vec2(lo.x, hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

void frameRect(std::vector<UiQuad>& out, vec2 lo, vec2 hi, f32 t, u32 color) {
    out.push_back(rect(lo, vec2(hi.x, lo.y + t), color));
    out.push_back(rect(vec2(lo.x, hi.y - t), hi, color));
    out.push_back(rect(vec2(lo.x, lo.y + t), vec2(lo.x + t, hi.y - t), color));
    out.push_back(rect(vec2(hi.x - t, lo.y + t), vec2(hi.x, hi.y - t), color));
}

ivec2 stickDir(vec2 move) {
    if (std::max(std::abs(move.x), std::abs(move.y)) < 0.5f)
        return ivec2(0);
    if (std::abs(move.x) >= std::abs(move.y))
        return ivec2(move.x > 0.0f ? 1 : -1, 0);
    return ivec2(0, move.y > 0.0f ? -1 : 1); // screen rows grow downward
}

} // namespace

// ---- access -----------------------------------------------------------------

std::optional<SignToEdit> ClientSignAccess::takeSignEdit(u32 local) {
    std::optional<client::SignEdit> e = m_client.takeSignEdit(local);
    if (!e)
        return std::nullopt;
    return SignToEdit{e->voxel, e->lines};
}

void ClientSignAccess::requestSignText(u32 local, ivec3 voxel, const world::SignLines& lines) {
    m_client.requestSignText(local, voxel, lines);
}

// ---- layout -----------------------------------------------------------------

struct SignUi::Layout {
    vec2 vpLo, vpSize;
    f32 u = 1.0f;
    f32 ts = 1.0f;        // board text scale (font pixels -> screen pixels)
    f32 glyph = 8.0f;     // board glyph size
    f32 lineH = 10.0f;
    vec2 boardLo, boardHi;
    f32 key = 18.0f, gap = 2.0f;
    vec2 keysLo;
    vec2 keyLo(ivec2 k) const { return keysLo + vec2(static_cast<f32>(k.x), static_cast<f32>(k.y)) * (key + gap); }
    vec2 keyHi(ivec2 k, i32 span) const {
        return keyLo(k) + vec2(static_cast<f32>(span) * key + static_cast<f32>(span - 1) * gap, key);
    }
};

SignUi::Layout SignUi::layoutFor(u32 local) const {
    Layout L;
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    const render::Viewport v = local < vps.size() ? vps[local] : render::Viewport{};
    const vec2 fb(m_framebuffer);
    L.vpLo = glm::floor(vec2(v.x, v.y) * fb);
    L.vpSize = glm::floor(vec2(v.width, v.height) * fb);
    L.u = static_cast<f32>(InventoryUi::scaleFor(uvec2(glm::max(L.vpSize, vec2(1.0f)))));
    const f32 u = L.u;
    L.ts = std::max(1.0f, std::round(u * 1.5f));
    L.glyph = static_cast<f32>(render::kFontGlyphPx) * L.ts;
    L.lineH = std::round(L.glyph * 1.3f);
    const f32 pad = std::round(L.glyph * 0.8f);
    const vec2 board(static_cast<f32>(world::kSignLineChars) * L.glyph + 2.0f * pad,
                     static_cast<f32>(world::kSignLines) * L.lineH + 2.0f * pad);
    L.key = 18.0f * u;
    L.gap = 2.0f * u;
    const f32 keysW = static_cast<f32>(kKeyCols) * L.key + static_cast<f32>(kKeyCols - 1) * L.gap;
    const f32 keysH = static_cast<f32>(kKeyRows) * L.key + static_cast<f32>(kKeyRows - 1) * L.gap;
    const f32 title = 14.0f * u, between = 10.0f * u, hints = 14.0f * u;
    const f32 total = title + board.y + between + keysH + hints;
    const f32 top = L.vpLo.y + std::max(4.0f * u, std::floor((L.vpSize.y - total) * 0.5f));
    L.boardLo = vec2(L.vpLo.x + std::floor((L.vpSize.x - board.x) * 0.5f), top + title);
    L.boardHi = L.boardLo + board;
    L.keysLo = vec2(L.vpLo.x + std::floor((L.vpSize.x - keysW) * 0.5f), L.boardHi.y + between);
    return L;
}

// ---- keys -------------------------------------------------------------------

char SignUi::keyChar(ivec2 k, bool shift) {
    if (k.y < 0 || k.y >= 4 || k.x < 0 || k.x >= kKeyCols)
        return 0;
    const char c = kRows[k.y][k.x];
    return shift || c < 'A' || c > 'Z' ? c : static_cast<char>(c - 'A' + 'a');
}

SignUi::Special SignUi::keySpecial(ivec2 k) {
    if (k.y != kKeyRows - 1)
        return Special::None;
    static constexpr Special kBottom[5] = {Special::Shift, Special::Space, Special::Delete, Special::NextLine,
                                           Special::Done};
    return kBottom[std::clamp(k.x / 2, 0, 4)];
}

vec2 SignUi::keyCentre(u32 local, ivec2 k) const {
    if (local >= m_players.size() || m_framebuffer.x == 0)
        return vec2(-1.0f);
    const Layout L = layoutFor(local);
    if (k.y == kKeyRows - 1) {
        k.x &= ~1;
        return (L.keyLo(k) + L.keyHi(k, 2)) * 0.5f;
    }
    return (L.keyLo(k) + L.keyHi(k, 1)) * 0.5f;
}

std::optional<ivec2> SignUi::keyAt(u32 local, vec2 pointer) const {
    const Layout L = layoutFor(local);
    for (i32 row = 0; row < kKeyRows; ++row)
        for (i32 col = 0; col < kKeyCols; col += row == kKeyRows - 1 ? 2 : 1) {
            const ivec2 k(col, row);
            const vec2 lo = L.keyLo(k), hi = L.keyHi(k, row == kKeyRows - 1 ? 2 : 1);
            if (pointer.x >= lo.x && pointer.y >= lo.y && pointer.x < hi.x && pointer.y < hi.y)
                return k;
        }
    return std::nullopt;
}

// ---- editing ----------------------------------------------------------------

SignUi::SignUi(SignAccess& access, u32 localPlayers) : m_access(access), m_players(localPlayers) {}

void SignUi::setTextures(const world::BlockRegistry& registry) {
    if (const auto planks = registry.find("oak_planks"))
        m_planks = registry.texture(*planks, world::Face::PosZ);
}

bool SignUi::keyboardTyping() const {
    return std::any_of(m_players.begin(), m_players.end(), [](const PlayerUi& p) { return p.open && p.keyboard; });
}

void SignUi::type(PlayerUi& p, char c) {
    if (c < 32 || c > 126)
        return;
    std::string& line = p.lines[p.line];
    if (line.size() < world::kSignLineChars)
        line += c;
}

void SignUi::backspace(PlayerUi& p) {
    std::string& line = p.lines[p.line];
    if (!line.empty())
        line.pop_back();
    else if (p.line > 0)
        --p.line;
}

void SignUi::nextLine(u32 local, PlayerUi& p, bool closeOnLast) {
    if (p.line + 1 < world::kSignLines)
        ++p.line;
    else if (closeOnLast)
        close(local, p);
    else
        p.line = 0;
}

void SignUi::press(u32 local, PlayerUi& p, ivec2 k) {
    switch (keySpecial(k)) {
    case Special::None: type(p, keyChar(k, p.shift)); break;
    case Special::Shift: p.shift = !p.shift; break;
    case Special::Space: type(p, ' '); break;
    case Special::Delete: backspace(p); break;
    case Special::NextLine: nextLine(local, p, false); break;
    case Special::Done: close(local, p); break;
    }
}

void SignUi::close(u32 local, PlayerUi& p) {
    p.open = false;
    const world::SignLines clean = world::sanitizeSignLines(p.lines);
    if (clean != world::sanitizeSignLines(p.original))
        m_access.requestSignText(local, p.voxel, clean);
}

void SignUi::handleInput(u32 local, platform::InputSnapshot& in, std::string_view typed,
                         platform::Control lastPressed, f32 dt) {
    if (local >= m_players.size())
        return;
    PlayerUi& p = m_players[local];
    if (!p.open) {
        std::optional<SignToEdit> e = m_access.takeSignEdit(local);
        if (!e)
            return;
        p = PlayerUi{};
        p.open = true;
        p.keyboard = in.device == platform::DeviceKind::KeyboardMouse;
        p.voxel = e->voxel;
        p.lines = p.original = world::sanitizeSignLines(e->lines);
        p.line = 0;
        p.skipFrame = true;
    } else if (p.skipFrame) {
        p.skipFrame = false;
    }

    if (in.connected && !p.skipFrame) {
        if (in.device == platform::DeviceKind::Gamepad) {
            // On-screen keyboard.
            const ivec2 dir = stickDir(in.move);
            auto step = [&](ivec2 d) {
                if (d.y != 0) {
                    p.key.y = (p.key.y + d.y + kKeyRows) % kKeyRows;
                    if (p.key.y == kKeyRows - 1)
                        p.key.x &= ~1;
                } else if (p.key.y == kKeyRows - 1) {
                    p.key.x = ((p.key.x & ~1) + 2 * d.x + kKeyCols) % kKeyCols;
                } else {
                    p.key.x = (p.key.x + d.x + kKeyCols) % kKeyCols;
                }
            };
            if (dir != p.heldDir) {
                p.heldDir = dir;
                p.repeatIn = kRepeatDelay;
                if (dir != ivec2(0))
                    step(dir);
            } else if (dir != ivec2(0)) {
                p.repeatIn -= dt;
                if (p.repeatIn <= 0.0f) {
                    p.repeatIn += kRepeatEvery;
                    step(dir);
                }
            }
            if (in.wasPressed(Action::Jump))
                press(local, p, p.key);
            if (p.open && in.wasPressed(Action::PickBlock))
                backspace(p);
            if (p.open && in.wasPressed(Action::Inventory))
                nextLine(local, p, false);
            if (p.open && in.wasPressed(Action::PrevItem))
                p.line = (p.line + world::kSignLines - 1) % world::kSignLines;
            if (p.open && in.wasPressed(Action::NextItem))
                p.line = (p.line + 1) % world::kSignLines;
            if (p.open && (in.wasPressed(Action::Crouch) || in.wasPressed(Action::Pause)))
                close(local, p);
        } else {
            // Keyboard: the window's text, with '\b' for Backspace and '\n' for Enter.
            for (char c : typed) {
                if (!p.open)
                    break;
                if (c == '\b')
                    backspace(p);
                else if (c == '\n' || c == '\r')
                    nextLine(local, p, true);
                else
                    type(p, c);
            }
            if (p.open && lastPressed.kind == platform::ControlKind::Key) {
                if (lastPressed.code == kKeyDown)
                    nextLine(local, p, false);
                else if (lastPressed.code == kKeyUp && p.line > 0)
                    --p.line;
            }
            if (p.open && in.hasCursor && in.wasPressed(Action::Break) && m_framebuffer.x > 0)
                if (const std::optional<ivec2> k = keyAt(local, in.cursor))
                    press(local, p, *k);
            if (p.open && in.wasPressed(Action::Pause))
                close(local, p);
        }
    }

    // The editor has the player's attention: nothing reaches the world.
    platform::InputSnapshot idle;
    idle.connected = in.connected;
    idle.device = in.device;
    idle.cursor = in.cursor;
    idle.hasCursor = in.hasCursor;
    in = idle;
}

// ---- drawing ----------------------------------------------------------------

void SignUi::build(uvec2 framebuffer, f32 dt, std::vector<UiQuad>& out) {
    m_framebuffer = framebuffer;
    for (u32 i = 0; i < m_players.size(); ++i) {
        PlayerUi& p = m_players[i];
        if (!p.open)
            continue;
        p.blink = std::fmod(p.blink + dt, 1.0f);
        const Layout L = layoutFor(i);
        const f32 u = L.u;
        out.push_back(rect(L.vpLo, L.vpLo + L.vpSize, kShade));

        const std::string_view title = "Write on the sign";
        const f32 titleScale = std::max(1.0f, u);
        appendText(out, vec2(std::floor(L.vpLo.x + (L.vpSize.x - textWidth(title, titleScale)) * 0.5f), L.boardLo.y - 12.0f * u),
                   title, titleScale, kCream, true);

        // The board: a dark frame around planks (tiled square by square).
        out.push_back(rect(L.boardLo - vec2(2.0f * u), L.boardHi + vec2(2.0f * u), kBoardFrame));
        if (m_planks != ~0u) {
            const f32 tile = std::round((L.boardHi.y - L.boardLo.y) * 0.5f);
            for (f32 y = L.boardLo.y; y < L.boardHi.y - 0.5f; y += tile)
                for (f32 x = L.boardLo.x; x < L.boardHi.x - 0.5f; x += tile) {
                    const vec2 hi = glm::min(vec2(x, y) + vec2(tile), L.boardHi);
                    UiQuad q = rect(vec2(x, y), hi, rgba(255, 244, 228));
                    const vec2 f = (hi - vec2(x, y)) / tile;
                    q.uv = {vec2(0, 0), vec2(f.x, 0), vec2(f.x, f.y), vec2(0, f.y)};
                    q.texture = render::UiTexture::Block;
                    q.layer = m_planks;
                    out.push_back(q);
                }
        } else {
            out.push_back(rect(L.boardLo, L.boardHi, kBoardFlat));
        }

        // The four lines, centred; the line being written gets markers and a caret.
        const f32 pad = std::round(L.glyph * 0.8f);
        for (u32 li = 0; li < world::kSignLines; ++li) {
            const std::string& line = p.lines[li];
            const f32 y = L.boardLo.y + pad + static_cast<f32>(li) * L.lineH + std::floor((L.lineH - L.glyph) * 0.5f);
            const f32 w = textWidth(line, L.ts);
            const f32 x = std::floor((L.boardLo.x + L.boardHi.x - w) * 0.5f);
            appendText(out, vec2(x, y), line, L.ts, kInk, false);
            if (li == p.line) {
                const f32 mark = std::max(1.0f, std::round(L.ts * 0.75f));
                appendText(out, vec2(L.boardLo.x + 2.0f * u, y), ">", mark, kInk, false);
                appendText(out, vec2(L.boardHi.x - 2.0f * u - 8.0f * mark, y), "<", mark, kInk, false);
                if (p.blink < 0.6f && line.size() < world::kSignLineChars)
                    appendText(out, vec2(x + w, y), "_", L.ts, kInk, false);
            }
        }

        // On-screen keyboard.
        const bool pad_ = !p.keyboard;
        const f32 ks = std::max(1.0f, std::round(u));
        for (i32 row = 0; row < kKeyRows; ++row)
            for (i32 col = 0; col < kKeyCols; col += row == kKeyRows - 1 ? 2 : 1) {
                const ivec2 k(col, row);
                const i32 span = row == kKeyRows - 1 ? 2 : 1;
                const vec2 lo = L.keyLo(k), hi = L.keyHi(k, span);
                const bool focus = pad_ && (p.key == k || (span == 2 && p.key.y == row && (p.key.x & ~1) == col));
                const Special sp = keySpecial(k);
                const bool lit = sp == Special::Shift && p.shift;
                out.push_back(rect(lo, hi, focus ? kFocusKey : lit ? kGold : (span == 2 ? kKeyDark : kKey)));
                frameRect(out, lo, hi, std::max(1.0f, std::round(u * 0.5f)), kBoardFrame);
                if (focus)
                    frameRect(out, lo - vec2(2.0f * u), hi + vec2(2.0f * u), 2.0f * u, kGold);
                std::string label;
                switch (sp) {
                case Special::None: label = std::string(1, keyChar(k, p.shift)); break;
                case Special::Shift: label = p.shift ? "ABC" : "abc"; break;
                case Special::Space: label = "Space"; break;
                case Special::Delete: label = "Del"; break;
                case Special::NextLine: label = "Line"; break;
                case Special::Done: label = "Done"; break;
                }
                f32 ls = ks; // shrink long labels to fit their key
                while (ls > 1.0f && textWidth(label, ls) > (hi.x - lo.x) - 4.0f * u)
                    ls -= 1.0f;
                const f32 lw = textWidth(label, ls);
                appendText(out, glm::floor((lo + hi - vec2(lw, 8.0f * ls)) * 0.5f), label, ls, kKeyInk, false);
            }

        const std::string_view hint = pad_ ? "A type  X delete  Y next line  LB/RB line  B done"
                                           : "Type to write  Enter next line  Esc done";
        const f32 hs = std::max(1.0f, std::round(u * 0.75f));
        const vec2 keysHi = L.keyHi(ivec2(kKeyCols - 1, kKeyRows - 1), 1);
        appendText(out, vec2(std::floor(L.vpLo.x + (L.vpSize.x - textWidth(hint, hs)) * 0.5f), keysHi.y + 4.0f * u),
                   hint, hs, kCream, true);
    }
}

} // namespace dc::game
