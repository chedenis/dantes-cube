#include "menus.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <random>

#include "dc/core/hash.hpp"
#include "dc/world/block.hpp"

namespace dc::game {
namespace {

using namespace menu_colors;
using platform::Action;
using platform::ControlKind;

constexpr u32 kVersionMajor = 0, kVersionMinor = 1;

i64 nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

u32 lerpColor(u32 a, u32 b, f32 t) {
    u32 out = 0;
    for (u32 sh = 0; sh < 32; sh += 8) {
        const f32 x = static_cast<f32>((a >> sh) & 255u), y = static_cast<f32>((b >> sh) & 255u);
        out |= static_cast<u32>(std::clamp(x + (y - x) * t, 0.0f, 255.0f)) << sh;
    }
    return out;
}

i32 layerNamed(const world::BlockRegistry& r, std::string_view name) {
    const auto names = r.textureNames();
    for (usize i = 0; i < names.size(); ++i)
        if (names[i] == name)
            return static_cast<i32>(i);
    return -1;
}

std::string percent(f32 v) {
    return std::format("{}%", static_cast<i32>(std::lround(v * 100.0f)));
}

std::string times(f32 v) {
    if (v <= 0.001f)
        return "None";
    return std::format("{:.1f}x", v);
}

std::string modeName(GameMode m) {
    return m == GameMode::Creative ? "Creative" : m == GameMode::Hardcore ? "Hardcore" : "Survival";
}

constexpr std::string_view kTabNames[] = {"Graphics", "Audio", "Controls", "Players"};

} // namespace

std::string agoText(i64 then, i64 now) {
    const i64 d = std::max<i64>(0, now - then);
    if (then <= 0)
        return "never";
    if (d < 60)
        return "just now";
    if (d < 3600)
        return d < 120 ? "a minute ago" : std::format("{} minutes ago", d / 60);
    if (d < 86400)
        return d < 7200 ? "an hour ago" : std::format("{} hours ago", d / 3600);
    if (d < 2 * 86400)
        return "yesterday";
    return std::format("{} days ago", d / 86400);
}

Menus::Menus(const world::BlockRegistry& registry, GameSettings& settings, std::filesystem::path savesDir,
             std::filesystem::path settingsFile)
    : m_registry(registry), m_settings(settings), m_savesDir(std::move(savesDir)),
      m_settingsFile(std::move(settingsFile)) {
    m_ui.setTextures(registry);
    m_address = settings.lastServer;
}

void Menus::showTitle() {
    m_inGame = false;
    openScreen(MenuScreen::Title);
}

void Menus::showPause(bool online) {
    m_online = online;
    m_inGame = true;
    openScreen(MenuScreen::Pause);
}

void Menus::showLoading(std::string text) {
    m_loadingText = std::move(text);
    openScreen(MenuScreen::Loading);
}

void Menus::showMessage(std::string titleText, std::string text) {
    m_inGame = false;
    m_messageTitle = std::move(titleText);
    m_messageText = std::move(text);
    openScreen(MenuScreen::Message);
}

void Menus::openScreen(MenuScreen s) {
    if (s == MenuScreen::Settings && m_screen != MenuScreen::Settings)
        m_settingsReturn = m_screen == MenuScreen::None ? MenuScreen::Pause : m_screen;
    if (s == MenuScreen::Worlds)
        refreshWorlds();
    if (s == MenuScreen::CreateWorld) {
        m_draft = WorldOptions{};
        m_draft.name = std::format("New World {}", m_worlds.size() + 1);
        m_draftSeed.clear();
    }
    m_screen = s;
    m_scroll = 0.0f;
    m_capture = {};
    m_confirm = {};
    m_ui.setFocus(0); // the first widget of the new screen takes the focus
}

void Menus::refreshWorlds() {
    m_worlds = listWorlds(m_savesDir);
    m_selected = m_worlds.empty() ? -1 : 0;
    m_listScroll = 0;
}

void Menus::saveSettingsNow() {
    m_settings.clamp();
    saveSettings(m_settings, m_settingsFile);
}

void Menus::goBack() {
    switch (m_screen) {
    case MenuScreen::Worlds:
    case MenuScreen::Join:
        openScreen(MenuScreen::Title);
        break;
    case MenuScreen::CreateWorld:
        openScreen(MenuScreen::Worlds);
        break;
    case MenuScreen::Settings:
        saveSettingsNow();
        openScreen(m_settingsReturn);
        break;
    default:
        break;
    }
}

MenuRequest Menus::update(const MenuInput& input, uvec2 fb, f32 dt, bool inGame, std::vector<render::UiQuad>& out) {
    MenuRequest req;
    const MenuScreen startScreen = m_screen;
    m_time += dt;
    m_dt = dt;
    m_inGame = inGame;
    if (m_screen == MenuScreen::None)
        return req;
    const bool capturing = m_capture.active;
    MenuInput in = input;
    if (capturing) { // the next press is the new binding, not menu input
        in.nav = ivec2(0);
        in.confirm = in.back = in.alt = in.tabPrev = in.tabNext = in.click = false;
        in.wheel = 0.0f;
    }
    m_ui.begin(fb, m_settings.guiScale, in, dt);

    if (inGame)
        m_ui.fill({vec2(0), m_ui.screen()}, rgba(24, 14, 28, 130));
    else
        drawBackdrop();

    if (m_confirm.open)
        m_ui.setInteractive(false);
    switch (m_screen) {
    case MenuScreen::Title: title(req); break;
    case MenuScreen::Worlds: worlds(req); break;
    case MenuScreen::CreateWorld: createWorld(req); break;
    case MenuScreen::Join: join(req); break;
    case MenuScreen::Settings: settings(); break;
    case MenuScreen::Pause: pause(req); break;
    case MenuScreen::Loading: loading(); break;
    case MenuScreen::Message: message(); break;
    case MenuScreen::None: break;
    }
    m_ui.setInteractive(true);
    if (m_confirm.open)
        confirmDialog();
    if (capturing)
        captureBinding();
    drawHints(inGame);

    // Back (B / Esc) when no widget used it.
    if (m_ui.input().back && !m_ui.keyboardOpen() && !m_confirm.open && !capturing) {
        if (m_screen == MenuScreen::Pause)
            req.kind = MenuRequest::Kind::Resume;
        else
            goBack();
    }
    m_ui.end(out);
    if (m_screen != startScreen)
        m_ui.setFocus(0); // the new screen picks its own first focus next frame
    return req;
}

// ---------------------------------------------------------------- backdrop

void Menus::blockTile(Rect r, std::string_view texture, u32 tint) {
    const i32 layer = layerNamed(m_registry, texture);
    if (layer < 0) {
        m_ui.fill(r, tint);
        return;
    }
    render::UiQuad q;
    q.pos = {r.lo, vec2(r.hi.x, r.lo.y), r.hi, vec2(r.lo.x, r.hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = tint;
    q.texture = render::UiTexture::Block;
    q.layer = static_cast<u32>(layer);
    m_ui.quads().push_back(q);
}

void Menus::grassTile(Rect r) {
    blockTile(r, "dirt", rgba(236, 226, 216));
    blockTile(r, "grass_side", rgba(118, 186, 84)); // greyscale overlay, tinted like meadow grass
}

void Menus::drawBackdrop() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    // Sky: warm morning gradient in bands.
    constexpr i32 kBands = 32;
    for (i32 i = 0; i < kBands; ++i) {
        const f32 t = static_cast<f32>(i) / (kBands - 1);
        const u32 c = t < 0.6f ? lerpColor(rgba(122, 178, 228), rgba(186, 220, 240), t / 0.6f)
                               : lerpColor(rgba(186, 220, 240), rgba(255, 228, 196), (t - 0.6f) / 0.4f);
        const f32 y0 = std::floor(S.y * static_cast<f32>(i) / kBands), y1 = std::floor(S.y * static_cast<f32>(i + 1) / kBands);
        m_ui.fill({vec2(0, y0), vec2(S.x, y1)}, c);
    }
    // Sun: a pixel disc with two soft halos.
    const vec2 sun = glm::floor(vec2(S.x * 0.8f, S.y * 0.2f));
    auto disc = [&](f32 radius, u32 col) {
        const i32 n = static_cast<i32>(radius / u);
        for (i32 j = -n; j < n; ++j) {
            const f32 yy = (static_cast<f32>(j) + 0.5f) / static_cast<f32>(n);
            const f32 half = std::floor(std::sqrt(std::max(0.0f, 1.0f - yy * yy)) * static_cast<f32>(n)) * u;
            m_ui.fill({vec2(sun.x - half, sun.y + static_cast<f32>(j) * u), vec2(sun.x + half, sun.y + static_cast<f32>(j + 1) * u)},
                      col);
        }
    };
    disc(26 * u, rgba(255, 246, 214, 40));
    disc(18 * u, rgba(255, 246, 214, 60));
    disc(12 * u, rgba(255, 244, 196));
    disc(10 * u, rgba(255, 250, 226));
    // Puffy clouds drifting right.
    for (u32 c = 0; c < 6; ++c) {
        const u64 h = hashCombine(0xC10D, c);
        const f32 speed = 4.0f + static_cast<f32>(h % 5);
        const f32 w = (40.0f + static_cast<f32>((h >> 8) % 40)) * u;
        const f32 x = std::fmod(static_cast<f32>((h >> 16) % 1000) / 1000.0f * (S.x + w) + m_time * speed * u, S.x + w) - w;
        const f32 y = (14.0f + static_cast<f32>((h >> 24) % 70)) * u;
        const u32 col = rgba(255, 255, 255, 200);
        m_ui.fill({vec2(x, y + 6 * u), vec2(x + w, y + 14 * u)}, col);
        m_ui.fill({vec2(x + w * 0.15f, y + 2 * u), vec2(x + w * 0.6f, y + 6 * u)}, col);
        m_ui.fill({vec2(x + w * 0.45f, y - 2 * u), vec2(x + w * 0.8f, y + 6 * u)}, col);
        m_ui.fill({vec2(x + 2 * u, y + 14 * u), vec2(x + w - 2 * u, y + 15 * u)}, rgba(220, 230, 245, 200));
    }
    // Far hills (flat, misty), then blocky near hills with grass and dirt.
    const f32 block = 16.0f * u;
    for (i32 layer = 0; layer < 2; ++layer) {
        const u32 col = layer == 0 ? rgba(150, 196, 170) : rgba(112, 170, 120);
        const f32 base = S.y * (layer == 0 ? 0.62f : 0.7f);
        const f32 step = block * 0.5f;
        for (f32 x = 0; x < S.x; x += step) {
            const f32 hgt = (std::sin(x / S.x * 7.0f + static_cast<f32>(layer) * 2.0f) * 0.5f + 0.5f) * 30.0f * u +
                            std::sin(x / S.x * 17.0f + static_cast<f32>(layer)) * 6.0f * u;
            const f32 top = std::floor((base - hgt) / u) * u;
            m_ui.fill({vec2(x, top), vec2(x + step, S.y)}, col);
        }
    }
    const i32 grassSide = layerNamed(m_registry, "grass_side");
    const i32 dirt = layerNamed(m_registry, "dirt");
    const i32 log = layerNamed(m_registry, "oak_log");
    const i32 leaves = layerNamed(m_registry, "oak_leaves");
    const i32 flower = layerNamed(m_registry, "flower_red");
    auto tile = [&](vec2 lo, i32 layer, u32 tint) {
        if (layer < 0) {
            m_ui.fill(Rect::at(lo, vec2(block)), tint);
            return;
        }
        render::UiQuad q;
        q.pos = {lo, lo + vec2(block, 0), lo + vec2(block), lo + vec2(0, block)};
        q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
        q.color = tint;
        q.texture = render::UiTexture::Block;
        q.layer = static_cast<u32>(layer);
        m_ui.quads().push_back(q);
    };
    const i32 cols = static_cast<i32>(S.x / block) + 2;
    const f32 ground = S.y * 0.78f;
    for (i32 c = 0; c < cols; ++c) {
        const f32 x = static_cast<f32>(c) * block;
        const i32 hgt = static_cast<i32>(std::round(1.5f + 1.5f * std::sin(static_cast<f32>(c) * 0.45f) +
                                                    std::sin(static_cast<f32>(c) * 0.13f + 1.0f)));
        const f32 top = std::floor(ground - static_cast<f32>(hgt) * block);
        tile(vec2(x, top), dirt, rgba(236, 226, 216));
        tile(vec2(x, top), grassSide, rgba(118, 186, 84)); // greyscale overlay, tinted like meadow grass
        for (f32 y = top + block; y < S.y; y += block)
            tile(vec2(x, y), dirt, rgba(236, 226, 216));
        const u64 h = hashCombine(0x7EE, static_cast<u64>(c));
        if (h % 7 == 0 && c > 1 && c < cols - 3) { // a little tree
            tile(vec2(x, top - block), log, rgba(255, 255, 255));
            tile(vec2(x, top - 2 * block), log, rgba(255, 255, 255));
            for (i32 dx = -1; dx <= 1; ++dx)
                for (i32 dy = 0; dy < 2; ++dy)
                    if (!(dy == 1 && dx != 0))
                        tile(vec2(x + static_cast<f32>(dx) * block, top - static_cast<f32>(3 + dy) * block), leaves,
                             rgba(118, 186, 84));
        } else if (h % 5 == 1 && flower >= 0) {
            tile(vec2(x, top - block), flower, rgba(255, 255, 255));
        }
    }
    // Warm vignette at the bottom so the footer reads.
    m_ui.fill({vec2(0, S.y - 22 * u), S}, rgba(40, 24, 20, 110));
}

void Menus::drawHints(bool inGame) {
    (void)inGame;
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    std::string hint;
    if (m_capture.active)
        hint.clear();
    else if (m_ui.keyboardOpen())
        hint = "Stick: move   A: type   X: delete   B: done";
    else if (!m_ui.usingPointer() && m_ui.padHints())
        hint = m_screen == MenuScreen::Settings ? "Stick: move   A: select   Left/Right: change   LB/RB: tabs   B: back"
                                                : "Stick: move   A: select   Left/Right: change   B: back";
    else if (!m_ui.usingPointer())
        hint = m_screen == MenuScreen::Settings ? "Arrows: move   Enter: select   Left/Right: change   Tab: tabs   Esc: back"
                                                : "Arrows: move   Enter: select   Left/Right: change   Esc: back";
    const std::string help(m_ui.help());
    const f32 y = S.y - 14 * u;
    if (!help.empty())
        m_ui.textFit(vec2(S.x * 0.5f, y - 12 * u), help, m_ui.textScale(), S.x - 20 * u, kCream, TextAlign::Centre, true);
    if (!hint.empty())
        m_ui.textFit(vec2(S.x * 0.5f, y), hint, m_ui.textScale(), S.x - 20 * u, rgba(255, 236, 200, 220), TextAlign::Centre, true);
}

// ---------------------------------------------------------------- screens

void Menus::title(MenuRequest& req) {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    // Title: big cream letters with a bark outline and a gentle bob.
    const std::string_view name = "Dante's Cube";
    f32 ts = 5.0f * u;
    while (ts > u && m_ui.textWidth(name, ts) > S.x - 20 * u)
        ts -= u;
    const f32 bob = std::round(std::sin(m_time * 1.6f) * 1.5f) * u;
    const vec2 tp(S.x * 0.5f, std::floor(S.y * 0.14f) + bob);
    for (const vec2 o : {vec2(-1, 0), vec2(1, 0), vec2(0, -1), vec2(0, 1), vec2(1, 1), vec2(2, 2)})
        m_ui.text(tp + o * (ts / 4.0f), name, ts, o == vec2(2, 2) ? rgba(60, 34, 30, 120) : kBark, TextAlign::Centre);
    m_ui.text(tp, name, ts, kCream, TextAlign::Centre);
    m_ui.text(tp + vec2(0, 8 * ts + 6 * u), "dig all the way down", m_ui.textScale(), kInk, TextAlign::Centre);

    const f32 bw = 150 * u, bh = 22 * u, gap = 6 * u;
    f32 y = std::floor(S.y * 0.40f);
    const f32 x = std::floor((S.x - bw) * 0.5f);
    auto next = [&] {
        const Rect r = Rect::at(vec2(x, y), vec2(bw, bh));
        y += bh + gap;
        return r;
    };
    if (m_ui.button(widgetId("title.single"), next(), "Singleplayer", ButtonStyle::Primary, true,
                    "Play your own worlds (split screen too)")) {
        m_hostMode = false;
        openScreen(MenuScreen::Worlds);
    }
    if (m_ui.button(widgetId("title.multi"), next(), "Multiplayer", ButtonStyle::Normal, true,
                    "Join a friend's game, or host one of your worlds"))
        openScreen(MenuScreen::Join);
    if (m_ui.button(widgetId("title.settings"), next(), "Settings", ButtonStyle::Normal, true,
                    "Graphics, sound, controls and split screen"))
        openScreen(MenuScreen::Settings);
    if (m_ui.button(widgetId("title.quit"), next(), "Quit", ButtonStyle::Normal, true))
        req.kind = MenuRequest::Kind::Quit;

    m_ui.text(vec2(6 * u, S.y - 10 * u), std::format("v{}.{}", kVersionMajor, kVersionMinor), m_ui.textScale(), rgba(255, 236, 210, 200));
    const u32 n = m_settings.splitScreenPlayers;
    m_ui.text(vec2(S.x - 6 * u, S.y - 10 * u), n == 1 ? std::string("1 player") : std::format("{} players, split screen", n),
              u, rgba(255, 236, 210, 200), TextAlign::Right);
}

void Menus::worlds(MenuRequest& req) {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = std::min(360 * u, S.x - 16 * u), ph = std::min(206 * u, S.y - 44 * u);
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f - vec2(0, 6 * u)), vec2(pw, ph));
    m_ui.panel(p, m_hostMode ? "Host a World" : "Singleplayer");

