#pragma once
// Item registry. Every block that can be held has a matching item (same name);
// other items (sticks, ingots, later gear) come from the content file. Item id
// 0 is "nothing". Ids are assigned in registration order on both server and
// client from the same content, so they agree; ServerWelcome carries a hash to
// detect a mismatch.

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::items {

using ItemId = u16;
inline constexpr ItemId kNoItem = 0;

// Broad item category. Block items place a block; the rest are reserved for
// the Diablo-style loot that comes later (tools, weapons, armour, potions).
enum class ItemKind : u8 { Block, Material, Tool, Weapon, Armor, Consumable };

struct ItemDesc {
    std::string name;                    // unique, e.g. "oak_planks", "iron_ingot"
    std::string displayName;             // empty = derived from name ("Iron ingot")
    ItemKind kind = ItemKind::Material;
    u16 maxStack = 64;                   // 1 for unique gear
    world::BlockId block = world::kInvalidBlock; // block placed by this item (Block kind)
    std::vector<std::string> tags;       // free-form, e.g. "fuel", "wood"

    bool hasTag(std::string_view tag) const;
};

// A pile of one item. `instance` is 0 for plain stackable items; unique gear
// (rolled affixes, durability) will carry a nonzero server-side instance id
// and never stacks with anything.
struct ItemStack {
    ItemId item = kNoItem;
    u16 count = 0;
    u32 instance = 0;

    bool empty() const { return item == kNoItem || count == 0; }
    bool operator==(const ItemStack&) const = default;
};

class ItemRegistry {
public:
    ItemRegistry(); // registers kNoItem as "none"

    // Returns the new id, or kNoItem if the name is taken or the registry is full.
    ItemId add(ItemDesc desc);

    const ItemDesc& info(ItemId id) const { return m_items[id]; }
    std::optional<ItemId> find(std::string_view name) const;
    usize size() const { return m_items.size(); }
    bool valid(ItemId id) const { return id != kNoItem && id < m_items.size(); }
    u16 maxStack(ItemId id) const { return valid(id) ? m_items[id].maxStack : u16{0}; }

    // The item that places `block`, or kNoItem.
    ItemId itemForBlock(world::BlockId block) const;

    // What breaking `block` gives. Defaults to one of the block's own item;
    // setDrop() overrides it (grass gives dirt, iron ore stays ore, ...).
    // An empty stack means the block drops nothing.
    void setDrop(world::BlockId block, ItemStack drop);
    ItemStack dropFor(world::BlockId block) const;

    static std::string defaultDisplayName(std::string_view name);

private:
    std::vector<ItemDesc> m_items;
    std::unordered_map<std::string, ItemId> m_byName;
    std::unordered_map<world::BlockId, ItemId> m_byBlock;
    std::unordered_map<world::BlockId, ItemStack> m_drops;
};

} // namespace dc::items
