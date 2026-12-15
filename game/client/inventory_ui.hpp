#pragma once
// On-screen inventory for every local player, drawn with the renderer's UI
// quads (dc/render/ui.hpp) inside each player's split-screen viewport:
//
//   * HUD: the hotbar (number keys, scroll wheel or shoulder buttons select),
//     the selected item's name for a moment after it changes, and the held
//     block in the corner.
//   * Inventory screen (Inventory: E / pad Y): the 4 armour slots (head,
//     chest, legs, feet) with the armour total, all 36 slots and the recipe
//     book side by side; every split-screen player has their own screen.
//     The recipe book (recipe_book.hpp) only has what can be made by hand;
//     using a workbench (right click / LT on it) opens the same screen with
//     its recipes too, titled with the station. It is a grid of what can be made, ready
//     ones first (bright, with how many), then ones that only need a station
//     in reach (amber, with the station's icon), then the rest (dim). Tabs on
//     top (all, building, tools and combat, food, materials, furnace), a
//     search box (click it and type; any tab) and a "craftable" filter. The
//     chosen recipe's inputs (have / need), station and how to make it are
//     spelled out under the grid.
//     Armour slots only take the matching piece; shift-click / Y on a piece
//     puts it on (or takes it off into the backpack).
//     With the mouse (the game frees the pointer while it is open):
//       left click            pick up / put down / swap a stack; craft one
//       right click           pick up half; put down one at a time
//       shift + left click    move a stack between hotbar and backpack; craft all
//       click outside         drop the stack on the pointer (right click: one)
//       Q                     drop one (from the pointer, or the slot under it)
//       wheel                 scroll the recipe book
//       click a tab / the search box / the filter   switch tab, type a
//                             search (Enter or Esc stops typing), craftable only
//     With a gamepad (a selection frame that snaps from slot to slot):
//       stick / d-pad         move between slots or recipes
//       A                     take / put down / swap a stack; craft one
//       X                     take half; put down one; in the book: craftable only
//       Y                     move a stack between hotbar and backpack; craft all
//       LB / RB               inventory / crafting
//       LT / RT               throw one / the whole stack; in the book: tabs
//       B                     put the stack in hand back, else close
//     The scheme follows the last device used (moving the mouse or clicking
//     switches to mouse; any pad input to the pad). E, Esc or Start closes.
//   * Furnace screen: using a furnace (right click / LT on it) opens the same
//     screen with the furnace in place of the recipe list: the input slot on
//     top, the flame (fuel left) and the fuel slot below it, the arrow (smelt
//     progress) and the output slot to the right. Stacks move between the
//     inventory and the furnace with the same clicks and buttons; shift-click
//     or Y sends an item to the input if it can be smelted, else to the fuel
//     slot, and from the furnace back into the inventory. Closing the screen
//     closes the furnace (it keeps burning). A brewing stand opens the same
//     way: fuel and ingredient on top, the three bottles below.
//   * The offhand slot (a shield) sits under the armour column.
//   * Chest screen: using a chest or barrel opens the same screen with the
//     chest's slots (3 rows, 6 for a double chest) above the inventory grid
//     and no recipe list. Up from the top backpack row (or RB) moves the pad
//     frame into the chest, down from its bottom row (or LB) back out.
//     Shift-click or Y moves a stack between the chest and the inventory,
//     topping up matching stacks first. Closing the screen closes the chest.
//   * Trade screen: using a townsperson (right click / LT on them) opens the
//     screen with their offers in place of the recipe list, titled with
//     their trade: price (one or two stacks) -> goods, dim when sold out or
//     unaffordable. Click / A buys once, shift-click / Y as many times as
//     the price allows. Closing the screen ends the trade.
//     While it is open the player's input does nothing else. Closed, Q drops
//     one of the selected hotbar item.
//
// Everything goes through InventoryAccess, so tests drive it without a client.
#include <optional>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/inventory.hpp"
#include "dc/net/protocol.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"
#include "dc/render/view.hpp"
#include "dc/world/block.hpp"
#include "recipe_book.hpp"

namespace dc::client {
class Client;
}

