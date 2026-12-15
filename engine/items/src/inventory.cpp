#include "dc/items/inventory.hpp"

#include <algorithm>
#include <span>

#include "dc/items/content.hpp"

namespace dc::items {
namespace {

bool stackable(const ItemStack& s, ItemId item) {
    return s.item == item && s.instance == 0 && s.count > 0 && s.enchants == ItemStack{}.enchants && s.repairCost == 0;
}

// Two stacks that may merge: same plain item, same enchantments and repair cost.
bool sameKind(const ItemStack& a, const ItemStack& b) {
    return a.item == b.item && a.instance == 0 && b.instance == 0 && a.enchants == b.enchants &&
           a.repairCost == b.repairCost;
}

// Storage slots only: armour slots are worn gear.
template <typename A>
auto storage(A& slots) {
    return std::span(slots.data(), kInventorySlots);
}

// Whether `s` may sit in slot `index`: anything in storage, only a matching
// piece (or nothing) in an armour slot, only a shield in the offhand slot.
bool fits(const ItemRegistry& items, u32 index, const ItemStack& s) {
    if (!isWornSlot(index) || s.empty())
        return true;
    if (!items.valid(s.item))
        return false;
    if (index == kOffhandSlot)
        return items.info(s.item).isShield();
    return armorSlot(items.info(s.item).armor.slot) == index;
}

} // namespace

u32 Inventory::add(const ItemRegistry& items, ItemStack stack) {
    if (stack.empty() || !items.valid(stack.item))
        return stack.count;
    const u32 max = items.maxStack(stack.item);
    u32 left = stack.count;
    if (stack.instance == 0) {
        for (ItemStack& s : storage(m_slots)) {
            if (left == 0)
                break;
            if (s.empty() || !sameKind(s, stack) || s.count >= max)
                continue;
            const u32 n = std::min<u32>(left, max - s.count);
            s.count = static_cast<u16>(s.count + n);
            left -= n;
        }
    }
    for (ItemStack& s : storage(m_slots)) {
        if (left == 0)
            break;
        if (!s.empty())
            continue;
        const u32 n = stack.instance == 0 ? std::min(left, max) : 1u;
        s = stack;
        s.count = static_cast<u16>(n);
        left -= n;
    }
    return left;
}

u32 Inventory::room(const ItemRegistry& items, ItemId item) const {
    if (!items.valid(item))
        return 0;
    const u32 max = items.maxStack(item);
    u32 n = 0;
    for (const ItemStack& s : storage(m_slots)) {
        if (s.empty())
            n += max;
        else if (stackable(s, item))
            n += max - std::min<u32>(s.count, max);
    }
    return n;
}

u32 Inventory::count(ItemId item) const {
    u32 n = 0;
    for (const ItemStack& s : storage(m_slots))
        if (s.item == item)
            n += s.count;
    return n;
}

bool Inventory::remove(ItemId item, u32 amount) {
    if (item == kNoItem || count(item) < amount)
        return false;
    for (auto it = m_slots.rbegin() + (kTotalSlots - kInventorySlots); it != m_slots.rend() && amount > 0; ++it) {
        if (it->item != item)
            continue;
        const u32 n = std::min<u32>(amount, it->count);
        it->count = static_cast<u16>(it->count - n);
        amount -= n;
        if (it->count == 0)
            *it = {};
    }
    return true;
}

bool Inventory::takeOne(u32 index) {
    if (index >= kInventorySlots || m_slots[index].empty())
        return false;
    ItemStack& s = m_slots[index];
    if (--s.count == 0)
        s = {};
    return true;
}

bool Inventory::move(const ItemRegistry& items, u32 from, u32 to) {
    if (from >= kTotalSlots || to >= kTotalSlots)
        return false;
    if (from == to)
        return true;
    ItemStack& a = m_slots[from];
    ItemStack& b = m_slots[to];
    // A merge leaves both slots holding what they held; a swap must suit both.
    if (!fits(items, to, a) || !fits(items, from, b))
        return false;
    if (!a.empty() && !b.empty() && sameKind(a, b)) {
        const u32 max = items.maxStack(a.item);
        const u32 n = std::min<u32>(a.count, max - std::min<u32>(b.count, max));
        b.count = static_cast<u16>(b.count + n);
        a.count = static_cast<u16>(a.count - n);
        if (a.count == 0)
            a = {};
        return true;
    }
    std::swap(a, b);
    return true;
}

bool Inventory::moveCount(const ItemRegistry& items, u32 from, u32 to, u32 count) {
    if (from >= kTotalSlots || to >= kTotalSlots || from == to || count == 0)
        return false;
    ItemStack& a = m_slots[from];
    ItemStack& b = m_slots[to];
    if (a.empty() || !fits(items, to, a))
        return false;
    u32 n = std::min<u32>(count, a.count);
    if (b.empty()) {
        b = a;
        b.count = static_cast<u16>(n);
    } else {
        if (!sameKind(a, b))
            return false;
        const u32 max = items.maxStack(a.item);
        n = std::min<u32>(n, max - std::min<u32>(b.count, max));
        if (n == 0)
            return false;
        b.count = static_cast<u16>(b.count + n);
    }
    a.count = static_cast<u16>(a.count - n);
    if (a.count == 0)
        a = {};
    return true;
}

bool Inventory::equip(const ItemRegistry& items, u32 from) {
    if (from >= kTotalSlots || m_slots[from].empty() || !items.valid(m_slots[from].item))
        return false;
    const ItemDesc& d = items.info(m_slots[from].item);
    const u32 to = d.isShield() ? kOffhandSlot : armorSlot(d.armor.slot);
    if (to >= kTotalSlots)
        return false;
    if (to != from)
        std::swap(m_slots[from], m_slots[to]);
    return true;
}

bool Inventory::canCraft(const ItemRegistry& items, const Recipe& recipe) const {
    Inventory copy = *this;
    return copy.craft(items, recipe);
}

bool Inventory::craft(const ItemRegistry& items, const Recipe& recipe) {
    if (recipe.output.empty() || !items.valid(recipe.output.item))
        return false;
    Inventory next = *this;
    for (const ItemStack& in : recipe.inputs)
        if (!next.remove(in.item, in.count))
            return false;
    if (next.add(items, {recipe.output.item, recipe.output.count, 0}) != 0)
        return false;
    *this = next;
    return true;
}

} // namespace dc::items