    const f32 rowH = 26 * u;
    const Rect list = {p.lo + vec2(10 * u, 16 * u), vec2(p.hi.x - 10 * u, p.hi.y - 38 * u)};
    const u32 visible = std::max(1u, static_cast<u32>(list.size().y / rowH));
    const u32 count = static_cast<u32>(m_worlds.size());
    const WidgetId listId = widgetId("worlds.list");
    if (const i32 f = m_ui.focusedRow(listId); f >= 0) {
        m_selected = f;
        if (static_cast<u32>(f) < m_listScroll)
            m_listScroll = static_cast<u32>(f);
        if (static_cast<u32>(f) >= m_listScroll + visible)
            m_listScroll = static_cast<u32>(f) - visible + 1;
    }
    if (m_ui.input().wheel != 0.0f && m_ui.input().hasPointer && list.contains(m_ui.input().pointer)) {
        const i32 s = static_cast<i32>(m_listScroll) - static_cast<i32>(m_ui.input().wheel);
        m_listScroll = static_cast<u32>(std::clamp(s, 0, std::max(0, static_cast<i32>(count) - static_cast<i32>(visible))));
    }
    m_listScroll = std::min(m_listScroll, count > visible ? count - visible : 0u);

    bool play = false;
    if (count == 0) {
        m_ui.text(list.centre() - vec2(0, 10 * u), "No worlds yet.", 2 * u, kInk, TextAlign::Centre);
        m_ui.text(list.centre() + vec2(0, 10 * u), "Create one and start digging!", m_ui.textScale(), kInkDim, TextAlign::Centre);
    }
    const i64 now = nowSeconds();
    for (u32 i = m_listScroll; i < count && i < m_listScroll + visible; ++i) {
        const Rect r = Rect::at(list.lo + vec2(0, static_cast<f32>(i - m_listScroll) * rowH), vec2(list.size().x, rowH - 2 * u));
        const WorldEntry& w = m_worlds[i];
        const bool wasSelected = m_selected == static_cast<i32>(i);
        if (m_ui.listRow(listId, i, count, r, wasSelected)) {
            // A controller plays straight away; a click selects, a second click plays.
            play = m_ui.input().click ? wasSelected : true;
            m_selected = static_cast<i32>(i);
        }
        // A little grass-block badge, then the name and details.
        const f32 b = rowH - 10 * u;
        const Rect badge = Rect::at(r.lo + vec2(4 * u, 4 * u), vec2(b));
        if (w.options.mode == GameMode::Creative)
            blockTile(badge, "oak_planks");
        else
            grassTile(badge);
        const f32 tx = badge.hi.x + 6 * u;
        m_ui.textFit(vec2(tx, r.lo.y + 4 * u), w.options.name, m_ui.textScale(), r.hi.x - tx - 4 * u, kInk);
        const std::string details =
            w.hasMeta ? std::format("{} - seed {} - {}", modeName(w.options.mode), static_cast<i64>(w.options.seed),
                                    agoText(w.lastPlayed, now))
                      : std::format("Older world - {}", agoText(w.lastPlayed, now));
        m_ui.textFit(vec2(tx, r.lo.y + 14 * u), details, m_ui.textScale(), r.hi.x - tx - 4 * u, kInkDim);
    }
    if (count > visible) { // scroll bar
        const f32 t0 = static_cast<f32>(m_listScroll) / static_cast<f32>(count);
        const f32 t1 = static_cast<f32>(m_listScroll + visible) / static_cast<f32>(count);
        const Rect bar = {vec2(list.hi.x + 3 * u, list.lo.y), vec2(list.hi.x + 5 * u, list.hi.y)};
        m_ui.fill(bar, rgba(220, 198, 160));
        m_ui.fill({vec2(bar.lo.x, bar.lo.y + t0 * bar.size().y), vec2(bar.hi.x, bar.lo.y + t1 * bar.size().y)}, kBark);
    }