namespace dc::game {

class InventoryAccess {
public:
    virtual ~InventoryAccess() = default;
    virtual const net::InventorySnapshot* inventory(u32 local) const = 0;
    virtual u32 selectedSlot(u32 local) const = 0;
    virtual void requestCraft(u32 local, items::RecipeId recipe, u8 times) = 0;
    // count 0: the whole stack (merge or swap); otherwise up to count items
    // onto an empty or matching slot.
    virtual void requestMoveSlot(u32 local, u8 from, u8 to, u8 count = 0) = 0;
    virtual void requestDrop(u32 local, u8 slot, u8 count) = 0;
    // The container (furnace) the player has open, or null; closing it.
    virtual const net::ContainerSnapshot* container(u32 /*local*/) const { return nullptr; }
    virtual void requestCloseContainer(u32 /*local*/) {}
    // Enchanting table: take offer 0..2.
    virtual void requestEnchant(u32 /*local*/, u8 /*offer*/) {}
    // Buys offer `offer` of the open trader `times` times.
    virtual void requestTrade(u32 /*local*/, u16 /*offer*/, u8 /*times*/) {}
    // Whether a crafting station block (a recipe's stationBlock) is in reach.
    virtual bool stationNear(u32 /*local*/, world::BlockId /*station*/) const { return true; }
    // A crafting station the player just used (right click a workbench), once.
    virtual std::optional<world::BlockId> takeStationUse(u32 /*local*/) { return std::nullopt; }
};

// InventoryAccess over a client::Client.
class ClientInventoryAccess final : public InventoryAccess {
public:
    explicit ClientInventoryAccess(client::Client& c) : m_client(c) {}
    const net::InventorySnapshot* inventory(u32 local) const override;
    u32 selectedSlot(u32 local) const override;
    void requestCraft(u32 local, items::RecipeId recipe, u8 times) override;
    void requestMoveSlot(u32 local, u8 from, u8 to, u8 count = 0) override;
    void requestDrop(u32 local, u8 slot, u8 count) override;
    const net::ContainerSnapshot* container(u32 local) const override;
    void requestCloseContainer(u32 local) override;
    void requestEnchant(u32 local, u8 offer) override;
    void requestTrade(u32 local, u16 offer, u8 times) override;
    bool stationNear(u32 local, world::BlockId station) const override;
    std::optional<world::BlockId> takeStationUse(u32 local) override;

private:
    client::Client& m_client;
};

class InventoryUi {
public:
    InventoryUi(InventoryAccess& access, const items::Content& content, const world::BlockRegistry& registry,
                u32 localPlayers);

    // Before Client::frame, with each player's snapshot. While the screen is
    // open the snapshot is consumed (no walking, looking or editing).
    // `typed`: the window's text this frame ('\b' Backspace, '\n' Enter) for
    // the recipe search; only used while the search box has the keyboard.
    void handleInput(u32 local, platform::InputSnapshot& input, f32 dt, std::string_view typed = {});
    // Whether a player is typing in the recipe search (turn on text input).
    bool keyboardTyping() const;

    // Every local player's HUD and open screen, in framebuffer pixels, laid
    // out in render::splitScreenLayout(localPlayers). Call once per frame.
    void build(uvec2 framebuffer, f32 dt, std::vector<render::UiQuad>& out);

    bool isOpen(u32 local) const { return local < m_players.size() && m_players[local].open; }
    // Whether the open screen shows a furnace or station, and which.
    bool furnaceOpen(u32 local) const { return isOpen(local) && m_players[local].furnace; }
    net::ContainerKind paneKind(u32 local) const {
        return furnaceOpen(local) ? m_players[local].pane : net::ContainerKind::None;
    }
    // Framebuffer-pixel centre of enchanting table offer 0..2 (tests, tools).
    vec2 offerCentre(u32 local, u32 offer) const;
    bool brewingOpen(u32 local) const { return paneKind(local) == net::ContainerKind::BrewingStand; }
    // Rows of the chest the open screen shows (3, or 6 for a double chest); 0 = none.
    u32 chestRows(u32 local) const { return isOpen(local) ? m_players[local].chestRows : 0u; }
    // Whether the open screen shows a trader's offers.
    bool traderOpen(u32 local) const { return isOpen(local) && m_players[local].trader; }

