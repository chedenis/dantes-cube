#include "dc/items/armor.hpp"

#include <algorithm>

namespace dc::items {

ArmorTotals wornArmor(const ItemRegistry& items, const Inventory& inventory) {
    ArmorTotals t;
    for (const ItemStack& s : inventory.armor()) {
        if (s.empty() || !items.valid(s.item))
            continue;
        const ArmorStats& a = items.info(s.item).armor;
        if (a.slot == ArmorSlot::None)
            continue;
        t.defense += a.defense;
        t.toughness += a.toughness;
        t.fireProtection += a.fireProtection;
        ++t.pieces;
    }
    t.fireProtection = std::clamp(t.fireProtection, 0.0f, kMaxFireProtection);
    return t;
}

f32 armorReducedDamage(f32 damage, const ArmorTotals& armor) {
    if (damage <= 0.0f || armor.defense == 0)
        return std::max(damage, 0.0f);
    const f32 def = static_cast<f32>(armor.defense);
    const f32 tough = static_cast<f32>(armor.toughness);
    const f32 points = std::clamp(def - 4.0f * damage / (tough + 8.0f), def / 5.0f, kMaxArmorPoints);
    return damage * (1.0f - points / 25.0f);
}

f32 fireReducedDamage(f32 damage, const ArmorTotals& armor) {
    return std::max(damage, 0.0f) * (1.0f - std::clamp(armor.fireProtection, 0.0f, kMaxFireProtection));
}

u16 armorWearForHit(f32 damage) {
    return static_cast<u16>(std::max(1.0f, damage / 4.0f));
}

} // namespace dc::items
