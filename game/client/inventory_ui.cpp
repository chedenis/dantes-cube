#include "inventory_ui.hpp"

#include "dc/items/brewing.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/furnace.hpp"
#include "dc/items/tools.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>

#include "dc/client/client.hpp"
#include "dc/items/armor.hpp"
#include "dc/items/inventory.hpp"
#include "dc/world/shapes.hpp"

namespace dc::game {
namespace {

using platform::Action;
using render::UiQuad;

constexpr u32 kBookCols = 8; // recipe book tiles per row
constexpr u32 kBookRows = 4; // rows in view
constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }

constexpr u32 kSlotBg = rgba(20, 16, 28, 170);
constexpr u32 kSlotBgHotbar = rgba(36, 28, 44, 190);
constexpr u32 kPanelBg = rgba(28, 22, 36, 250); // blending is linear: below ~250 bright scenes show through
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

// A small 8x8 shield (the armour points), top-left at `at`, `u` px per art pixel.
void appendShield(std::vector<UiQuad>& out, vec2 at, f32 u, u32 color) {
    static constexpr const char* kArt[8] = {"########", "#oooooo#", "#oooooo#", "#oooooo#",
                                            ".#oooo#.", ".#oooo#.", "..#oo#..", "...##..."};
    for (u32 y = 0; y < 8; ++y)
        for (u32 x = 0; x < 8; ++x) {
            const char c = kArt[y][x];
            if (c == '.')
                continue;
            const vec2 lo = at + vec2(static_cast<f32>(x), static_cast<f32>(y)) * u;
            out.push_back(rect(lo, lo + vec2(u), c == '#' ? shade(color, 0.6f) : color));
        }
}

// A faint outline of the piece an empty armour slot takes.
void appendArmorHint(std::vector<UiQuad>& out, items::ArmorSlot slot, vec2 c, f32 size) {
    const u32 col = rgba(255, 244, 214, 22);
    const f32 s = size / 12.0f;
    auto box = [&](f32 x0, f32 y0, f32 x1, f32 y1) {
        out.push_back(rect(c + vec2(x0, y0) * s, c + vec2(x1, y1) * s, col));
    };
    switch (slot) {
    case items::ArmorSlot::Head:
        box(-4, -4, 4, -1);
        box(-5, -1, -3, 3);
        box(3, -1, 5, 3);
        break;
    case items::ArmorSlot::Chest:
        box(-5, -5, -1, -2);
        box(1, -5, 5, -2);
        box(-3, -2, 3, 5);
        break;
    case items::ArmorSlot::Legs:
        box(-3, -5, 3, -2);
        box(-3, -2, -1, 5);
        box(1, -2, 3, 5);
        break;
    case items::ArmorSlot::Feet:
        box(-5, -1, -2, 3);
        box(2, -1, 5, 3);
        box(-5, 3, -1, 4);
        box(2, 3, 6, 4);
        break;
    case items::ArmorSlot::None: break;
    }
}

// Foliage, grass tops and water are greyscale in the texture set and tinted
// by biome in the world; icons use a fixed tint.
u32 iconTint(const world::BlockRegistry& registry, u32 layer) {
    const auto names = registry.textureNames();
    if (layer >= names.size())
        return rgba(255, 255, 255);
    const std::string& n = names[layer];
    if (n == "grass_top" || n.ends_with("leaves") || n == "pine_needles" || n == "tall_grass" || n == "fern" ||
        n == "vines")
        return rgba(118, 186, 84);
    if (n.starts_with("water"))
        return rgba(70, 130, 220);
    return rgba(255, 255, 255);
}

std::string displayName(const items::Content& c, items::ItemId item) {
    return c.items.valid(item) ? c.items.info(item).displayName : std::string();
}

items::Inventory toInventory(const net::InventorySnapshot* snap) {
    items::Inventory inv;
    if (!snap)
        return inv;
    for (u32 i = 0; i < items::kTotalSlots && i < snap->slots.size(); ++i)
        inv.setSlot(i, {snap->slots[i].item, snap->slots[i].count, snap->slots[i].instance, snap->slots[i].wear});
    // (Enchantments do not matter to crafting or armour totals.)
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

// Where everything sits in one player's viewport, in framebuffer pixels.
struct Layout {
    vec2 vpLo, vpSize;
    f32 u, slot, gap, barW;
    vec2 barLo;
    f32 gridW, gridH, listW, rowH, pad, titleH, hintScale, panelW, panelH;
    vec2 panelLo, gridLo, listLo, armorLo;
    u32 visible;
    u32 chestRows; // open chest: 3 or 6 rows of 9 above the inventory grid; 0 = none
    vec2 chestLo;
    // Recipe book (crafting screen only): tabs, search box and filter, a grid
    // of tiles, and the chosen recipe's details under it.
    bool book = false;
    vec2 bookLo;          // top-left of the tab row
    f32 tabW, tabH, tabStep;
    vec2 searchLo, searchSize, toggleLo, toggleSize;
    vec2 tilesLo;
    f32 tile, tileStep;
    u32 tileCols, tileRows;
    vec2 detailsLo;       // the chosen recipe's details, under the tiles

    vec2 tabLo(u32 k) const { return bookLo + vec2(static_cast<f32>(k) * tabStep, 0.0f); }
    vec2 tileLo(u32 n) const {
        return tilesLo + vec2(static_cast<f32>(n % tileCols) * tileStep, static_cast<f32>(n / tileCols) * tileStep);
    }
    vec2 tilesSize() const {
        return {static_cast<f32>(tileCols) * tileStep, static_cast<f32>(tileRows) * tileStep};
    }

    vec2 chestSlotLo(u32 r, u32 c) const {
        return chestLo + vec2(static_cast<f32>(c) * (slot + gap), static_cast<f32>(r) * (slot + gap));
    }

    vec2 armorSlotLo(u32 r) const { return armorLo + vec2(0.0f, static_cast<f32>(r) * (slot + gap) + (r == 3 ? 4.0f * u : 0.0f)); }

    vec2 gridSlotLo(u32 r, u32 c) const {
        return gridLo + vec2(static_cast<f32>(c) * (slot + gap), static_cast<f32>(r) * (slot + gap) + (r == 3 ? 4.0f * u : 0.0f));
    }
    // Furnace pane (in place of the recipe list): input over flame over fuel
    // on the left, the arrow, then the output.
    vec2 furnaceSlotLo(u32 i) const {
        const f32 x = listLo.x + std::floor(listW * 0.22f), top = listLo.y + 8.0f * u;
        const f32 fuelY = top + slot + 16.0f * u;
        if (i == items::kFurnaceInput)
            return {x, top};
        if (i == items::kFurnaceFuel)
            return {x, fuelY};
        return {listLo.x + std::floor(listW * 0.68f), std::floor((top + fuelY) * 0.5f)};
    }
    // Brewing stand pane: fuel and ingredient on top, the three bottles below.
    vec2 brewingSlotLo(u32 i) const {
        const f32 centre = listLo.x + std::floor(listW * 0.5f - slot * 0.5f), top = listLo.y + 8.0f * u;
        if (i == items::kBrewFuel)
            return {listLo.x + std::floor(listW * 0.1f), top};
        if (i == items::kBrewIngredient)
            return {centre, top};
        const f32 y = top + slot + 22.0f * u;
        if (i == 0)
            return {centre - slot - 6.0f * u, y};
        if (i == 1)
            return {centre, y + 4.0f * u};
        return {centre + slot + 6.0f * u, y};
    }
    // The offhand (shield) slot, under the armour column.
    vec2 offhandSlotLo() const { return armorLo + vec2(0.0f, gridH + pad); }
    // Station panes. Enchanting table: the item over the azurite on the left,
    // the three offers to the right. Anvil, grindstone, smithing table: left
    // + right -> output in a row.
    vec2 paneSlotLo(net::ContainerKind kind, u32 i) const {
        using K = net::ContainerKind;
        const f32 top = listLo.y + 8.0f * u;
        if (kind == K::BrewingStand)
            return brewingSlotLo(i);
        if (kind == K::EnchantingTable)
            return {listLo.x + 4.0f * u, top + static_cast<f32>(i) * (slot + 8.0f * u)};
        if (kind == K::Anvil || kind == K::Grindstone || kind == K::SmithingTable) {
            constexpr f32 kX[3] = {0.04f, 0.34f, 0.72f};
            return {listLo.x + std::floor(listW * kX[std::min(i, 2u)]), top + 8.0f * u};
        }
        return furnaceSlotLo(i);
    }
    vec2 offerLo(u32 k) const {
        return listLo + vec2(slot + 10.0f * u, 6.0f * u + static_cast<f32>(k) * (offerSize().y + 3.0f * u));
    }
    vec2 offerSize() const { return {listW - slot - 12.0f * u, 18.0f * u}; }
};

u32 paneSlotCount(net::ContainerKind kind) {
    using K = net::ContainerKind;
    switch (kind) {
    case K::Furnace: return items::kFurnaceSlots;
    case K::BrewingStand: return items::kBrewSlots;
    case K::EnchantingTable: return items::kEnchantTableSlots;
    case K::Anvil:
    case K::Grindstone:
    case K::SmithingTable: return items::kStationSlots;
    default: return 0;
    }
}

bool isPaneKind(net::ContainerKind kind) { return paneSlotCount(kind) > 0; }

const char* paneTitle(net::ContainerKind kind) {
    using K = net::ContainerKind;
    switch (kind) {
    case K::Furnace: return "Furnace";
    case K::BrewingStand: return "Brewing stand";
    case K::EnchantingTable: return "Enchanting table";
    case K::Anvil: return "Anvil";
    case K::Grindstone: return "Grindstone";
    case K::SmithingTable: return "Smithing table";
    default: return "Crafting";
    }
}

// Enchantments on a slot from the server, as text ("Keen III, Sturdy I").
std::string enchantText(const net::SlotState& s) {
    std::string t;
    for (u32 k = 0; k + 1 < s.enchants.size(); k += 2) {
        if (s.enchants[k] == 0)
            continue;
        if (!t.empty())
            t += ", ";
        t += items::enchantLabel({s.enchants[k], s.enchants[k + 1]});
    }
    return t;
}
bool enchanted(const net::SlotState& s) { return s.enchants[0] != 0; }

Layout layoutFor(uvec2 fb, const render::Viewport& v, u32 chestRows = 0, bool book = false) {
    Layout L{};
    L.chestRows = chestRows;
    L.book = book && chestRows == 0;
    L.vpLo = vec2(std::floor(v.x * static_cast<f32>(fb.x)), std::floor(v.y * static_cast<f32>(fb.y)));
    L.vpSize = vec2(std::floor(v.width * static_cast<f32>(fb.x)), std::floor(v.height * static_cast<f32>(fb.y)));
    L.u = static_cast<f32>(InventoryUi::scaleFor(uvec2(L.vpSize)));
    const f32 u = L.u;
    L.slot = 20.0f * u;
    L.gap = 2.0f * u;
    L.barW = static_cast<f32>(kHotbar) * L.slot + static_cast<f32>(kHotbar - 1) * L.gap;
    L.barLo = vec2(L.vpLo.x + std::floor((L.vpSize.x - L.barW) * 0.5f), L.vpLo.y + L.vpSize.y - L.slot - 4.0f * u);
    L.gridW = L.barW;
    L.gridH = static_cast<f32>(kRows) * L.slot + static_cast<f32>(kRows - 1) * L.gap + 4.0f * u;
    L.listW = 168.0f * u;
    L.rowH = 12.0f * u;
    L.pad = 6.0f * u;
    L.titleH = 12.0f * u;
    L.hintScale = std::max(1.0f, std::floor(u * 0.5f));
    L.panelW = L.pad + L.slot + L.pad + L.gridW + L.pad + L.listW + L.pad;
    // A chest's grid sits above the inventory grid, with its own title.
    const f32 chestH = chestRows > 0 ? static_cast<f32>(chestRows) * L.slot +
                                           static_cast<f32>(chestRows - 1) * L.gap + L.pad + L.titleH
                                     : 0.0f;
    L.panelH = L.pad + L.titleH + chestH + L.gridH + L.pad + 2.0f * L.rowH + 10.0f * L.hintScale + L.pad +
               (L.book ? 18.0f * u : 0.0f);
    L.panelLo = L.vpLo + glm::floor((L.vpSize - vec2(L.panelW, L.panelH)) * 0.5f);
    L.chestLo = L.panelLo + vec2(L.pad + L.slot + L.pad, L.pad + L.titleH);
    L.armorLo = L.panelLo + vec2(L.pad, L.pad + L.titleH + chestH);
    L.gridLo = L.armorLo + vec2(L.slot + L.pad, 0.0f);
    L.listLo = L.gridLo + vec2(L.gridW + L.pad, 0.0f);
    L.visible = std::max(1u, static_cast<u32>(L.gridH / L.rowH));
    if (L.book) {
        L.bookLo = vec2(L.listLo.x, L.panelLo.y + L.pad);
        L.tabW = 17.0f * u;
        L.tabH = 16.0f * u;
        L.tabStep = 19.0f * u;
        L.toggleSize = vec2(48.0f * u, 12.0f * u);
        L.searchLo = L.bookLo + vec2(0.0f, L.tabH + 2.0f * u);
        L.searchSize = vec2(L.listW - L.toggleSize.x - 2.0f * u, 12.0f * u);
        L.toggleLo = vec2(L.listLo.x + L.listW - L.toggleSize.x, L.searchLo.y);
        L.tile = 18.0f * u;
        L.tileStep = 20.0f * u;
        L.tileCols = kBookCols;
        L.tileRows = kBookRows;
        L.tilesLo = L.searchLo + vec2(0.0f, L.searchSize.y + 3.0f * u);
        L.detailsLo = L.tilesLo + vec2(0.0f, L.tilesSize().y + 2.0f * u);
    }
    return L;
}

bool inside(vec2 p, vec2 lo, vec2 size) {
    return p.x >= lo.x && p.y >= lo.y && p.x < lo.x + size.x && p.y < lo.y + size.y;
}

u32 gridSlot(u32 r, u32 c) { return r < 3 ? 9 + r * 9 + c : c; }

} // namespace

// ---- InventoryAccess over the client ----------------------------------------

const net::InventorySnapshot* ClientInventoryAccess::inventory(u32 local) const { return m_client.inventory(local); }
u32 ClientInventoryAccess::selectedSlot(u32 local) const { return m_client.selectedSlot(local); }
void ClientInventoryAccess::requestCraft(u32 local, items::RecipeId recipe, u8 times) {
    m_client.requestCraft(local, recipe, times);
}
void ClientInventoryAccess::requestMoveSlot(u32 local, u8 from, u8 to, u8 count) {
    m_client.requestMoveSlot(local, from, to, count);
}
void ClientInventoryAccess::requestDrop(u32 local, u8 slot, u8 count) { m_client.requestDrop(local, slot, count); }
const net::ContainerSnapshot* ClientInventoryAccess::container(u32 local) const { return m_client.container(local); }
void ClientInventoryAccess::requestCloseContainer(u32 local) { m_client.requestCloseContainer(local); }
void ClientInventoryAccess::requestEnchant(u32 local, u8 offer) { m_client.requestEnchant(local, offer); }
void ClientInventoryAccess::requestTrade(u32 local, u16 offer, u8 times) { m_client.requestTrade(local, offer, times); }
bool ClientInventoryAccess::stationNear(u32 local, world::BlockId station) const {
    return m_client.stationNear(local, station);
}
std::optional<world::BlockId> ClientInventoryAccess::takeStationUse(u32 local) { return m_client.takeStationUse(local); }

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

namespace {

// Items that are not blocks have a painted icon layer, and so do items that
// plant a block of another name (wheat seeds plant wheat_crop).
bool hasIconLayer(const world::BlockRegistry& registry, std::span<const std::string> base, const items::ItemDesc& d) {
    const bool ownLook = d.block == world::kInvalidBlock || d.block >= registry.size() || registry.info(d.block).name != d.name;
    return ownLook && std::find(base.begin(), base.end(), d.name) == base.end();
}

} // namespace

std::vector<std::string> textureLayerNames(const world::BlockRegistry& registry, const items::Content* content) {
    const auto base = registry.textureNames();
    std::vector<std::string> names(base.begin(), base.end());
    if (!content)
        return names;
    for (usize id = 1; id < content->items.size(); ++id)
        if (const items::ItemDesc& d = content->items.info(static_cast<items::ItemId>(id)); hasIconLayer(registry, base, d))
            names.push_back(d.name);
    return names;
}

i32 itemIconLayer(const world::BlockRegistry& registry, const items::Content& content, items::ItemId item) {
    if (!content.items.valid(item))
        return -1;
    const auto base = registry.textureNames();
    if (!hasIconLayer(registry, base, content.items.info(item)) && content.items.info(item).block != world::kInvalidBlock)
        return -1;
    if (const auto it = std::find(base.begin(), base.end(), content.items.info(item).name); it != base.end())
        return static_cast<i32>(it - base.begin());
    i32 layer = static_cast<i32>(base.size());
    for (usize id = 1; id < content.items.size(); ++id) {
        if (id == item)
            return layer;
        if (hasIconLayer(registry, base, content.items.info(static_cast<items::ItemId>(id))))
            ++layer;
    }
    return -1;
}

namespace {

// Props whose texture is a picture with see-through texels around it (a
// torch, a hanging lantern): wrapped round a cube they fall apart into
// floating bits, so their icon is the picture itself.
bool flatPropIcon(std::string_view name) {
    static constexpr std::string_view kFlat[] = {"torch", "lantern", "soul_lantern", "copper_lantern", "bell"};
    return std::find(std::begin(kFlat), std::end(kFlat), name) != std::end(kFlat);
}

// A box inside the unit block, drawn as three faces of an isometric view.
struct IconBox {
    vec3 lo, hi;
};

std::vector<IconBox> blockIconBoxes(const world::BlockInfo& info) {
    using S = world::BlockShape;
    switch (info.shape) {
    case S::Slab: return {{vec3(0.0f), vec3(1.0f, 0.5f, 1.0f)}};
    // The step at the back (the item variant ascends north), like the world.
    case S::Stairs: return {{vec3(0.0f), vec3(1.0f, 0.5f, 1.0f)}, {vec3(0.0f, 0.5f, 0.0f), vec3(1.0f, 1.0f, 0.5f)}};
    case S::Fence:
        return {{vec3(0.0625f, 0.0f, 0.375f), vec3(0.3125f, 1.0f, 0.625f)},
                {vec3(0.3125f, 0.75f, 0.4375f), vec3(0.6875f, 0.9375f, 0.5625f)},
                {vec3(0.3125f, 0.375f, 0.4375f), vec3(0.6875f, 0.5625f, 0.5625f)},
                {vec3(0.6875f, 0.0f, 0.375f), vec3(0.9375f, 1.0f, 0.625f)}};
    case S::Sign:
        return {{vec3(0.4375f, 0.0f, 0.4375f), vec3(0.5625f, 0.5f, 0.5625f)},
                {vec3(0.0f, 0.4375f, 0.4375f), vec3(1.0f, 0.9375f, 0.5625f)}};
    case S::Carpet: return {{vec3(0.0f), vec3(1.0f, 0.125f, 1.0f)}};
    // Circuit blocks (docs/circuits.md) show their own shape; a wire as a cross.
    case S::Wire:
    case S::Lever:
    case S::Button:
    case S::Plate:
    case S::LogicAnd:
    case S::LogicOr:
    case S::LogicNot:
    case S::PistonBase:
    case S::PistonHead:
    case S::Hopper: {
        const world::ShapeBoxes sb = world::shapeBoxes(info, info.shape == S::Wire ? u8{15} : u8{0});
        std::vector<IconBox> out;
        for (u32 i = 0; i < sb.count; ++i)
            out.push_back({sb.boxes[i].min, sb.boxes[i].max});
        return out;
    }
    default: return {{vec3(0.0f), vec3(1.0f)}};
    }
}

void appendBlockIcon(std::vector<UiQuad>& out, const world::BlockRegistry& registry, world::BlockId block, vec2 c,
                     f32 size, f32 alpha) {
    const world::BlockShape shape = registry.shape(block);
    // Plants (saplings, flowers), wall panels (ladders, paintings, wall
    // signs) and hanging props show their picture flat, the way it reads in
    // the world.
    const bool flat = shape == world::BlockShape::Cross || shape == world::BlockShape::Ladder ||
                      shape == world::BlockShape::WallSign || flatPropIcon(registry.info(block).name);
    if (flat) {
        const vec2 lo = c - vec2(size * 0.5f), hi = c + vec2(size * 0.5f);
        const u32 layer = registry.texture(block, world::Face::PosZ);
        UiQuad q = rect(lo, hi, withAlpha(shade(iconTint(registry, layer), 1.0f), alpha));
        q.texture = render::UiTexture::Block;
        q.layer = layer;
        out.push_back(q);
        return;
    }
    // Isometric view from above the south-east corner: block point (x, y, z)
    // lands at c + ((x - z) w, (x + z - 2y) q4); the top, south (left) and
    // east (right) faces show. Shapes are boxes drawn back to front.
    const f32 w = size * 0.4330127f, q4 = size * 0.25f;
    auto P = [&](f32 x, f32 y, f32 z) { return c + vec2((x - z) * w, (x + z - 2.0f * y) * q4); };
    for (const IconBox& b : blockIconBoxes(registry.info(block))) {
        const vec3 l = b.lo, h = b.hi;
        struct FaceQuad {
            world::Face face;
            std::array<vec2, 4> p, uv;
            f32 light;
        };
        const FaceQuad faces[] = {
            {world::Face::PosY,
             {P(l.x, h.y, l.z), P(h.x, h.y, l.z), P(h.x, h.y, h.z), P(l.x, h.y, h.z)},
             {vec2(l.x, l.z), vec2(h.x, l.z), vec2(h.x, h.z), vec2(l.x, h.z)},
             1.0f},
            {world::Face::PosZ,
             {P(l.x, h.y, h.z), P(h.x, h.y, h.z), P(h.x, l.y, h.z), P(l.x, l.y, h.z)},
             {vec2(l.x, 1.0f - h.y), vec2(h.x, 1.0f - h.y), vec2(h.x, 1.0f - l.y), vec2(l.x, 1.0f - l.y)},
             0.78f},
            {world::Face::PosX,
             {P(h.x, h.y, h.z), P(h.x, h.y, l.z), P(h.x, l.y, l.z), P(h.x, l.y, h.z)},
             {vec2(1.0f - h.z, 1.0f - h.y), vec2(1.0f - l.z, 1.0f - h.y), vec2(1.0f - l.z, 1.0f - l.y),
              vec2(1.0f - h.z, 1.0f - l.y)},
             0.6f},
        };
        for (const FaceQuad& f : faces) {
            UiQuad q;
            q.pos = f.p;
            q.uv = f.uv;
            q.texture = render::UiTexture::Block;
            q.layer = registry.texture(block, f.face);
            q.color = withAlpha(shade(iconTint(registry, q.layer), f.light), alpha);
            out.push_back(q);
        }
    }
}

} // namespace

void appendItemIcon(std::vector<UiQuad>& out, const items::Content& content, const world::BlockRegistry& registry,
                    items::ItemId item, vec2 c, f32 size, f32 alpha) {
    if (!content.items.valid(item))
        return;
    const items::ItemDesc& d = content.items.info(item);
    const i32 icon = itemIconLayer(registry, content, item);
    if (icon < 0 && d.block != world::kInvalidBlock && d.block < registry.size()) {
        appendBlockIcon(out, registry, d.block, c, size, alpha);
        return;
    }
    // Not a block (or seeds): its painted icon (a cutout filling the slot), else a tile with its initial.
    const i32 layer = icon;
    if (layer >= 0) {
        const vec2 lo = c - vec2(size * 0.5f), hi = c + vec2(size * 0.5f);
        UiQuad q = rect(lo, hi, withAlpha(rgba(255, 255, 255), alpha));
        q.texture = render::UiTexture::Block;
        q.layer = static_cast<u32>(layer);
        out.push_back(q);
        return;
    }
    const vec2 lo = c - vec2(size * 0.4f), hi = c + vec2(size * 0.4f);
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
    c.recipe = p.trader || p.recipeRow >= p.book.size() ? static_cast<items::RecipeId>(p.recipeRow)
                                                        : p.book[p.recipeRow].recipe;
    c.heldSlot = p.heldSlot;
    c.heldCount = p.heldCount;
    return c;
}

net::SlotState InventoryUi::stackAt(u32 local, u32 slot) const {
    if (slot >= net::kContainerSlotBase) {
        const net::ContainerSnapshot* c = m_access.container(local);
        const u32 i = slot - net::kContainerSlotBase;
        return c && i < c->slots.size() ? c->slots[i] : net::SlotState{};
    }
    const net::InventorySnapshot* inv = m_access.inventory(local);
    return inv && slot < inv->slots.size() ? inv->slots[slot] : net::SlotState{};
}

vec2 InventoryUi::slotCentre(u32 local, u32 slot) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size())
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], m_players[local].chestRows, bookShown(m_players[local]));
    if (slot >= net::kContainerSlotBase && L.chestRows > 0) {
        const u32 i = slot - net::kContainerSlotBase;
        if (i >= L.chestRows * kHotbar)
            return vec2(-1.0f);
        return L.chestSlotLo(i / kHotbar, i % kHotbar) + vec2(L.slot * 0.5f);
    }
    const net::ContainerKind kind = m_players[local].furnace ? m_players[local].pane : net::ContainerKind::Furnace;
    if (slot >= net::kContainerSlotBase && slot < net::kContainerSlotBase + paneSlotCount(kind))
        return L.paneSlotLo(kind, slot - net::kContainerSlotBase) + vec2(L.slot * 0.5f);
    if (slot >= items::kTotalSlots)
        return vec2(-1.0f);
    if (slot == items::kOffhandSlot)
        return L.offhandSlotLo() + vec2(L.slot * 0.5f);
    if (items::isArmorSlot(slot))
        return L.armorSlotLo(slot - items::kFirstArmorSlot) + vec2(L.slot * 0.5f);
    const u32 r = slot < kHotbar ? 3 : (slot - kHotbar) / kHotbar, c = slot % kHotbar;
    return L.gridSlotLo(r, c) + vec2(L.slot * 0.5f);
}

