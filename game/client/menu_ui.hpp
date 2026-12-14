#pragma once
// A small immediate-mode widget kit for the game's menus (title screen, world
// list, create world, settings, pause), drawn with the renderer's UI quads in
// the storybook style: parchment panels, wooden buttons, warm gold focus.
//
// Each frame a screen calls begin(), then one function per widget (button,
// toggle, slider, choice, text field, list row) with the widget's rectangle,
// then end(). A widget returns true on the frame its value changed or it was
// activated. Two ways to drive it, switching by the last device used, like
// the inventory screen:
//
//   * Mouse: hover highlights, click activates, drag sliders, wheel scrolls
//     lists, click a text field and type.
//   * Controller (or keyboard without the mouse): a gold focus frame jumps to
//     the nearest widget in the stick / d-pad / WASD / arrow direction; A,
//     Enter or Space activates; left / right change sliders and choices; B or
//     Esc goes back. A text field opens an on-screen keyboard.
//
// Layout is in framebuffer pixels; unit() is the size of one art pixel
// (automatic from the window size, or the GUI scale setting).

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/platform/bindings.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"

namespace dc::world {
class BlockRegistry;
}

namespace dc::game {

// One frame of menu input, merged from every local player (menus are full
// screen, so anyone may drive them).
struct MenuInput {
    bool hasPointer = false;  // the free mouse pointer is over the window
    vec2 pointer{0.0f};       // framebuffer pixels
    bool pointerActive = false; // the mouse moved or clicked this frame
    bool click = false;       // left button went down
    bool clickHeld = false;   // left button is down
    f32 wheel = 0.0f;         // notches, + = away from you
    ivec2 nav{0};             // one navigation step (auto-repeats while held); +y = down the screen
    bool confirm = false;     // A / Enter / Space
    bool back = false;        // B / Esc / Start
    bool alt = false;         // X / Backspace (secondary action: delete, clear)
    bool tabPrev = false;     // LB / Q
    bool tabNext = false;     // RB / E / Tab
    bool focusInput = false;  // a pad or the keyboard drove the menu this frame
    bool fromPad = false;     // ... and it was a pad
    std::string text;         // typed text, '\b' = backspace, '\n' = Enter
    platform::Control lastPressed; // raw, for "press a key" prompts
};

// Turns the frame's player snapshots and window state into a MenuInput, with
// auto-repeat for held directions.
class MenuInputReader {
public:
    // `typing`: a text field is being edited with the keyboard, so letter keys
    // (WASD, Space, Q, E) type instead of navigating.
    MenuInput read(std::span<const platform::InputSnapshot> inputs, std::string_view typed,
                   platform::Control lastPressed, bool typing, f32 dt);

private:
    ivec2 m_heldDir{0};
    f32 m_repeatIn = 0.0f;
    vec2 m_lastPointer{-1.0f};
    bool m_hadPointer = false;
};

struct Rect {
    vec2 lo{0.0f}, hi{0.0f};
    vec2 size() const { return hi - lo; }
    vec2 centre() const { return (lo + hi) * 0.5f; }
    bool contains(vec2 p) const { return p.x >= lo.x && p.y >= lo.y && p.x < hi.x && p.y < hi.y; }
    static Rect at(vec2 lo, vec2 size) { return {lo, lo + size}; }
};

using WidgetId = u64;
WidgetId widgetId(std::string_view name, u64 index = 0);

enum class ButtonStyle : u8 { Normal, Primary, Danger, Flat };

// UI cues the widgets report (the game plays them as "ui.click", ...; see
// sound_events.hpp): a press, toggle, slider step or choice change clicks; the
// pointer moving onto a widget or the focus moving to another hovers; a press
// on a disabled button is an error.
enum class UiSound : u8 { Click, Hover, Open, Close, Craft, Error };
enum class TextAlign : u8 { Left, Centre, Right };

class MenuUi {
public:
    // Block texture layers for the wooden and parchment looks ("oak_planks",
    // "birch_planks"); without them the widgets are flat colours.
    void setTextures(const world::BlockRegistry& registry);

