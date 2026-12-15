#include "progress_ui.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/client/client.hpp"
#include "dc/render/view.hpp"
#include "inventory_ui.hpp" // appendText, appendItemIcon, InventoryUi::scaleFor

namespace dc::game {
namespace {

using render::UiQuad;

constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }
constexpr u32 kPanel = rgba(28, 24, 30, 232);
constexpr u32 kPanelEdge = rgba(214, 190, 140);
constexpr u32 kRow = rgba(255, 255, 255, 14);
constexpr u32 kInk = rgba(255, 250, 240);
constexpr u32 kDim = rgba(170, 160, 150);
constexpr u32 kDone = rgba(140, 220, 120);
constexpr u32 kTask = rgba(230, 226, 214);
constexpr u32 kGoal = rgba(120, 190, 255);
constexpr u32 kChallenge = rgba(255, 200, 70);
constexpr u32 kBarBack = rgba(60, 52, 58);

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {lo, vec2(hi.x, lo.y), hi, vec2(lo.x, hi.y)};
    q.color = color;
    return q;
}

void frameRect(std::vector<UiQuad>& out, vec2 lo, vec2 hi, f32 w, u32 c) {
    out.push_back(rect(lo, vec2(hi.x, lo.y + w), c));
    out.push_back(rect(vec2(lo.x, hi.y - w), hi, c));
    out.push_back(rect(vec2(lo.x, lo.y + w), vec2(lo.x + w, hi.y - w), c));
    out.push_back(rect(vec2(hi.x - w, lo.y + w), vec2(hi.x, hi.y - w), c));
}

u32 frameColor(items::AdvancementFrame f) {
    switch (f) {
    case items::AdvancementFrame::Goal: return kGoal;
    case items::AdvancementFrame::Challenge: return kChallenge;
    case items::AdvancementFrame::Task: break;
    }
    return kTask;
}

std::string_view toastHeading(items::AdvancementFrame f) {
    switch (f) {
    case items::AdvancementFrame::Goal: return "Goal reached!";
    case items::AdvancementFrame::Challenge: return "Challenge complete!";
    case items::AdvancementFrame::Task: break;
    }
    return "Advancement made!";
}

std::string pretty(std::string_view name) {
    return items::ItemRegistry::defaultDisplayName(name);
}

std::string distanceText(u64 cm) {
    if (cm >= 100000)
        return std::format("{:.2f} km", static_cast<f64>(cm) / 100000.0);
    return std::format("{:.1f} m", static_cast<f64>(cm) / 100.0);
}

std::string timeText(u64 ticks, u32 hz) {
    const u64 s = ticks / std::max(1u, hz);
    if (s >= 3600)
        return std::format("{} h {:02} min", s / 3600, (s / 60) % 60);
    if (s >= 60)
        return std::format("{} min {:02} s", s / 60, s % 60);
    return std::format("{} s", s);
}

u64 lookup(std::span<const net::StatValue> stats, std::string_view key) {
    auto it = std::lower_bound(stats.begin(), stats.end(), key,
                               [](const net::StatValue& v, std::string_view k) { return v.key < k; });
    return it != stats.end() && it->key == key ? it->value : 0;
}

u64 prefixSum(std::span<const net::StatValue> stats, std::string_view prefix) {
    u64 total = 0;
    for (const net::StatValue& v : stats)
        if (v.key.starts_with(prefix))
            total += v.value;
    return total;
}

items::PlayerStats toStats(std::span<const net::StatValue> stats) {
    items::PlayerStats s;
    for (const net::StatValue& v : stats)
        s.set(v.key, v.value);
    return s;
}

// Depth of an advancement in the tree (roots 0).
u32 depthOf(const items::AdvancementBook& book, const items::Advancement& a) {
    u32 d = 0;
    const items::Advancement* at = &a;
    while (!at->parent.empty() && d < 16) {
        at = book.find(at->parent);
        if (!at)
            break;
        ++d;
    }
    return d;
}

} // namespace