    // Buttons along the bottom.
    const f32 bh = 20 * u, gap = 5 * u;
    const f32 bw = std::floor((p.size().x - 20 * u - 3 * gap) / 4.0f);
    f32 x = p.lo.x + 10 * u;
    const f32 y = p.hi.y - bh - 10 * u;
    auto next = [&] {
        const Rect r = Rect::at(vec2(x, y), vec2(bw, bh));
        x += bw + gap;
        return r;
    };
    const bool has = m_selected >= 0 && m_selected < static_cast<i32>(count);
    if (m_ui.button(widgetId("worlds.play"), next(), m_hostMode ? "Host" : "Play", ButtonStyle::Primary, has,
                    m_hostMode ? "Open the world to others: they join with your address, port 27020" : ""))
        play = true;
    if (m_ui.button(widgetId("worlds.create"), next(), "New World", ButtonStyle::Normal, true, "Make a new world"))
        openScreen(MenuScreen::CreateWorld);
    if (m_ui.button(widgetId("worlds.delete"), next(), "Delete", ButtonStyle::Danger, has) && has) {
        m_confirm.open = true;
        m_confirm.title = "Delete World?";
        m_confirm.text = std::format("'{}' will be gone for good.", m_worlds[static_cast<usize>(m_selected)].options.name);
        m_confirm.ok = "Delete";
        m_confirm.target = m_worlds[static_cast<usize>(m_selected)].dir;
        m_ui.setFocus(widgetId("confirm.cancel"));
    }
    if (m_ui.button(widgetId("worlds.back"), next(), "Back"))
        openScreen(MenuScreen::Title);
    // Pad X deletes the focused world too.
    if (m_ui.input().alt && has && m_ui.focusedRow(listId) >= 0 && !m_confirm.open) {
        m_confirm.open = true;
        m_confirm.title = "Delete World?";
        m_confirm.text = std::format("'{}' will be gone for good.", m_worlds[static_cast<usize>(m_selected)].options.name);
        m_confirm.ok = "Delete";
        m_confirm.target = m_worlds[static_cast<usize>(m_selected)].dir;
        m_ui.setFocus(widgetId("confirm.cancel"));
    }
    if (count == 0 && m_ui.focus() == 0)
        m_ui.setFocus(widgetId("worlds.create"));