vec2 InventoryUi::offerCentre(u32 local, u32 offer) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size())
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], m_players[local].chestRows, bookShown(m_players[local]));
    return L.offerLo(offer) + L.offerSize() * 0.5f;
}

vec2 InventoryUi::recipeRowCentre(u32 local, u32 visibleRow) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size())
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], m_players[local].chestRows, bookShown(m_players[local]));
    return L.listLo + vec2(L.listW * 0.5f, (static_cast<f32>(visibleRow) + 0.5f) * L.rowH);
}

vec2 InventoryUi::recipeTileCentre(u32 local, u32 visibleTile) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size() || !bookShown(m_players[local]))
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], 0, true);
    return L.tileLo(visibleTile) + vec2(L.tile * 0.5f);
}

vec2 InventoryUi::recipeTabCentre(u32 local, RecipeTab tab) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size() || !bookShown(m_players[local]))
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], 0, true);
    return L.tabLo(static_cast<u32>(tab)) + vec2(L.tabW, L.tabH) * 0.5f;
}

vec2 InventoryUi::searchBoxCentre(u32 local) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size() || !bookShown(m_players[local]))
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], 0, true);
    return L.searchLo + L.searchSize * 0.5f;
}

vec2 InventoryUi::craftableToggleCentre(u32 local) const {
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (local >= vps.size() || !bookShown(m_players[local]))
        return vec2(-1.0f);
    const Layout L = layoutFor(m_framebuffer, vps[local], 0, true);
    return L.toggleLo + L.toggleSize * 0.5f;
}