std::vector<std::string> ClientProgressAccess::advancements(u32 local) {
    const std::span<const std::string> a = m_client.advancements(local);
    return {a.begin(), a.end()};
}
std::vector<std::string> ClientProgressAccess::takeNewAdvancements(u32 local) {
    return m_client.takeNewAdvancements(local);
}
void ClientProgressAccess::requestStats(u32 local) {
    m_client.requestStats(local);
}
std::vector<net::StatValue> ClientProgressAccess::stats(u32 local) {
    const std::span<const net::StatValue> s = m_client.stats(local);
    return {s.begin(), s.end()};
}

std::vector<StatRow> statRows(std::span<const net::StatValue> stats, u32 hz) {
    std::vector<StatRow> rows;
    rows.push_back({"General", "", true});
    rows.push_back({"Time played", timeText(lookup(stats, "play_time"), hz)});
    rows.push_back({"Since last death", timeText(lookup(stats, "time_since_death"), hz)});
    rows.push_back({"Walked", distanceText(lookup(stats, "walk_cm"))});
    rows.push_back({"Sprinted", distanceText(lookup(stats, "sprint_cm"))});
    rows.push_back({"Swum", distanceText(lookup(stats, "swim_cm"))});
    rows.push_back({"Flown", distanceText(lookup(stats, "fly_cm"))});
    rows.push_back({"Climbed", distanceText(lookup(stats, "climb_cm"))});
    rows.push_back({"Fallen", distanceText(lookup(stats, "fall_cm"))});
    rows.push_back({"Deepest", std::format("{} m below the surface", lookup(stats, "max_depth"))});
    rows.push_back({"Jumps", std::to_string(lookup(stats, "jumps"))});
    rows.push_back({"Blocks mined", std::to_string(prefixSum(stats, "mined."))});
    rows.push_back({"Blocks placed", std::to_string(prefixSum(stats, "placed."))});
    rows.push_back({"Items crafted", std::to_string(prefixSum(stats, "crafted."))});
    rows.push_back({"Food eaten", std::to_string(prefixSum(stats, "eaten."))});
    rows.push_back({"Creatures defeated", std::to_string(lookup(stats, "mob_kills"))});
    rows.push_back({"Players defeated", std::to_string(lookup(stats, "player_kills"))});
    rows.push_back({"Damage dealt", std::format("{:.1f} hearts", static_cast<f64>(lookup(stats, "damage_dealt")) / 2.0)});
    rows.push_back({"Damage taken", std::format("{:.1f} hearts", static_cast<f64>(lookup(stats, "damage_taken")) / 2.0)});
    rows.push_back({"Deaths", std::to_string(lookup(stats, "deaths"))});
    // Settling-in counters other workstreams bump; shown once they happen.
    for (auto [key, label] : {std::pair{"sleep", "Nights slept"}, std::pair{"trades", "Trades"},
                              std::pair{"bred", "Animals bred"}, std::pair{"tamed", "Animals tamed"},
                              std::pair{"enchanted", "Items enchanted"}, std::pair{"brewed", "Potions brewed"}})
        if (const u64 v = lookup(stats, key))
            rows.push_back({label, std::to_string(v)});
    // The biggest per-thing counters.
    for (auto [prefix, heading] : {std::pair{"mined.", "Mined"}, std::pair{"crafted.", "Crafted"},
                                   std::pair{"killed.", "Defeated"}, std::pair{"killed_by.", "Killed by"},
                                   std::pair{"visited.", "Biomes visited"}}) {
        std::vector<const net::StatValue*> list;
        for (const net::StatValue& v : stats)
            if (v.key.starts_with(prefix) && v.value > 0)
                list.push_back(&v);
        if (list.empty())
            continue;
        std::stable_sort(list.begin(), list.end(),
                         [](const net::StatValue* a, const net::StatValue* b) { return a->value > b->value; });
        const std::string_view p(prefix);
        rows.push_back({std::string(heading) + (p == "visited." ? std::format(" ({})", list.size()) : ""), "", true});
        for (usize i = 0; i < list.size() && i < 10; ++i)
            rows.push_back({pretty(std::string_view(list[i]->key).substr(p.size())),
                            p == "visited." ? std::string("yes") : std::to_string(list[i]->value)});
    }
    return rows;
}