    if (play && has && !m_confirm.open) {
        const WorldEntry& w = m_worlds[static_cast<usize>(m_selected)];
        req.kind = MenuRequest::Kind::PlayWorld;
        req.worldDir = w.dir;
        req.options = w.options;
        req.host = m_hostMode;
    }
}

void Menus::createWorld(MenuRequest& req) {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = std::min(400 * u, S.x - 16 * u), ph = std::min(214 * u, S.y - 40 * u);
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f - vec2(0, 6 * u)), vec2(pw, ph));
    m_ui.panel(p, "Create World");
    WorldOptions& o = m_draft;
    worldgen::GeneratorParams& g = o.generator;

    const f32 colGap = 10 * u;
    const f32 colW = std::floor((p.size().x - 20 * u - colGap) * 0.5f);
    const f32 rowH = 16 * u, rowGap = 2 * u;
    const vec2 left = p.lo + vec2(10 * u, 16 * u);
    const vec2 right = left + vec2(colW + colGap, 0);
    f32 yl = left.y, yr = right.y;
    auto rowL = [&] {
        const Rect r = Rect::at(vec2(left.x, yl), vec2(colW, rowH));
        yl += rowH + rowGap;
        return r;
    };
    auto rowR = [&] {
        const Rect r = Rect::at(vec2(right.x, yr), vec2(colW, rowH));
        yr += rowH + rowGap;
        return r;
    };

    m_ui.text(vec2(left.x + 4 * u, yl), "World", m_ui.textScale(), kBark);
    yl += 11 * u;
    m_ui.textField(widgetId("create.name"), rowL(), "Name", o.name, 32, MenuUi::Charset::Name, "New World",
                   "What to call this world");
    {
        Rect r = rowL();
        const Rect dice = {vec2(r.hi.x - rowH, r.lo.y), r.hi};
        r.hi.x -= rowH + 2 * u;
        m_ui.textField(widgetId("create.seed"), r, "Seed", m_draftSeed, 20, MenuUi::Charset::Seed, "Random",
                       "Same seed, same world. Words work too. Empty = random");
        if (m_ui.button(widgetId("create.dice"), dice, "?", ButtonStyle::Normal, true, "Roll a random seed")) {
            std::random_device rd;
            m_draftSeed = std::to_string(((static_cast<u64>(rd()) << 32) ^ rd()) % 1000000000000ull);
        }
    }
    {
        static constexpr std::string_view modes[] = {"Survival", "Creative", "Hardcore"};
        static constexpr std::string_view modeTips[] = {"Gather, craft and survive", "Every block, free to place",
                                                        "Survival on Hard with one life: die and you can only watch"};
        u32 m = std::min(static_cast<u32>(o.mode), 2u);
        m_ui.choice(widgetId("create.mode"), rowL(), "Game mode", m, modes, modeTips[std::min(m, 2u)]);
        o.mode = static_cast<GameMode>(std::min(m, 2u));
        if (o.mode == GameMode::Hardcore)
            o.difficulty = world::Difficulty::Hard; // hardcore is always hard
    }
    {
        static constexpr std::string_view levels[] = {"Peaceful", "Easy", "Normal", "Hard"};
        static constexpr std::string_view tips[] = {"No monsters, no hunger, health refills",
                                                    "Monsters hit softly; hunger stops at half health",
                                                    "The intended challenge",
                                                    "Monsters hit hard; starving can kill"};
        u32 d = static_cast<u32>(o.difficulty);
        m_ui.choice(widgetId("create.difficulty"), rowL(), "Difficulty", d, levels, tips[std::min(d, 3u)]);
        o.difficulty = static_cast<world::Difficulty>(std::min(d, 3u));
    }
    m_ui.toggle(widgetId("create.cheats"), rowL(), "Allow cheats", o.cheats,
                "Chat commands like /give, /tp and /gamerule (press / in game)");
    m_ui.toggle(widgetId("create.towns"), rowL(), "Towns", o.towns, "Villages with townsfolk to meet");
    m_ui.toggle(widgetId("create.structures"), rowL(), "Dungeons", o.structures,
                "Dungeons, mineshafts and ruins with loot (and monster spawners)");
    m_ui.toggle(widgetId("create.creatures"), rowL(), "Creatures", o.creatures, "Animals, fish and townsfolk");
    m_ui.toggle(widgetId("create.nature"), rowL(), "Plants", o.nature, "Trees, tall grass and flowers (and gravel and clay pockets)");

    m_ui.text(vec2(right.x + 4 * u, yr), "Terrain", m_ui.textScale(), kBark);
    yr += 11 * u;
    m_ui.toggle(widgetId("create.biomes"), rowR(), "Biomes", g.biomes,
                "Deserts, forests, snowy peaks... Off: one gentle grassland");
    {
        f32 v = static_cast<f32>(g.surfaceAmplitude);
        m_ui.slider(widgetId("create.hills"), rowR(), "Hills", v, 4, 48, 2, std::format("{} m", static_cast<i32>(v)),
                    "How tall the rolling hills are");
        g.surfaceAmplitude = static_cast<i32>(v);
    }
    {
        f32 v = static_cast<f32>(g.mountainHeight);
        m_ui.slider(widgetId("create.mountains"), rowR(), "Mountains", v, 0, 120, 4,
                    v == 0 ? std::string("None") : std::format("{} m", static_cast<i32>(v)),
                    "Extra height of mountain ranges");
        g.mountainHeight = static_cast<i32>(v);
    }
    {
        f32 v = g.caveDensity / 0.08f;
        m_ui.slider(widgetId("create.caves"), rowR(), "Caves", v, 0.0f, 2.5f, 0.25f, times(v), "How hollow the ground is");
        g.caveDensity = v * 0.08f;
    }
    m_ui.slider(widgetId("create.ores"), rowR(), "Ores", g.oreDensity, 0.0f, 3.0f, 0.25f, times(g.oreDensity),
                "Coal, iron, gold and gems");
    m_ui.slider(widgetId("create.lakes"), rowR(), "Lakes", g.lakeDensity, 0.0f, 3.0f, 0.25f, times(g.lakeDensity));
    m_ui.slider(widgetId("create.lava"), rowR(), "Lava pools", g.lavaPoolDensity, 0.0f, 3.0f, 0.25f,
                times(g.lavaPoolDensity), "Never within 64 m of spawn");
    if (m_ui.slider(widgetId("create.reefs"), rowR(), "Coral reefs", g.coralDensity, 0.0f, 3.0f, 0.25f,
                    times(g.coralDensity), "Coral and seaweed in the seas"))
        g.seaweedDensity = g.coralDensity;

    const f32 bh = 20 * u, bw = 120 * u;
    const f32 by = p.hi.y - bh - 10 * u;
    const Rect createR = Rect::at(vec2(p.centre().x - bw - 4 * u, by), vec2(bw, bh));
    const Rect cancelR = Rect::at(vec2(p.centre().x + 4 * u, by), vec2(bw, bh));
    if (m_ui.button(widgetId("create.go"), createR, "Create World", ButtonStyle::Primary)) {
        if (o.name.empty())
            o.name = "New World";
        o.seed = seedFromText(m_draftSeed);
        req.kind = MenuRequest::Kind::CreateWorld;
        req.options = o;
        req.worldDir = newWorldFolder(m_savesDir, o.name);
        req.host = m_hostMode;
    }
    if (m_ui.button(widgetId("create.cancel"), cancelR, "Cancel"))
        openScreen(MenuScreen::Worlds);
    if (m_ui.focus() == 0)
        m_ui.setFocus(widgetId("create.go"));
}

