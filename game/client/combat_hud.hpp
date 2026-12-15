#pragma once
// Combat HUD for every local player, in each split-screen viewport, drawn
// with UI quads next to the hotbar (inventory_ui.hpp):
//
//   * Hearts above the hotbar's left end: 2 health per heart, half hearts,
//     a shake when hit and a pulse when low.
//   * Armour above the hearts: one shield per 2 armour points (half shields
//     too), only while wearing any (Minecraft-style).
//   * Food above the hotbar's right end: ten bread rolls, 2 food points
//     each, emptying from the left; they shiver at 6 points or less (too
//     hungry to sprint).
//   * A red flash at the screen edges when hurt.
//   * Under the crosshair: the swing cooldown, the bow's draw, or eating.
//   * Top right: status effects with level and time left (blinking near
//     the end).
//   * Top centre: the name and health bar of the creature under the
//     crosshair, Diablo style (monsters in red, villagers named only).

#include <span>
#include <vector>

#include "dc/client/client.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/core/types.hpp"
#include "dc/render/ui.hpp"

namespace dc::game {

// Armour points worn in an inventory snapshot (items::wornArmor().defense).
u32 wornArmorPoints(const items::Content& content, const net::InventorySnapshot* inventory);

class CombatHud {
public:
    // statuses: one per local player (client::Client::status). Skips players
    // whose inventory screen is open (hidden[i]). armorPoints[i]: worn
    // armour defense (wornArmorPoints), none drawn when empty or 0.
    void build(uvec2 framebuffer, f32 dt, std::span<const client::PlayerStatus> statuses, std::span<const bool> hidden,
               std::vector<render::UiQuad>& out, std::span<const u32> armorPoints = {});

    // The display name of a creature archetype ("bone_knight" -> "Bone knight").
    static std::string creatureName(u16 archetype);

private:
    f32 m_time = 0.0f;
};

} // namespace dc::game
