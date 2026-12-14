#include "dc/items/armor.hpp"

namespace dc::items {

// TODO(armour): stubs until the armour impl PR; armour does nothing yet.

ArmorTotals wornArmor(const ItemRegistry& items, const Inventory& inventory) {
    (void)items;
    (void)inventory;
    return {};
}

f32 armorReducedDamage(f32 damage, const ArmorTotals& armor) {
    (void)armor;
    return damage;
}

f32 fireReducedDamage(f32 damage, const ArmorTotals& armor) {
    (void)armor;
    return damage;
}

u16 armorWearForHit(f32 damage) {
    (void)damage;
    return 1;
}

} // namespace dc::items
