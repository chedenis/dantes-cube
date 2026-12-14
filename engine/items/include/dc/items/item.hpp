#pragma once
// Item registry. Every block that can be held has a matching item (same name);
// other items (sticks, ingots, later gear) come from the content file. Item id
// 0 is "nothing". Ids are assigned in registration order on both server and
// client from the same content, so they agree; ServerWelcome carries a hash to
// detect a mismatch.

#include <array>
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

// Mining tools (dc/items/tools.hpp has the rules). A tool is the right tool
// for the blocks the content file's [mining <tool>] sections list: it breaks
// them `speed` times faster and harvests them when its tier is high enough.
enum class ToolType : u8 { None = 0, Pickaxe, Shovel, Axe, Hoe, Shears };

// Material tiers, lowest first. Gold mines fast but only at stone tier.
inline constexpr u8 kTierWood = 0;
inline constexpr u8 kTierStone = 1;
inline constexpr u8 kTierIron = 2;
inline constexpr u8 kTierGarnet = 3;
inline constexpr u8 kTierHellfire = 4;

struct ToolStats {
    ToolType type = ToolType::None;
    u8 tier = kTierWood;
    f32 speed = 1.0f; // break-speed multiplier on blocks this tool is right for
};

// Weapons. Swords hit the one target under the crosshair quickly; axes are
// slower and cleave everything in an arc; clubs are slow and knock targets
// far back. Bows shoot the `ammo` item: hold to draw, release to fire.
enum class WeaponClass : u8 { None = 0, Sword, Axe, Club, Bow };

struct WeaponStats {
    WeaponClass type = WeaponClass::None;
    u16 damageMin = 1;     // rolled per hit, inclusive (bows: at full draw)
    u16 damageMax = 1;
    f32 cooldown = 0.4f;   // seconds between swings; bows: seconds to full draw
    f32 reach = 2.5f;      // metres from the eye
    f32 knockback = 3.0f;  // m/s (bows: arrow knockback at full draw)
    f32 arc = 0.0f;        // degrees: > 0 hits every target inside the arc (cleave)
    ItemId ammo = kNoItem; // bows: what each shot uses up
};

// Armour (dc/items/armor.hpp has the damage rules). Each piece goes in the
// one inventory armour slot of its kind (Inventory::armorSlot()).
enum class ArmorSlot : u8 { None = 0, Head, Chest, Legs, Feet };
inline constexpr u32 kArmorSlotCount = 4; // Head, Chest, Legs, Feet

struct ArmorStats {
    ArmorSlot slot = ArmorSlot::None;
    u8 defense = 0;            // armour points; a full set of the best gear is 20
    u8 toughness = 0;          // keeps the defense from melting away against big hits
    f32 fireProtection = 0.0f; // 0..1 cut of lava and fire damage (hellfire gear)
};

// Food (dc/items/hunger.hpp has the hunger rules). Holding the use button
// with a food item eats it after `eatSeconds`: the food bar gains `points`
// (of 20) and saturation gains points * saturation * 2, both capped.
struct FoodStats {
    u8 points = 0;             // 0 = not food
    f32 saturation = 0.0f;     // saturation modifier (bread 0.6, cooked venison 0.8)
    f32 eatSeconds = 1.6f;
    bool alwaysEdible = false; // may be eaten on a full food bar
    ItemId leftover = kNoItem; // given back after eating (a stew's bowl)
};

// One enchantment on an item (dc/items/enchant.hpp has the list and rules).
// `id` is an items::EnchantId; level 0 = empty entry.
struct Enchant {
    u8 id = 0;
    u8 level = 0;
    bool operator==(const Enchant&) const = default;
};
inline constexpr u32 kMaxEnchants = 4; // per item

// Bare hands (and anything that is not a weapon).
inline constexpr WeaponStats kFistStats{WeaponClass::None, 1, 1, 0.4f, 2.5f, 3.0f, 0.0f, kNoItem};

struct ItemDesc {
    std::string name;                    // unique, e.g. "oak_planks", "iron_ingot"
    std::string displayName;             // empty = derived from name ("Iron ingot")
    ItemKind kind = ItemKind::Material;
    u16 maxStack = 64;                   // 1 for unique gear
    world::BlockId block = world::kInvalidBlock; // block placed by this item (Block kind)
    std::vector<std::string> tags;       // free-form, e.g. "fuel", "wood"
    ToolStats tool;                      // type None for everything that is not a tool
    // Uses before the item breaks (tools, weapons); 0 = never wears out.
    // ItemStack::wear counts the uses so far.
    u16 durability = 0;
    // Weapon stats; type None for everything that is not a weapon. Items
    // that are not weapons hit like bare hands (kFistStats).
    WeaponStats weapon;
    // Armour stats; slot None for everything that is not armour.
    ArmorStats armor;
    // Food stats; points 0 for everything that is not food.
    FoodStats food;
    // Enchanting table: how good the offers are (Minecraft: wood 15, stone 5,
    // iron 14 / armour 9, gold 22 / 25, garnet 10, hellfire 15, books 1).
    // 0 = the table refuses it (the anvil may still add a book to it).
    u8 enchantability = 0;
    // Anvil: items that repair it, 25% of durability each ("repair = iron_ingot",
    // "repair = tag:planks"); empty = only another copy repairs it.
    std::vector<ItemId> repairWith;

    bool isFood() const { return food.points > 0; }
    bool isWeapon() const { return weapon.type != WeaponClass::None; }
    bool isArmor() const { return armor.slot != ArmorSlot::None; }
    const WeaponStats& weaponOrFist() const { return isWeapon() ? weapon : kFistStats; }
    bool hasTag(std::string_view tag) const;
};

// A pile of one item. `instance` is 0 for plain stackable items; unique gear
// (rolled affixes) will carry a nonzero server-side instance id and never
// stacks with anything. `wear` is how much of ItemDesc::durability is used up
// (items with durability have max_stack 1, so a stack is one tool).
// `enchants` are the item's enchantments (empty entries have level 0) and
// `repairCost` counts anvil jobs done on it (the anvil's prior-work penalty).
// Stacks only merge when all of these match.
struct ItemStack {
    ItemId item = kNoItem;
    u16 count = 0;
    u32 instance = 0;
    u16 wear = 0;
    std::array<Enchant, kMaxEnchants> enchants{};
    u8 repairCost = 0;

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