    // Where the cursor is (for tests and tools).
    struct Cursor {
        bool inRecipes = false;  // in the right-hand pane (recipes, or the furnace)
        // Slot under the cursor: 0..8 hotbar, 9..35 backpack, 36..39 armour,
        // 40 the offhand (shield), and from net::kContainerSlotBase the open
        // container's slots (furnace input, fuel, output; brewing stand
        // bottles, ingredient, fuel).
        u32 slot = 0;
        items::RecipeId recipe = 0; // recipe, or trade offer on the trade screen
        i32 heldSlot = -1;       // mouse: slot the stack on the pointer comes from
        u32 heldCount = 0;       // mouse: how many of it are on the pointer
    };
    Cursor cursor(u32 local) const;

    // Framebuffer-pixel centres of an inventory or furnace slot and of the recipe list's
    // n-th visible row on the open screen, as of the last build() (tests, tools).
    vec2 slotCentre(u32 local, u32 slot) const;
    vec2 recipeRowCentre(u32 local, u32 visibleRow) const; // trade offers
    // Recipe book: the n-th visible tile, a tab, the search box, the filter.
    vec2 recipeTileCentre(u32 local, u32 visibleTile) const;
    vec2 recipeTabCentre(u32 local, RecipeTab tab) const;
    vec2 searchBoxCentre(u32 local) const;
    vec2 craftableToggleCentre(u32 local) const;
    // What the book shows now, in order (tests, tools).
    const std::vector<RecipeEntry>& recipeBook(u32 local) const { return m_players[local].book; }
    RecipeTab recipeTab(u32 local) const { return m_players[local].tab; }
    bool craftableOnly(u32 local) const { return m_players[local].craftableOnly; }
    const std::string& searchText(u32 local) const { return m_players[local].search; }
    bool searching(u32 local) const { return isOpen(local) && m_players[local].searchFocus; }
    // The crafting station the open screen is for (a workbench), or kInvalidBlock.
    world::BlockId station(u32 local) const { return isOpen(local) ? m_players[local].station : world::kInvalidBlock; }

