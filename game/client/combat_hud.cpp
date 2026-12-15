#include "combat_hud.hpp"


#include <algorithm>
#include <cmath>
#include <string>

#include "dc/creatures/catalog.hpp"
#include "dc/items/armor.hpp"
#include "dc/items/effects.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/item.hpp"
#include "dc/render/view.hpp"
#include "inventory_ui.hpp"

namespace dc::game {
namespace {

using creatures::rgba;
using render::UiQuad;

// 9x8 pixel heart.
constexpr const char* kHeart[8] = {
    ".XX...XX.",
    "XXXX.XXXX",
    "XXXXXXXXX",
    "XXXXXXXXX",
    ".XXXXXXX.",
    "..XXXXX..",
    "...XXX...",
    "....X....",
};
constexpr u32 kHeartRed = rgba(226, 48, 58);
constexpr u32 kHeartShine = rgba(255, 160, 160);
constexpr u32 kHeartEmpty = rgba(58, 30, 36, 220);
constexpr u32 kOutline = rgba(24, 10, 12, 230);

// 9x8 bread roll for the food bar (tools/texgen/make_food_art.py, HUD_BUN):
// our own food icon, drawn like the hearts.
constexpr const char* kBun[8] = {
    "..cccc...",
    ".chhccc..",
    "chhcccscd",
    "chccccsdd",
    "cccccsddd",
    "ccccsdddd",
    "bbbbbbbbb",
    ".bbbbbbb.",
};
constexpr u32 kBunHighlight = rgba(255, 226, 150);
constexpr u32 kBunCrust = rgba(226, 150, 58);
constexpr u32 kBunScore = rgba(156, 84, 28);
constexpr u32 kBunShadow = rgba(132, 70, 26);
constexpr u32 kBunBase = rgba(246, 214, 156);
constexpr u32 kBunEmpty = rgba(58, 40, 30, 220);

u32 withAlpha(u32 c, f32 a) {
    const u32 alpha = static_cast<u32>(std::clamp(static_cast<f32>(c >> 24) * a, 0.0f, 255.0f));
    return (c & 0x00FFFFFFu) | (alpha << 24);
}

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(hi.x, hi.y), vec2(lo.x, hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

bool heartPixel(i32 x, i32 y) {
    return x >= 0 && y >= 0 && x < 9 && y < 8 && kHeart[y][x] == 'X';
}

// Hardcore hearts: darker blood red in a gold rim, with two white "eyes".
constexpr u32 kHardcoreRed = rgba(150, 16, 30);
constexpr u32 kHardcoreRim = rgba(214, 170, 64);
constexpr u32 kHardcoreEye = rgba(250, 240, 230);

// fill: 0 empty, 1 half (left side), 2 full.
void heart(std::vector<UiQuad>& out, vec2 lo, f32 u, u32 fill, bool hardcore = false) {
    // Outline: every pixel next to the heart.
    for (i32 y = -1; y <= 8; ++y)
        for (i32 x = -1; x <= 9; ++x) {
            if (heartPixel(x, y))
                continue;
            const bool edge = heartPixel(x - 1, y) || heartPixel(x + 1, y) || heartPixel(x, y - 1) || heartPixel(x, y + 1);
            if (edge)
                out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, hardcore ? kHardcoreRim : kOutline));
        }
    for (i32 y = 0; y < 8; ++y)
        for (i32 x = 0; x < 9; ++x) {
            if (!heartPixel(x, y))
                continue;
            const bool red = fill == 2 || (fill == 1 && x <= 4);
            u32 c = red ? (hardcore ? kHardcoreRed : kHeartRed) : kHeartEmpty;
            if (hardcore && red && y == 2 && (x == 2 || x == 6))
                c = kHardcoreEye;
            else if (!hardcore && red && ((x == 1 && y == 1) || (x == 2 && y == 1) || (x == 1 && y == 2)))
                c = kHeartShine;
            out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, c));
        }
}

bool bunPixel(i32 x, i32 y) {
    return x >= 0 && y >= 0 && x < 9 && y < 8 && kBun[y][x] != '.';
}

// fill: 0 empty, 1 half (right side: the food bar empties from the left), 2 full.
void bun(std::vector<UiQuad>& out, vec2 lo, f32 u, u32 fill) {
    for (i32 y = -1; y <= 8; ++y)
        for (i32 x = -1; x <= 9; ++x) {
            if (bunPixel(x, y))
                continue;
            const bool edge = bunPixel(x - 1, y) || bunPixel(x + 1, y) || bunPixel(x, y - 1) || bunPixel(x, y + 1);
            if (edge)
                out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, kOutline));
        }
    for (i32 y = 0; y < 8; ++y)
        for (i32 x = 0; x < 9; ++x) {
            if (!bunPixel(x, y))
                continue;
            const bool lit = fill == 2 || (fill == 1 && x >= 4);
            u32 c = kBunEmpty;
            if (lit)
                switch (kBun[y][x]) {
                case 'h': c = kBunHighlight; break;
                case 's': c = kBunScore; break;
                case 'd': c = kBunShadow; break;
                case 'b': c = kBunBase; break;
                default: c = kBunCrust; break;
                }
            out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, c));
        }
}

