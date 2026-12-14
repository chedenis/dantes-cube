#pragma once
// A player's inventory: 9 hotbar slots followed by 27 backpack slots. Pure
// data plus rules; the sim owns the authoritative copy and replicates it.

#include <array>
#include <span>

#include "dc/core/types.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u32 kHotbarSlots = 9;
inline constexpr u32 kInventorySlots = 36;

struct Recipe;

class Inventory {
public:
    std::span<const ItemStack, kInventorySlots> slots() const { return m_slots; }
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
    // stackable item, otherwise swaps. False on an invalid slot.
    bool move(const ItemRegistry& items, u32 from, u32 to);
    // Moves up to `count` items from `from` onto `to` if `to` is empty or holds
    // the same stackable item (as many as fit). False if nothing moved.
    bool moveCount(const ItemRegistry& items, u32 from, u32 to, u32 count);

    // Whether the inputs are here and the output fits after taking them.
    bool canCraft(const ItemRegistry& items, const Recipe& recipe) const;
    // Crafts once if canCraft(); all-or-nothing.
    bool craft(const ItemRegistry& items, const Recipe& recipe);

    bool operator==(const Inventory&) const = default;

private:
    std::array<ItemStack, kInventorySlots> m_slots{};
};

} // namespace dc::items
