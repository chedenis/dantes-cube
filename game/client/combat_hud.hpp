#pragma once
// Combat HUD for every local player, in each split-screen viewport, drawn
// with UI quads next to the hotbar (inventory_ui.hpp):
//
//   * Hearts above the hotbar's left end: 2 health per heart, half hearts,
//     a shake when hit and a pulse when low.
//   * A red flash at the screen edges when hurt.
//   * Under the crosshair: the swing cooldown and the bow's draw.
//   * Top centre: the name and health bar of the creature under the
//     crosshair, Diablo style (monsters in red, villagers named only).

#include <span>
#include <vector>

#include "dc/client/client.hpp"
#include "dc/core/types.hpp"
#include "dc/render/ui.hpp"

namespace dc::game {

class CombatHud {
public:
    // statuses: one per local player (client::Client::status). Skips players
    // whose inventory screen is open (hidden[i]).
    void build(uvec2 framebuffer, f32 dt, std::span<const client::PlayerStatus> statuses, std::span<const bool> hidden,
               std::vector<render::UiQuad>& out);

    // The display name of a creature archetype ("bone_knight" -> "Bone knight").
    static std::string creatureName(u16 archetype);

private:
    f32 m_time = 0.0f;
};

} // namespace dc::game