// 9x9 shield: 0 empty, 1 left half, 2 full.
void shield(std::vector<UiQuad>& out, vec2 lo, f32 u, u32 fill) {
    static constexpr const char* kArt[9] = {".#######.", "#ooooooo#", "#ooooooo#", "#ooooooo#", "#ooooooo#",
                                            ".#ooooo#.", "..#ooo#..", "...#o#...", "....#...."};
    for (i32 y = 0; y < 9; ++y)
        for (i32 x = 0; x < 9; ++x) {
            const char c = kArt[y][x];
            if (c == '.')
                continue;
            const bool lit = fill == 2 || (fill == 1 && x <= 4);
            const u32 col = c == '#' ? kOutline : lit ? (x <= 2 && y <= 3 ? rgba(236, 240, 248) : rgba(186, 194, 210))
                                                     : rgba(60, 58, 70, 200);
            out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, col));
        }
}

// 8x8 air bubble (breath under water).
void bubble(std::vector<UiQuad>& out, vec2 lo, f32 u) {
    static constexpr const char* kArt[8] = {"..####..", ".#hhoo#.", "#hhoooo#", "#hooooo#",
                                            "#oooooo#", "#ooooos#", ".#ooss#.", "..####.."};
    for (i32 y = 0; y < 8; ++y)
        for (i32 x = 0; x < 8; ++x) {
            const char c = kArt[y][x];
            if (c == '.')
                continue;
            const u32 col = c == '#'   ? rgba(30, 60, 110)
                            : c == 'h' ? rgba(236, 248, 255)
                            : c == 's' ? rgba(70, 130, 210)
                                       : rgba(120, 190, 250, 200);
            out.push_back(rect(lo + vec2(x, y) * u, lo + vec2(x + 1, y + 1) * u, col));
        }
}

void bar(std::vector<UiQuad>& out, vec2 lo, vec2 size, f32 u, f32 frac, u32 fill, u32 back) {
    out.push_back(rect(lo - vec2(u), lo + size + vec2(u), kOutline));
    out.push_back(rect(lo, lo + size, back));
    out.push_back(rect(lo, lo + vec2(std::floor(size.x * std::clamp(frac, 0.0f, 1.0f)), size.y), fill));
}

} // namespace

std::string CombatHud::creatureName(u16 archetype) {
    const creatures::Catalog& c = creatures::defaultCatalog();
    if (archetype == creatures::kNoArchetype || archetype >= c.size())
        return {};
    if (c.get(archetype).name == "hollow_king")
        return "The Hollow King";
    return items::ItemRegistry::defaultDisplayName(c.get(archetype).name);
}

u32 wornArmorPoints(const items::Content& content, const net::InventorySnapshot* inventory) {
    if (!inventory)
        return 0;
    items::Inventory inv;
    for (u32 i = items::kFirstArmorSlot; i < items::kTotalSlots && i < inventory->slots.size(); ++i) {
        const net::SlotState& s = inventory->slots[i];
        inv.setSlot(i, {s.item, s.count, s.instance, s.wear});
    }
    return items::wornArmor(content.items, inv).defense;
}