bool InventoryUi::keyboardTyping() const {
    return std::any_of(m_players.begin(), m_players.end(), [](const PlayerUi& p) { return p.open && p.searchFocus; });
}

u32 InventoryUi::listRowsFor(u32 local, const PlayerUi& p) const {
    if (p.furnace || p.chestRows > 0)
        return 0;
    if (p.trader) {
        const net::ContainerSnapshot* c = m_access.container(local);
        return c && c->kind == net::ContainerKind::Trader ? static_cast<u32>(c->offers.size()) : 0u;
    }
    return static_cast<u32>(p.book.size());
}

// Rebuilds what the recipe book shows, keeping the chosen entry chosen.
void InventoryUi::refreshBook(u32 local, PlayerUi& p) {
    if (!bookShown(p)) {
        p.book.clear();
        return;
    }
    const items::Inventory inv = toInventory(m_access.inventory(local));
    RecipeBookQuery q;
    q.tab = p.tab;
    q.craftableOnly = p.craftableOnly;
    q.search = p.search;
    q.station = p.station;
    p.book = buildRecipeBook(m_content, inv, q, [&](world::BlockId b) { return m_access.stationNear(local, b); });
    if (p.bookItem != items::kNoItem) {
        for (u32 i = 0; i < p.book.size(); ++i)
            if (p.book[i].output == p.bookItem) {
                p.recipeRow = i;
                break;
            }
    }
    p.listRows = static_cast<u32>(p.book.size());
    p.recipeRow = p.book.empty() ? 0u : std::min(p.recipeRow, static_cast<u32>(p.book.size()) - 1);
    p.bookItem = p.book.empty() ? items::kNoItem : p.book[p.recipeRow].output;
}

void InventoryUi::craftEntry(u32 local, const PlayerUi& p, bool all) {
    if (p.recipeRow >= p.book.size())
        return;
    const RecipeEntry& e = p.book[p.recipeRow];
    if (e.state != RecipeState::Ready)
        return; // the details under the grid say what is missing
    m_access.requestCraft(local, e.recipe, all ? 64 : 1);
}

void InventoryUi::useRow(u32 local, const PlayerUi& p, bool all) {
    if (p.recipeRow >= p.listRows)
        return;
    if (p.trader)
        m_access.requestTrade(local, static_cast<u16>(p.recipeRow), all ? 64 : 1);
    else
        craftEntry(local, p, all);
}

void InventoryUi::navigate(PlayerUi& p, ivec2 d) {
    const u32 recipes = p.listRows;
    if (p.chestRows > 0) {
        // Chest grid above the inventory: up from the top backpack row goes
        // in, down from its bottom row comes back out.
        if (p.inChest) {
            if (d.y > 0 && p.chestRow + 1 >= p.chestRows) {
                p.inChest = false;
                p.row = 0;
            } else if (d.y != 0) {
                p.chestRow = static_cast<u32>(std::clamp(static_cast<i32>(p.chestRow) + d.y, 0,
                                                         static_cast<i32>(p.chestRows) - 1));
            }
            p.col = static_cast<u32>(std::clamp(static_cast<i32>(p.col) + d.x, 0, static_cast<i32>(kHotbar) - 1));
            return;
        }
        if (!p.inArmor && !p.inRecipes && d.y < 0 && p.row == 0) {
            p.inChest = true;
            p.chestRow = p.chestRows - 1;
            return;
        }
    }
    if (p.furnace && p.pane == net::ContainerKind::BrewingStand) {
        if (!p.inRecipes) {
            if (d.x > 0 && p.col == kHotbar - 1 && !p.inArmor) {
                p.inRecipes = true;
                p.furnaceSlot = items::kBrewIngredient;
                return;
            }
        } else {
            // Top row: fuel, ingredient. Bottom row: the three bottles.
            const u32 at = p.furnaceSlot;
            const bool top = at == items::kBrewFuel || at == items::kBrewIngredient;
            if (d.y != 0)
                p.furnaceSlot = top ? (at == items::kBrewFuel ? 0u : 1u) : (at == 0 ? items::kBrewFuel : items::kBrewIngredient);
            else if (d.x < 0 && (at == items::kBrewFuel || at == 0)) {
                p.inRecipes = false;
                p.col = kHotbar - 1;
            } else if (d.x < 0)
                p.furnaceSlot = top ? items::kBrewFuel : at - 1;
            else if (d.x > 0)
                p.furnaceSlot = top ? items::kBrewIngredient : std::min(at + 1, 2u);
            return;
        }
    } else if (p.furnace && p.pane != net::ContainerKind::Furnace) {
        if (!p.inRecipes) {
            if (d.x > 0 && p.col == kHotbar - 1 && !p.inArmor) {
                p.inRecipes = true;
                p.furnaceSlot = 0;
                return;
            }
        } else if (p.pane == net::ContainerKind::EnchantingTable) {
            // Column of two slots, column of three offers (2..4).
            const bool offer = p.furnaceSlot >= 2;
            if (d.x < 0 && offer)
                p.furnaceSlot = 0;
            else if (d.x < 0) {
                p.inRecipes = false;
                p.col = kHotbar - 1;
            } else if (d.x > 0 && !offer)
                p.furnaceSlot = 2;
            else if (d.y != 0 && offer)
                p.furnaceSlot = 2 + static_cast<u32>((static_cast<i32>(p.furnaceSlot) - 2 + d.y + 3) % 3);
            else if (d.y != 0)
                p.furnaceSlot = 1 - p.furnaceSlot;
            return;
        } else {
            if (d.x < 0 && p.furnaceSlot == 0) {
                p.inRecipes = false;
                p.col = kHotbar - 1;
            } else if (d.x != 0)
                p.furnaceSlot = static_cast<u32>(std::clamp(static_cast<i32>(p.furnaceSlot) + d.x, 0, 2));
            return;
        }
    }
    if (p.furnace) {
        if (!p.inRecipes) {
            if (d.x > 0 && p.col == kHotbar - 1 && !p.inArmor) {
                p.inRecipes = true;
                p.furnaceSlot = items::kFurnaceInput;
                return;
            }
        } else {
            if (d.x < 0 && p.furnaceSlot == items::kFurnaceOutput)
                p.furnaceSlot = items::kFurnaceInput;
            else if (d.x < 0) {
                p.inRecipes = false;
                p.col = kHotbar - 1;
            } else if (d.x > 0)
                p.furnaceSlot = items::kFurnaceOutput;
            else if (d.y != 0)
                p.furnaceSlot = p.furnaceSlot == items::kFurnaceInput ? items::kFurnaceFuel : items::kFurnaceInput;
            return;
        }
    }
    if (p.inRecipes && bookShown(p)) {
        // Recipe book grid: left from the first column goes back to the inventory.
        const u32 col = p.recipeRow % kBookCols;
        if (d.x < 0 && col == 0) {
            p.inRecipes = false;
            p.col = kHotbar - 1;
        } else if (recipes > 0) {
            i32 next = static_cast<i32>(p.recipeRow) + d.x + d.y * static_cast<i32>(kBookCols);
            if (d.x > 0 && col + 1 == kBookCols)
                next = static_cast<i32>(p.recipeRow);
            if (next >= static_cast<i32>(recipes) && d.y > 0 &&
                p.recipeRow / kBookCols < (recipes - 1) / kBookCols)
                next = static_cast<i32>(recipes) - 1; // down onto a short last row
            if (next >= 0 && next < static_cast<i32>(recipes))
                p.recipeRow = static_cast<u32>(next);
            p.bookItem = p.book[p.recipeRow].output;
        }
        return;
    }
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
    if (p.inArmor) { // head, chest, legs, feet, then the offhand below
        constexpr i32 kColumn = static_cast<i32>(items::kArmorSlots) + 1;
        if (d.x > 0) {
            p.inArmor = false;
            p.col = 0;
            p.row = std::min(p.row, kRows - 1);
            return;
        }
        p.row = static_cast<u32>((static_cast<i32>(p.row) + d.y + kColumn) % kColumn);
        return;
    }
    if (d.x < 0 && p.col == 0) {
        p.inArmor = true;
        return;
    }
    if (d.x > 0 && p.col == kHotbar - 1 && (recipes > 0 || bookShown(p))) {
        p.inRecipes = true;
        return;
    }
    p.col = static_cast<u32>(std::clamp(static_cast<i32>(p.col) + d.x, 0, static_cast<i32>(kHotbar) - 1));
    p.row = static_cast<u32>((static_cast<i32>(p.row) + d.y + static_cast<i32>(kRows)) % static_cast<i32>(kRows));
}

// Controller scheme, on the slot or recipe under the selection frame.
void InventoryUi::padInput(u32 local, PlayerUi& p, const platform::InputSnapshot& in) {
    const net::InventorySnapshot* inv = m_access.inventory(local);
    const bool keyboard = in.device == platform::DeviceKind::KeyboardMouse;
    // Bumpers switch between the inventory grid and the recipe list.
    if (p.chestRows > 0) { // RB: into the chest, LB: back to the inventory
        if (in.wasPressed(Action::NextItem)) {
            p.inChest = true;
            p.inArmor = false;
            p.chestRow = std::min(p.chestRow, p.chestRows - 1);
        }
        if (in.wasPressed(Action::PrevItem))
            p.inChest = false;
    } else if (in.wasPressed(Action::NextItem) && (p.furnace || p.listRows > 0 || bookShown(p))) {
        p.inRecipes = true;
    }
    if (in.wasPressed(Action::PrevItem))
        p.inRecipes = false;
    const bool a = in.wasPressed(Action::Jump), x = in.wasPressed(Action::PickBlock);
    const bool y = !keyboard && in.wasPressed(Action::Inventory);
    if (p.inRecipes && bookShown(p)) {
        // Recipe book: A crafts one, Y as many as possible, X the craftable
        // filter, the triggers switch tabs.
        if (a || y)
            craftEntry(local, p, y);
        if (x) {
            p.craftableOnly = !p.craftableOnly;
            refreshBook(local, p);
        }
        const i32 step = (in.wasPressed(Action::Place) ? 1 : 0) - (in.wasPressed(Action::Break) ? 1 : 0);
        if (step != 0) {
            p.tab = static_cast<RecipeTab>((static_cast<i32>(p.tab) + step + static_cast<i32>(kRecipeTabs)) %
                                           static_cast<i32>(kRecipeTabs));
            p.recipeRow = 0;
            p.recipeScroll = 0;
            p.bookItem = items::kNoItem;
            refreshBook(local, p);
        }
        return;
    }
    if (p.inRecipes && !p.furnace && p.chestRows == 0) {
        if (a || x || y)
            useRow(local, p, y);
        return;
    }
    if (p.inRecipes && p.furnace && onOffer(p)) {
        if (a || y)
            m_access.requestEnchant(local, static_cast<u8>(p.furnaceSlot - 2));
        return;
    }
    const u32 slot = slotUnderCursor(p);
    if (a || x)
        clickSlot(local, p, slot, a, false);
    else if (y && p.heldSlot < 0)
        quickMove(local, slot);
    // Triggers throw: left one, right the whole stack (held, or under the frame).
    const bool one = in.wasPressed(Action::Break), all = in.wasPressed(Action::Place);
    if (one || all) {
        if (p.heldSlot >= 0) {
            const u32 n = all ? p.heldCount : 1u;
            m_access.requestDrop(local, static_cast<u8>(p.heldSlot), static_cast<u8>(n));
            takeHeld(p, n);
        } else if (const net::SlotState s = stackAt(local, slot); inv && s.count > 0) {
            m_access.requestDrop(local, static_cast<u8>(slot), static_cast<u8>(all ? s.count : 1u));
        }
    }
}

void InventoryUi::takeHeld(PlayerUi& p, u32 n) {
    p.heldCount -= std::min(n, p.heldCount);
    p.heldGrace = 0.5f;
    if (p.heldCount == 0)
        p.heldSlot = -1;
}