ProgressUi::ProgressUi(ProgressAccess& access, const items::AdvancementBook* book, const items::Content* content,
                       const world::BlockRegistry* registry, u32 localPlayers)
    : m_access(access), m_book(book), m_content(content), m_registry(registry), m_players(localPlayers) {}

void ProgressUi::update(f32 dt) {
    for (u32 i = 0; i < m_players.size(); ++i) {
        PlayerProgress& p = m_players[i];
        for (std::string& name : m_access.takeNewAdvancements(i))
            if (!m_book || m_book->find(name))
                p.toasts.push_back({std::move(name), 0.0f});
        if (!p.toasts.empty()) {
            p.toasts.front().age += dt;
            if (p.toasts.front().age >= kToastSeconds)
                p.toasts.pop_front();
        }
        p.earned = m_access.advancements(i);
        if (p.open) {
            m_access.requestStats(i); // the client sends at most two asks a second
            p.stats = m_access.stats(i);
        }
    }
}

void ProgressUi::open(u32 local, Tab t) {
    if (local >= m_players.size())
        return;
    PlayerProgress& p = m_players[local];
    p.open = true;
    p.tab = m_book ? t : Tab::Statistics;
    p.scroll = 0.0f;
    m_access.requestStats(local);
}

void ProgressUi::close(u32 local) {
    if (local < m_players.size())
        m_players[local].open = false;
}

bool ProgressUi::isOpen(u32 local) const {
    return local < m_players.size() && m_players[local].open;
}

ProgressUi::Tab ProgressUi::tab(u32 local) const {
    return local < m_players.size() ? m_players[local].tab : Tab::Advancements;
}

std::vector<std::string> ProgressUi::toasts(u32 local) const {
    std::vector<std::string> out;
    if (local < m_players.size())
        for (const Toast& t : m_players[local].toasts)
            out.push_back(t.name);
    return out;
}

void ProgressUi::handleInput(u32 local, platform::InputSnapshot& in) {
    if (local >= m_players.size())
        return;
    PlayerProgress& p = m_players[local];
    using platform::Action;
    if (!p.open) {
        if (in.wasPressed(Action::Advancements)) {
            open(local);
            in.pressed.reset(); // the opening press does nothing else
        }
        return;
    }
    if (in.wasPressed(Action::Advancements) || in.wasPressed(Action::Pause) || in.wasPressed(Action::Inventory)) {
        p.open = false;
    } else {
        if (in.wasPressed(Action::Hotbar1) || in.wasPressed(Action::Break))
            p.tab = m_book ? Tab::Advancements : Tab::Statistics;
        if (in.wasPressed(Action::Hotbar2) || in.wasPressed(Action::Place))
            p.tab = Tab::Statistics;
        if (in.wasPressed(Action::NextItem) || in.wasPressed(Action::Crouch))
            p.scroll += 3.0f;
        if (in.wasPressed(Action::PrevItem) || in.wasPressed(Action::Jump))
            p.scroll = std::max(0.0f, p.scroll - 3.0f);
        // Sticks scroll smoothly.
        if (std::abs(in.move.y) > 0.3f)
            p.scroll = std::max(0.0f, p.scroll - in.move.y * 0.25f);
    }
    // The player stands still and does nothing else while the screen is up.
    const vec2 cursor = in.cursor;
    const bool hasCursor = in.hasCursor;
    const platform::DeviceKind device = in.device;
    const bool connected = in.connected;
    in = platform::InputSnapshot{};
    in.cursor = cursor;
    in.hasCursor = hasCursor;
    in.device = device;
    in.connected = connected;
}

void ProgressUi::icon(std::string_view item, vec2 centre, f32 size, std::vector<UiQuad>& out) const {
    if (!m_content || !m_registry || item.empty())
        return;
    if (const std::optional<items::ItemId> id = m_content->items.find(item))
        appendItemIcon(out, *m_content, *m_registry, *id, centre, size);
}

