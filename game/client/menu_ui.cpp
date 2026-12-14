#include "menu_ui.hpp"

#include <algorithm>
#include <cmath>

#include "dc/core/hash.hpp"
#include "dc/world/block.hpp"

namespace dc::game {
namespace {

using namespace menu_colors;
using platform::Action;
using platform::ControlKind;
using render::UiQuad;

constexpr f32 kRepeatDelay = 0.34f, kRepeatEvery = 0.085f;

u32 withAlpha(u32 c, u32 a) {
    return (c & 0x00FFFFFFu) | (std::min(a, 255u) << 24);
}

u32 lerpColor(u32 a, u32 b, f32 t) {
    u32 out = 0;
    for (u32 sh = 0; sh < 32; sh += 8) {
        const f32 x = static_cast<f32>((a >> sh) & 255u), y = static_cast<f32>((b >> sh) & 255u);
        out |= static_cast<u32>(std::clamp(x + (y - x) * t, 0.0f, 255.0f)) << sh;
    }
    return out;
}

UiQuad quad(Rect r, u32 color) {
    UiQuad q;
    q.pos = {r.lo, vec2(r.hi.x, r.lo.y), r.hi, vec2(r.lo.x, r.hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

Rect shrink(Rect r, f32 d) {
    return {r.lo + vec2(d), r.hi - vec2(d)};
}

ivec2 stickDir(vec2 move) {
    if (std::max(std::abs(move.x), std::abs(move.y)) < 0.5f)
        return ivec2(0);
    if (std::abs(move.x) >= std::abs(move.y))
        return ivec2(move.x > 0.0f ? 1 : -1, 0);
    return ivec2(0, move.y > 0.0f ? -1 : 1); // forward / up = toward the top of the screen
}

WidgetId rowId(WidgetId list, u32 index) {
    return hashCombine(list, static_cast<u64>(index) + 1);
}

bool allowed(char c, MenuUi::Charset cs) {
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    switch (cs) {
    case MenuUi::Charset::Any:
    case MenuUi::Charset::Seed:
        return c >= 32 && c <= 126;
    case MenuUi::Charset::Name:
        return alnum || c == ' ' || c == '-' || c == '_' || c == '\'' || c == '!' || c == '.' || c == ',' || c == '&';
    case MenuUi::Charset::Address:
        return alnum || c == '.' || c == ':' || c == '-' || c == '[' || c == ']';
    }
    return false;
}

// The on-screen keyboard.
constexpr std::string_view kOskRows[4] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm_.:"};
constexpr u32 kOskCols = 10;
constexpr u32 kOskSpecials = 4; // Shift, Space, Delete, Done

} // namespace

WidgetId widgetId(std::string_view name, u64 index) {
    u64 h = 0x6D656E75ull;
    for (char c : name)
        h = hashCombine(h, static_cast<u8>(c));
    return hashCombine(h, index);
}

// ---------------------------------------------------------------- input

MenuInput MenuInputReader::read(std::span<const platform::InputSnapshot> inputs, std::string_view typed,
                                platform::Control lastPressed, bool typing, f32 dt) {
    MenuInput m;
    m.text = std::string(typed);
    m.lastPressed = lastPressed;
    ivec2 dir{0};
    bool padActive = false;
    for (const platform::InputSnapshot& s : inputs) {
        if (!s.connected)
            continue;
        if (s.device == platform::DeviceKind::KeyboardMouse) {
            if (s.hasCursor) {
                m.hasPointer = true;
                m.pointer = s.cursor;
                m.click |= s.wasPressed(Action::Break);
                m.clickHeld |= s.isDown(Action::Break);
            }
            m.wheel += (s.wasPressed(Action::NextItem) ? 1.0f : 0.0f) - (s.wasPressed(Action::PrevItem) ? 1.0f : 0.0f);
            m.back |= s.wasPressed(Action::Pause);
            if (!typing) {
                m.confirm |= s.wasPressed(Action::Jump);
                m.tabPrev |= s.wasPressed(Action::Drop);
                m.tabNext |= s.wasPressed(Action::Inventory);
                if (dir == ivec2(0))
                    dir = stickDir(s.move);
            }
        } else if (s.device == platform::DeviceKind::Gamepad) {
            const bool any = s.pressed.any() || glm::length(s.move) > 0.5f;
            padActive |= any;
            m.confirm |= s.wasPressed(Action::Jump);
            m.back |= s.wasPressed(Action::Crouch) || s.wasPressed(Action::Pause);
            m.alt |= s.wasPressed(Action::PickBlock);
            m.tabPrev |= s.wasPressed(Action::PrevItem);
            m.tabNext |= s.wasPressed(Action::NextItem);
            if (dir == ivec2(0))
                dir = stickDir(s.move);
        }
    }
    // Raw controls, so menus keep working whatever the game bindings are.
    ivec2 tap{0};
    if (lastPressed.kind == ControlKind::Key) {
        switch (lastPressed.code) {
        case 40: // Enter
        case 88: // keypad Enter
            m.confirm |= !typing;
            break;
        case 41: m.back = true; break;           // Esc
        case 43: m.tabNext |= !typing; break;    // Tab
        case 42: m.alt |= !typing; break;        // Backspace
        case 79: tap = {1, 0}; break;            // arrows
        case 80: tap = {-1, 0}; break;
        case 81: tap = {0, 1}; break;
        case 82: tap = {0, -1}; break;
        default: break;
        }
    } else if (lastPressed.kind == ControlKind::PadButton) {
        padActive = true;
        switch (static_cast<platform::PadControl>(lastPressed.code)) {
        case platform::PadControl::South: m.confirm = true; break;
        case platform::PadControl::East: m.back = true; break;
        case platform::PadControl::West: m.alt = true; break;
        default: break;
        }
    }

    // Held directions step once, then repeat.
    if (dir != m_heldDir) {
        m_heldDir = dir;
        m_repeatIn = kRepeatDelay;
        m.nav = dir;
    } else if (dir != ivec2(0)) {
        m_repeatIn -= dt;
        if (m_repeatIn <= 0.0f) {
            m_repeatIn += kRepeatEvery;
            m.nav = dir;
        }
    }
    if (tap != ivec2(0))
        m.nav = tap;

    const bool moved = m.hasPointer && m_hadPointer && glm::length(m.pointer - m_lastPointer) > 0.5f;
    m.pointerActive = m.hasPointer && (moved || m.click || m.wheel != 0.0f);
    m_hadPointer = m.hasPointer;
    m_lastPointer = m.pointer;
    m.fromPad = padActive;
    m.focusInput = padActive || m.nav != ivec2(0) || (m.confirm && !m.click) || m.tabPrev || m.tabNext;
    return m;
}

// ---------------------------------------------------------------- frame

u32 MenuUi::autoScale(uvec2 fb) {
    const f32 s = std::min(static_cast<f32>(fb.x) / 480.0f, static_cast<f32>(fb.y) / 270.0f);
    return std::max(1u, static_cast<u32>(std::round(s))); // as the inventory screen
}

void MenuUi::setTextures(const world::BlockRegistry& registry) {
    const auto names = registry.textureNames();
    for (usize i = 0; i < names.size(); ++i) {
        if (names[i] == "oak_planks")
            m_planks = static_cast<u32>(i);
        else if (names[i] == "birch_planks")
            m_parchment = static_cast<u32>(i);
    }
}

void MenuUi::begin(uvec2 fb, u32 guiScale, const MenuInput& input, f32 dt) {
    m_in = input;
    m_screen = vec2(fb);
    const u32 autoU = autoScale(fb);
    m_u = static_cast<f32>(guiScale == 0 ? autoU : std::min(guiScale, std::max(autoU + 1, 1u)));
    m_time += dt;
    m_out.clear();
    m_focusables.clear();
    m_hot = 0;
    m_navConsumed = false;
    m_help.clear();
    m_editSeen = false;
    m_interactive = true;
    m_clipOn = false;
    if (input.pointerActive)
        m_pointerMode = true;
    else if (input.focusInput)
        m_pointerMode = false;
    if (input.focusInput)
        m_padHints = input.fromPad;
    if (!input.clickHeld)
        m_drag = 0;
}

void MenuUi::end(std::vector<render::UiQuad>& out) {
    if (m_editing != 0 && !m_editSeen) { // the field went away (screen changed)
        m_editing = 0;
        m_osk = false;
    }
    if (m_osk)
        keyboard(m_out);
    else
        navigate();
    m_helpShown = m_help;
    m_oskTarget = nullptr;
    // Hover cue: the pointer moved onto another widget, or keys / a pad moved the focus.
    const bool hoverMoved = m_hot != 0 && m_hot != m_prevHot;
    const bool focusMoved = !m_pointerMode && m_focus != 0 && m_prevFocus != 0 && m_focus != m_prevFocus;
    if ((hoverMoved || focusMoved) && m_sounds.empty())
        cue(UiSound::Hover);
    m_prevHot = m_hot;
    m_prevFocus = m_focus;
    out.insert(out.end(), m_out.begin(), m_out.end());
}

MenuUi::Interaction MenuUi::interact(WidgetId id, Rect r, bool enabled, WidgetId list, u32 index, u32 count) {
    Interaction it;
    if (!m_interactive || m_osk)
        return it;
    if (enabled)
        m_focusables.push_back({id, r, list, index, count});
    it.hover = enabled && m_in.hasPointer && m_pointerMode && r.contains(m_in.pointer);
    if (it.hover) {
        m_hot = id;
        if (m_in.pointerActive)
            m_focus = id;
    }
    it.focused = enabled && m_focus == id;
    if (it.focused && list != 0) {
        m_rowList = list;
        m_rowIndex = static_cast<i32>(index);
    }
    it.activate = enabled && ((it.hover && m_in.click) || (it.focused && m_in.confirm && !m_in.click));
    it.highlight = it.hover || (it.focused && !m_pointerMode);
    if (it.activate)
        m_in.confirm = false; // one widget per press
    return it;
}

void MenuUi::navigate() {
    if (m_focusables.empty())
        return;
    auto cur = std::find_if(m_focusables.begin(), m_focusables.end(),
                            [&](const Focusable& f) { return f.id == m_focus; });
    if (cur == m_focusables.end()) {
        m_focus = m_focusables.front().id;
        return;
    }
    const ivec2 nav = m_in.nav;
    if (nav == ivec2(0) || m_navConsumed)
        return;
    if (cur->list != 0 && nav.x == 0) {
        const i64 t = static_cast<i64>(cur->index) + nav.y;
        if (t >= 0 && t < static_cast<i64>(cur->count)) {
            m_focus = rowId(cur->list, static_cast<u32>(t));
            m_rowList = cur->list;
            m_rowIndex = static_cast<i32>(t);
            return;
        }
    }
    // Nearest widget in that direction: distance along it plus twice the
    // sideways gap between the two rectangles.
    const Rect a = cur->r;
    f32 best = 1e30f;
    WidgetId bestId = 0;
    for (const Focusable& f : m_focusables) {
        if (f.id == cur->id)
            continue;
        const Rect b = f.r;
        f32 along = 0.0f, side = 0.0f;
        if (nav.x != 0) {
            along = nav.x > 0 ? b.lo.x - a.hi.x : a.lo.x - b.hi.x;
            side = std::max({0.0f, b.lo.y - a.hi.y, a.lo.y - b.hi.y});
            if (b.centre().x * static_cast<f32>(nav.x) <= a.centre().x * static_cast<f32>(nav.x))
                continue;
        } else {
            along = nav.y > 0 ? b.lo.y - a.hi.y : a.lo.y - b.hi.y;
            side = std::max({0.0f, b.lo.x - a.hi.x, a.lo.x - b.hi.x});
            if (b.centre().y * static_cast<f32>(nav.y) <= a.centre().y * static_cast<f32>(nav.y))
                continue;
        }
        const f32 score = std::max(along, 0.0f) + 2.0f * side;
        if (score < best) {
            best = score;
            bestId = f.id;
        }
    }
    if (bestId != 0)
        m_focus = bestId;
}

i32 MenuUi::focusedRow(WidgetId list) const {
    if (m_rowList == list && m_rowIndex >= 0 && m_focus == rowId(list, static_cast<u32>(m_rowIndex)))
        return m_rowIndex;
    return -1;
}

// ---------------------------------------------------------------- drawing

void MenuUi::fill(Rect r, u32 color) {
    m_out.push_back(quad(r, color));
}

void MenuUi::woodStrip(Rect r, u32 tint) {
    if (m_planks == ~0u) {
        fill(r, lerpColor(rgba(176, 124, 78), tint, 0.0f));
        return;
    }
    UiQuad q = quad(r, tint);
    q.texture = render::UiTexture::Block;
    q.layer = m_planks;
    const vec2 t = r.size() / (32.0f * m_u); // one plank tile per 32 art px
    q.uv = {vec2(0, 0), vec2(t.x, 0), t, vec2(0, t.y)};
    m_out.push_back(q);
}

f32 MenuUi::textWidth(std::string_view s, f32 scale) const {
    return static_cast<f32>(s.size()) * 8.0f * scale;
}

void MenuUi::text(vec2 pos, std::string_view s, f32 scale, u32 color, TextAlign align, bool shadow) {
    const f32 w = textWidth(s, scale);
    if (align == TextAlign::Centre)
        pos.x -= std::floor(w * 0.5f);
    else if (align == TextAlign::Right)
        pos.x -= w;
    pos = glm::floor(pos);
    const f32 g = 8.0f * scale;
    for (u32 pass = shadow ? 0u : 1u; pass < 2; ++pass) {
        const vec2 off = pass == 0 ? vec2(scale) : vec2(0.0f);
        const u32 c = pass == 0 ? withAlpha(rgba(60, 34, 24), (color >> 24) * 3 / 4) : color;
        vec2 p = pos + off;
        for (char ch : s) {
            if (ch != ' ') {
                const vec4 uv = render::fontGlyphUv(ch);
                UiQuad q = quad(Rect::at(p, vec2(g)), c);
                q.uv = {vec2(uv.x, uv.y), vec2(uv.z, uv.y), vec2(uv.z, uv.w), vec2(uv.x, uv.w)};
                q.texture = render::UiTexture::Font;
                m_out.push_back(q);
            }
            p.x += g;
        }
    }
}

void MenuUi::textFit(vec2 pos, std::string_view s, f32 scale, f32 width, u32 color, TextAlign align, bool shadow) {
    while (scale > 1.0f && textWidth(s, scale) > width)
        scale -= 1.0f;
    std::string cut;
    if (textWidth(s, scale) > width) {
        const usize fit = static_cast<usize>(std::max(0.0f, width / (8.0f * scale)));
        cut = std::string(s.substr(0, fit > 2 ? fit - 2 : 0)) + "..";
        s = cut;
    }
    // Keep the text vertically centred on the line it was meant for.
    text(pos, s, scale, color, align, shadow);
}

void MenuUi::panel(Rect r, std::string_view title) {
    const f32 u = m_u;
    fill({r.lo + vec2(2 * u, 3 * u), r.hi + vec2(2 * u, 3 * u)}, rgba(40, 24, 30, 90)); // soft drop shadow
    // Rounded border: two overlapping rectangles leave the corners notched.
    fill({r.lo + vec2(u, 0), r.hi - vec2(u, 0)}, kBark);
    fill({r.lo + vec2(0, u), r.hi - vec2(0, u)}, kBark);
    const Rect inner = shrink(r, u);
    fill(inner, kParchmentDark);
    fill({inner.lo + vec2(u), inner.hi - vec2(u, 2 * u)}, kParchment);
    // A faint grain of horizontal lines, like a painted page.
    for (f32 y = inner.lo.y + 9 * u; y < inner.hi.y - 4 * u; y += 14 * u)
        fill({vec2(inner.lo.x + 3 * u, y), vec2(inner.hi.x - 3 * u, y + u)}, rgba(236, 220, 184, 120));
    if (title.empty())
        return;
    const f32 ts = std::max(u, std::floor(1.5f * u));
    const f32 w = textWidth(title, ts) + 20 * u, h = 8 * ts + 8 * u;
    const Rect rib = Rect::at(vec2(std::floor(r.centre().x - w * 0.5f), r.lo.y - 9 * u), vec2(w, h));
    // Ribbon tails, then the ribbon.
    fill(Rect::at(rib.lo + vec2(-8 * u, 5 * u), vec2(12 * u, h - 4 * u)), rgba(120, 76, 50));
    fill(Rect::at(vec2(rib.hi.x - 4 * u, rib.lo.y + 5 * u), vec2(12 * u, h - 4 * u)), rgba(120, 76, 50));
    fill({rib.lo + vec2(u, 0), rib.hi - vec2(u, 0)}, kBark);
    fill({rib.lo + vec2(0, u), rib.hi - vec2(0, u)}, kBark);
    woodStrip(shrink(rib, u), rgba(255, 226, 190));
    fill({rib.lo + vec2(u), vec2(rib.hi.x - u, rib.lo.y + 2 * u)}, rgba(255, 255, 255, 50));
    text(vec2(rib.centre().x, rib.lo.y + (h - 8 * ts) * 0.5f), title, ts, kCream, TextAlign::Centre, true);
}

void MenuUi::drawFocusGlow(Rect r) {
    const f32 u = m_u;
    const f32 pulse = 0.5f + 0.5f * std::sin(m_time * 5.0f);
    const u32 glow = withAlpha(kGold, static_cast<u32>(150 + 105 * pulse));
    const Rect g = {r.lo - vec2(2 * u), r.hi + vec2(2 * u)};
    fill({g.lo + vec2(u, 0), g.hi - vec2(u, 0)}, glow);
    fill({g.lo + vec2(0, u), g.hi - vec2(0, u)}, glow);
}

void MenuUi::drawButtonFrame(Rect r, bool highlight, bool pressed, ButtonStyle style, bool enabled) {
    const f32 u = m_u;
    if (highlight)
        drawFocusGlow(r);
    if (!pressed)
        fill({r.lo + vec2(u, 2 * u), r.hi + vec2(-u, 2 * u)}, rgba(50, 28, 22, 110));
    const vec2 push = pressed ? vec2(0, u) : vec2(0);
    r = {r.lo + push, r.hi + push};
    fill({r.lo + vec2(u, 0), r.hi - vec2(u, 0)}, kBark);
    fill({r.lo + vec2(0, u), r.hi - vec2(0, u)}, kBark);
    const Rect inner = shrink(r, u);
    if (style == ButtonStyle::Flat) {
        fill(inner, highlight ? rgba(255, 250, 232) : kParchmentDark);
        return;
    }
    u32 tint = rgba(255, 232, 200);
    if (style == ButtonStyle::Primary)
        tint = rgba(176, 232, 150);
    else if (style == ButtonStyle::Danger)
        tint = rgba(255, 160, 150);
    if (highlight)
        tint = lerpColor(tint, rgba(255, 255, 255), 0.35f);
    if (!enabled)
        tint = rgba(170, 160, 150);
    woodStrip(inner, tint);
    fill({inner.lo, vec2(inner.hi.x, inner.lo.y + u)}, rgba(255, 255, 255, highlight ? 110 : 70)); // bevel
    fill({vec2(inner.lo.x, inner.hi.y - u), inner.hi}, rgba(40, 20, 10, 70));
}

// ---------------------------------------------------------------- widgets

bool MenuUi::button(WidgetId id, Rect r, std::string_view label, ButtonStyle style, bool enabled, std::string_view help) {
    const Interaction it = interact(id, r, enabled);
    const bool pressed = it.hover && m_in.clickHeld && enabled;
    drawButtonFrame(r, it.highlight && enabled, pressed, style, enabled);
    const f32 u = m_u;
    // Big buttons use 1.5 art px per font pixel (kept whole for crisp glyphs).
    const f32 scale = r.size().y >= 22 * u ? std::max(u, std::floor(1.5f * u)) : r.size().y >= 18 * u ? u : textScale();
    const vec2 push = pressed ? vec2(0, u) : vec2(0);
    const u32 col = enabled ? (style == ButtonStyle::Flat ? kInk : kCream) : rgba(230, 222, 214);
    textFit(vec2(r.centre().x, r.centre().y - 4.0f * scale) + push, label, scale, r.size().x - 8 * u, col,
            TextAlign::Centre, style != ButtonStyle::Flat && enabled);
    if (it.highlight && !help.empty())
        m_help = std::string(help);
    if (it.activate)
        cue(UiSound::Click);
    else if (!enabled && m_interactive && !m_osk && m_in.click && m_in.hasPointer && r.contains(m_in.pointer))
        cue(UiSound::Error);
    return it.activate;
}

namespace {
// Row widgets: a label on the left, the control on the right.
struct RowParts {
    Rect label, control;
};
RowParts rowParts(Rect r, f32 u, bool hasLabel) {
    if (!hasLabel)
        return {{r.lo, r.lo}, r};
    const f32 cw = std::min(std::floor(r.size().x * 0.55f), 150.0f * u);
    return {{r.lo, vec2(r.hi.x - cw, r.hi.y)}, {vec2(r.hi.x - cw, r.lo.y), r.hi}};
}
} // namespace

bool MenuUi::toggle(WidgetId id, Rect r, std::string_view label, bool& value, std::string_view help) {
    const f32 u = m_u, ts = textScale();
    const Interaction it = interact(id, r);
    if (it.highlight) {
        drawFocusGlow(r);
        fill(r, rgba(255, 250, 236));
    }
    const RowParts p = rowParts(r, u, true);
    textFit(vec2(p.label.lo.x + 4 * u, r.centre().y - 4 * ts), label, ts, p.label.size().x - 6 * u, kInk);
    bool changed = false;
    if (it.activate) {
        value = !value;
        changed = true;
    }
    if (it.focused && m_in.nav.x != 0) {
        const bool want = m_in.nav.x > 0;
        changed |= want != value;
        value = want;
        m_navConsumed = true;
    }
    // Pill switch.
    const f32 h = std::min(12 * u, r.size().y - 4 * u), w = 26 * u;
    const Rect track = Rect::at(vec2(p.control.hi.x - w - 4 * u, r.centre().y - h * 0.5f), vec2(w, h));
    fill({track.lo + vec2(u, 0), track.hi - vec2(u, 0)}, kBark);
    fill({track.lo + vec2(0, u), track.hi - vec2(0, u)}, kBark);
    fill(shrink(track, u), value ? kMoss : rgba(200, 180, 160));
    const f32 k = h - 4 * u;
    const Rect knob = Rect::at(vec2(value ? track.hi.x - 2 * u - k : track.lo.x + 2 * u, track.lo.y + 2 * u), vec2(k));
    fill(knob, kCream);
    fill({vec2(knob.lo.x, knob.hi.y - u), knob.hi}, rgba(200, 180, 150));
    text(vec2(track.lo.x - 4 * u, r.centre().y - 4 * ts), value ? "On" : "Off", ts, value ? rgba(70, 120, 60) : kInkDim,
         TextAlign::Right);
    if (it.highlight && !help.empty())
        m_help = std::string(help);
    if (changed)
        cue(UiSound::Click);
    return changed;
}

bool MenuUi::slider(WidgetId id, Rect r, std::string_view label, f32& value, f32 lo, f32 hi, f32 step,
                    std::string_view valueText, std::string_view help) {
    const f32 u = m_u, ts = textScale();
    const Interaction it = interact(id, r);
    if (it.highlight || m_drag == id) {
        drawFocusGlow(r);
        fill(r, rgba(255, 250, 236));
    }
    const RowParts p = rowParts(r, u, !label.empty());
    if (!label.empty())
        textFit(vec2(p.label.lo.x + 4 * u, r.centre().y - 4 * ts), label, ts, p.label.size().x - 6 * u, kInk);
    const f32 valueW = 46 * u;
    const Rect track = {vec2(p.control.lo.x + 4 * u, r.centre().y - 2 * u),
                        vec2(p.control.hi.x - valueW - 4 * u, r.centre().y + 2 * u)};
    const f32 before = value;
    if (it.hover && m_in.click)
        m_drag = id;
    if (m_drag == id && m_in.hasPointer) {
        const f32 t = std::clamp((m_in.pointer.x - track.lo.x) / std::max(track.size().x, 1.0f), 0.0f, 1.0f);
        value = lo + t * (hi - lo);
    }
    if (it.focused && m_in.nav.x != 0) {
        value += step * static_cast<f32>(m_in.nav.x);
        m_navConsumed = true;
    }
    if (step > 0.0f)
        value = lo + std::round((value - lo) / step) * step;
    value = std::clamp(value, lo, hi);
    // Groove, golden fill, wooden knob.
    fill({track.lo - vec2(u), track.hi + vec2(u)}, kBark);
    fill(track, rgba(200, 176, 146));
    const f32 t = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
    const f32 x = track.lo.x + t * track.size().x;
    fill({track.lo, vec2(x, track.hi.y)}, kGold);
    const Rect knob = {vec2(x - 4 * u, r.centre().y - 6 * u), vec2(x + 4 * u, r.centre().y + 6 * u)};
    fill({knob.lo - vec2(u, 0), knob.hi + vec2(u, 0)}, kBark);
    fill({knob.lo - vec2(0, u), knob.hi + vec2(0, u)}, kBark);
    woodStrip(knob, it.highlight || m_drag == id ? rgba(255, 250, 230) : rgba(255, 226, 190));
    textFit(vec2(p.control.hi.x - 2 * u, r.centre().y - 4 * ts), valueText, ts, valueW - 4 * u, kInk, TextAlign::Right);
    if (it.highlight && !help.empty())
        m_help = std::string(help);
    if (value != before && (m_drag == id || (it.focused && m_in.nav.x != 0))) // a step the player made
        cue(UiSound::Click);
    return value != before;
}

bool MenuUi::choice(WidgetId id, Rect r, std::string_view label, u32& index, std::span<const std::string_view> options,
                    std::string_view help) {
    const f32 u = m_u, ts = textScale();
    const Interaction it = interact(id, r);
    if (it.highlight) {
        drawFocusGlow(r);
        fill(r, rgba(255, 250, 236));
    }
    const RowParts p = rowParts(r, u, !label.empty());
    if (!label.empty())
        textFit(vec2(p.label.lo.x + 4 * u, r.centre().y - 4 * ts), label, ts, p.label.size().x - 6 * u, kInk);
    const u32 n = static_cast<u32>(options.size());
    if (n == 0)
        return false;
    const u32 before = index;
    if (it.activate) {
        // Clicking the left arrow goes back; anywhere else (or A) goes forward.
        const bool leftArrow = m_in.hasPointer && m_pointerMode && m_in.pointer.x < p.control.lo.x + 14 * u &&
                               p.control.contains(m_in.pointer);
        index = leftArrow ? (index + n - 1) % n : (index + 1) % n;
    }
    if (it.focused && m_in.nav.x != 0) {
        index = (index + n + (m_in.nav.x > 0 ? 1u : n - 1u)) % n;
        m_navConsumed = true;
    }
    index = std::min(index, n - 1);
    const Rect box = {p.control.lo + vec2(2 * u, 2 * u), p.control.hi - vec2(2 * u, 2 * u)};
    fill(box, rgba(236, 220, 186));
    text(vec2(box.lo.x + 3 * u, r.centre().y - 4 * ts), "<", ts, kBark);
    text(vec2(box.hi.x - 3 * u, r.centre().y - 4 * ts), ">", ts, kBark, TextAlign::Right);
    textFit(vec2(box.centre().x, r.centre().y - 4 * ts), options[index], ts, box.size().x - 22 * u, kInk,
            TextAlign::Centre);
    if (it.highlight && !help.empty())
        m_help = std::string(help);
    if (index != before)
        cue(UiSound::Click);
    return index != before;
}

void MenuUi::editText(std::string& value, std::string_view typed, u32 maxLength, Charset charset) {
    for (char c : typed) {
        if (c == '\b') {
            if (!value.empty())
                value.pop_back();
        } else if (c != '\n' && allowed(c, charset) && value.size() < maxLength) {
            value += c;
        }
    }
}

bool MenuUi::textField(WidgetId id, Rect r, std::string_view label, std::string& value, u32 maxLength, Charset charset,
                       std::string_view placeholder, std::string_view help) {
    const f32 u = m_u, ts = textScale();
    const Interaction it = interact(id, r);
    const bool editing = m_editing == id;
    if (it.highlight || editing) {
        drawFocusGlow(r);
        fill(r, rgba(255, 250, 236));
    }
    const RowParts p = rowParts(r, u, !label.empty());
    if (!label.empty())
        textFit(vec2(p.label.lo.x + 4 * u, r.centre().y - 4 * ts), label, ts, p.label.size().x - 6 * u, kInk);
    const std::string before = value;
    if (it.activate && !editing) {
        cue(UiSound::Click);
        m_editing = id;
        m_osk = m_in.focusInput && !m_in.click; // a controller gets the on-screen keyboard
        m_oskKey = ivec2(0, 1);
    } else if (editing) {
        editText(value, m_in.text, maxLength, charset);
        const bool enter = m_in.text.find('\n') != std::string::npos;
        const bool clickedAway = m_in.click && !(m_in.hasPointer && r.contains(m_in.pointer)) && !m_osk;
        if (enter || clickedAway || (m_in.back && !m_osk)) {
            m_editing = 0;
            m_osk = false;
            if (m_in.back)
                m_in.back = false;
        }
    }
    if (m_editing == id) {
        m_editSeen = true;
        m_oskTarget = &value;
        m_oskMax = maxLength;
        m_oskCharset = charset;
    }
    const Rect box = {p.control.lo + vec2(2 * u, 2 * u), p.control.hi - vec2(2 * u, 2 * u)};
    fill(box, kBark);
    fill(shrink(box, u), rgba(255, 252, 240));
    fill({box.lo + vec2(u), vec2(box.hi.x - u, box.lo.y + 2 * u)}, rgba(220, 200, 170)); // inset shadow
    const vec2 tp(box.lo.x + 4 * u, r.centre().y - 4 * ts);
    const f32 room = box.size().x - 10 * u;
    if (value.empty() && m_editing != id) {
        textFit(tp, placeholder, ts, room, kInkDim);
    } else {
        // Show the end of long text so the caret stays visible.
        std::string_view shown = value;
        const usize fit = static_cast<usize>(room / (8 * ts));
        if (shown.size() > fit)
            shown = shown.substr(shown.size() - fit);
        text(tp, shown, ts, kInk);
        if (m_editing == id && std::fmod(m_time, 1.0f) < 0.6f) {
            const f32 cx = tp.x + textWidth(shown, ts) + u;
            fill({vec2(cx, tp.y - u), vec2(cx + u, tp.y + 8 * ts + u)}, kBark);
        }
    }
    if (it.highlight && !help.empty())
        m_help = std::string(help);
    return value != before;
}

bool MenuUi::listRow(WidgetId list, u32 index, u32 count, Rect r, bool selected) {
    const f32 u = m_u;
    const Interaction it = interact(rowId(list, index), r, true, list, index, count);
    if (it.highlight)
        drawFocusGlow(r);
    fill(r, selected ? rgba(255, 236, 190) : (it.highlight ? rgba(255, 250, 236) : rgba(244, 230, 200)));
    if (selected)
        fill({r.lo, vec2(r.lo.x + 2 * u, r.hi.y)}, kGold);
    fill({vec2(r.lo.x, r.hi.y - u), r.hi}, rgba(220, 198, 160));
    if (it.activate)
        cue(UiSound::Click);
    return it.activate;
}

// ---------------------------------------------------------------- on-screen keyboard

void MenuUi::keyboard(std::vector<render::UiQuad>& out) {
    (void)out;
    const f32 u = m_u;
    const f32 key = 18 * u, gap = 3 * u;
    const f32 w = kOskCols * key + (kOskCols - 1) * gap;
    const f32 h = 5 * key + 4 * gap;
    const Rect area = Rect::at(vec2(std::floor((m_screen.x - w) * 0.5f), m_screen.y - h - 18 * u), vec2(w, h));
    fill({vec2(0), m_screen}, rgba(20, 12, 16, 90));
    panel({area.lo - vec2(8 * u, 14 * u), area.hi + vec2(8 * u, 8 * u)}, "Keyboard");

    // Key rectangles: four rows of ten, then Shift / Space / Delete / Done.
    auto keyRect = [&](ivec2 k) {
        if (k.y < 4)
            return Rect::at(area.lo + vec2(static_cast<f32>(k.x) * (key + gap), static_cast<f32>(k.y) * (key + gap)),
                            vec2(key));
        const f32 sw = (w - (kOskSpecials - 1) * gap) / kOskSpecials;
        return Rect::at(area.lo + vec2(static_cast<f32>(k.x) * (sw + gap), 4 * (key + gap)), vec2(sw, key));
    };
    auto keyCount = [](i32 row) { return row < 4 ? static_cast<i32>(kOskCols) : static_cast<i32>(kOskSpecials); };

    // Navigation (grid), pointer hover, presses.
    ivec2& k = m_oskKey;
    if (m_in.nav.x != 0)
        k.x = (k.x + m_in.nav.x + keyCount(k.y)) % keyCount(k.y);
    if (m_in.nav.y != 0) {
        const i32 ny = std::clamp(k.y + m_in.nav.y, 0, 4);
        if (ny != k.y) {
            if (ny == 4)
                k.x = k.x * static_cast<i32>(kOskSpecials) / static_cast<i32>(kOskCols);
            else if (k.y == 4)
                k.x = std::min(k.x * static_cast<i32>(kOskCols) / static_cast<i32>(kOskSpecials) + 1,
                               static_cast<i32>(kOskCols) - 1);
            k.y = ny;
        }
    }
    bool press = m_in.confirm;
    bool clickedKey = false;
    if (m_in.hasPointer && m_pointerMode)
        for (i32 y = 0; y < 5; ++y)
            for (i32 x = 0; x < keyCount(y); ++x)
                if (keyRect({x, y}).contains(m_in.pointer)) {
                    if (m_in.pointerActive)
                        k = {x, y};
                    if (m_in.click) {
                        k = {x, y};
                        press = clickedKey = true;
                    }
                }
    if (m_in.click && !clickedKey && !area.contains(m_in.pointer)) {
        m_osk = false; // clicked outside: keep typing on the real keyboard
    }
    std::string* target = m_oskTarget;
    auto typeChar = [&](char c) {
        if (target && allowed(c, m_oskCharset) && target->size() < m_oskMax)
            *target += c;
    };
    if (target && m_in.alt && !target->empty())
        target->pop_back();
    if (press) {
        if (k.y < 4) {
            char c = kOskRows[k.y][static_cast<usize>(k.x)];
            if (m_oskShift && c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
            typeChar(c);
            m_oskShift = false;
        } else if (k.x == 0) {
            m_oskShift = !m_oskShift;
        } else if (k.x == 1) {
            typeChar(' ');
        } else if (k.x == 2) {
            if (target && !target->empty())
                target->pop_back();
        } else {
            m_osk = false;
            m_editing = 0;
        }
    }
    if (m_in.back || m_in.tabNext) {
        m_osk = false;
        m_editing = 0;
        m_in.back = false;
    }

    for (i32 y = 0; y < 5; ++y)
        for (i32 x = 0; x < keyCount(y); ++x) {
            const Rect r = keyRect({x, y});
            const bool hi = k == ivec2(x, y);
            drawButtonFrame(r, hi, false, y == 4 && x == 3 ? ButtonStyle::Primary : ButtonStyle::Normal, true);
            std::string label;
            if (y < 4) {
                char c = kOskRows[y][static_cast<usize>(x)];
                if (m_oskShift && c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 'a' + 'A');
                label = std::string(1, c);
            } else {
                label = x == 0 ? (m_oskShift ? "SHIFT" : "Shift") : x == 1 ? "Space" : x == 2 ? "Delete" : "Done";
            }
            const f32 s = y < 4 ? 2 * u : u;
            text(vec2(r.centre().x, r.centre().y - 4 * s), label, s, kCream, TextAlign::Centre, true);
        }
    text(vec2(area.centre().x, area.hi.y + 2 * u), "A type   X delete   B done", textScale(), kInkDim, TextAlign::Centre);
}

} // namespace dc::game