    // UI scale (1 px of art = scale screen pixels) for a viewport size.
    static u32 scaleFor(uvec2 viewportPx);

private:
    enum class Hover : u8 { Outside, Panel, Slot, Recipe, Offer, Tab, Search, Toggle };
    struct PlayerUi {
        bool open = false;
        // Mouse: the pointer, what is under it and the stack it carries. The
        // stack stays in heldSlot on the server until it is put down.
        bool mouse = false;
        vec2 pointer{0.0f};
        Hover hover = Hover::Outside;
        i32 heldSlot = -1;
        u32 heldCount = 0;
        items::ItemId heldItem = items::kNoItem;
        f32 heldGrace = 0.0f;     // seconds to wait for the server before checking the held stack
        u32 row = 3, col = 0;     // grid cursor: rows 0..2 backpack, row 3 hotbar
        bool inArmor = false;     // cursor in the armour column (row = head..feet)
        bool inRecipes = false;
        u32 recipeRow = 0;        // index into the recipe list
        u32 recipeScroll = 0;
        ivec2 heldDir{0};         // navigation auto-repeat
        f32 repeatIn = 0.0f;
        u32 lastSelected = ~0u;   // for the item-name popup
        f32 nameSeconds = 0.0f;
        // Furnace screen: the right pane shows the open furnace.
        // Also the station screens (enchanting table, anvil, grindstone,
        // smithing table) and the brewing stand: `pane` says which.
        bool furnace = false;
        net::ContainerKind pane = net::ContainerKind::None;
        u32 furnaceSlot = 0;      // pad cursor in the pane: its slots, then (table) offers 0..2
        f32 ignoreContainer = 0.0f; // after closing: seconds to ignore the server's stale copy
        // Chest screen: the open chest's rows (3, or 6 for a double chest) above
        // the inventory grid; 0 = no chest.
        u32 chestRows = 0;
        bool inChest = false;      // cursor in the chest grid (chestRow, col)
        u32 chestRow = 0;
        // Trade screen: the right-hand list shows the open trader's offers.
        bool trader = false;
        u32 listRows = 0;         // rows in the right-hand list (recipes or offers)
        // Recipe book: recipeRow indexes `book`, recipeScroll counts tile rows.
        std::vector<RecipeEntry> book;
        RecipeTab tab = RecipeTab::All;
        RecipeTab hoverTab = RecipeTab::All;
        bool craftableOnly = false;
        std::string search;
        bool searchFocus = false;
        f32 caret = 0.0f;
        items::ItemId bookItem = items::kNoItem; // the chosen entry's output: it stays chosen when the order changes
        world::BlockId station = world::kInvalidBlock; // opened by using this station (workbench)
    };
    bool bookShown(const PlayerUi& p) const { return p.open && !p.furnace && !p.trader && p.chestRows == 0; }
    void refreshBook(u32 local, PlayerUi& p);
    void craftEntry(u32 local, const PlayerUi& p, bool all);
    // Crafts the recipe, or buys the offer, on the list's chosen row.
    void useRow(u32 local, const PlayerUi& p, bool all);
    u32 listRowsFor(u32 local, const PlayerUi& p) const;
    void navigate(PlayerUi& p, ivec2 dir);
    void padInput(u32 local, PlayerUi& p, const platform::InputSnapshot& in);
    void validateHeld(u32 local, PlayerUi& p, f32 dt);
    void handleMouse(u32 local, PlayerUi& p, const platform::InputSnapshot& in, f32 dt);
    void clickSlot(u32 local, PlayerUi& p, u32 slot, bool left, bool shift);
    void quickMove(u32 local, u32 slot);
    void takeHeld(PlayerUi& p, u32 n);
    u32 slotUnderCursor(const PlayerUi& p) const {
        if (p.furnace && p.inRecipes && onOffer(p))
            return ~0u;
        if (p.chestRows > 0 && p.inChest)
            return net::kContainerSlotBase + p.chestRow * items::kHotbarSlots + p.col;
        if (p.furnace && p.inRecipes)
            return net::kContainerSlotBase + p.furnaceSlot;
        if (p.inArmor)
            return p.row >= items::kArmorSlots ? items::kOffhandSlot : items::kFirstArmorSlot + p.row;
        return p.row < 3 ? 9 + p.row * 9 + p.col : p.col;
    }
    static bool onOffer(const PlayerUi& p) {
        return p.pane == net::ContainerKind::EnchantingTable && p.furnaceSlot >= 2;
    }
    // Whether `item` may go in `slot` (armour slots take their own piece only).
    bool fitsSlot(u32 slot, u16 item) const;
    // An inventory or open-container slot (empty when out of range).
    net::SlotState stackAt(u32 local, u32 slot) const;
    void closeScreen(u32 local, PlayerUi& p);

    InventoryAccess& m_access;
    const items::Content& m_content;
    const world::BlockRegistry& m_registry;
    std::vector<PlayerUi> m_players;
    uvec2 m_framebuffer{0}; // from the last build(), for hit testing
};

// Item icons are layers of the block texture array after the registry's own:
// one per item that is not a block, named after the item, in item id order
// (an item whose name is already a registry texture reuses it). Pass
// textureLayerNames() to Renderer::loadBlockTextures. Same rule as
// client::itemTextureNames() for item pickups in the world.
std::vector<std::string> textureLayerNames(const world::BlockRegistry& registry, const items::Content* content);
i32 itemIconLayer(const world::BlockRegistry& registry, const items::Content& content, items::ItemId item);

// Drawing helpers shared by the HUD and tests: an item's icon (an isometric
// cube for blocks, a flat tile otherwise) and pixel text in the built-in font.
void appendItemIcon(std::vector<render::UiQuad>& out, const items::Content& content,
                    const world::BlockRegistry& registry, items::ItemId item, vec2 centre, f32 size, f32 alpha = 1.0f);
void appendText(std::vector<render::UiQuad>& out, vec2 topLeft, std::string_view text, f32 scale, u32 color,
                bool shadow = true);
f32 textWidth(std::string_view text, f32 scale);

} // namespace dc::game
