#pragma once
// Crafting and inventory UI for local players.
//
// Two front ends over the same Client calls (requestCraft, requestMoveSlot):
//   * ImGui panels "Hotbar" and "Crafting" in the debug overlay: click a
//     recipe to craft, click two slots to move or swap them.
//   * A controller-friendly crafting mode that needs no overlay: Inventory
//     (E / pad North) toggles it per player; Next/Prev item cycles recipes,
//     Place crafts one, PickBlock drops one of the held item, Break or
//     Inventory leaves. Each change is logged.
#include <vector>

#include "dc/client/client.hpp"
#include "dc/items/content.hpp"
#include "dc/platform/input.hpp"
#include "dc/tools/debug_ui.hpp"

namespace dc::game {

class CraftingUi {
public:
    CraftingUi(client::Client& client, const items::Content& content, u32 localPlayers);
    ~CraftingUi();
    CraftingUi(const CraftingUi&) = delete;
    CraftingUi& operator=(const CraftingUi&) = delete;

    // Call before Client::frame with each player's snapshot. In crafting mode
    // the item/place/break presses are consumed here instead of reaching the world.
    void handleInput(u32 local, platform::InputSnapshot& input);

    bool craftingMode(u32 local) const { return local < m_players.size() && m_players[local].open; }
    items::RecipeId selectedRecipe(u32 local) const { return m_players[local].recipe; }

    // Whether local player `local` has the inputs and room for `recipe` (station not checked).
    bool hasInputs(u32 local, items::RecipeId recipe) const;

private:
    struct PlayerUi {
        bool open = false;
        items::RecipeId recipe = 0;
    };
    void describe(u32 local) const;
    void drawHotbar();
    void drawCrafting();

    client::Client& m_client;
    const items::Content& m_content;
    std::vector<PlayerUi> m_players;
    tools::PanelId m_hotbarPanel = 0;
    tools::PanelId m_craftPanel = 0;
    i32 m_moveFrom = -1;  // ImGui slot picked for a move
    i32 m_panelPlayer = 0; // which local player the panels show
};

} // namespace dc::game
