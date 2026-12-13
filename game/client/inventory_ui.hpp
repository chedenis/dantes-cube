#pragma once
// On-screen inventory for every local player, drawn with the renderer's UI
// quads (dc/render/ui.hpp) inside each player's split-screen viewport:
//
//   * HUD: the hotbar (number keys, scroll wheel or shoulder buttons select),
//     the selected item's name for a moment after it changes, and the held
//     block in the corner.
//   * Inventory screen (Inventory: E / pad Y): all 36 slots and the recipe
//     list side by side, driven by movement input so a gamepad works as well
//     as a keyboard and every split-screen player has their own screen.
//       move (WASD / stick)   choose a slot or recipe
//       Jump or Place         take a slot / put it down (move or swap) / craft one
//       Crouch or Break       drop one from the slot / craft as many as 8
//       Inventory or Pause    close
//     While it is open the player's input does nothing else.
//
// Everything goes through InventoryAccess, so tests drive it without a client.
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"
#include "dc/render/view.hpp"
#include "dc/world/block.hpp"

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
    virtual void requestMoveSlot(u32 local, u8 from, u8 to) = 0;
    virtual void requestDrop(u32 local, u8 slot, u8 count) = 0;
};

// InventoryAccess over a client::Client.
class ClientInventoryAccess final : public InventoryAccess {
public:
    explicit ClientInventoryAccess(client::Client& c) : m_client(c) {}
    const net::InventorySnapshot* inventory(u32 local) const override;
    u32 selectedSlot(u32 local) const override;
    void requestCraft(u32 local, items::RecipeId recipe, u8 times) override;
    void requestMoveSlot(u32 local, u8 from, u8 to) override;
    void requestDrop(u32 local, u8 slot, u8 count) override;

private:
    client::Client& m_client;
};

class InventoryUi {
public:
    InventoryUi(InventoryAccess& access, const items::Content& content, const world::BlockRegistry& registry,
                u32 localPlayers);

    // Before Client::frame, with each player's snapshot. While the screen is
    // open the snapshot is consumed (no walking, looking or editing).
    void handleInput(u32 local, platform::InputSnapshot& input, f32 dt);

    // Every local player's HUD and open screen, in framebuffer pixels, laid
    // out in render::splitScreenLayout(localPlayers). Call once per frame.
    void build(uvec2 framebuffer, f32 dt, std::vector<render::UiQuad>& out);

    bool isOpen(u32 local) const { return local < m_players.size() && m_players[local].open; }

    // Where the cursor is (for tests and tools).
    struct Cursor {
        bool inRecipes = false;
        u32 slot = 0;            // inventory slot under the cursor (0..8 hotbar, 9..35 backpack)
        items::RecipeId recipe = 0;
        i32 picked = -1;         // slot taken by the last activate, waiting to be put down
    };
    Cursor cursor(u32 local) const;

    // UI scale (1 px of art = scale screen pixels) for a viewport size.
    static u32 scaleFor(uvec2 viewportPx);

private:
    struct PlayerUi {
        bool open = false;
        u32 row = 3, col = 0;     // grid cursor: rows 0..2 backpack, row 3 hotbar
        bool inRecipes = false;
        u32 recipeRow = 0;        // index into the recipe list
        u32 recipeScroll = 0;
        i32 picked = -1;
        ivec2 heldDir{0};         // navigation auto-repeat
        f32 repeatIn = 0.0f;
        u32 lastSelected = ~0u;   // for the item-name popup
        f32 nameSeconds = 0.0f;
    };
    void navigate(PlayerUi& p, ivec2 dir);
    void activate(u32 local, PlayerUi& p, bool secondary);
    u32 slotUnderCursor(const PlayerUi& p) const { return p.row < 3 ? 9 + p.row * 9 + p.col : p.col; }

    InventoryAccess& m_access;
    const items::Content& m_content;
    const world::BlockRegistry& m_registry;
    std::vector<PlayerUi> m_players;
};

// Drawing helpers shared by the HUD and tests: an item's icon (an isometric
// cube for blocks, a flat tile otherwise) and pixel text in the built-in font.
void appendItemIcon(std::vector<render::UiQuad>& out, const items::Content& content,
                    const world::BlockRegistry& registry, items::ItemId item, vec2 centre, f32 size, f32 alpha = 1.0f);
void appendText(std::vector<render::UiQuad>& out, vec2 topLeft, std::string_view text, f32 scale, u32 color,
                bool shadow = true);
f32 textWidth(std::string_view text, f32 scale);

} // namespace dc::game