// Shift-click: hotbar <-> backpack, topping up matching stacks first. With a
// furnace open: inventory -> furnace input (if it smelts) or fuel slot, and
// furnace -> inventory.
void InventoryUi::quickMove(u32 local, u32 slot) {
    const net::InventorySnapshot* inv = m_access.inventory(local);
    const net::SlotState s = stackAt(local, slot);
    if (!inv || s.count == 0)
        return;
    const bool furnace = m_players[local].furnace && m_access.container(local);
    const net::ContainerKind pane = m_players[local].pane;
    if (furnace && pane != net::ContainerKind::Furnace && slot < net::kContainerSlotBase) {
        // Table: azurite to its slot, anything else onto the table (one).
        // Stations: the left slot, else the right one.
        u32 target = ~0u;
        if (pane == net::ContainerKind::EnchantingTable) {
            const bool fuel = s.item == m_content.enchantFuel;
            target = fuel ? items::kEnchantFuelSlot : items::kEnchantItemSlot;
            const net::SlotState t = stackAt(local, net::kContainerSlotBase + target);
            if (fuel && t.count > 0 && t.item == s.item) {
                const u32 max = m_content.items.maxStack(s.item);
                if (t.count < max)
                    m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + target),
                                             static_cast<u8>(std::min<u32>(s.count, max - t.count)));
                return;
            }
            if (t.count > 0)
                return;
            m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + target),
                                     fuel ? 0 : 1);
            return;
        }
        for (u32 i = items::kStationLeft; i <= items::kStationRight && target == ~0u; ++i)
            if (stackAt(local, net::kContainerSlotBase + i).count == 0)
                target = i;
        if (target != ~0u)
            m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + target), 0);
        return;
    }
    const net::ContainerSnapshot* chest = m_players[local].chestRows > 0 ? m_access.container(local) : nullptr;
    if (chest && slot < net::kContainerSlotBase) {
        // Into the chest: top up matching stacks first, then the first empty slot.
        const u32 max = m_content.items.maxStack(s.item);
        u32 left = s.count;
        if (s.instance == 0)
            for (u32 i = 0; i < chest->slots.size() && left > 0; ++i) {
                const net::SlotState& t = chest->slots[i];
                if (t.count > 0 && t.item == s.item && t.instance == 0 && t.count < max) {
                    const u32 n = std::min(left, max - t.count);
                    m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + i),
                                             static_cast<u8>(n));
                    left -= n;
                }
            }
        if (left == 0)
            return;
        for (u32 i = 0; i < chest->slots.size(); ++i)
            if (chest->slots[i].count == 0) {
                m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + i), 0);
                return;
            }
        return;
    }
    if (furnace && slot < net::kContainerSlotBase && m_players[local].pane == net::ContainerKind::BrewingStand) {
        // Fuel, then the ingredient, then the first empty bottle slot.
        const items::ItemStack st{s.item, s.count, s.instance, s.wear};
        u32 target = ~0u;
        for (u32 i : {items::kBrewFuel, items::kBrewIngredient, 0u, 1u, 2u}) {
            const net::SlotState t = stackAt(local, net::kContainerSlotBase + i);
            const bool bottle = i < items::kBrewBottles;
            if (items::brewingAccepts(m_content, i, st) &&
                (t.count == 0 || (!bottle && t.item == s.item && t.count < m_content.items.maxStack(s.item)))) {
                target = i;
                break;
            }
        }
        if (target == ~0u)
            return;
        const net::SlotState t = stackAt(local, net::kContainerSlotBase + target);
        const u32 max = target < items::kBrewBottles ? 1u : m_content.items.maxStack(s.item);
        m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(net::kContainerSlotBase + target),
                                 static_cast<u8>(std::min<u32>(s.count, max - std::min<u32>(t.count, max))));
        return;
    }
    if (furnace && slot < net::kContainerSlotBase) {
        const items::ItemStack st{s.item, s.count, s.instance, s.wear};
        u32 target = ~0u;
        if (items::smeltingRecipeFor(m_content, {s.item, 0xFFFF, 0, 0}) != items::kNoRecipe)
            target = items::kFurnaceInput;
        else if (items::furnaceAccepts(m_content, items::kFurnaceFuel, st))
            target = items::kFurnaceFuel;
        if (target == ~0u)
            return;
        const net::SlotState t = stackAt(local, net::kContainerSlotBase + target);
        const u32 max = m_content.items.maxStack(s.item);
        const auto to = static_cast<u8>(net::kContainerSlotBase + target);
        if (t.count == 0)
            m_access.requestMoveSlot(local, static_cast<u8>(slot), to, 0);
        else if (t.item == s.item && s.instance == 0 && t.count < max)
            m_access.requestMoveSlot(local, static_cast<u8>(slot), to, static_cast<u8>(std::min<u32>(s.count, max - t.count)));
        return;
    }
    // Armour and the shield: off into the backpack (else the hotbar), or on when its slot is free.
    if (items::isWornSlot(slot)) {
        for (u32 pass = 0; pass < 2; ++pass)
            for (u32 i = pass == 0 ? kHotbar : 0; i < (pass == 0 ? items::kInventorySlots : kHotbar); ++i)
                if (i < inv->slots.size() && inv->slots[i].count == 0) {
                    m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(i), 0);
                    return;
                }
        return;
    }
    if (m_content.items.valid(s.item)) {
        const items::ItemDesc& d = m_content.items.info(s.item);
        const u32 wear = d.isShield() ? items::kOffhandSlot : items::armorSlot(d.armor.slot);
        if (wear < inv->slots.size() && inv->slots[wear].count == 0) {
            m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(wear), 0);
            return;
        }
    }
    const u32 lo = slot >= net::kContainerSlotBase ? 0 : slot < kHotbar ? kHotbar : 0;
    const u32 hi = slot >= net::kContainerSlotBase ? items::kInventorySlots
                   : slot < kHotbar                ? items::kInventorySlots
                                                   : kHotbar;
    const u32 max = m_content.items.maxStack(s.item);
    u32 left = s.count;
    if (s.instance == 0)
        for (u32 i = lo; i < hi && i < inv->slots.size() && left > 0; ++i) {
            const net::SlotState& t = inv->slots[i];
            if (t.count > 0 && t.item == s.item && t.instance == 0 && t.count < max) {
                const u32 n = std::min(left, max - t.count);
                m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(i), static_cast<u8>(n));
                left -= n;
            }
        }
    if (left == 0)
        return;
    for (u32 i = lo; i < hi && i < inv->slots.size(); ++i)
        if (inv->slots[i].count == 0) {
            m_access.requestMoveSlot(local, static_cast<u8>(slot), static_cast<u8>(i), 0);
            return;
        }
}

void InventoryUi::clickSlot(u32 local, PlayerUi& p, u32 slot, bool left, bool shift) {
    if (slot == ~0u)
        return;
    const auto stackAt = [&](u32 i) { return this->stackAt(local, i); };
    const net::SlotState s = stackAt(slot);
    if (p.heldSlot < 0) {
        if (s.count == 0)
            return;
        if (left && shift) {
            quickMove(local, slot);
            return;
        }
        p.heldSlot = static_cast<i32>(slot);
        p.heldItem = s.item;
        p.heldCount = left ? s.count : (s.count + 1u) / 2u;
        p.heldGrace = 0.0f;
        return;
    }
    const auto from = static_cast<u32>(p.heldSlot);
    if (slot == from) { // back where it came from: all of it, or one
        takeHeld(p, left ? p.heldCount : 1u);
        p.heldGrace = 0.0f;
        return;
    }
    // Furnace slots take only what they accept (nothing goes into the output);
    // armour slots take their own piece only, and a swap must suit both slots.
    const bool brewing = p.pane == net::ContainerKind::BrewingStand;
    const auto accepts = [&](u32 i, items::ItemId item) {
        if (i < net::kContainerSlotBase || item == items::kNoItem || !p.furnace)
            return true;
        const u32 k = i - net::kContainerSlotBase;
        switch (p.pane) {
        case net::ContainerKind::EnchantingTable:
            return k == items::kEnchantFuelSlot ? item == m_content.enchantFuel : k == items::kEnchantItemSlot;
        case net::ContainerKind::Anvil:
        case net::ContainerKind::Grindstone:
        case net::ContainerKind::SmithingTable: return k != items::kStationOutput;
        case net::ContainerKind::BrewingStand: return items::brewingAccepts(m_content, k, {item, 1, 0, 0});
        default: return items::furnaceAccepts(m_content, k, {item, 1, 0, 0});
        }
    };
    if (!accepts(slot, p.heldItem) || !fitsSlot(slot, p.heldItem) ||
        (s.count > 0 && s.item != p.heldItem && !fitsSlot(from, s.item)))
        return;
    const bool bottleSlot = brewing && slot >= net::kContainerSlotBase && slot - net::kContainerSlotBase < items::kBrewBottles;
    const u32 max = bottleSlot ? 1u : m_content.items.maxStack(p.heldItem);
    const bool fits = s.count == 0 || (s.item == p.heldItem && s.instance == 0 && stackAt(from).instance == 0);
    if (fits) {
        const u32 room = max - std::min<u32>(s.count, max);
        const u32 n = std::min(left ? p.heldCount : 1u, room);
        if (n == 0)
            return;
        m_access.requestMoveSlot(local, static_cast<u8>(from), static_cast<u8>(slot), static_cast<u8>(n));
        takeHeld(p, n);
        return;
    }
    // A different item: swap when the whole stack is on the pointer; the
    // pointer then carries what was there (now sitting in `from`).
    if (left && p.heldCount >= stackAt(from).count && accepts(from, s.item)) {
        m_access.requestMoveSlot(local, static_cast<u8>(from), static_cast<u8>(slot), 0);
        p.heldItem = s.item;
        p.heldCount = s.count;
        p.heldGrace = 0.5f;
    }
}

bool InventoryUi::fitsSlot(u32 slot, u16 item) const {
    if (slot == items::kOffhandSlot && item != items::kNoItem) // shields only
        return m_content.items.valid(item) && m_content.items.info(item).isShield();
    if (!items::isArmorSlot(slot) || item == items::kNoItem)
        return true;
    return m_content.items.valid(item) && items::armorSlot(m_content.items.info(item).armor.slot) == slot;
}

// The stack in hand must still be in its slot (once the server has caught
// up with our last request).
void InventoryUi::validateHeld(u32 local, PlayerUi& p, f32 dt) {
    const net::InventorySnapshot* inv = m_access.inventory(local);
    if (p.heldSlot < 0 || !inv)
        return;
    p.heldGrace = std::max(0.0f, p.heldGrace - dt);
    const net::SlotState s = stackAt(local, static_cast<u32>(p.heldSlot));
    if (p.heldGrace > 0.0f)
        return;
    if (s.count == 0 || s.item != p.heldItem) {
        p.heldSlot = -1;
        p.heldCount = 0;
    } else {
        p.heldCount = std::min<u32>(p.heldCount, s.count);
    }
}

void InventoryUi::handleMouse(u32 local, PlayerUi& p, const platform::InputSnapshot& in, f32 dt) {
    const net::InventorySnapshot* inv = m_access.inventory(local);
    const std::vector<render::Viewport> vps = render::splitScreenLayout(static_cast<u32>(m_players.size()));
    if (!inv || m_framebuffer.x == 0 || local >= vps.size())
        return;
    const Layout L = layoutFor(m_framebuffer, vps[local], p.chestRows, bookShown(p));
    const u32 recipes = p.listRows;

    validateHeld(local, p, dt);

    // What is under the pointer.
    p.hover = inside(p.pointer, L.panelLo, vec2(L.panelW, L.panelH)) ? Hover::Panel : Hover::Outside;
    u32 hoverSlot = 0;
    for (u32 r = 0; r < kRows; ++r)
        for (u32 c = 0; c < kHotbar; ++c)
            if (inside(p.pointer, L.gridSlotLo(r, c), vec2(L.slot))) {
                p.hover = Hover::Slot;
                p.inRecipes = false;
                p.row = r;
                p.col = c;
                hoverSlot = gridSlot(r, c);
                p.inArmor = false;
                p.inChest = false;
            }
    for (u32 r = 0; r < items::kArmorSlots; ++r)
        if (inside(p.pointer, L.armorSlotLo(r), vec2(L.slot))) {
            p.hover = Hover::Slot;
            p.inRecipes = false;
            p.inArmor = true;
            p.inChest = false;
            p.row = r;
            hoverSlot = items::kFirstArmorSlot + r;
        }
    if (inside(p.pointer, L.offhandSlotLo(), vec2(L.slot))) {
        p.hover = Hover::Slot;
        p.inRecipes = false;
        p.inArmor = true;
        p.row = items::kArmorSlots;
        hoverSlot = items::kOffhandSlot;
    }
    if (p.furnace && p.pane == net::ContainerKind::EnchantingTable)
        for (u32 k = 0; k < items::kEnchantOffers; ++k)
            if (inside(p.pointer, L.offerLo(k), L.offerSize())) {
                p.hover = Hover::Offer;
                p.inRecipes = true;
                p.inArmor = false;
                p.furnaceSlot = 2 + k;
            }
    for (u32 r = 0; r < L.chestRows; ++r)
        for (u32 c = 0; c < kHotbar; ++c)
            if (inside(p.pointer, L.chestSlotLo(r, c), vec2(L.slot))) {
                p.hover = Hover::Slot;
                p.inRecipes = false;
                p.inArmor = false;
                p.inChest = true;
                p.chestRow = r;
                p.col = c;
                hoverSlot = net::kContainerSlotBase + r * kHotbar + c;
            }
    if (p.furnace)
        for (u32 i = 0; i < paneSlotCount(p.pane); ++i)
            if (inside(p.pointer, L.paneSlotLo(p.pane, i), vec2(L.slot))) {
                p.hover = Hover::Slot;
                p.inRecipes = true;
                p.inArmor = false;
                p.furnaceSlot = i;
                hoverSlot = net::kContainerSlotBase + i;
            }
    if (L.book) {
        for (u32 k = 0; k < kRecipeTabs; ++k)
            if (inside(p.pointer, L.tabLo(k), vec2(L.tabW, L.tabH))) {
                p.hover = Hover::Tab;
                p.hoverTab = static_cast<RecipeTab>(k);
            }
        if (inside(p.pointer, L.searchLo, L.searchSize))
            p.hover = Hover::Search;
        if (inside(p.pointer, L.toggleLo, L.toggleSize))
            p.hover = Hover::Toggle;
        const u32 rows = (recipes + kBookCols - 1) / kBookCols;
        if (inside(p.pointer, L.tilesLo, L.tilesSize() + vec2(L.u * 3.0f, 0.0f))) {
            const i32 wheel = (in.wasPressed(Action::PrevItem) ? 1 : 0) - (in.wasPressed(Action::NextItem) ? 1 : 0);
            if (wheel != 0 && rows > kBookRows)
                p.recipeScroll = static_cast<u32>(
                    std::clamp(static_cast<i32>(p.recipeScroll) - wheel, 0, static_cast<i32>(rows - kBookRows)));
            const vec2 at = (p.pointer - L.tilesLo) / L.tileStep;
            const vec2 within = p.pointer - L.tilesLo - glm::floor(at) * L.tileStep;
            const u32 col = static_cast<u32>(at.x), row = static_cast<u32>(at.y);
            const u32 i = (p.recipeScroll + row) * kBookCols + col;
            if (col < kBookCols && row < kBookRows && i < recipes && within.x < L.tile && within.y < L.tile) {
                p.hover = Hover::Recipe;
                p.inRecipes = true;
                p.inArmor = false;
                p.recipeRow = i;
                p.bookItem = p.book[i].output;
            }
        }
    }
    const bool overList = inside(p.pointer, L.listLo, vec2(L.listW + L.u, static_cast<f32>(L.visible) * L.rowH));
    if (overList && recipes > 0 && !p.furnace && !L.book) {
        const i32 wheel = (in.wasPressed(Action::PrevItem) ? 1 : 0) - (in.wasPressed(Action::NextItem) ? 1 : 0);
        if (wheel != 0 && recipes > L.visible)
            p.recipeScroll = static_cast<u32>(
                std::clamp(static_cast<i32>(p.recipeScroll) + wheel * 3, 0, static_cast<i32>(recipes - L.visible)));
        const u32 r = p.recipeScroll + static_cast<u32>((p.pointer.y - L.listLo.y) / L.rowH);
        if (r < recipes && r < p.recipeScroll + L.visible) {
            p.hover = Hover::Recipe;
            p.inRecipes = true;
            p.recipeRow = r;
        }
    }

    const bool shift = in.isDown(Action::Crouch);
    if (in.wasPressed(Action::Drop)) {
        if (p.heldSlot >= 0) {
            m_access.requestDrop(local, static_cast<u8>(p.heldSlot), 1);
            takeHeld(p, 1);
        } else if (const net::SlotState s = stackAt(local, hoverSlot); p.hover == Hover::Slot && s.count > 0) {
            const bool all = in.isDown(Action::Sprint); // Ctrl+Q: the whole stack
            m_access.requestDrop(local, static_cast<u8>(hoverSlot), static_cast<u8>(all ? s.count : 1u));
        }
    }
    const bool left = in.wasPressed(Action::Break), right = in.wasPressed(Action::Place);
    if (!left && !right)
        return;
    if (p.searchFocus && p.hover != Hover::Search)
        p.searchFocus = false; // a click anywhere else stops typing
    switch (p.hover) {
    case Hover::Tab:
        if (left && p.tab != p.hoverTab) {
            p.tab = p.hoverTab;
            p.search.clear(); // a tab shows its own recipes, not the last search
            p.recipeScroll = 0;
            p.recipeRow = 0;
            p.bookItem = items::kNoItem;
            refreshBook(local, p);
        }
        break;
    case Hover::Search:
        if (right)
            p.search.clear();
        p.searchFocus = true;
        p.caret = 0.0f;
        refreshBook(local, p);
        break;
    case Hover::Toggle:
        if (left) {
            p.craftableOnly = !p.craftableOnly;
            p.recipeScroll = 0;
            refreshBook(local, p);
        }
        break;
    case Hover::Outside:
        if (p.heldSlot >= 0) {
            const u32 n = left ? p.heldCount : 1u;
            m_access.requestDrop(local, static_cast<u8>(p.heldSlot), static_cast<u8>(n));
            takeHeld(p, n);
        }
        break;
    case Hover::Panel:
        break;
    case Hover::Offer:
        if (left && p.heldSlot < 0)
            m_access.requestEnchant(local, static_cast<u8>(p.furnaceSlot - 2));
        break;
    case Hover::Recipe:
        if (p.heldSlot < 0)
            useRow(local, p, left && shift);
        break;
    case Hover::Slot:
        clickSlot(local, p, hoverSlot, left, shift);
        break;
    }
}

