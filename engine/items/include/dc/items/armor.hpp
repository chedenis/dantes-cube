#pragma once
// Armour: how much worn gear cuts the damage a player takes, and its wear.
// Pure functions of the shared content, so the server (authoritative) and
// the client (inventory tooltips, the armour bar) agree.
//
// Defense works like Minecraft's (Java 1.9+), on the same half-heart scale
// (players have 20 health):
//
//   points = clamp(defense - 4 * damage / (toughness + 8), defense / 5, 20)
//   damage * (1 - points / 25)
//
// so a full set of 20 points takes 80% off small hits and toughness keeps
// big hits from cutting through it. Armour only stops hits (creatures,
// melee, arrows); fire protection cuts lava and fire separately. Falls,
// drowning and suffocation go straight through.

#include "dc/core/types.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr f32 kMaxArmorPoints = 20.0f;

struct ArmorTotals {
    u32 defense = 0;
    u32 toughness = 0;
    f32 fireProtection = 0.0f; // summed over pieces, capped at kMaxFireProtection
    u32 pieces = 0;
};

inline constexpr f32 kMaxFireProtection = 0.8f;

// What the armour slots of `inventory` add up to.
ArmorTotals wornArmor(const ItemRegistry& items, const Inventory& inventory);

// Damage left after armour for one hit of `damage` (fractional; the sim
// carries the remainder so small hits still add up).
f32 armorReducedDamage(f32 damage, const ArmorTotals& armor);

// Damage left after fire protection for lava or fire.
f32 fireReducedDamage(f32 damage, const ArmorTotals& armor);

// Wear each worn piece takes from one hit of `damage`: max(1, damage / 4).
u16 armorWearForHit(f32 damage);

} // namespace dc::items
