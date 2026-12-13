#include "inventory_ui.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/client/client.hpp"
#include "dc/items/inventory.hpp"

namespace dc::game {
namespace {

using platform::Action;
using render::UiQuad;

constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }

constexpr u32 kSlotBg = rgba(20, 16, 28, 170);
constexpr u32 kSlotBgHotbar = rgba(36, 28, 44, 190);
constexpr u32 kPanelBg = rgba(28, 22, 36, 235);
constexpr u32 kDim = rgba(0, 0, 0, 110);
constexpr u32 kFrame = rgba(255, 244, 214);
constexpr u32 kPicked = rgba(255, 196, 64);
constexpr u32 kText = rgba(255, 248, 232);
constexpr u32 kTextDim = rgba(150, 140, 150);
constexpr u32 kTitle = rgba(255, 214, 120);

constexpr u32 kHotbar = items::kHotbarSlots;
constexpr u32 kRows = 4; // 3 backpack rows + the hotbar
constexpr f32 kRepeatDelay = 0.32f, kRepeatEvery = 0.09f;

u32 withAlpha(u32 c, f32 a) {
    const u32 alpha = static_cast<u32>(std::clamp(static_cast<f32>(c >> 24) * a, 0.0f, 255.0f));
    return (c & 0x00FFFFFFu) | (alpha << 24);
}

// Multiplies RGB by `k` (face shading for icons).
u32 shade(u32 c, f32 k) {
    auto ch = [&](u32 v) { return static_cast<u32>(std::clamp(static_cast<f32>(v) * k, 0.0f, 255.0f)); };
    return ch(c & 255u) | (ch((c >> 8) & 255u) << 8) | (ch((c >> 16) & 255u) << 16) | (c & 0xFF000000u);
}

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(hi.x, hi.y), vec2(lo.x, hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

void frame(std::vector<UiQuad>& out, vec2 lo, vec2 hi, f32 t, u32 color) {
    out.push_back(rect(lo, {hi.x, lo.y + t}, color));
    out.push_back(rect({lo.x, hi.y - t}, hi, color));
    out.push_back(rect({lo.x, lo.y + t}, {lo.x + t, hi.y - t}, color));
    out.push_back(rect({hi.x - t, lo.y + t}, {hi.x, hi.y - t}, color));
}

// Foliage, grass tops and water are greyscale in the texture set and tinted
// by biome in the world; icons use a fixed tint.
u32 iconTint(const world::BlockRegistry& registry, u32 layer) {
    const auto names = registry.textureNames();
    if (layer >= names.size())
        return rgba(255, 255, 255);
    const std::string& n = names[layer];
    if (n == "grass_top" || n.ends_with("leaves") || n == "pine_needles" || n == "tall_grass" || n == "vines")
        return rgba(118, 186, 84);
    if (n.starts_with("water"))
        return rgba(70, 130, 220);
    return rgba(255, 255, 255);
}

i32 textureLayerNamed(const world::BlockRegistry& registry, std::string_view name) {
    const auto names = registry.textureNames();
    for (usize i = 0; i < names.size(); ++i)
        if (names[i] == name)
            return static_cast<i32>(i);
    return -1;
}

std::string displayName(const items::Content& c, items::ItemId item) {
    return c.items.valid(item) ? c.items.info(item).displayName : std::string();
}

items::Inventory toInventory(const net::InventorySnapshot* snap) {
    items::Inventory inv;
    if (!snap)
        return inv;
    for (u32 i = 0; i < items::kInventorySlots && i < snap->slots.size(); ++i)
        inv.setSlot(i, {snap->slots[i].item, snap->slots[i].count, snap->slots[i].instance});
    return inv;
}

ivec2 stickDir(vec2 move) {
    // Dominant axis past a threshold; up on the stick / W is forward (+y).
    if (std::max(std::abs(move.x), std::abs(move.y)) < 0.5f)
        return ivec2(0);
    if (std::abs(move.x) >= std::abs(move.y))
        return ivec2(move.x > 0.0f ? 1 : -1, 0);
    return ivec2(0, move.y > 0.0f ? -1 : 1); // screen rows grow downward
}

} // namespace

// ---- InventoryAccess over the client ----------------------------------------

const net::InventorySnapshot* ClientInventoryAccess::inventory(u32 local) const { return m_client.inventory(local); }
u32 ClientInventoryAccess::selectedSlot(u32 local) const { return m_client.selectedSlot(local); }
void ClientInventoryAccess::requestCraft(u32 local, items::RecipeId recipe, u8 times) {
    m_client.requestCraft(local, recipe, times);
}
void ClientInventoryAccess::requestMoveSlot(u32 local, u8 from, u8 to) { m_client.requestMoveSlot(local, from, to); }
void ClientInventoryAccess::requestDrop(u32 local, u8 slot, u8 count) { m_client.requestDrop(local, slot, count); }

// ---- Drawing helpers ----------------------------------------------------------

f32 textWidth(std::string_view text, f32 scale) {
    return static_cast<f32>(text.size()) * static_cast<f32>(render::kFontGlyphPx) * scale;
}

void appendText(std::vector<UiQuad>& out, vec2 topLeft, std::string_view text, f32 scale, u32 color, bool shadow) {
    const f32 g = static_cast<f32>(render::kFontGlyphPx) * scale;
    for (u32 pass = shadow ? 0u : 1u; pass < 2; ++pass) {
        const vec2 off = pass == 0 ? vec2(scale) : vec2(0.0f);
        const u32 c = pass == 0 ? rgba(0, 0, 0, (color >> 24) * 3 / 4) : color;
        vec2 p = topLeft + off;
        for (char ch : text) {
            if (ch != ' ') {
                const vec4 uv = render::fontGlyphUv(ch);
                UiQuad q = rect(p, p + vec2(g), c);
                q.uv = {vec2(uv.x, uv.y), vec2(uv.z, uv.y), vec2(uv.z, uv.w), vec2(uv.x, uv.w)};
                q.texture = render::UiTexture::Font;
                out.push_back(q);
            }
            p.x += g;
        }
    }
}

void appendItemIcon(std::vector<UiQuad>& out, const items::Content& content, const world::BlockRegistry& registry,
                    items::ItemId item, vec2 c, f32 size, f32 alpha) {
    if (!content.items.valid(item))
        return;
    const items::ItemDesc& d = content.items.info(item);
    if (d.block != world::kInvalidBlock && d.block < registry.size()) {
        // Isometric cube: top, left (south) and right (east) faces.
        const f32 h = size * 0.5f, w = size * 0.4330127f, q4 = size * 0.25f;
        const vec2 T(c.x, c.y - h), UL(c.x - w, c.y - q4), UR(c.x + w, c.y - q4), C = c, LL(c.x - w, c.y + q4),
            LR(c.x + w, c.y + q4), B(c.x, c.y + h);
        struct FaceQuad {
            world::Face face;
            std::array<vec2, 4> p;
            f32 light;
        };
        const FaceQuad faces[] = {
            {world::Face::PosY, {T, UR, C, UL}, 1.0f},
            {world::Face::PosZ, {UL, C, B, LL}, 0.78f},
            {world::Face::PosX, {C, UR, LR, B}, 0.6f},
        };
        for (const FaceQuad& f : faces) {
            UiQuad q;
            q.pos = f.p;
            q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
            q.texture = render::UiTexture::Block;
            q.layer = registry.texture(d.block, f.face);
            q.color = withAlpha(shade(iconTint(registry, q.layer), f.light), alpha);
            out.push_back(q);
        }
        return;
    }
    // Not a block: the texture named after the item, else a tile with its initial.
    const vec2 lo = c - vec2(size * 0.4f), hi = c + vec2(size * 0.4f);
    const i32 layer = textureLayerNamed(registry, d.name);
    if (layer >= 0) {
        UiQuad q = rect(lo, hi, withAlpha(rgba(255, 255, 255), alpha));
        q.texture = render::UiTexture::Block;
        q.layer = static_cast<u32>(layer);
        out.push_back(q);
        return;
    }
    out.push_back(rect(lo, hi, withAlpha(rgba(200, 138, 58), alpha)));
    frame(out, lo, hi, std::max(1.0f, std::floor(size / 16.0f)), withAlpha(rgba(120, 72, 30), alpha));
    const f32 s = std::max(1.0f, std::floor(size * 0.5f / static_cast<f32>(render::kFontGlyphPx)));
    const char initial = d.displayName.empty() ? '?' : d.displayName[0];
    appendText(out, c - vec2(s * 4.0f), std::string_view(&initial, 1), s, withAlpha(kText, alpha), false);
}

// ---- InventoryUi ----------------------------------------------------------------

InventoryUi::InventoryUi(InventoryAccess& access, const items::Content& content, const world::BlockRegistry& registry,
                         u32 localPlayers)
    : m_access(access), m_content(content), m_registry(registry), m_players(localPlayers) {}

u32 InventoryUi::scaleFor(uvec2 vp) {
    const f32 s = std::min(static_cast<f32>(vp.x) / 480.0f, static_cast<f32>(vp.y) / 270.0f);
    return std::max(1u, static_cast<u32>(std::round(s)));
}

InventoryUi::Cursor InventoryUi::cursor(u32 local) const {
    const PlayerUi& p = m_players[local];
    Cursor c;
    c.inRecipes = p.inRecipes;
    c.slot = slotUnderCursor(p);
    c.recipe = static_cast<items::RecipeId>(p.recipeRow);
    c.picked = p.picked;
    return c;
}

void InventoryUi::navigate(PlayerUi& p, ivec2 d) {
    const auto recipes = static_cast<u32>(m_content.recipes.size());
    if (p.inRecipes) {
        if (d.x < 0) {
            p.inRecipes = false;
            p.col = kHotbar - 1;
        } else if (d.y != 0 && recipes > 0) {
            p.recipeRow = static_cast<u32>((static_cast<i32>(p.recipeRow) + d.y + static_cast<i32>(recipes)) %
                                           static_cast<i32>(recipes));
        }
        return;
    }
    if (d.x > 0 && p.col == kHotbar - 1 && recipes > 0) {
        p.inRecipes = true;
        return;
    }
    p.col = static_cast<u32>(std::clamp(static_cast<i32>(p.col) + d.x, 0, static_cast<i32>(kHotbar) - 1));
    p.row = static_cast<u32>((static_cast<i32>(p.row) + d.y + static_cast<i32>(kRows)) % static_cast<i32>(kRows));
}

void InventoryUi::activate(u32 local, PlayerUi& p, bool secondary) {
    if (p.inRecipes) {
        if (p.recipeRow < m_content.recipes.size())
            m_access.requestCraft(local, static_cast<items::RecipeId>(p.recipeRow), secondary ? 8 : 1);
        return;
    }
    const u32 slot = slotUnderCursor(p);
    const net::InventorySnapshot* inv = m_access.inventory(local);
    const bool empty = !inv || slot >= inv->slots.size() || inv->slots[slot].count == 0;
    if (secondary) {
        if (!empty)
            m_access.requestDrop(local, static_cast<u8>(slot), 1);
        return;
    }
    if (p.picked < 0) {
        if (!empty)
            p.picked = static_cast<i32>(slot);
        return;
    }
    if (static_cast<u32>(p.picked) != slot)
        m_access.requestMoveSlot(local, static_cast<u8>(p.picked), static_cast<u8>(slot));
    p.picked = -1;
}

void InventoryUi::handleInput(u32 local, platform::InputSnapshot& in, f32 dt) {
    if (local >= m_players.size() || !in.connected)
        return;
    PlayerUi& p = m_players[local];
    if (!p.open) {
        if (in.wasPressed(Action::Inventory) && m_access.inventory(local)) {
            p.open = true;
            p.picked = -1;
            p.heldDir = ivec2(0);
            p.row = kRows - 1; // start on the selected hotbar slot
            p.col = std::min(m_access.selectedSlot(local), kHotbar - 1);
            p.inRecipes = false;
            in.pressed[static_cast<usize>(Action::Inventory)] = false;
        }
        return;
    }

    if (in.wasPressed(Action::Inventory) || in.wasPressed(Action::Pause)) {
        p.open = false;
        p.picked = -1;
    } else {
        // Navigation with auto-repeat while held.
        const ivec2 dir = stickDir(in.move);
        if (dir != p.heldDir) {
            p.heldDir = dir;
            p.repeatIn = kRepeatDelay;
            if (dir != ivec2(0))
                navigate(p, dir);
        } else if (dir != ivec2(0)) {
            p.repeatIn -= dt;
            if (p.repeatIn <= 0.0f) {
                p.repeatIn += kRepeatEvery;
                navigate(p, dir);
            }
        }
        if (in.wasPressed(Action::Jump) || in.wasPressed(Action::Place))
            activate(local, p, false);
        if (in.wasPressed(Action::Crouch) || in.wasPressed(Action::Break))
            activate(local, p, true);
    }
    // The screen has the player's attention: nothing reaches the world.
    in.move = vec2(0.0f);
    in.look = vec2(0.0f);
    in.down.reset();
    in.pressed.reset();
    in.released.reset();
}

void InventoryUi::build(uvec2 fb, f32 dt, std::vector<UiQuad>& out) {
    const auto n = static_cast<u32>(m_players.size());
    const std::vector<render::Viewport> layout = render::splitScreenLayout(n);
    for (u32 local = 0; local < n && local < layout.size(); ++local) {
        PlayerUi& p = m_players[local];
        const net::InventorySnapshot* inv = m_access.inventory(local);
        if (!inv)
            continue;
        const render::Viewport& v = layout[local];
        const vec2 vpLo(std::floor(v.x * static_cast<f32>(fb.x)), std::floor(v.y * static_cast<f32>(fb.y)));
        const vec2 vpSize(std::floor(v.width * static_cast<f32>(fb.x)), std::floor(v.height * static_cast<f32>(fb.y)));
        const f32 u = static_cast<f32>(scaleFor(uvec2(vpSize)));
        const f32 slot = 20.0f * u, gap = 2.0f * u;
        const u32 selected = std::min(m_access.selectedSlot(local), kHotbar - 1);
        auto stackAt = [&](u32 i) -> net::SlotState {
            return i < inv->slots.size() ? inv->slots[i] : net::SlotState{};
        };
        auto drawSlot = [&](vec2 lo, u32 i, u32 bg, f32 alpha) {
            out.push_back(rect(lo, lo + vec2(slot), withAlpha(bg, alpha)));
            const net::SlotState s = stackAt(i);
            if (s.count == 0)
                return;
            appendItemIcon(out, m_content, m_registry, s.item, lo + vec2(slot * 0.5f), slot - 6.0f * u, alpha);
            if (s.count > 1) {
                const std::string c = std::to_string(s.count);
                appendText(out, lo + vec2(slot - textWidth(c, u) - u, slot - 9.0f * u), c, u, withAlpha(kText, alpha));
            }
        };

        // ---- HUD: hotbar, selected item name, held block.
        const f32 barW = static_cast<f32>(kHotbar) * slot + static_cast<f32>(kHotbar - 1) * gap;
        const vec2 barLo(vpLo.x + std::floor((vpSize.x - barW) * 0.5f), vpLo.y + vpSize.y - slot - 4.0f * u);
        for (u32 i = 0; i < kHotbar; ++i) {
            const vec2 lo = barLo + vec2(static_cast<f32>(i) * (slot + gap), 0.0f);
            drawSlot(lo, i, kSlotBgHotbar, 1.0f);
            if (i == selected)
                frame(out, lo - vec2(u), lo + vec2(slot + u), 2.0f * u, kFrame);
        }
        if (selected != p.lastSelected || (stackAt(selected).count == 0 && p.nameSeconds > 0.0f)) {
            p.lastSelected = selected;
            p.nameSeconds = stackAt(selected).count > 0 ? 2.0f : 0.0f;
        }
        p.nameSeconds = std::max(0.0f, p.nameSeconds - dt);
        if (p.nameSeconds > 0.0f && !p.open) {
            const std::string name = displayName(m_content, stackAt(selected).item);
            const f32 a = std::min(1.0f, p.nameSeconds / 0.5f);
            appendText(out, {vpLo.x + std::floor((vpSize.x - textWidth(name, u)) * 0.5f), barLo.y - 12.0f * u}, name,
                       u, withAlpha(kText, a));
        }
        const net::SlotState held = stackAt(selected);
        if (held.count > 0 && !p.open)
            appendItemIcon(out, m_content, m_registry, held.item,
                           vpLo + vpSize - vec2(28.0f * u, 34.0f * u), 36.0f * u);

        if (!p.open)
            continue;

        // ---- Inventory screen.
        out.push_back(rect(vpLo, vpLo + vpSize, kDim));
        const items::Inventory items = toInventory(inv);
        const f32 gridW = barW, gridH = static_cast<f32>(kRows) * slot + static_cast<f32>(kRows - 1) * gap + 4.0f * u;
        const f32 listW = 150.0f * u, rowH = 12.0f * u, pad = 6.0f * u, titleH = 12.0f * u;
        const f32 hintScale = std::max(1.0f, std::floor(u * 0.5f));
        const f32 panelW = pad + gridW + pad + listW + pad;
        const f32 detailH = 2.0f * rowH;
        const f32 panelH = pad + titleH + gridH + pad + detailH + 10.0f * hintScale + pad;
        const vec2 panelLo = vpLo + glm::floor((vpSize - vec2(panelW, panelH)) * 0.5f);
        out.push_back(rect(panelLo, panelLo + vec2(panelW, panelH), kPanelBg));
        frame(out, panelLo, panelLo + vec2(panelW, panelH), u, rgba(90, 70, 110));
        appendText(out, panelLo + vec2(pad, pad), "Inventory", u, kTitle);
        appendText(out, panelLo + vec2(pad + gridW + pad, pad), "Crafting", u, kTitle);

        // Grid: three backpack rows, then the hotbar a little apart.
        const vec2 gridLo = panelLo + vec2(pad, pad + titleH);
        for (u32 r = 0; r < kRows; ++r)
            for (u32 c = 0; c < kHotbar; ++c) {
                const u32 i = r < 3 ? 9 + r * 9 + c : c;
                const vec2 lo = gridLo + vec2(static_cast<f32>(c) * (slot + gap),
                                              static_cast<f32>(r) * (slot + gap) + (r == 3 ? 4.0f * u : 0.0f));
                drawSlot(lo, i, r == 3 ? kSlotBgHotbar : kSlotBg, 1.0f);
                if (static_cast<i32>(i) == p.picked)
                    frame(out, lo, lo + vec2(slot), 2.0f * u, kPicked);
                if (!p.inRecipes && r == p.row && c == p.col)
                    frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
            }

        // Recipe list: output icon and name; dim when the inputs are missing.
        const auto recipes = static_cast<u32>(m_content.recipes.size());
        const vec2 listLo = panelLo + vec2(pad + gridW + pad, pad + titleH);
        const u32 visible = std::max(1u, static_cast<u32>(gridH / rowH));
        p.recipeRow = recipes > 0 ? std::min(p.recipeRow, recipes - 1) : 0;
        if (p.recipeRow < p.recipeScroll)
            p.recipeScroll = p.recipeRow;
        if (p.recipeRow >= p.recipeScroll + visible)
            p.recipeScroll = p.recipeRow - visible + 1;
        const u32 maxChars = static_cast<u32>((listW - rowH - 2.0f * u) / (8.0f * u));
        for (u32 k = 0; k < visible && p.recipeScroll + k < recipes; ++k) {
            const u32 r = p.recipeScroll + k;
            const items::Recipe& rec = m_content.recipes.get(static_cast<items::RecipeId>(r));
            const bool can = items.canCraft(m_content.items, rec);
            const vec2 lo = listLo + vec2(0.0f, static_cast<f32>(k) * rowH);
            if (p.inRecipes && r == p.recipeRow)
                out.push_back(rect(lo, lo + vec2(listW, rowH), rgba(255, 244, 214, 60)));
            appendItemIcon(out, m_content, m_registry, rec.output.item, lo + vec2(rowH * 0.5f), rowH - 2.0f * u,
                           can ? 1.0f : 0.45f);
            std::string label = displayName(m_content, rec.output.item);
            if (rec.output.count > 1)
                label += std::format(" x{}", rec.output.count);
            if (label.size() > maxChars)
                label.resize(maxChars);
            appendText(out, lo + vec2(rowH + u, 2.0f * u), label, u, can ? kText : kTextDim);
        }
        if (recipes > visible) { // scroll bar
            const f32 h = gridH * static_cast<f32>(visible) / static_cast<f32>(recipes);
            const f32 y = gridH * static_cast<f32>(p.recipeScroll) / static_cast<f32>(recipes);
            out.push_back(rect(listLo + vec2(listW - u, y), listLo + vec2(listW + u, y + h), rgba(255, 244, 214, 90)));
        }

        // Details: the selected recipe's inputs and station, or the slot's item.
        const vec2 detailLo = panelLo + vec2(pad, pad + titleH + gridH + pad);
        if (p.inRecipes && p.recipeRow < recipes) {
            const items::Recipe& rec = m_content.recipes.get(static_cast<items::RecipeId>(p.recipeRow));
            vec2 at = detailLo;
            appendText(out, at + vec2(0.0f, 2.0f * u), "Needs", u, kTextDim);
            at.x += textWidth("Needs ", u);
            for (const items::ItemStack& s : rec.inputs) {
                const bool have = items.count(s.item) >= s.count;
                appendItemIcon(out, m_content, m_registry, s.item, at + vec2(rowH * 0.5f), rowH - 2.0f * u);
                const std::string c = std::format("{}{} ", s.count, have ? "" : "!");
                appendText(out, at + vec2(rowH + u, 2.0f * u), c, u, have ? kText : kPicked);
                at.x += rowH + u + textWidth(c, u);
            }
            if (!rec.station.empty())
                appendText(out, detailLo + vec2(0.0f, rowH + 2.0f * u),
                           std::format("at a {}", items::ItemRegistry::defaultDisplayName(rec.station)), u, kTextDim);
        } else {
            const net::SlotState s = stackAt(slotUnderCursor(p));
            if (s.count > 0)
                appendText(out, detailLo + vec2(0.0f, 2.0f * u),
                           std::format("{} x{}", displayName(m_content, s.item), s.count), u, kText);
        }
        appendText(out, panelLo + vec2(pad, panelH - pad - 8.0f * hintScale),
                   "Move: choose   Jump: take/put/craft   Crouch: drop one/craft 8   E: close", hintScale, kTextDim);
    }
}

} // namespace dc::game