void InventoryUi::handleInput(u32 local, platform::InputSnapshot& in, f32 dt, std::string_view typed) {
    if (local >= m_players.size() || !in.connected)
        return;
    PlayerUi& p = m_players[local];
    // The furnace the server says is open (after a close, its old copy is
    // ignored until the server has caught up).
    p.ignoreContainer = std::max(0.0f, p.ignoreContainer - dt);
    const net::ContainerSnapshot* container = m_access.container(local);
    if (!container)
        p.ignoreContainer = 0.0f;
    const bool live = container && p.ignoreContainer <= 0.0f;
    const bool furnaceUp = live && isPaneKind(container->kind);
    if (furnaceUp && p.open && p.furnace)
        p.pane = container->kind;
    const bool traderUp = live && container->kind == net::ContainerKind::Trader;
    const bool chestUp = live && container->kind == net::ContainerKind::Chest;
    const u32 chestRows =
        chestUp ? std::clamp<u32>(static_cast<u32>((container->slots.size() + kHotbar - 1) / kHotbar), 1u, 6u) : 0u;
    if (p.open && ((p.furnace && !furnaceUp) || (p.trader && !traderUp) || (p.chestRows > 0 && !chestUp)) &&
        p.ignoreContainer <= 0.0f) {
        p.open = false; // broken, walked away or the trader left: the server closed it
        p.furnace = false;
        p.trader = false;
        p.chestRows = 0;
        p.inChest = false;
        p.heldSlot = -1;
        p.heldCount = 0;
    }
    if (p.open && p.chestRows > 0 && chestRows > 0 && chestRows != p.chestRows) {
        p.chestRows = chestRows; // a chest was put beside it (or its partner broken)
        p.chestRow = std::min(p.chestRow, chestRows - 1);
        if (p.heldSlot >= static_cast<i32>(net::kContainerSlotBase + chestRows * kHotbar)) {
            p.heldSlot = -1;
            p.heldCount = 0;
        }
    }
    if (!p.open) {
        const bool openFurnace = furnaceUp && m_access.inventory(local);
        const bool openTrader = traderUp && m_access.inventory(local);
        const bool openChest = chestUp && m_access.inventory(local);
        const std::optional<world::BlockId> usedStation = m_access.takeStationUse(local);
        if ((in.wasPressed(Action::Inventory) || openFurnace || openTrader || openChest || usedStation) &&
            m_access.inventory(local)) {
            p.open = true;
            p.station = !openFurnace && !openTrader && !openChest && usedStation ? *usedStation : world::kInvalidBlock;
            p.bookItem = items::kNoItem;
            p.furnace = openFurnace;
            p.pane = openFurnace ? container->kind : net::ContainerKind::None;
            p.furnaceSlot = p.pane == net::ContainerKind::BrewingStand ? items::kBrewIngredient : 0u;
            p.trader = openTrader;
            p.recipeRow = 0;
            p.recipeScroll = 0;
            p.chestRows = openChest ? chestRows : 0u;
            p.inChest = false;
            p.chestRow = 0;
            p.mouse = in.hasCursor && in.device == platform::DeviceKind::KeyboardMouse;
            p.pointer = in.cursor;
            p.heldSlot = -1;
            p.heldCount = 0;
            p.heldDir = ivec2(0);
            p.row = kRows - 1; // start on the selected hotbar slot
            p.col = std::min(m_access.selectedSlot(local), kHotbar - 1);
            p.inRecipes = openTrader || p.station != world::kInvalidBlock; // what the player came for
            p.inArmor = false;
            in.pressed[static_cast<usize>(Action::Inventory)] = false;
        } else if (in.wasPressed(Action::Drop)) {
            const net::InventorySnapshot* inv = m_access.inventory(local);
            const u32 sel = m_access.selectedSlot(local);
            if (inv && sel < inv->slots.size() && inv->slots[sel].count > 0)
                m_access.requestDrop(local, static_cast<u8>(sel), 1);
        }
        return;
    }

    refreshBook(local, p);
    p.listRows = listRowsFor(local, p);
    p.caret += dt;

    // Mouse or controller scheme: whichever was used last.
    const bool padUsed = in.device == platform::DeviceKind::Gamepad && (in.pressed.any() || in.move != vec2(0.0f));
    const bool pointerMoved = in.hasCursor && glm::distance(in.cursor, p.pointer) > 2.0f;
    if (!in.hasCursor || padUsed)
        p.mouse = false;
    else if (pointerMoved || (in.device == platform::DeviceKind::KeyboardMouse && in.pressed.any()))
        p.mouse = true;
    if (in.hasCursor)
        p.pointer = in.cursor;

    const bool keyboard = in.device == platform::DeviceKind::KeyboardMouse;
    if (p.searchFocus && (!keyboard || !bookShown(p)))
        p.searchFocus = false;
    if (p.searchFocus) {
        // Typing a search: letters go in the box, not to the game's keys
        // (E would close, Q drop). Enter or Esc stops typing; clicks still work.
        bool done = in.wasPressed(Action::Pause);
        const usize before = p.search.size();
        for (char c : typed) {
            if (c == '\b') {
                if (!p.search.empty())
                    p.search.pop_back();
            } else if (c == '\n' || c == '\r') {
                done = true;
            } else if (static_cast<unsigned char>(c) >= 32 && static_cast<unsigned char>(c) < 127 && p.search.size() < 24) {
                p.search += c;
            }
        }
        if (p.search.size() != before || !typed.empty()) {
            p.caret = 0.0f;
            p.recipeScroll = 0;
            p.recipeRow = 0;
            p.bookItem = items::kNoItem;
            refreshBook(local, p);
            p.listRows = listRowsFor(local, p);
        }
        if (done)
            p.searchFocus = false;
        else if (in.hasCursor) {
            platform::InputSnapshot mouseOnly;
            mouseOnly.connected = true;
            mouseOnly.device = in.device;
            mouseOnly.hasCursor = true;
            mouseOnly.cursor = in.cursor;
            for (Action a : {Action::Break, Action::Place, Action::PrevItem, Action::NextItem, Action::Crouch}) {
                mouseOnly.pressed[static_cast<usize>(a)] = in.wasPressed(a);
                mouseOnly.down[static_cast<usize>(a)] = in.isDown(a);
            }
            p.mouse = true;
            handleMouse(local, p, mouseOnly, dt);
        }
        in.move = vec2(0.0f);
        in.look = vec2(0.0f);
        in.down.reset();
        in.pressed.reset();
        in.released.reset();
        return;
    }
    const bool cancel = !p.mouse && in.wasPressed(Action::Crouch) && !keyboard; // B
    if (cancel && p.heldSlot >= 0) {
        p.heldSlot = -1; // B with a stack in hand puts it back
        p.heldCount = 0;
    } else if (in.wasPressed(Action::Pause) || cancel || (keyboard && in.wasPressed(Action::Inventory))) {
        closeScreen(local, p);
    } else if (p.mouse) {
        handleMouse(local, p, in, dt);
    } else {
        // Navigation with auto-repeat while held (stick, d-pad or WASD).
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
        validateHeld(local, p, dt);
        padInput(local, p, in);
    }
    // The screen has the player's attention: nothing reaches the world.
    in.move = vec2(0.0f);
    in.look = vec2(0.0f);
    in.down.reset();
    in.pressed.reset();
    in.released.reset();
}

void InventoryUi::closeScreen(u32 local, PlayerUi& p) {
    p.open = false;
    p.searchFocus = false;
    p.heldSlot = -1; // the held stack never left its slot
    p.heldCount = 0;
    if (p.furnace || p.trader || p.chestRows > 0) {
        m_access.requestCloseContainer(local);
        p.ignoreContainer = 1.0f;
        p.furnace = false;
        p.pane = net::ContainerKind::None;
        p.trader = false;
        p.chestRows = 0;
        p.inChest = false;
    }
}

