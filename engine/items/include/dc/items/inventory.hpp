#pragma once
// A player's inventory: 9 hotbar slots, 27 backpack slots, then 4 armour
// slots (head, chest, legs, feet) and the offhand slot. Pure data plus
// rules; the sim owns the authoritative copy and replicates it.
//
// The armour and offhand slots are worn gear, not storage: add(), room(),
// count(), remove() and crafting only see the first kInventorySlots, and
// move() / moveCount() refuse anything that would leave an armour slot
// holding something other than a piece for that slot, or the offhand slot
// holding anything but a shield.

#include <array>
#include <span>

#include "dc/core/types.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u32 kHotbarSlots = 9;
inline constexpr u32 kInventorySlots = 36; // hotbar + backpack (storage)
inline constexpr u32 kArmorSlots = kArmorSlotCount;
inline constexpr u32 kFirstArmorSlot = kInventorySlots; // 36 head, 37 chest, 38 legs, 39 feet
inline constexpr u32 kOffhandSlot = kInventorySlots + kArmorSlots; // 40: a shield
inline constexpr u32 kTotalSlots = kOffhandSlot + 1;

// The armour slot index for a piece's slot kind, or kTotalSlots for None.
// (Armour slots end before the offhand slot.)
constexpr u32 armorSlot(ArmorSlot s) {
    return s == ArmorSlot::None ? kTotalSlots : kFirstArmorSlot + static_cast<u32>(s) - 1u;
}
constexpr bool isArmorSlot(u32 index) { return index >= kFirstArmorSlot && index < kOffhandSlot; }
// Armour or offhand: worn, not storage.
constexpr bool isWornSlot(u32 index) { return index >= kFirstArmorSlot && index < kTotalSlots; }

struct Recipe;

class Inventory {
public:
    // Every slot: storage, armour, offhand.
    std::span<const ItemStack, kTotalSlots> slots() const { return m_slots; }
    // The worn armour, head first.
    std::span<const ItemStack, kArmorSlots> armor() const {
        return std::span<const ItemStack, kTotalSlots>(m_slots).subspan<kFirstArmorSlot, kArmorSlots>();
    }
    const ItemStack& slot(u32 index) const { return m_slots[index]; }
    void setSlot(u32 index, ItemStack stack) { m_slots[index] = stack; }
    void clear() { m_slots = {}; }

    // Adds as much of `stack` as fits: tops up matching stacks first, then
    // fills empty slots, hotbar first. Returns how many did not fit.
    u32 add(const ItemRegistry& items, ItemStack stack);
    // How many more of `item` would fit.
    u32 room(const ItemRegistry& items, ItemId item) const;

    u32 count(ItemId item) const;
    // Removes `amount` of `item` (from the back, so the hotbar empties last).
    // Removes nothing and returns false if there are fewer than `amount`.
    bool remove(ItemId item, u32 amount);
    // Takes one item out of a slot (placing a block). False if the slot is empty.
    bool takeOne(u32 index);

    // Moves the stack in `from` onto `to`: merges when they hold the same
    // stackable item, otherwise swaps. False on an invalid slot, or when an
    // armour slot would end up holding anything but armour of its kind.
    bool move(const ItemRegistry& items, u32 from, u32 to);
    // Moves up to `count` items from `from` onto `to` if `to` is empty or holds
    // the same stackable item (as many as fit). False if nothing moved
    // (armour slots take one matching piece).
    bool moveCount(const ItemRegistry& items, u32 from, u32 to, u32 count);

    // The shield in the offhand slot (may be empty).
    const ItemStack& offhand() const { return m_slots[kOffhandSlot]; }

    // Puts the armour piece (or shield) in `from` on, swapping out whatever
    // was worn in its slot. False if `from` holds neither.
    bool equip(const ItemRegistry& items, u32 from);

    // Whether the inputs are here and the output fits after taking them.
    bool canCraft(const ItemRegistry& items, const Recipe& recipe) const;
    // Crafts once if canCraft(); all-or-nothing.
    bool craft(const ItemRegistry& items, const Recipe& recipe);

    bool operator==(const Inventory&) const = default;

private:
    std::array<ItemStack, kTotalSlots> m_slots{};
};

} // namespace dc::items
