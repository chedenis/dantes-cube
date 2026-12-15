#pragma once
// Worn armour drawn on player avatars.
//
// The avatar is a static mesh (game/assets/models/my_dude.glb, a blocky
// dwarf), so armour is a set of boxes fitted around it, posed with the
// avatar's own model instance: a helmet over the crown and the back of the
// head (the face and beard stay visible), a breastplate with pauldrons, a
// tasset skirt with knee guards, and two boots that step with the feet the
// way model.vert steps them. Boxes are solid-colour world quads in the
// piece's material colour (leather, iron, garnet, hellfire), shaded per face
// with a darker trim, so they need no texture art.
//
// Avatar space: fractions of the avatar's height, feet at the origin, the
// face towards -Z (like the fitted model), x to the avatar's left.

#include <array>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/render/model.hpp"
#include "dc/render/ui.hpp"

namespace dc::client {

// One box of a piece, in avatar space.
struct ArmorBox {
    vec3 min{0.0f};
    vec3 max{0.0f};
    i8 tone = 0;       // 0 the material colour, -1 darker trim, +1 lighter highlight
    i8 foot = 0;       // boots: -1 / +1 steps with that foot (x < 0 / x > 0), 0 = rigid
};

// The boxes for one armour slot (items::ArmorSlot), avatar space.
std::span<const ArmorBox> armorBoxes(items::ArmorSlot slot);

// RGBA8 colour of an armour item's material, from its name prefix (the
// held-item sprite colours: leather, iron, garnet, hellfire, ...).
u32 armorColor(const items::ItemDesc& item);

// Appends the quads for every worn piece (`worn`: item ids head, chest,
// legs, feet; 0 = none) on the avatar posed as `pose`, `height` metres tall.
// Returns how many quads it added.
usize appendWornArmor(std::vector<render::WorldQuad>& out, const items::Content& content,
                      std::span<const u16, 4> worn, const render::ModelInstance& pose, f32 height, u32 viewMask);

// Appends a shield (offhand item `shield`, an items::ItemKind::Shield) on
// the avatar's left arm: flat at its side, or held up in front of the chest
// while `raised`. A plank board with an iron rim and boss. Returns the quads added.
usize appendShield(std::vector<render::WorldQuad>& out, const items::Content& content, u16 shield, bool raised,
                   const render::ModelInstance& pose, f32 height, u32 viewMask);

} // namespace dc::client