    void begin(uvec2 framebuffer, u32 guiScale, const MenuInput& input, f32 dt);
    void end(std::vector<render::UiQuad>& out);

    // Size of one art pixel in framebuffer pixels, and the screen.
    f32 unit() const { return m_u; }
    // Font scale for body text (labels, values, help): about two thirds of an
    // art pixel per font pixel, whole screen pixels for crisp glyphs.
    f32 textScale() const { return std::max(1.0f, std::round(m_u * 2.0f / 3.0f)); }
    vec2 screen() const { return m_screen; }
    const MenuInput& input() const { return m_in; }
    bool usingPointer() const { return m_pointerMode; }
    // The last focus navigation came from a pad (hints name pad buttons) rather than keys.
    bool padHints() const { return m_padHints; }
    // Automatic unit for a framebuffer size (as the inventory: a 480x270 canvas).
    static u32 autoScale(uvec2 framebuffer);

    // ---- drawing (no input) ----
    std::vector<render::UiQuad>& quads() { return m_out; }
    void fill(Rect r, u32 color);
    void panel(Rect r, std::string_view title = {});       // parchment with a wooden title ribbon
    void woodStrip(Rect r, u32 tint = 0xFFFFFFFFu);
    void text(vec2 pos, std::string_view s, f32 scale, u32 color, TextAlign align = TextAlign::Left, bool shadow = false);
    // Text that shrinks (down to scale 1) to fit `width`, then trims with "..".
    void textFit(vec2 pos, std::string_view s, f32 scale, f32 width, u32 color, TextAlign align = TextAlign::Left,
                 bool shadow = false);
    f32 textWidth(std::string_view s, f32 scale) const;
    f32 lineHeight(f32 scale) const { return 8.0f * scale; }

    // ---- widgets ----
    bool button(WidgetId id, Rect r, std::string_view label, ButtonStyle style = ButtonStyle::Normal,
                bool enabled = true, std::string_view help = {});
    bool toggle(WidgetId id, Rect r, std::string_view label, bool& value, std::string_view help = {});
    bool slider(WidgetId id, Rect r, std::string_view label, f32& value, f32 lo, f32 hi, f32 step,
                std::string_view valueText, std::string_view help = {});
    bool choice(WidgetId id, Rect r, std::string_view label, u32& index, std::span<const std::string_view> options,
                std::string_view help = {});
    enum class Charset : u8 { Any, Name, Seed, Address };
    // Returns true when the text changed. Placeholder shows (dimmed) while empty.
    bool textField(WidgetId id, Rect r, std::string_view label, std::string& value, u32 maxLength, Charset charset,
                   std::string_view placeholder = {}, std::string_view help = {});
    // A selectable row of a scrolling list; `index` of `count` rows. Returns true
    // when clicked or confirmed. The caller draws the row's content on top.
    bool listRow(WidgetId list, u32 index, u32 count, Rect r, bool selected);
    // Which row of `list` has the focus (for keeping it scrolled into view), or -1.
    i32 focusedRow(WidgetId list) const;

    // ---- scrolling regions ----
    // Widgets fully inside the clip draw as usual; a widget outside it should
    // call reserve() instead, which keeps it reachable by the stick (the
    // screen then scrolls it into view) without drawing it.
    void setClip(Rect r) { m_clip = r; m_clipOn = true; }
    void clearClip() { m_clipOn = false; }
    bool visible(Rect r) const {
        return !m_clipOn || (r.lo.y >= m_clip.lo.y - 0.5f && r.hi.y <= m_clip.hi.y + 0.5f);
    }
    void reserve(WidgetId id, Rect r) {
        if (m_interactive && !m_osk)
            m_focusables.push_back({id, r});
    }