void Menus::join(MenuRequest& req) {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = std::min(280 * u, S.x - 16 * u), ph = 150 * u;
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f - vec2(0, 10 * u)), vec2(pw, ph));
    m_ui.panel(p, "Multiplayer");
    const f32 x = p.lo.x + 12 * u, w = p.size().x - 24 * u;
    f32 y = p.lo.y + 18 * u;
    m_ui.text(vec2(x + 4 * u, y), "Join a friend", m_ui.textScale(), kBark);
    y += 12 * u;
    m_ui.textField(widgetId("join.address"), Rect::at(vec2(x, y), vec2(w, 18 * u)), "Address", m_address, 64,
                   MenuUi::Charset::Address, "host:port", "Ask the host for their address (port 27020 by default)");
    y += 24 * u;
    const f32 bw = std::floor((w - 6 * u) * 0.5f), bh = 20 * u;
    if (m_ui.button(widgetId("join.go"), Rect::at(vec2(x, y), vec2(bw, bh)), "Join Server", ButtonStyle::Primary,
                    !m_address.empty())) {
        m_settings.lastServer = m_address;
        saveSettingsNow();
        req.kind = MenuRequest::Kind::JoinServer;
        req.address = m_address;
    }
    if (m_ui.button(widgetId("join.host"), Rect::at(vec2(x + bw + 6 * u, y), vec2(bw, bh)), "Host a World",
                    ButtonStyle::Normal, true, "Pick one of your worlds and let friends join it")) {
        m_hostMode = true;
        openScreen(MenuScreen::Worlds);
    }
    y += bh + 10 * u;
    if (m_ui.button(widgetId("join.back"), Rect::at(vec2(p.centre().x - 50 * u, y), vec2(100 * u, bh)), "Back"))
        openScreen(MenuScreen::Title);
    if (m_ui.focus() == 0)
        m_ui.setFocus(widgetId("join.go"));
}

// ---------------------------------------------------------------- settings

Rect Menus::row(Rect area, f32& y, f32 h) {
    const Rect r = Rect::at(vec2(area.lo.x, area.lo.y + y - m_scroll), vec2(area.size().x, h));
    y += h + 2 * m_ui.unit();
    return r;
}

void Menus::followFocus(Rect area, f32 contentHeight) {
    const f32 view = area.size().y;
    const f32 maxScroll = std::max(0.0f, contentHeight - view);
    if (m_ui.input().wheel != 0.0f && m_ui.input().hasPointer && area.contains(m_ui.input().pointer))
        m_scroll -= m_ui.input().wheel * 24.0f * m_ui.unit();
    if (m_focusTop >= 0.0f && !m_ui.usingPointer()) {
        const f32 margin = 4 * m_ui.unit();
        if (m_focusTop - margin < m_scroll)
            m_scroll = m_focusTop - margin;
        if (m_focusBottom + margin > m_scroll + view)
            m_scroll = m_focusBottom + margin - view;
    }
    m_scroll = std::clamp(m_scroll, 0.0f, maxScroll);
}