void InventoryUi::build(uvec2 fb, f32 dt, std::vector<UiQuad>& out) {
    m_framebuffer = fb;
    const auto n = static_cast<u32>(m_players.size());
    const std::vector<render::Viewport> layout = render::splitScreenLayout(n);
    for (u32 local = 0; local < n && local < layout.size(); ++local) {
        PlayerUi& p = m_players[local];
        const net::InventorySnapshot* inv = m_access.inventory(local);
        if (!inv)
            continue;
        const Layout L = layoutFor(fb, layout[local], p.open ? p.chestRows : 0u, bookShown(p));
        const vec2 vpLo = L.vpLo, vpSize = L.vpSize;
        const f32 u = L.u, slot = L.slot, gap = L.gap;
        const u32 selected = std::min(m_access.selectedSlot(local), kHotbar - 1);
        const bool mouse = p.open && p.mouse;
        auto stackAt = [&](u32 i) -> net::SlotState { return this->stackAt(local, i); };
        // What a slot shows: less what is on the pointer.
        auto shownAt = [&](u32 i) -> net::SlotState {
            net::SlotState s = stackAt(i);
            if (p.open && p.heldSlot == static_cast<i32>(i) && s.item == p.heldItem) {
                s.count = static_cast<u16>(s.count - std::min<u32>(s.count, p.heldCount));
                if (s.count == 0)
                    s = {};
            }
            return s;
        };
        auto drawSlot = [&](vec2 lo, u32 i, u32 bg, f32 alpha) {
            out.push_back(rect(lo, lo + vec2(slot), withAlpha(bg, alpha)));
            const net::SlotState s = shownAt(i);
            if (s.count == 0)
                return;
            appendItemIcon(out, m_content, m_registry, s.item, lo + vec2(slot * 0.5f), slot - 6.0f * u, alpha);
            if (enchanted(s)) { // glint: a violet sheen and a bright corner spark
                out.push_back(rect(lo + vec2(u), lo + vec2(slot - u), withAlpha(rgba(170, 110, 255, 56), alpha)));
                out.push_back(rect(lo + vec2(2.0f * u), lo + vec2(4.0f * u), withAlpha(rgba(236, 210, 255, 220), alpha)));
            }
            if (s.count > 1) {
                const std::string c = std::to_string(s.count);
                appendText(out, lo + vec2(slot - textWidth(c, u) - u, slot - 9.0f * u), c, u, withAlpha(kText, alpha));
            }
            // Worn tools: a bar along the bottom, green to red as it wears.
            if (s.wear > 0) {
                const f32 left = items::durabilityLeft(m_content, {s.item, s.count, s.instance, s.wear});
                const vec2 a = lo + vec2(3.0f * u, slot - 4.0f * u), b = lo + vec2(slot - 3.0f * u, slot - 2.0f * u);
                out.push_back(rect(a, b, withAlpha(0xFF101010u, alpha)));
                const auto ch = [](f32 v) { return static_cast<u32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
                const u32 color = 0xFF000000u | (ch(std::min(1.0f, 2.0f * left)) << 8) | ch(std::min(1.0f, 2.0f - 2.0f * left));
                out.push_back(rect(a, vec2(a.x + (b.x - a.x) * left, b.y - u), withAlpha(color, alpha)));
            }
        };

        // ---- HUD: hotbar, selected item name, held block.
        const vec2 barLo = L.barLo;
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
            appendText(out, {vpLo.x + std::floor((vpSize.x - textWidth(name, u)) * 0.5f), barLo.y - 24.0f * u}, name,
                       u, withAlpha(kText, a));
        }
        const net::SlotState held = stackAt(selected);
        if (held.count > 0 && !p.open)
            appendItemIcon(out, m_content, m_registry, held.item,
                           vpLo + vpSize - vec2(28.0f * u, 34.0f * u), 36.0f * u);

        if (!p.open)
            continue;

        // ---- Inventory screen.
        refreshBook(local, p);
        out.push_back(rect(vpLo, vpLo + vpSize, kDim));
        const items::Inventory items = toInventory(inv);
        const f32 gridH = L.gridH, listW = L.listW, rowH = L.rowH, pad = L.pad, titleH = L.titleH;
        const f32 hintScale = L.hintScale, panelW = L.panelW, panelH = L.panelH;
        const vec2 panelLo = L.panelLo;
        const bool hoverSlot = !mouse || p.hover == Hover::Slot;
        const bool hoverRecipe = !mouse || p.hover == Hover::Recipe;
        out.push_back(rect(panelLo, panelLo + vec2(panelW, panelH), kPanelBg));
        frame(out, panelLo, panelLo + vec2(panelW, panelH), u, rgba(90, 70, 110));
        appendText(out, L.gridLo + vec2(0.0f, -titleH), "Inventory", u, kTitle);
        const net::ContainerSnapshot* trader = p.trader ? m_access.container(local) : nullptr;
        if (trader && trader->kind != net::ContainerKind::Trader)
            trader = nullptr;
        std::string title = p.furnace ? paneTitle(p.pane) : "Crafting";
        if (p.trader) {
            title = "Trading";
            if (trader && trader->profession < m_content.professions.size())
                title = m_content.professions[trader->profession].title;
        }
        if (p.chestRows == 0 && !L.book)
            appendText(out, L.listLo + vec2(0.0f, -titleH), title, u, kTitle);

        // Chest grid above the inventory: 3 rows, 6 for a double chest.
        if (p.chestRows > 0) {
            appendText(out, L.chestLo + vec2(0.0f, -titleH), p.chestRows > 3 ? "Large chest" : "Chest", u, kTitle);
            for (u32 r = 0; r < p.chestRows; ++r)
                for (u32 c = 0; c < kHotbar; ++c) {
                    const vec2 lo = L.chestSlotLo(r, c);
                    drawSlot(lo, net::kContainerSlotBase + r * kHotbar + c, kSlotBg, 1.0f);
                    if (hoverSlot && p.inChest && r == p.chestRow && c == p.col) {
                        if (mouse)
                            out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                        frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
                    }
                }
        }

        // Grid: three backpack rows, then the hotbar a little apart.
        for (u32 r = 0; r < kRows; ++r)
            for (u32 c = 0; c < kHotbar; ++c) {
                const u32 i = gridSlot(r, c);
                const vec2 lo = L.gridSlotLo(r, c);
                drawSlot(lo, i, r == 3 ? kSlotBgHotbar : kSlotBg, 1.0f);
                if (hoverSlot && !p.inRecipes && !p.inArmor && !p.inChest && r == p.row && c == p.col) {
                    if (mouse)
                        out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                    frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
                }
            }

        // Furnace pane: input, flame, fuel, arrow, output.
        const net::ContainerSnapshot* furnace = p.furnace ? m_access.container(local) : nullptr;
        const bool brewingPane = furnace && p.pane == net::ContainerKind::BrewingStand;
        if (brewingPane) {
            // Brewing pane: fuel with its gauge, the ingredient, a drip line
            // filling down with the brew, and the three bottles.
            const bool inPane = hoverSlot && p.inRecipes;
            for (u32 i = 0; i < items::kBrewSlots; ++i) {
                const vec2 lo = L.brewingSlotLo(i);
                drawSlot(lo, net::kContainerSlotBase + i, i < items::kBrewBottles ? rgba(52, 60, 78, 220) : kSlotBg, 1.0f);
                if (inPane && p.furnaceSlot == i) {
                    if (mouse)
                        out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                    frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
                }
            }
            const vec2 fuelLo = L.brewingSlotLo(items::kBrewFuel) + vec2(0.0f, slot + 3.0f * u);
            out.push_back(rect(fuelLo, fuelLo + vec2(slot, 3.0f * u), rgba(50, 40, 44, 220)));
            const f32 burn = static_cast<f32>(furnace->burn) / 255.0f;
            if (burn > 0.0f)
                out.push_back(rect(fuelLo, fuelLo + vec2(slot * burn, 3.0f * u), rgba(236, 196, 72)));
            const vec2 ing = L.brewingSlotLo(items::kBrewIngredient);
            const f32 x = ing.x + slot * 0.5f - 2.0f * u, y0 = ing.y + slot + 3.0f * u;
            const f32 y1 = L.brewingSlotLo(1).y - 3.0f * u;
            out.push_back(rect({x, y0}, {x + 4.0f * u, y1}, rgba(50, 40, 44, 220)));
            const f32 cook = static_cast<f32>(furnace->cook) / 255.0f;
            if (cook > 0.0f)
                out.push_back(rect({x, y0}, {x + 4.0f * u, y0 + (y1 - y0) * cook}, rgba(150, 210, 255)));
        }
        const net::ContainerSnapshot* station = furnace && !brewingPane && p.pane != net::ContainerKind::Furnace ? furnace : nullptr;
        if (station) {
            const bool inPane = hoverSlot && p.inRecipes;
            const u32 paneSlots = paneSlotCount(p.pane);
            for (u32 i = 0; i < paneSlots; ++i) {
                const vec2 lo = L.paneSlotLo(p.pane, i);
                if (i == items::kStationOutput) // the output slot framed larger, like the furnace's
                    out.push_back(rect(lo - vec2(3.0f * u), lo + vec2(slot + 3.0f * u), rgba(60, 46, 34, 200)));
                drawSlot(lo, net::kContainerSlotBase + i, kSlotBg, 1.0f);
                if (inPane && p.furnaceSlot == i) {
                    if (mouse)
                        out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                    frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
                }
            }
            if (p.pane == net::ContainerKind::EnchantingTable) {
                const bool hasItem = station->slots.size() > 0 && station->slots[0].count > 0;
                const u32 azurite = station->slots.size() > 1 && station->slots[1].item == m_content.enchantFuel
                                        ? station->slots[1].count : 0u;
                for (u32 k = 0; k < items::kEnchantOffers; ++k) {
                    const net::EnchantOfferState& o = station->enchantOffers[k];
                    const vec2 lo = L.offerLo(k), size = L.offerSize();
                    const bool live = hasItem && o.cost > 0;
                    const bool affordable = live && azurite >= k + 1;
                    out.push_back(rect(lo, lo + size, live ? rgba(66, 46, 86, 230) : rgba(40, 32, 46, 200)));
                    if (p.inRecipes && p.furnaceSlot == 2 + k && (hoverRecipe || p.hover == Hover::Offer || !mouse))
                        frame(out, lo - vec2(u), lo + size + vec2(u), u, kFrame);
                    if (!live)
                        continue;
                    // The hint (one enchantment it gives, like Minecraft's "...?").
                    std::string hint = items::enchantLabel({o.enchant, o.level}) + "?";
                    const u32 maxChars = static_cast<u32>((size.x - 16.0f * u) / (8.0f * u));
                    if (hint.size() > maxChars)
                        hint.resize(maxChars);
                    appendText(out, lo + vec2(3.0f * u, 5.0f * u), hint, u, affordable ? kText : kTextDim);
                    // Level cost in green, and the azurite it takes (1..3 pips).
                    const std::string c = std::to_string(o.cost);
                    appendText(out, lo + vec2(size.x - textWidth(c, u) - 3.0f * u, 5.0f * u), c, u,
                               affordable ? rgba(150, 240, 90) : kTextDim);
                    for (u32 d = 0; d <= k; ++d)
                        out.push_back(rect(lo + vec2(3.0f * u + static_cast<f32>(d) * 4.0f * u, size.y - 4.0f * u),
                                           lo + vec2(6.0f * u + static_cast<f32>(d) * 4.0f * u, size.y - 2.0f * u),
                                           affordable ? rgba(70, 110, 230) : rgba(70, 70, 90)));
                }
            } else {
                // Plus between the inputs, arrow to the output, and the cost.
                const vec2 a = L.paneSlotLo(p.pane, 0), b = L.paneSlotLo(p.pane, 1), o = L.paneSlotLo(p.pane, 2);
                const f32 cy = a.y + slot * 0.5f;
                const f32 px = std::floor((a.x + slot + b.x) * 0.5f);
                out.push_back(rect({px - 3.0f * u, cy - u}, {px + 3.0f * u, cy + u}, rgba(200, 190, 200)));
                out.push_back(rect({px - u, cy - 3.0f * u}, {px + u, cy + 3.0f * u}, rgba(200, 190, 200)));
                const f32 ax0 = b.x + slot + 4.0f * u, ax1 = o.x - 8.0f * u;
                const bool ready = station->slots.size() > 2 && station->slots[2].count > 0;
                const bool tooMuch = station->levelCost == 255;
                const u32 ac = ready ? rgba(255, 244, 214) : tooMuch ? rgba(210, 70, 60) : rgba(70, 60, 74);
                out.push_back(rect({ax0, cy - 2.0f * u}, {ax1, cy + 2.0f * u}, ac));
                for (u32 k = 0; k < 4; ++k) {
                    const f32 dx = static_cast<f32>(k) * u, h = static_cast<f32>(4 - k) * u;
                    out.push_back(rect({ax1 + dx, cy - h}, {ax1 + dx + u, cy + h}, ac));
                }
                if (p.pane == net::ContainerKind::Anvil && (ready || tooMuch)) {
                    const std::string cost = tooMuch ? "Too expensive!" : std::format("Cost: {} levels", station->levelCost);
                    appendText(out, a + vec2(0.0f, slot + 10.0f * u), cost, u, tooMuch ? rgba(240, 90, 80) : rgba(150, 240, 90));
                }
            }
        }
        if (furnace && !station && !brewingPane) {
            const bool inPane = hoverSlot && p.inRecipes;
            for (u32 i = 0; i < items::kFurnaceSlots; ++i) {
                const vec2 lo = L.furnaceSlotLo(i);
                const f32 big = i == items::kFurnaceOutput ? 3.0f * u : 0.0f; // the output slot is framed larger
                if (big > 0.0f)
                    out.push_back(rect(lo - vec2(big), lo + vec2(slot + big), rgba(60, 46, 34, 200)));
                drawSlot(lo, net::kContainerSlotBase + i, kSlotBg, 1.0f);
                if (inPane && p.furnaceSlot == i) {
                    if (mouse)
                        out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                    frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
                }
            }
            // Flame between input and fuel: fills from the bottom with the fuel left.
            const vec2 in = L.furnaceSlotLo(items::kFurnaceInput);
            const vec2 flameLo = in + vec2(slot * 0.5f - 4.0f * u, slot + 3.0f * u);
            const vec2 flameHi = flameLo + vec2(8.0f * u, 10.0f * u);
            out.push_back(rect(flameLo, flameHi, rgba(50, 40, 44, 220)));
            const f32 burn = static_cast<f32>(furnace->burn) / 255.0f;
            if (burn > 0.0f) {
                const f32 top = flameHi.y - (flameHi.y - flameLo.y) * burn;
                out.push_back(rect({flameLo.x, top}, flameHi, rgba(255, 150, 40)));
                out.push_back(rect({flameLo.x + 2.0f * u, std::max(top, flameHi.y - 5.0f * u)},
                                   {flameHi.x - 2.0f * u, flameHi.y}, rgba(255, 228, 120)));
            }
            // Arrow from the input/fuel column to the output: fills with the smelt.
            const vec2 outLo = L.furnaceSlotLo(items::kFurnaceOutput);
            const f32 ay = outLo.y + slot * 0.5f;
            const f32 ax0 = in.x + slot + 6.0f * u, ax1 = outLo.x - 10.0f * u;
            out.push_back(rect({ax0, ay - 2.0f * u}, {ax1, ay + 2.0f * u}, rgba(50, 40, 44, 220)));
            for (u32 k = 0; k < 4; ++k) { // the head, a little stepped triangle
                const f32 dx = static_cast<f32>(k) * u, h = static_cast<f32>(4 - k) * u;
                out.push_back(rect({ax1 + dx, ay - h}, {ax1 + dx + u, ay + h}, rgba(50, 40, 44, 220)));
            }
            const f32 cook = static_cast<f32>(furnace->cook) / 255.0f;
            if (cook > 0.0f)
                out.push_back(rect({ax0, ay - 2.0f * u}, {ax0 + (ax1 + 4.0f * u - ax0) * cook, ay + 2.0f * u},
                                   rgba(255, 244, 214)));
        }

        // Armour column: head, chest, legs, feet, an outline of the piece in
        // empty slots, and the armour total over it.
        for (u32 r = 0; r < items::kArmorSlots; ++r) {
            const vec2 lo = L.armorSlotLo(r);
            const u32 i = items::kFirstArmorSlot + r;
            drawSlot(lo, i, kSlotBg, 1.0f);
            if (shownAt(i).count == 0)
                appendArmorHint(out, static_cast<items::ArmorSlot>(r + 1), lo + vec2(slot * 0.5f), slot - 8.0f * u);
            if (hoverSlot && !p.inRecipes && !p.inChest && p.inArmor && r == p.row) {
                if (mouse)
                    out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
            }
        }
        { // Offhand: a shield, with a faint shield outline while empty.
            const vec2 lo = L.offhandSlotLo();
            drawSlot(lo, items::kOffhandSlot, kSlotBg, 1.0f);
            if (shownAt(items::kOffhandSlot).count == 0)
                appendShield(out, lo + vec2(slot * 0.5f - 4.0f * u, slot * 0.5f - 4.0f * u), u, rgba(255, 255, 255, 40));
            if (hoverSlot && !p.inRecipes && p.inArmor && p.row >= items::kArmorSlots) {
                if (mouse)
                    out.push_back(rect(lo, lo + vec2(slot), rgba(255, 244, 214, 32)));
                frame(out, lo - vec2(u), lo + vec2(slot + u), u, kFrame);
            }
        }
        {
            const u32 points = items::wornArmor(m_content.items, items).defense;
            const std::string a = std::to_string(points);
            const vec2 at = L.armorLo + vec2(std::floor((slot - textWidth(a, u) - 9.0f * u) * 0.5f), -L.titleH);
            appendShield(out, at, u, rgba(200, 206, 220));
            appendText(out, at + vec2(9.0f * u, 0.0f), a, u, points > 0 ? kText : kTextDim);
        }

        // Recipe list: output icon and name; dim when the inputs are missing.
        const u32 recipes = p.furnace || p.chestRows > 0 ? 0u : p.trader ? (trader ? static_cast<u32>(trader->offers.size()) : 0u)
                                                     : static_cast<u32>(p.book.size());
        // A trade offer: whether it is sold out, and whether the price is in the inventory.
        auto offerState = [&](u32 r) {
            const net::TradeOfferState& o = trader->offers[r];
            const bool soldOut = o.uses >= o.maxUses;
            u32 need1 = o.cost.count, need2 = o.cost2.count;
            if (o.cost2.count > 0 && o.cost2.item == o.cost.item) {
                need1 += need2;
                need2 = 0;
            }
            const bool afford = (o.cost.count == 0 || items.count(o.cost.item) >= need1) &&
                                (need2 == 0 || items.count(o.cost2.item) >= need2);
            return std::pair{soldOut, afford};
        };
        const vec2 listLo = L.listLo;
        const u32 visible = L.visible;
        p.recipeRow = recipes > 0 ? std::min(p.recipeRow, recipes - 1) : 0;
        if (L.book) { // tile rows: keep the chosen tile in view on the pad
            const u32 rows = (recipes + kBookCols - 1) / kBookCols, row = p.recipeRow / kBookCols;
            if (!mouse && row < p.recipeScroll)
                p.recipeScroll = row;
            if (!mouse && row >= p.recipeScroll + kBookRows)
                p.recipeScroll = row - kBookRows + 1;
            p.recipeScroll = rows > kBookRows ? std::min(p.recipeScroll, rows - kBookRows) : 0;
        } else if (!mouse) { // keep the chosen recipe in view (the mouse scrolls with the wheel)
            if (p.recipeRow < p.recipeScroll)
                p.recipeScroll = p.recipeRow;
            if (p.recipeRow >= p.recipeScroll + visible)
                p.recipeScroll = p.recipeRow - visible + 1;
        }
        if (!L.book)
            p.recipeScroll = recipes > visible ? std::min(p.recipeScroll, recipes - visible) : 0;
        for (u32 k = 0; trader && k < visible && p.recipeScroll + k < recipes; ++k) {
            // price -> goods, as icons with counts
            const u32 r = p.recipeScroll + k;
            const net::TradeOfferState& o = trader->offers[r];
            const auto [soldOut, afford] = offerState(r);
            const f32 alpha = !soldOut && afford ? 1.0f : 0.45f;
            const vec2 lo = listLo + vec2(0.0f, static_cast<f32>(k) * rowH);
            if (hoverRecipe && p.inRecipes && r == p.recipeRow)
                out.push_back(rect(lo, lo + vec2(listW, rowH), rgba(255, 244, 214, 60)));
            f32 x = lo.x;
            auto stack = [&](const net::SlotState& st) {
                appendItemIcon(out, m_content, m_registry, st.item, vec2(x + rowH * 0.5f, lo.y + rowH * 0.5f),
                               rowH - 2.0f * u, alpha);
                x += rowH;
                const std::string num = std::to_string(st.count);
                appendText(out, vec2(x, lo.y + 2.0f * u), num, u, withAlpha(kText, alpha));
                x += textWidth(num, u) + 2.0f * u;
            };
            if (o.cost.count > 0)
                stack(o.cost);
            if (o.cost2.count > 0) {
                appendText(out, vec2(x, lo.y + 2.0f * u), "+", u, kTextDim);
                x += textWidth("+ ", u);
                stack(o.cost2);
            }
            appendText(out, vec2(x, lo.y + 2.0f * u), "->", u, kTextDim);
            x += textWidth("-> ", u);
            stack(o.result);
            if (soldOut)
                appendText(out, vec2(x, lo.y + 2.0f * u), "sold out", u, kPicked);
        }
        if (L.book) {
            // ---- Recipe book: tabs, search and filter, tiles, details.
            const vec2 tileSz(L.tile);
            for (u32 k = 0; k < kRecipeTabs; ++k) {
                const vec2 lo = L.tabLo(k), hi = lo + vec2(L.tabW, L.tabH);
                const bool on = static_cast<u32>(p.tab) == k && p.search.empty();
                const bool over = mouse && p.hover == Hover::Tab && static_cast<u32>(p.hoverTab) == k;
                out.push_back(rect(lo, hi, on ? rgba(84, 64, 104, 255) : over ? rgba(62, 50, 76, 255) : rgba(40, 32, 50, 255)));
                if (on) {
                    out.push_back(rect(vec2(lo.x, hi.y - u), hi, kTitle));
                    frame(out, lo, hi, u, rgba(150, 120, 170));
                }
                static constexpr const char* kTabIcons[kRecipeTabs][2] = {
                    {"oak_planks", "stick"}, {"stone_bricks", "cobblestone"}, {"iron_pickaxe", "wooden_pickaxe"},
                    {"bread", "apple"},      {"stick", "coal"}};
                items::ItemId icon = m_content.items.find(kTabIcons[k][0]).value_or(items::kNoItem);
                if (icon == items::kNoItem)
                    icon = m_content.items.find(kTabIcons[k][1]).value_or(items::kNoItem);
                if (icon != items::kNoItem)
                    appendItemIcon(out, m_content, m_registry, icon, lo + vec2(L.tabW, L.tabH) * 0.5f, L.tabH - 5.0f * u,
                                   on || over ? 1.0f : 0.7f);
            }
            // Where the recipes are made: by hand, or the station's name.
            {
                std::string where = "By hand";
                if (p.station != world::kInvalidBlock)
                    if (const auto it = m_content.items.itemForBlock(p.station); m_content.items.valid(it))
                        where = displayName(m_content, it);
                const f32 x0 = L.tabLo(kRecipeTabs).x, room = L.listLo.x + L.listW - x0;
                const f32 ts = textWidth(where, u) <= room ? u : L.hintScale;
                appendText(out, vec2(L.listLo.x + L.listW - textWidth(where, ts), L.bookLo.y + std::floor((L.tabH - 8.0f * ts) * 0.5f)),
                           where, ts, kTitle);
            }
            // Search box: the typed text, or the tab's name as a dim hint.
            {
                const vec2 lo = L.searchLo, hi = lo + L.searchSize;
                out.push_back(rect(lo, hi, p.searchFocus ? rgba(12, 8, 18, 255) : rgba(20, 16, 28, 255)));
                frame(out, lo, hi, u, p.searchFocus ? kFrame : rgba(90, 70, 110));
                // A little magnifier: ring and handle.
                const vec2 m = lo + vec2(3.0f * u, 2.0f * u);
                frame(out, m, m + vec2(5.0f * u), u, kTextDim);
                out.push_back(rect(m + vec2(5.0f * u, 5.0f * u), m + vec2(7.0f * u, 7.0f * u), kTextDim));
                const vec2 textAt = lo + vec2(11.0f * u, 2.0f * u);
                const u32 room = static_cast<u32>((L.searchSize.x - 13.0f * u) / (8.0f * u));
                if (!p.search.empty() || p.searchFocus) {
                    std::string shown = p.search;
                    if (shown.size() > room)
                        shown = shown.substr(shown.size() - room);
                    appendText(out, textAt, shown, u, kText);
                    if (p.searchFocus && std::fmod(p.caret, 1.0f) < 0.6f) {
                        const f32 x = textAt.x + textWidth(shown, u);
                        out.push_back(rect(vec2(x, textAt.y - u), vec2(x + u, textAt.y + 8.0f * u), kText));
                    }
                } else {
                    std::string hint = mouse ? "Search" : recipeTabName(p.tab);
                    if (hint.size() > room)
                        hint.resize(room);
                    appendText(out, textAt, hint, u, kTextDim);
                }
            }
            // "Craftable" filter: a tick box.
            {
                const vec2 lo = L.toggleLo;
                const bool over = mouse && p.hover == Hover::Toggle;
                const vec2 box = lo + vec2(u, 2.0f * u);
                out.push_back(rect(box, box + vec2(8.0f * u), over ? rgba(62, 50, 76, 255) : rgba(20, 16, 28, 255)));
                frame(out, box, box + vec2(8.0f * u), u, p.craftableOnly ? rgba(150, 240, 90) : rgba(120, 100, 140));
                if (p.craftableOnly)
                    out.push_back(rect(box + vec2(2.0f * u), box + vec2(6.0f * u), rgba(150, 240, 90)));
                appendText(out, box + vec2(10.0f * u, std::floor(4.0f * u - 4.0f * L.hintScale)), "Craftable",
                           L.hintScale, p.craftableOnly ? kText : kTextDim);
            }
            // Tiles: bright and tinted green when ready, amber with the station's
            // icon when only the station is missing, dim otherwise.
            const u32 first = p.recipeScroll * kBookCols;
            for (u32 k = 0; k < kBookCols * kBookRows && first + k < recipes; ++k) {
                const RecipeEntry& e = p.book[first + k];
                const items::Recipe& rec = m_content.recipes.get(e.recipe);
                const vec2 lo = L.tileLo(k), hi = lo + tileSz;
                const bool chosen = p.inRecipes && first + k == p.recipeRow && (hoverRecipe || !mouse);
                u32 bg = rgba(30, 24, 38, 255);
                f32 alpha = 0.4f;
                switch (e.state) {
                case RecipeState::Ready: bg = rgba(46, 74, 48, 255); alpha = 1.0f; break;
                case RecipeState::NeedsStation: bg = rgba(82, 62, 30, 255); alpha = 0.85f; break;
                case RecipeState::Missing: alpha = 0.3f + 0.45f * e.progress; break;
                case RecipeState::Elsewhere: bg = rgba(36, 30, 46, 255); alpha = 0.75f; break;
                }
                out.push_back(rect(lo, hi, bg));
                if (chosen)
                    out.push_back(rect(lo, hi, rgba(255, 244, 214, 40)));
                appendItemIcon(out, m_content, m_registry, e.output, lo + tileSz * 0.5f, L.tile - 6.0f * u, alpha);
                if (rec.output.count > 1) {
                    const std::string c = std::to_string(rec.output.count);
                    appendText(out, lo + vec2(L.tile - textWidth(c, u) - u, L.tile - 9.0f * u), c, u,
                               withAlpha(kText, std::max(alpha, 0.6f)));
                }
                if (e.state == RecipeState::NeedsStation || e.state == RecipeState::Elsewhere) {
                    // Where it is made: the station's icon in the top-right corner.
                    const items::ItemId st = m_content.items.find(rec.station).value_or(items::kNoItem);
                    if (st != items::kNoItem)
                        appendItemIcon(out, m_content, m_registry, st, lo + vec2(L.tile - 4.0f * u, 4.0f * u), 7.0f * u);
                }
                if (chosen)
                    frame(out, lo - vec2(u), hi + vec2(u), u, kFrame);
            }
            if (recipes == 0) {
                const char* none = !p.search.empty() ? "Nothing by that name"
                                   : p.craftableOnly ? "Nothing to make yet" : "No recipes here";
                appendText(out, L.tilesLo + vec2(2.0f * u, 4.0f * u), none, u, kTextDim);
            }
            const u32 rows = (recipes + kBookCols - 1) / kBookCols;
            if (rows > kBookRows) { // scroll bar
                const f32 h = L.tilesSize().y * static_cast<f32>(kBookRows) / static_cast<f32>(rows);
                const f32 y = L.tilesSize().y * static_cast<f32>(p.recipeScroll) / static_cast<f32>(rows);
                const vec2 at = L.tilesLo + vec2(L.tilesSize().x, y);
                out.push_back(rect(at, at + vec2(2.0f * u, h - 2.0f * u), rgba(255, 244, 214, 90)));
            }
            // Details of the chosen recipe: name, inputs (have / need), how to make it.
            const bool showDetails = p.inRecipes && p.recipeRow < recipes && (hoverRecipe || !mouse);
            if (showDetails) {
                const RecipeEntry& e = p.book[p.recipeRow];
                const items::Recipe& rec = m_content.recipes.get(e.recipe);
                vec2 at = L.detailsLo;
                std::string name = displayName(m_content, e.output);
                if (rec.output.count > 1)
                    name += std::format(" x{}", rec.output.count);
                appendText(out, at, name, u, kTitle);
                at.y += 10.0f * u;
                // Each input: its icon, then have/need (green when enough). Full
                // size text when it fits the pane, else the small hint size.
                auto haveNeed = [&](const items::ItemStack& in) {
                    return std::format("{}/{}", std::min<u32>(items.count(in.item), 999), in.count);
                };
                f32 width = 0.0f;
                for (const items::ItemStack& in : rec.inputs)
                    width += 11.0f * u + textWidth(haveNeed(in), u) + 5.0f * u;
                const f32 ts = width <= L.listW ? u : L.hintScale;
                f32 x = at.x;
                for (const items::ItemStack& in : rec.inputs) {
                    const bool enough = items.count(in.item) >= in.count;
                    appendItemIcon(out, m_content, m_registry, in.item, vec2(x + 5.0f * u, at.y + 5.0f * u), 10.0f * u);
                    x += 11.0f * u;
                    const std::string c = haveNeed(in);
                    appendText(out, vec2(x, at.y + std::floor(5.0f * u - 4.0f * ts)), c, ts,
                               enough ? rgba(150, 240, 90) : rgba(240, 110, 90));
                    x += textWidth(c, ts) + 5.0f * u;
                }
                at.y += 12.0f * u;
                std::string status;
                u32 color = kTextDim;
                std::string stationName = rec.station.empty() ? std::string()
                                          : items::ItemRegistry::defaultDisplayName(rec.station);
                if (!stationName.empty()) // mid-sentence: "a workbench"
                    stationName[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(stationName[0])));
                switch (e.state) {
                case RecipeState::Ready:
                    status = mouse ? std::format("Click: make {}   Shift+click: make all ({})",
                                                 rec.output.count, e.times * rec.output.count)
                                   : std::format("A: make {}   Y: make all ({})", rec.output.count,
                                                 e.times * rec.output.count);
                    color = rgba(150, 240, 90);
                    break;
                case RecipeState::NeedsStation:
                    status = std::format("Stand near a {} to make this", stationName);
                    color = rgba(255, 196, 90);
                    break;
                case RecipeState::Missing: {
                    status = "Missing:";
                    for (const items::ItemStack& in : rec.inputs) {
                        const u32 have = items.count(in.item);
                        if (have < in.count)
                            status += std::format(" {} {},", in.count - have, displayName(m_content, in.item));
                    }
                    status.pop_back();
                    if (!stationName.empty())
                        status += std::format(" (at a {})", stationName);
                    color = rgba(240, 110, 90);
                    break;
                }
                case RecipeState::Elsewhere:
                    status = rec.smelting ? "Cooked in a furnace: put it in the top slot, fuel below"
                                          : std::format("Made at a {}: base gear plus the addition", stationName);
                    break;
                }
                if (e.variants > 1)
                    status += std::format("   ({} recipes)", e.variants);
                const u32 room = static_cast<u32>(L.listW / (8.0f * L.hintScale));
                if (status.size() > room)
                    status.resize(room);
                appendText(out, at, status, L.hintScale, color);
            } else if (recipes > 0) {
                appendText(out, L.detailsLo, mouse ? "Point at a recipe to see what it needs"
                                                   : "RB: recipes", L.hintScale, kTextDim);
                if (p.station == world::kInvalidBlock)
                    appendText(out, L.detailsLo + vec2(0.0f, 20.0f * u), "Use a workbench for more recipes",
                               L.hintScale, kTextDim);
                appendText(out, L.detailsLo + vec2(0.0f, 10.0f * u),
                           std::format("{} ready to make", std::count_if(p.book.begin(), p.book.end(), [](const RecipeEntry& e) {
                               return e.state == RecipeState::Ready;
                           })),
                           L.hintScale, kTextDim);
            }
        }
        if (recipes > visible && !L.book) { // scroll bar
            const f32 h = gridH * static_cast<f32>(visible) / static_cast<f32>(recipes);
            const f32 y = gridH * static_cast<f32>(p.recipeScroll) / static_cast<f32>(recipes);
            out.push_back(rect(listLo + vec2(listW - u, y), listLo + vec2(listW + u, y + h), rgba(255, 244, 214, 90)));
        }

        // Details: the selected recipe's inputs and station, or the slot's item.
        const vec2 detailLo = L.armorLo + vec2(slot + pad, gridH + pad); // right of the offhand
        if (trader && hoverRecipe && p.inRecipes && p.recipeRow < recipes) {
            const net::TradeOfferState& o = trader->offers[p.recipeRow];
            const auto [soldOut, afford] = offerState(p.recipeRow);
            std::string line = displayName(m_content, o.result.item);
            if (o.result.count > 1)
                line += std::format(" x{}", o.result.count);
            appendText(out, detailLo + vec2(0.0f, 2.0f * u), line, u, kText);
            const std::string note = soldOut ? "Sold out for now: comes back in a while"
                                     : !afford
                                         ? "You can't pay for this yet"
                                         : std::format("{} more before it sells out", o.maxUses - o.uses);
            appendText(out, detailLo + vec2(0.0f, rowH + 2.0f * u), note, u, soldOut || !afford ? kPicked : kTextDim);
        } else if (p.trader && hoverRecipe && p.inRecipes) {
            // No offers yet (the server's copy is on its way).
        } else if (hoverSlot && (!p.inRecipes || p.furnace || p.chestRows > 0)) {
            const net::SlotState s = stackAt(slotUnderCursor(p));
            if (s.count > 0) {
                const items::ItemDesc& d = m_content.items.info(s.item);
                std::string line = s.count > 1 ? std::format("{} x{}", d.displayName, s.count) : d.displayName;
                if (d.isArmor()) {
                    line += std::format("   Armour +{}", d.armor.defense);
                    if (d.armor.toughness > 0)
                        line += std::format("  Toughness +{}", d.armor.toughness);
                    if (d.armor.fireProtection > 0.0f)
                        line += std::format("  Fire -{}%", static_cast<u32>(d.armor.fireProtection * 100.0f + 0.5f));
                }
                for (const items::EffectGrant& g : d.effects) // potions: what they give
                    if (g.chance >= 1.0f)
                        line += "   " + items::effectDisplayName(g.type, g.amplifier) +
                                (g.seconds > 0.0f ? std::format(" {}:{:02}", static_cast<u32>(g.seconds) / 60,
                                                                static_cast<u32>(g.seconds) % 60)
                                                  : std::string());
                appendText(out, detailLo + vec2(0.0f, 2.0f * u), line, u, kText);
                // What a furnace does with it, or the enchantments on it.
                std::string use = enchantText(s);
                const items::RecipeId smelt = items::smeltingRecipeFor(m_content, {s.item, 0xFFFF, 0, 0});
                if (smelt != items::kNoRecipe)
                    use = "smelts into " + displayName(m_content, m_content.recipes.get(smelt).output.item);
                if (const f32 fuel = m_content.fuelSmelts(s.item); fuel > 0.0f && use.empty())
                    use += std::format("{}burns for {:g} smelt{}", use.empty() ? "" : ", ", fuel, fuel == 1.0f ? "" : "s");
                if (!use.empty())
                    appendText(out, detailLo + vec2(0.0f, rowH + 2.0f * u), use, u, kTextDim);
            }
        } else if (station) {
            const char* help = p.pane == net::ContainerKind::EnchantingTable
                                   ? "A tool, weapon, armour or book on top, azurite below. Bookshelves around make it stronger"
                               : p.pane == net::ContainerKind::Anvil      ? "Repair, combine or add an enchanted book (costs levels)"
                               : p.pane == net::ContainerKind::Grindstone ? "Strip enchantments for some experience"
                                                                          : "Garnet gear and hellfire shards make hellfire gear";
            appendText(out, detailLo + vec2(0.0f, 2.0f * u), help, u, kTextDim);
        } else if (furnace) {
            appendText(out, detailLo + vec2(0.0f, 2.0f * u),
                       brewingPane ? "Brimstone dust fuel, an ingredient, bottles below" : "Ore or logs on top, fuel below", u,
                       kTextDim);
        }
        appendText(out, panelLo + vec2(pad, panelH - pad - 8.0f * hintScale),
                   p.trader ? (mouse ? "Click: buy   Shift+click: buy all you can   Q: drop   E: close"
                                     : "A: buy   Y: buy all you can   LB/RB: inventory/offers   B: back")
                   : p.chestRows > 0 ? (mouse ? "Click: take/put   Right click: half/one   Shift+click: to/from chest   "
                                              "Q: drop   E: close"
                                            : "A: take/put   X: half/one   Y: to/from chest   LB/RB: inventory/chest   "
                                              "LT/RT: throw one/all   B: back")
                   :
                   p.furnace && p.pane == net::ContainerKind::EnchantingTable
                       ? (mouse ? "Click: take/put, enchant   Shift+click: to/from table   Q: drop   E: close"
                                : "A: take/put, enchant   Y: to/from table   LB/RB: inventory/table   B: back")
                   : p.furnace && p.pane != net::ContainerKind::Furnace
                       ? (mouse ? "Click: take/put   Shift+click: to/from station   Q: drop   E: close"
                                : "A: take/put   Y: to/from station   LB/RB: inventory/station   B: back")
                   : p.furnace ? (mouse ? "Click: take/put   Right click: half/one   Shift+click: to/from furnace   "
                                        "Q: drop   E: close"
                                      : "A: take/put   X: half/one   Y: to/from furnace   LB/RB: inventory/furnace   "
                                        "LT/RT: throw one/all   B: back")
                   : mouse ? "Click: take/put, make   Right click: half/one   Shift+click: move, make all   "
                             "Q: drop   E: close"
                   : p.inRecipes ? "A: make one   Y: make all   X: craftable only   LT/RT: recipe tabs   "
                                   "LB: inventory   B: close"
                                 : "A: take/put   X: half/one   Y: move   LT/RT: throw one/all   RB: recipes   B: back",
                   hintScale, kTextDim);

        if (!mouse) {
            // Controller: the stack in hand floats over the selection frame.
            if (p.heldSlot >= 0 && p.heldCount > 0) {
                const vec2 at = p.inChest ? L.chestSlotLo(p.chestRow, p.col) + vec2(slot * 0.8f, slot * 0.2f)
                                : p.inRecipes && p.furnace ? L.paneSlotLo(p.pane, p.pane == net::ContainerKind::BrewingStand ? p.furnaceSlot : std::min(p.furnaceSlot, 2u)) + vec2(slot * 0.8f, slot * 0.2f)
                                : p.inRecipes ? L.listLo + vec2(L.listW - slot * 0.5f, -slot * 0.25f)
                                            : L.gridSlotLo(p.row, p.col) + vec2(slot * 0.8f, slot * 0.2f);
                appendItemIcon(out, m_content, m_registry, p.heldItem, at, slot - 4.0f * u);
                if (p.heldCount > 1) {
                    const std::string c = std::to_string(p.heldCount);
                    appendText(out, at + vec2(slot * 0.5f - textWidth(c, u), slot * 0.5f - 8.0f * u), c, u, kText);
                }
            }
            continue;
        }
        // The stack on the pointer, or a name tag for what is under it.
        if (p.heldSlot >= 0 && p.heldCount > 0) {
            appendItemIcon(out, m_content, m_registry, p.heldItem, p.pointer, slot - 4.0f * u);
            if (p.heldCount > 1) {
                const std::string c = std::to_string(p.heldCount);
                appendText(out, p.pointer + vec2(slot * 0.5f - textWidth(c, u), slot * 0.5f - 8.0f * u), c, u, kText);
            }
        } else {
            std::string tip;
            if (p.hover == Hover::Slot) {
                const net::SlotState s = stackAt(slotUnderCursor(p));
                if (s.count > 0)
                    tip = displayName(m_content, s.item);
                if (s.count > 0 && enchanted(s))
                    tip += " (" + enchantText(s) + ")";
            } else if (p.hover == Hover::Tab) {
                tip = recipeTabName(p.hoverTab);
            } else if (p.hover == Hover::Search && !p.searchFocus) {
                tip = "Click and type to find a recipe (right click clears)";
            } else if (p.hover == Hover::Toggle) {
                tip = p.craftableOnly ? "Showing what you can make now" : "Show only what you can make now";
            } else if (p.hover == Hover::Offer) {
                const net::ContainerSnapshot* c = m_access.container(local);
                const u32 k = p.furnaceSlot - 2;
                if (c && k < items::kEnchantOffers && c->enchantOffers[k].cost > 0)
                    tip = std::format("Enchant: needs level {}, uses {} level{} and {} azurite", c->enchantOffers[k].cost, k + 1,
                                      k == 0 ? "" : "s", k + 1);
            } else if (trader && p.hover == Hover::Recipe && p.recipeRow < recipes) {
                const net::TradeOfferState& o = trader->offers[p.recipeRow];
                const auto [soldOut, afford] = offerState(p.recipeRow);
                tip = soldOut ? "Sold out" : (afford ? "Buy " : "") + displayName(m_content, o.result.item);
            } // recipes: the details under the grid name them (a tag would hide the tiles around)
            if (!tip.empty()) {
                const vec2 lo = p.pointer + vec2(10.0f * u, -14.0f * u);
                const vec2 hi = lo + vec2(textWidth(tip, u) + 4.0f * u, 12.0f * u);
                out.push_back(rect(lo, hi, rgba(16, 10, 24, 235)));
                frame(out, lo, hi, u, rgba(90, 70, 110));
                appendText(out, lo + vec2(2.0f * u, 2.0f * u), tip, u, kText);
            }
        }
    }
}

} // namespace dc::game