void ProgressUi::build(uvec2 framebuffer, std::vector<UiQuad>& out) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    const vec2 fb(framebuffer);
    for (u32 i = 0; i < m_players.size() && i < vps.size(); ++i) {
        const PlayerProgress& p = m_players[i];
        const render::Viewport& v = vps[i];
        const vec2 lo = glm::floor(vec2(v.x, v.y) * fb);
        const vec2 size = glm::floor(vec2(v.width, v.height) * fb);
        const f32 u = static_cast<f32>(InventoryUi::scaleFor(uvec2(glm::max(size, vec2(1.0f)))));
        if (p.open)
            buildScreen(p, lo, size, u, out);
        if (!p.toasts.empty())
            buildToast(p.toasts.front(), lo, size, u, out);
    }
}

void ProgressUi::buildToast(const Toast& t, vec2 lo, vec2 size, f32 u, std::vector<UiQuad>& out) const {
    const items::Advancement* a = m_book ? m_book->find(t.name) : nullptr;
    if (!a)
        return;
    const f32 w = 160.0f * u, h = 32.0f * u;
    // Slides in for a quarter second and out over the last quarter.
    const f32 in = std::clamp(t.age / 0.25f, 0.0f, 1.0f);
    const f32 outT = std::clamp((kToastSeconds - t.age) / 0.25f, 0.0f, 1.0f);
    const f32 slide = std::min(in, outT);
    const vec2 tl(lo.x + size.x - (w + 4.0f * u) * slide, lo.y + 4.0f * u);
    out.push_back(rect(tl, tl + vec2(w, h), kPanel));
    frameRect(out, tl, tl + vec2(w, h), u, frameColor(a->frame));
    icon(a->icon, tl + vec2(16.0f * u, h * 0.5f), 20.0f * u, out);
    appendText(out, tl + vec2(30.0f * u, 6.0f * u), toastHeading(a->frame), u, frameColor(a->frame));
    std::string title = a->title;
    const usize maxChars = static_cast<usize>((w - 34.0f * u) / (static_cast<f32>(render::kFontGlyphPx) * u));
    if (title.size() > maxChars)
        title.resize(maxChars);
    appendText(out, tl + vec2(30.0f * u, 18.0f * u), title, u, kInk);
}