void CombatHud::build(uvec2 fb, f32 dt, std::span<const client::PlayerStatus> statuses, std::span<const bool> hidden,
                      std::vector<UiQuad>& out, std::span<const u32> armorPoints) {
    m_time = std::fmod(m_time + dt, 1000.0f);
    const auto n = static_cast<u32>(statuses.size());
    const std::vector<render::Viewport> layout = render::splitScreenLayout(n);
    for (u32 i = 0; i < n && i < layout.size(); ++i) {
        const client::PlayerStatus& s = statuses[i];
        if (s.maxHealth == 0 || (i < hidden.size() && hidden[i]))
            continue;
        const render::Viewport& v = layout[i];
        const vec2 vpLo(std::floor(v.x * static_cast<f32>(fb.x)), std::floor(v.y * static_cast<f32>(fb.y)));
        const vec2 vpSize(std::floor(v.width * static_cast<f32>(fb.x)), std::floor(v.height * static_cast<f32>(fb.y)));
        const f32 u = static_cast<f32>(InventoryUi::scaleFor(uvec2(vpSize)));
        // Same hotbar placement as InventoryUi (20u slots, 2u gaps, 4u from the bottom).
        const u32 slots = items::kHotbarSlots;
        const f32 barW = static_cast<f32>(slots) * 20.0f * u + static_cast<f32>(slots - 1) * 2.0f * u;
        const vec2 barLo(vpLo.x + std::floor((vpSize.x - barW) * 0.5f), vpLo.y + vpSize.y - 20.0f * u - 4.0f * u);

        // Hurt flash: red edges that fade.
        if (s.hurt > 0.0f) {
            // Nested bands, strongest at the edge: a soft red vignette.
            const f32 a = s.hurt * s.hurt;
            const f32 band = std::floor(std::min(vpSize.x, vpSize.y) * 0.035f);
            constexpr f32 kAlpha[4] = {0.75f, 0.5f, 0.3f, 0.14f};
            for (u32 b = 0; b < 4; ++b) {
                const f32 o = band * static_cast<f32>(b);
                const vec2 lo = vpLo + vec2(o), hi = vpLo + vpSize - vec2(o);
                const u32 c = withAlpha(rgba(190, 14, 20, 255), a * kAlpha[b]);
                out.push_back(rect(lo, {hi.x, lo.y + band}, c));
                out.push_back(rect({lo.x, hi.y - band}, hi, c));
                out.push_back(rect({lo.x, lo.y + band}, {lo.x + band, hi.y - band}, c));
                out.push_back(rect({hi.x - band, lo.y + band}, {hi.x, hi.y - band}, c));
            }
        }

        // Creative and spectator players have no hearts, food or armour to watch.
        if (s.mode != world::GameMode::Survival)
            continue;

        // Hearts: 2 health each.
        const u32 hearts = (s.maxHealth + 1u) / 2u;
        const bool low = s.health <= s.maxHealth / 5;
        for (u32 h = 0; h < hearts; ++h) {
            const u32 hp = h * 2u;
            const u32 fill = s.health >= hp + 2 ? 2u : s.health == hp + 1 ? 1u : 0u;
            vec2 lo = barLo + vec2(static_cast<f32>(h) * 10.0f * u, -11.0f * u);
            if (s.hurt > 0.4f) // shake right after a hit
                lo.y += std::floor(std::sin(m_time * 60.0f + static_cast<f32>(h) * 1.7f) * 1.5f) * u;
            else if (low) // pulse when low
                lo.y -= (std::fmod(m_time * 3.0f + static_cast<f32>(h) * 0.15f, 1.0f) < 0.2f ? 1.0f : 0.0f) * u;
            heart(out, lo, u, fill, s.hardcore);
        }

        // Food: ten buns at the right end of the hotbar, 2 points each,
        // emptying from the left. They shiver when the bar is nearly empty.
        if (s.food > 0 || s.health > 0) {
            const bool hungry = s.food <= 6;
            for (u32 k = 0; k < 10; ++k) {
                const u32 pts = k * 2u;
                const u32 fill = s.food >= pts + 2 ? 2u : s.food == pts + 1 ? 1u : 0u;
                vec2 lo = barLo + vec2(barW - 9.0f * u - static_cast<f32>(k) * 9.0f * u, -11.0f * u);
                if (hungry)
                    lo.y += (std::fmod(m_time * 2.0f + static_cast<f32>(k) * 0.37f, 1.0f) < 0.15f ? 1.0f : 0.0f) * u;
                bun(out, lo, u, fill);
            }
        }

        // Breath: a row of air bubbles over the food while it is not full
        // (under water), one popping every second of the ten.
        if (s.breath < 255 && (s.food > 0 || s.health > 0)) {
            const u32 bubbles = (u32{s.breath} * 10u + 254u) / 255u;
            for (u32 k = 0; k < bubbles; ++k)
                bubble(out, barLo + vec2(barW - 9.0f * u - static_cast<f32>(k) * 9.0f * u, -21.0f * u), u);
        }

        // Experience: a thin green bar under the hotbar (progress to the next
        // level) and the level beside its left end, once there is any.
        if (s.xpLevel > 0 || s.xpBar > 0) {
            const vec2 lo = barLo + vec2(0.0f, 21.0f * u);
            bar(out, lo, vec2(barW, 2.0f * u), u, static_cast<f32>(s.xpBar) / 255.0f, rgba(128, 226, 70),
                rgba(30, 40, 26, 170));
            if (s.xpLevel > 0) {
                const std::string level = std::to_string(s.xpLevel);
                appendText(out, barLo + vec2(-textWidth(level, u) - 4.0f * u, 6.0f * u), level, u, rgba(150, 240, 90));
            }
        }

        // Armour: a row of shields over the hearts.
        if (i < armorPoints.size() && armorPoints[i] > 0) {
            const u32 points = std::min<u32>(armorPoints[i], static_cast<u32>(items::kMaxArmorPoints));
            for (u32 a = 0; a < 10; ++a) {
                const u32 fill = points >= a * 2u + 2u ? 2u : points == a * 2u + 1u ? 1u : 0u;
                shield(out, barLo + vec2(static_cast<f32>(a) * 10.0f * u, -21.0f * u), u, fill);
            }
        }

        // Under the crosshair: swing cooldown or bow draw.
        const vec2 centre = vpLo + glm::floor(vpSize * 0.5f);
        if (s.eating > 0.0f) {
            const vec2 size(24.0f * u, 2.0f * u);
            bar(out, centre + vec2(-size.x * 0.5f, 9.0f * u), size, u, s.eating, kBunCrust, rgba(40, 36, 40, 180));
        } else if (s.draw > 0.0f) {
            const vec2 size(24.0f * u, 2.0f * u);
            const u32 c = s.draw >= 1.0f ? rgba(255, 214, 90) : rgba(230, 230, 230);
            bar(out, centre + vec2(-size.x * 0.5f, 9.0f * u), size, u, s.draw, c, rgba(40, 36, 40, 180));
        } else if (s.attackReady < 1.0f) {
            const vec2 size(16.0f * u, 2.0f * u);
            bar(out, centre + vec2(-size.x * 0.5f, 9.0f * u), size, u, s.attackReady, rgba(230, 230, 230, 220),
                rgba(40, 36, 40, 160));
        }

        // Top right: status effects, one row each (colour chip, name and level,
        // time left); the row blinks in its last ten seconds.
        f32 rowY = vpLo.y + 6.0f * u;
        for (const net::EffectInfo& e : s.effects) {
            if (e.type == 0 || e.type >= items::kEffectCount)
                continue;
            const auto type = static_cast<items::EffectType>(e.type);
            if (e.seconds <= 10 && std::fmod(m_time * 2.0f, 1.0f) < 0.3f) {
                rowY += 10.0f * u;
                continue;
            }
            const std::string text = items::effectDisplayName(type, e.amplifier) + "  " + std::to_string(e.seconds / 60) +
                                     ":" + (e.seconds % 60 < 10 ? "0" : "") + std::to_string(e.seconds % 60);
            const f32 w = textWidth(text, u);
            const f32 right = vpLo.x + vpSize.x - 6.0f * u;
            out.push_back(rect({right - w - 13.0f * u, rowY - 1.0f * u}, {right + 1.0f * u, rowY + 9.0f * u},
                               rgba(24, 20, 28, 150)));
            const u32 hex = items::effectColor(type);
            const u32 c = rgba((hex >> 16) & 255u, (hex >> 8) & 255u, hex & 255u);
            out.push_back(rect({right - w - 11.0f * u, rowY + 1.0f * u}, {right - w - 4.0f * u, rowY + 7.0f * u}, kOutline));
            out.push_back(rect({right - w - 10.0f * u, rowY + 2.0f * u}, {right - w - 5.0f * u, rowY + 6.0f * u}, c));
            appendText(out, {right - w, rowY}, text, u,
                       items::isHarmful(type) ? rgba(255, 170, 160) : rgba(240, 236, 228));
            rowY += 10.0f * u;
        }

        // Top centre: the target's name and health.
        if (s.targetArchetype != 0) {
            const std::string name = creatureName(s.targetArchetype);
            const bool monster = s.targetKind == net::EntityKind::Monster;
            const bool villager = s.targetKind == net::EntityKind::Npc;
            const u32 nameColor = monster ? rgba(255, 110, 96) : villager ? rgba(150, 230, 140) : rgba(240, 236, 228);
            const f32 top = vpLo.y + 6.0f * u;
            appendText(out, {vpLo.x + std::floor((vpSize.x - textWidth(name, u)) * 0.5f), top}, name, u, nameColor);
            if (!villager && s.targetMaxHealth > 0) {
                // The boss gets a long bar (its health stays up all fight, crosshair or not).
                const bool boss = s.targetMaxHealth >= 200;
                const vec2 size(boss ? 200.0f * u : 80.0f * u, boss ? 6.0f * u : 4.0f * u);
                bar(out, {vpLo.x + std::floor((vpSize.x - size.x) * 0.5f), top + 11.0f * u}, size, u,
                    static_cast<f32>(s.targetHealth) / static_cast<f32>(s.targetMaxHealth),
                    monster ? rgba(196, 30, 36) : rgba(120, 190, 90), rgba(40, 20, 24, 200));
            }
        }
    }
}

} // namespace dc::game
