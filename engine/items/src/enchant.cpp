// Experience, enchanting, anvils, grindstones and smithing.
// TODO(I): workstream I replaces these stubs with the real rules.

#include "dc/items/enchant.hpp"

namespace dc::items {

u32 xpToNextLevel(u32 level) {
    if (level >= 31)
        return 9 * level - 158;
    if (level >= 16)
        return 5 * level - 38;
    return 2 * level + 7;
}

u32 xpForLevel(u32 level) {
    u32 total = 0;
    for (u32 l = 0; l < level; ++l)
        total += xpToNextLevel(l);
    return total;
}

XpLevel xpLevelOf(u32 totalPoints) {
    XpLevel out;
    u32 left = totalPoints;
    while (left >= xpToNextLevel(out.level)) {
        left -= xpToNextLevel(out.level);
        ++out.level;
    }
    out.points = left;
    out.progress = static_cast<f32>(left) / static_cast<f32>(xpToNextLevel(out.level));
    return out;
}

std::optional<u32> spendLevels(u32, u32) { return std::nullopt; } // TODO(I)
u32 xpDroppedOnDeath(u32) { return 0; }                             // TODO(I)
std::vector<u16> splitXpOrbs(u32) { return {}; }                    // TODO(I)

namespace {
constexpr EnchantInfo kNone{};
}

std::span<const EnchantInfo> enchantCatalog() { return {&kNone, 1}; } // TODO(I)
const EnchantInfo& enchantInfo(EnchantId) { return kNone; }
EnchantId enchantByName(std::string_view) { return EnchantId::None; }
std::string enchantLabel(Enchant) { return {}; }

u8 enchantLevel(const ItemStack& stack, EnchantId id) {
    for (const Enchant& e : stack.enchants)
        if (e.level != 0 && e.id == static_cast<u8>(id))
            return e.level;
    return 0;
}
bool isEnchanted(const ItemStack& stack) { return stack.enchants[0].level != 0; }
bool addEnchant(ItemStack&, Enchant) { return false; }                 // TODO(I)
bool enchantFits(const Content&, ItemId, EnchantId) { return false; } // TODO(I)
bool enchantConflicts(const ItemStack&, EnchantId) { return false; }   // TODO(I)

f32 enchantDamageBonus(const ItemStack&, bool) { return 0.0f; }  // TODO(I)
f32 bowDamageMultiplier(const ItemStack&) { return 1.0f; }       // TODO(I)
f32 enchantKnockbackBonus(const ItemStack&) { return 0.0f; }     // TODO(I)
f32 swiftSpeedFactor(const ItemStack&, f32) { return 1.0f; }     // TODO(I)
u32 plunderExtra(const ItemStack&, u64) { return 0; }            // TODO(I)
u32 bountyCount(const ItemStack&, u32 count, u64) { return count; } // TODO(I)
bool sturdyWears(const ItemStack&, bool, u64) { return true; }   // TODO(I)
u32 protectionFactor(std::span<const ItemStack>, HitKind) { return 0; } // TODO(I)
f32 protectionReducedDamage(f32 damage, u32) { return damage; } // TODO(I)
f32 gillsBreathBonus(std::span<const ItemStack>) { return 0.0f; } // TODO(I)
u16 brambleDamage(std::span<const ItemStack>, u64) { return 0; }   // TODO(I)

std::array<EnchantOffer, kEnchantOffers> enchantOffers(const Content&, const ItemStack&, u32, u32) {
    return {}; // TODO(I)
}
ItemStack applyEnchantOffer(const Content&, const ItemStack& item, u32, u32, u32) { return item; } // TODO(I)

StationResult anvilResult(const Content&, const ItemStack&, const ItemStack&) { return {}; } // TODO(I)
StationResult grindstoneResult(const Content&, const ItemStack&, const ItemStack&, u64) { return {}; } // TODO(I)
RecipeId smithingRecipeFor(const Content&, const ItemStack&, const ItemStack&) { return kNoRecipe; } // TODO(I)
StationResult smithingResult(const Content&, const ItemStack&, const ItemStack&) { return {}; } // TODO(I)

std::string encodeStackExtras(const ItemStack&) { return {}; } // TODO(I)
bool decodeStackExtras(std::string_view, ItemStack&) { return true; } // TODO(I)

} // namespace dc::items