    // ---- focus ----
    void setFocus(WidgetId id) { m_focus = id; }
    WidgetId focus() const { return m_focus; }
    bool focused(WidgetId id) const { return m_focus == id; }
    bool hovered(WidgetId id) const { return m_hot == id; }
    // While disabled, widgets draw but take no input and no focus (a dialog on top).
    void setInteractive(bool on) { m_interactive = on; }
    // Help text of the focused (or hovered) widget, for a footer line.
    std::string_view help() const { return m_helpShown; }
    // Text editing: true while a field takes typed text (the game turns on the
    // window's text input), and while the on-screen keyboard is open.
    bool typing() const { return m_editing != 0; }
    bool keyboardOpen() const { return m_osk; }
    // Consume the back / confirm press (a screen handled it).
    void consumeBack() { m_in.back = false; }

    // UI cues since the last takeSounds() (appended to `out`, then cleared).
    void takeSounds(std::vector<UiSound>& out) {
        out.insert(out.end(), m_sounds.begin(), m_sounds.end());
        m_sounds.clear();
    }
    std::span<const UiSound> sounds() const { return m_sounds; }
    void cue(UiSound s) {
        if (m_sounds.size() < 16) // never grows without bound if nobody drains it
            m_sounds.push_back(s);
    }

private:
    struct Focusable {
        WidgetId id;
        Rect r;
        WidgetId list = 0;
        u32 index = 0, count = 0;
    };
    // Registers a focusable widget; returns whether the pointer is over it and
    // whether it was activated (click, or confirm while focused).
    struct Interaction {
        bool hover = false, focused = false, activate = false, highlight = false;
    };
    Interaction interact(WidgetId id, Rect r, bool enabled = true, WidgetId list = 0, u32 index = 0, u32 count = 0);
    void navigate();
    void drawButtonFrame(Rect r, bool highlight, bool pressed, ButtonStyle style, bool enabled);
    void drawFocusGlow(Rect r);
    void keyboard(std::vector<render::UiQuad>& out);
    void editText(std::string& value, std::string_view typed, u32 maxLength, Charset charset);

    MenuInput m_in;
    vec2 m_screen{0.0f};
    f32 m_u = 1.0f;
    f32 m_time = 0.0f;
    bool m_pointerMode = true;
    bool m_padHints = true;
    bool m_interactive = true;
    std::vector<render::UiQuad> m_out;
    std::vector<Focusable> m_focusables;
    WidgetId m_focus = 0, m_hot = 0, m_drag = 0;
    WidgetId m_rowList = 0;   // the list row that last had the focus
    i32 m_rowIndex = -1;
    bool m_navConsumed = false;
    Rect m_clip;
    bool m_clipOn = false;
    std::string m_help, m_helpShown;
    std::vector<UiSound> m_sounds;
    WidgetId m_prevHot = 0, m_prevFocus = 0; // for hover cues
    // Text editing / on-screen keyboard
    WidgetId m_editing = 0;
    bool m_osk = false;
    std::string* m_oskTarget = nullptr; // valid during the frame the field was drawn
    u32 m_oskMax = 0;
    Charset m_oskCharset = Charset::Any;
    ivec2 m_oskKey{0};
    bool m_oskShift = false;
    bool m_editSeen = false;
    // Textures
    u32 m_planks = ~0u, m_parchment = ~0u;
};

// Colours shared by the menus (RGBA8, R in the low byte).
namespace menu_colors {
constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }
inline constexpr u32 kInk = rgba(78, 52, 38);         // text on parchment
inline constexpr u32 kInkDim = rgba(140, 112, 88);
inline constexpr u32 kCream = rgba(255, 246, 222);    // text on wood
inline constexpr u32 kGold = rgba(255, 206, 96);
inline constexpr u32 kParchment = rgba(250, 238, 208);
inline constexpr u32 kParchmentDark = rgba(232, 214, 176);
inline constexpr u32 kBark = rgba(92, 60, 40);
inline constexpr u32 kMoss = rgba(120, 178, 92);
inline constexpr u32 kRose = rgba(214, 104, 96);
} // namespace menu_colors

} // namespace dc::game