void ProgressUi::buildScreen(const PlayerProgress& p, vec2 lo, vec2 size, f32 u, std::vector<UiQuad>& out) const {
    const f32 glyph = static_cast<f32>(render::kFontGlyphPx) * u;
    const vec2 panelSize = glm::min(size - vec2(8.0f * u), vec2(300.0f * u, 230.0f * u));
    const vec2 tl = lo + glm::floor((size - panelSize) * 0.5f);
    const vec2 br = tl + panelSize;
    out.push_back(rect(lo, lo + size, rgba(0, 0, 0, 110))); // dim the world behind
    out.push_back(rect(tl, br, kPanel));
    frameRect(out, tl, br, u, kPanelEdge);

    // Tabs.
    const f32 tabH = glyph + 6.0f * u;
    const bool adv = p.tab == Tab::Advancements;
    const usize total = m_book ? m_book->size() : 0;
    const usize earned = p.earned.size();
    const std::string advLabel = std::format("1 Advancements {}/{}", earned, total);
    const std::string statLabel = "2 Statistics";
    f32 x = tl.x + 4.0f * u;
    for (int t = 0; t < 2; ++t) {
        if (t == 0 && !m_book)
            continue;
        const std::string& label = t == 0 ? advLabel : statLabel;
        const f32 w = textWidth(label, u) + 8.0f * u;
        const bool sel = (t == 0) == adv;
        out.push_back(rect(vec2(x, tl.y + 4.0f * u), vec2(x + w, tl.y + 4.0f * u + tabH), sel ? rgba(80, 66, 60) : rgba(46, 40, 44)));
        appendText(out, vec2(x + 4.0f * u, tl.y + 7.0f * u), label, u, sel ? kInk : kDim);
        x += w + 4.0f * u;
    }
    const std::string hint = "L: close";
    appendText(out, vec2(br.x - textWidth(hint, u) - 6.0f * u, tl.y + 7.0f * u), hint, u, kDim);

    const f32 top = tl.y + 8.0f * u + tabH;
    const f32 bottom = br.y - 4.0f * u;
    const f32 left = tl.x + 6.0f * u;
    const f32 right = br.x - 6.0f * u;
    const usize columns = static_cast<usize>(std::max(8.0f, (right - left) / glyph));

    if (adv && m_book) {
        const items::PlayerStats stats = toStats(p.stats);
        const f32 rowH = 24.0f * u;
        const usize visible = static_cast<usize>(std::max(1.0f, (bottom - top) / rowH));
        const usize rows = m_book->size();
        const usize first = std::min(static_cast<usize>(p.scroll / 2.0f), rows > visible ? rows - visible : 0);
        for (usize r = 0; r < visible && first + r < rows; ++r) {
            const items::Advancement& a = m_book->all()[first + r];
            const bool done = std::find(p.earned.begin(), p.earned.end(), a.name) != p.earned.end();
            const f32 y = top + static_cast<f32>(r) * rowH;
            const f32 indent = static_cast<f32>(std::min<u32>(depthOf(*m_book, a), 6)) * 6.0f * u;
            if (r % 2 == 0)
                out.push_back(rect(vec2(left, y), vec2(right, y + rowH - u), kRow));
            const vec2 box(left + indent + 2.0f * u, y + 2.0f * u);
            const f32 bs = rowH - 5.0f * u;
            out.push_back(rect(box, box + vec2(bs), done ? rgba(60, 54, 40) : rgba(40, 36, 40)));
            frameRect(out, box, box + vec2(bs), u, done ? frameColor(a.frame) : rgba(90, 84, 80));
            const bool secret = a.hidden && !done;
            if (!secret)
                icon(a.icon, box + vec2(bs * 0.5f), bs - 4.0f * u, out);
            const f32 tx = box.x + bs + 4.0f * u;
            const usize avail = static_cast<usize>(std::max(4.0f, (right - tx) / glyph));
            std::string title = secret ? "???" : a.title;
            std::string text = secret ? "Keep exploring to find out" : a.text;
            if (title.size() > avail)
                title.resize(avail);
            if (text.size() > avail)
                text.resize(avail);
            appendText(out, vec2(tx, y + 3.0f * u), title, u, done ? frameColor(a.frame) : kInk);
            appendText(out, vec2(tx, y + 3.0f * u + glyph + 2.0f * u), text, u, kDim, false);
            if (done) {
                appendText(out, vec2(right - textWidth("Done", u) - 2.0f * u, y + 3.0f * u), "Done", u, kDone);
            } else if (!secret && !p.stats.empty()) {
                const f32 frac = items::AdvancementBook::progress(a, stats);
                const vec2 bl(right - 40.0f * u, y + 5.0f * u), bh(right - 2.0f * u, y + 8.0f * u);
                out.push_back(rect(bl, bh, kBarBack));
                out.push_back(rect(bl, vec2(bl.x + std::floor((bh.x - bl.x) * frac), bh.y), frameColor(a.frame)));
            }
        }
        return;
    }

    // Statistics.
    const std::vector<StatRow> rows = statRows(p.stats);
    const f32 rowH = std::round(glyph * 1.4f);
    const usize visible = static_cast<usize>(std::max(1.0f, (bottom - top) / rowH));
    const usize first = std::min(static_cast<usize>(p.scroll), rows.size() > visible ? rows.size() - visible : 0);
    if (p.stats.empty())
        appendText(out, vec2(left, top), "Counting...", u, kDim);
    for (usize r = 0; r < visible && first + r < rows.size() && !p.stats.empty(); ++r) {
        const StatRow& row = rows[first + r];
        const f32 y = top + static_cast<f32>(r) * rowH;
        if (row.heading) {
            appendText(out, vec2(left, y + 2.0f * u), row.label, u, kChallenge);
            continue;
        }
        if (r % 2 == 0)
            out.push_back(rect(vec2(left, y), vec2(right, y + rowH), kRow));
        std::string label = row.label;
        if (label.size() > columns / 2)
            label.resize(columns / 2);
        appendText(out, vec2(left + 6.0f * u, y + 2.0f * u), label, u, kInk);
        appendText(out, vec2(right - textWidth(row.value, u) - 2.0f * u, y + 2.0f * u), row.value, u, kInk);
    }
}

} // namespace dc::game