void Menus::settings() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = std::min(380 * u, S.x - 16 * u), ph = std::min(220 * u, S.y - 40 * u);
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f - vec2(0, 6 * u)), vec2(pw, ph));
    m_ui.panel(p, "Settings");

    // Tabs.
    const u32 nTabs = static_cast<u32>(SettingsTab::Count);
    const f32 tabW = std::floor((p.size().x - 20 * u - static_cast<f32>(nTabs - 1) * 4 * u) / static_cast<f32>(nTabs));
    const f32 tabH = 16 * u;
    for (u32 t = 0; t < nTabs; ++t) {
        const Rect r = Rect::at(p.lo + vec2(10 * u + static_cast<f32>(t) * (tabW + 4 * u), 14 * u), vec2(tabW, tabH));
        const bool current = static_cast<u32>(m_tab) == t;
        if (m_ui.button(widgetId("settings.tab", t), r, kTabNames[t], current ? ButtonStyle::Primary : ButtonStyle::Flat)) {
            m_tab = static_cast<SettingsTab>(t);
            m_scroll = 0.0f;
        }
    }
    if (m_ui.input().tabNext || m_ui.input().tabPrev) {
        const u32 t = (static_cast<u32>(m_tab) + (m_ui.input().tabNext ? 1u : nTabs - 1u)) % nTabs;
        m_tab = static_cast<SettingsTab>(t);
        m_scroll = 0.0f;
        m_ui.setFocus(widgetId("settings.tab", t));
    }

    const Rect area = {p.lo + vec2(12 * u, 14 * u + tabH + 8 * u), vec2(p.hi.x - 14 * u, p.hi.y - 34 * u)};
    m_ui.setClip(area);
    m_focusTop = m_focusBottom = -1.0f;
    f32 y = 0.0f;
    switch (m_tab) {
    case SettingsTab::Graphics: settingsGraphics(area, y); break;
    case SettingsTab::Audio: settingsAudio(area, y); break;
    case SettingsTab::Controls: settingsControls(area, y); break;
    case SettingsTab::Players: settingsPlayers(area, y); break;
    case SettingsTab::Count: break;
    }
    m_ui.clearClip();
    followFocus(area, y);
    if (y > area.size().y) { // scroll bar
        const f32 t0 = m_scroll / y, t1 = (m_scroll + area.size().y) / y;
        const Rect bar = {vec2(area.hi.x + 3 * u, area.lo.y), vec2(area.hi.x + 5 * u, area.hi.y)};
        m_ui.fill(bar, rgba(220, 198, 160));
        m_ui.fill({vec2(bar.lo.x, bar.lo.y + t0 * bar.size().y), vec2(bar.hi.x, bar.lo.y + t1 * bar.size().y)}, kBark);
    }

    const f32 bh = 18 * u, bw = 110 * u;
    if (m_ui.button(widgetId("settings.done"), Rect::at(vec2(p.centre().x - bw * 0.5f, p.hi.y - bh - 9 * u), vec2(bw, bh)),
                    "Done", ButtonStyle::Primary))
        goBack();
    if (m_ui.focus() == 0)
        m_ui.setFocus(widgetId("settings.tab", static_cast<u64>(m_tab)));
}

namespace {
// Runs a row widget when its row is in view, else reserves its place; notes
// where the focused row is so the view can follow it.
template <class F>
void settingsRow(MenuUi& ui, WidgetId id, Rect r, f32 scroll, Rect area, f32& focusTop, f32& focusBottom, F&& draw) {
    if (ui.focused(id)) {
        focusTop = r.lo.y - area.lo.y + scroll;
        focusBottom = r.hi.y - area.lo.y + scroll;
    }
    if (ui.visible(r))
        draw(r);
    else
        ui.reserve(id, r);
}
} // namespace

void Menus::settingsGraphics(Rect area, f32& y) {
    const f32 u = m_ui.unit(), h = 16 * u;
    GameSettings& s = m_settings;
    auto rowFor = [&](WidgetId id, auto&& draw) {
        settingsRow(m_ui, id, row(area, y, h), m_scroll, area, m_focusTop, m_focusBottom, draw);
    };
    bool changed = false;
    rowFor(widgetId("gfx.fullscreen"), [&](Rect r) {
        changed |= m_ui.toggle(widgetId("gfx.fullscreen"), r, "Fullscreen", s.fullscreen);
    });
    rowFor(widgetId("gfx.vsync"), [&](Rect r) {
        changed |= m_ui.toggle(widgetId("gfx.vsync"), r, "VSync", s.vsync, "Smooth, tear-free frames. Applies next start");
    });
    rowFor(widgetId("gfx.distance"), [&](Rect r) {
        f32 v = static_cast<f32>(s.renderDistance);
        changed |= m_ui.slider(widgetId("gfx.distance"), r, "Render distance", v, 4, 16, 1,
                               std::format("{} chunks", static_cast<u32>(v)),
                               "How far you can see (32 m per chunk). Applies to the next world you open");
        s.renderDistance = static_cast<u32>(v);
    });
    rowFor(widgetId("gfx.fov"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("gfx.fov"), r, "Field of view", s.fovDegrees, 50, 110, 1,
                               std::format("{}", static_cast<i32>(s.fovDegrees)), "Vertical, in degrees");
    });
    rowFor(widgetId("gfx.gui"), [&](Rect r) {
        static constexpr std::string_view scales[] = {"Auto", "1", "2", "3", "4", "5", "6"};
        changed |= m_ui.choice(widgetId("gfx.gui"), r, "Menu size", s.guiScale, scales, "Size of menus and text");
    });
    rowFor(widgetId("gfx.hud"), [&](Rect r) {
        static constexpr std::string_view huds[] = {"Compact", "Detailed", "Off"};
        u32 v = static_cast<u32>(s.hud);
        changed |= m_ui.choice(widgetId("gfx.hud"), r, "Coordinates", v, huds, "Where-am-I text in the corner (F3)");
        s.hud = static_cast<HudSetting>(v);
    });
    rowFor(widgetId("gfx.third"), [&](Rect r) {
        changed |= m_ui.toggle(widgetId("gfx.third"), r, "Start in third person", s.thirdPerson,
                               "F5 or the right stick click switches any time");
    });
    m_settingsChanged |= changed;
}

void Menus::settingsAudio(Rect area, f32& y) {
    const f32 u = m_ui.unit(), h = 16 * u;
    GameSettings& s = m_settings;
    auto rowFor = [&](WidgetId id, auto&& draw) {
        settingsRow(m_ui, id, row(area, y, h), m_scroll, area, m_focusTop, m_focusBottom, draw);
    };
    bool changed = false;
    rowFor(widgetId("audio.master"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("audio.master"), r, "Master volume", s.masterVolume, 0, 1, 0.05f, percent(s.masterVolume));
    });
    rowFor(widgetId("audio.music"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("audio.music"), r, "Music", s.musicVolume, 0, 1, 0.05f, percent(s.musicVolume));
    });
    rowFor(widgetId("audio.effects"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("audio.effects"), r, "Sound effects", s.effectsVolume, 0, 1, 0.05f,
                               percent(s.effectsVolume));
    });
    const Rect note = row(area, y, 12 * u);
    if (m_ui.visible(note))
        m_ui.textFit(note.lo + vec2(4 * u, 3 * u), "Music plays softly on the menus and in game.", m_ui.textScale(),                      note.size().x - 8 * u, kInkDim);
    m_settingsChanged |= changed;
}

void Menus::settingsControls(Rect area, f32& y) {
    const f32 u = m_ui.unit(), h = 16 * u;
    GameSettings& s = m_settings;
    auto rowFor = [&](WidgetId id, auto&& draw) {
        settingsRow(m_ui, id, row(area, y, h), m_scroll, area, m_focusTop, m_focusBottom, draw);
    };
    bool changed = false;
    rowFor(widgetId("ctl.mouse"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("ctl.mouse"), r, "Mouse sensitivity", s.mouseSensitivity, 0.1f, 3.0f, 0.05f,
                               percent(s.mouseSensitivity));
    });
    rowFor(widgetId("ctl.stick"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("ctl.stick"), r, "Controller look speed", s.stickSensitivity, 0.1f, 3.0f, 0.05f,
                               percent(s.stickSensitivity));
    });
    rowFor(widgetId("ctl.dead"), [&](Rect r) {
        changed |= m_ui.slider(widgetId("ctl.dead"), r, "Stick dead zone", s.stickDeadZone, 0.05f, 0.4f, 0.01f,
                               percent(s.stickDeadZone), "Raise it if the camera drifts on its own");
    });
    rowFor(widgetId("ctl.invert"), [&](Rect r) {
        changed |= m_ui.toggle(widgetId("ctl.invert"), r, "Invert look up/down", s.invertY);
    });

    // Key bindings: action | keyboard & mouse | controller.
    const Rect header = row(area, y, 12 * u);
    const f32 colW = std::min(std::floor(area.size().x * 0.28f), 100 * u);
    const f32 kbX = area.hi.x - 2 * colW - 4 * u, padX = area.hi.x - colW;
    if (m_ui.visible(header)) {
        m_ui.text(vec2(header.lo.x + 4 * u, header.lo.y + 3 * u), "Action", m_ui.textScale(), kBark);
        m_ui.text(vec2(kbX + colW * 0.5f, header.lo.y + 3 * u), "Keyboard", m_ui.textScale(), kBark, TextAlign::Centre);
        m_ui.text(vec2(padX + colW * 0.5f, header.lo.y + 3 * u), "Controller", m_ui.textScale(), kBark, TextAlign::Centre);
    }
    platform::Bindings& b = s.bindings;
    auto used = [&](platform::Control c, bool pad) {
        u32 n = 0;
        if (!c.bound())
            return n;
        for (usize a = 0; a < platform::kActionCount; ++a)
            n += (pad ? b.gamepad[a] : b.keyboardMouse[a]) == c ? 1u : 0u;
        if (!pad)
            for (const platform::Control& m : b.move)
                n += m == c ? 1u : 0u;
        return n;
    };
    auto bindRow = [&](std::string_view label, i32 action, platform::Control* kb, platform::Control* pad) {
        const Rect r = row(area, y, h);
        const WidgetId kbId = widgetId("bind.kb", static_cast<u64>(action + 100));
        const WidgetId padId = widgetId("bind.pad", static_cast<u64>(action + 100));
        const Rect kbR = Rect::at(vec2(kbX, r.lo.y + u), vec2(colW, h - 2 * u));
        const Rect padR = Rect::at(vec2(padX, r.lo.y + u), vec2(colW, h - 2 * u));
        for (WidgetId id : {kbId, padId})
            if (m_ui.focused(id)) {
                m_focusTop = r.lo.y - area.lo.y + m_scroll;
                m_focusBottom = r.hi.y - area.lo.y + m_scroll;
            }
        if (!m_ui.visible(r)) {
            if (kb)
                m_ui.reserve(kbId, kbR);
            if (pad)
                m_ui.reserve(padId, padR);
            return;
        }
        m_ui.textFit(vec2(r.lo.x + 4 * u, r.centre().y - 4 * m_ui.textScale()), label, m_ui.textScale(), kbX - r.lo.x - 8 * u, kInk);
        auto bindButton = [&](WidgetId id, Rect br, platform::Control* c, bool isPad) {
            const bool waiting = m_capture.active && m_capture.action == action && m_capture.pad == isPad;
            std::string text = waiting ? "..." : platform::controlName(*c);
            if (!waiting && used(*c, isPad) > 1)
                text = "! " + text;
            if (m_ui.button(id, br, text, waiting ? ButtonStyle::Primary : ButtonStyle::Flat, true,
                            used(*c, isPad) > 1 ? "Two actions share this control: both happen"
                                                : "Select, then press the new key or button")) {
                m_capture = {true, isPad, action, 0.0f};
            }
        };
        if (kb)
            bindButton(kbId, kbR, kb, false);
        if (pad)
            bindButton(padId, padR, pad, true);
        else
            m_ui.text(vec2(padX + colW * 0.5f, r.centre().y - 4 * m_ui.textScale()), "Left stick", m_ui.textScale(), kInkDim, TextAlign::Centre);
    };
    static constexpr std::string_view moveNames[] = {"Move forward", "Move back", "Move left", "Move right"};
    for (usize m = 0; m < platform::kMoveKeyCount; ++m)
        bindRow(moveNames[m], -1 - static_cast<i32>(m), &b.move[m], nullptr);
    for (usize a = 0; a < platform::kActionCount; ++a) {
        const auto act = static_cast<Action>(a);
        const bool hotbar = act >= Action::Hotbar1 && act <= Action::Hotbar9;
        bindRow(platform::actionName(act), static_cast<i32>(a), &b.keyboardMouse[a],
                hotbar || act == Action::Drop || act == Action::Chat || act == Action::Command ? nullptr : &b.gamepad[a]);
    }
    const Rect resetR = row(area, y, h + 2 * u);
    settingsRow(m_ui, widgetId("ctl.reset"), Rect::at(resetR.lo + vec2(resetR.size().x * 0.25f, 0), vec2(resetR.size().x * 0.5f, resetR.size().y)),
                m_scroll, area, m_focusTop, m_focusBottom, [&](Rect r) {
                    if (m_ui.button(widgetId("ctl.reset"), r, "Reset controls", ButtonStyle::Danger)) {
                        s.bindings = platform::Bindings::defaults();
                        s.mouseSensitivity = s.stickSensitivity = 1.0f;
                        s.stickDeadZone = 0.15f;
                        s.invertY = false;
                        changed = true;
                    }
                });
    m_settingsChanged |= changed;
}

void Menus::settingsPlayers(Rect area, f32& y) {
    const f32 u = m_ui.unit(), h = 16 * u;
    GameSettings& s = m_settings;
    auto rowFor = [&](WidgetId id, auto&& draw) {
        settingsRow(m_ui, id, row(area, y, h), m_scroll, area, m_focusTop, m_focusBottom, draw);
    };
    bool changed = false;
    rowFor(widgetId("players.name"), [&](Rect r) {
        changed |= m_ui.textField(widgetId("players.name"), r, "Your name", s.playerName, 24, MenuUi::Charset::Name,
                                  "Player 1", "Shown to others online; your inventory is saved under it");
    });
    rowFor(widgetId("players.split"), [&](Rect r) {
        static constexpr std::string_view counts[] = {"1 player", "2 players", "3 players", "4 players"};
        u32 v = s.splitScreenPlayers - 1;
        changed |= m_ui.choice(widgetId("players.split"), r, "Split screen", v, counts,
                               "Players on this screen in the next world you open");
        s.splitScreenPlayers = v + 1;
    });
    const Rect note = row(area, y, 30 * u);
    if (m_ui.visible(note)) {
        m_ui.textFit(note.lo + vec2(4 * u, 3 * u), "Keyboard and mouse always play as player 1.", m_ui.textScale(),                      note.size().x - 8 * u, kInkDim);
        m_ui.textFit(note.lo + vec2(4 * u, 14 * u), "Each extra player joins with a controller.", m_ui.textScale(),                      note.size().x - 8 * u, kInkDim);
    }
    m_settingsChanged |= changed;
}

void Menus::captureBinding() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    Capture& c = m_capture;
    c.seconds += m_dt;
    const platform::Control p = m_ui.input().lastPressed;
    platform::Bindings& b = m_settings.bindings;
    const bool moveKey = c.action < 0;
    platform::Control* slot = moveKey ? &b.move[static_cast<usize>(-1 - c.action)]
                                      : (c.pad ? &b.gamepad[static_cast<usize>(c.action)]
                                               : &b.keyboardMouse[static_cast<usize>(c.action)]);
    const bool esc = p.kind == ControlKind::Key && p.code == 41;
    const bool backspace = p.kind == ControlKind::Key && p.code == 42;
    if (esc || c.seconds > 6.0f) {
        c.active = false;
    } else if (backspace && !c.pad) {
        *slot = {};
        c.active = false;
        m_settingsChanged = true;
    } else if (p.bound()) {
        const bool kbKind = p.kind == ControlKind::Key || p.kind == ControlKind::MouseButton || p.kind == ControlKind::MouseWheel;
        const bool padKind = p.kind == ControlKind::PadButton || p.kind == ControlKind::PadTrigger;
        const bool ok = moveKey ? p.kind == ControlKind::Key : (c.pad ? padKind : kbKind);
        if (ok) {
            *slot = p;
            c.active = false;
            m_settingsChanged = true;
        }
    }
    // Prompt.
    m_ui.fill({vec2(0), S}, rgba(20, 12, 16, 110));
    const f32 pw = 220 * u, ph = 56 * u;
    const Rect r = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f), vec2(pw, ph));
    m_ui.panel(r, c.pad ? "Press a button" : "Press a key");
    const std::string what = moveKey ? std::string(std::array<std::string_view, 4>{"Move forward", "Move back", "Move left", "Move right"}[static_cast<usize>(-1 - c.action)])
                                     : std::string(platform::actionName(static_cast<Action>(c.action)));
    m_ui.textFit(vec2(r.centre().x, r.lo.y + 16 * u), std::format("for {}", what), m_ui.textScale(), pw - 16 * u, kInk, TextAlign::Centre);
    m_ui.textFit(vec2(r.centre().x, r.lo.y + 30 * u),
                 c.pad ? "Esc or wait to cancel" : "Esc cancels, Backspace clears", m_ui.textScale(), pw - 16 * u, kInkDim,
                 TextAlign::Centre);
    const f32 t = std::clamp(1.0f - c.seconds / 6.0f, 0.0f, 1.0f);
    m_ui.fill(Rect::at(vec2(r.lo.x + 10 * u, r.hi.y - 10 * u), vec2((pw - 20 * u) * t, 2 * u)), kGold);
}

// ---------------------------------------------------------------- in game

void Menus::pause(MenuRequest& req) {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = 200 * u, ph = 116 * u;
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f), vec2(pw, ph));
    m_ui.panel(p, "Paused");
    m_ui.textFit(vec2(p.centre().x, p.lo.y + 16 * u),
                 m_online ? "The world keeps going while you're here" : "The world waits for you", m_ui.textScale(), pw - 16 * u,
                 kInkDim, TextAlign::Centre);
    const f32 bw = pw - 30 * u, bh = 20 * u;
    f32 y = p.lo.y + 30 * u;
    auto next = [&] {
        const Rect r = Rect::at(vec2(p.lo.x + 15 * u, y), vec2(bw, bh));
        y += bh + 6 * u;
        return r;
    };
    if (m_ui.button(widgetId("pause.resume"), next(), "Resume", ButtonStyle::Primary))
        req.kind = MenuRequest::Kind::Resume;
    if (m_ui.button(widgetId("pause.settings"), next(), "Settings"))
        openScreen(MenuScreen::Settings);
    if (m_ui.button(widgetId("pause.quit"), next(), m_online ? "Save & Leave" : "Save & Quit to Title",
                    ButtonStyle::Normal, true, "Your world is saved; pick it up again from Singleplayer"))
        req.kind = MenuRequest::Kind::SaveAndQuit;
}

void Menus::loading() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = 220 * u, ph = 50 * u;
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f), vec2(pw, ph));
    m_ui.panel(p, "Just a moment");
    const i32 dots = static_cast<i32>(m_time * 3.0f) % 4;
    m_ui.textFit(vec2(p.centre().x, p.lo.y + 18 * u), m_loadingText + std::string(static_cast<usize>(dots), '.'), m_ui.textScale(),                  pw - 16 * u, kInk, TextAlign::Centre);
    // A little bouncing block.
    const f32 b = 10 * u;
    const f32 hop = std::floor(std::abs(std::sin(m_time * 4.0f)) * 6.0f) * u;
    grassTile(Rect::at(vec2(std::floor(p.centre().x - b * 0.5f), p.hi.y - b - 6 * u - hop), vec2(b)));
}

void Menus::message() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    const f32 pw = 260 * u, ph = 76 * u;
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f), vec2(pw, ph));
    m_ui.panel(p, m_messageTitle);
    m_ui.textFit(vec2(p.centre().x, p.lo.y + 20 * u), m_messageText, m_ui.textScale(), pw - 16 * u, kInk, TextAlign::Centre);
    if (m_ui.button(widgetId("message.ok"), Rect::at(vec2(p.centre().x - 50 * u, p.hi.y - 30 * u), vec2(100 * u, 20 * u)),
                    "OK", ButtonStyle::Primary))
        openScreen(MenuScreen::Title);
    if (m_ui.input().back)
        openScreen(MenuScreen::Title);
}

void Menus::confirmDialog() {
    const vec2 S = m_ui.screen();
    const f32 u = m_ui.unit();
    m_ui.fill({vec2(0), S}, rgba(20, 12, 16, 110));
    const f32 pw = 240 * u, ph = 74 * u;
    const Rect p = Rect::at(glm::floor((S - vec2(pw, ph)) * 0.5f), vec2(pw, ph));
    m_ui.panel(p, m_confirm.title);
    m_ui.textFit(vec2(p.centre().x, p.lo.y + 18 * u), m_confirm.text, m_ui.textScale(), pw - 16 * u, kInk, TextAlign::Centre);
    const f32 bw = 90 * u, bh = 20 * u, by = p.hi.y - bh - 10 * u;
    if (m_ui.button(widgetId("confirm.ok"), Rect::at(vec2(p.centre().x - bw - 4 * u, by), vec2(bw, bh)), m_confirm.ok,
                    ButtonStyle::Danger)) {
        deleteWorld(m_savesDir, m_confirm.target);
        m_confirm = {};
        refreshWorlds();
        m_ui.setFocus(0);
        return;
    }
    if (m_ui.button(widgetId("confirm.cancel"), Rect::at(vec2(p.centre().x + 4 * u, by), vec2(bw, bh)), "Cancel") ||
        m_ui.input().back) {
        m_confirm = {};
        m_ui.consumeBack();
    }
}

} // namespace dc::game
