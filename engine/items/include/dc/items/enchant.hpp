#pragma once
// Experience, enchanting, anvils, grindstones and smithing (workstream I).
// Pure functions of the shared content and an explicit seed, like tools.hpp,
// so the server (authoritative) and the client (offer previews, tooltips,
// the XP bar) compute the same numbers.
//
// Experience: players collect points (orbs from ores, kills, smelting and the
// grindstone); points make levels on Minecraft's curve, and the enchanting
// table and anvil spend levels.
//
// Enchantments are our own list covering Minecraft's roles (docs/enchanting.md):
// an item carries up to kMaxEnchants (id, level) pairs in ItemStack::enchants.
// Ids are stable and append-only, like content ids: saves store names.
//
// Stations (blocks named in the content file's [enchanting] section):
//
//   enchanting table  item + azurite; three offers costing 1/2/3 levels and
//                     azurite, strength from bookshelves within 2 blocks
//   anvil             item + same item or enchanted book (combine), or item +
//                     its repair material (ItemDesc::repairWith); costs levels
//   grindstone        strips enchantments (gives some XP back), or joins two
//                     damaged copies of an item
//   smithing table    base gear + addition -> upgraded gear keeping enchantments
//                     and wear (recipes with station = smithing table)

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

// ---- Experience --------------------------------------------------------------

// Points needed to go from `level` to level + 1 (Minecraft Java):
// 2L+7 below 16, 5L-38 below 31, 9L-158 from 31.
u32 xpToNextLevel(u32 level);
// Total points that make exactly `level`.
u32 xpForLevel(u32 level);

struct XpLevel {
    u32 level = 0;
    u32 points = 0;     // into the current level
    f32 progress = 0.0f; // points / xpToNextLevel(level), 0..1 (the bar)
};
XpLevel xpLevelOf(u32 totalPoints);

// Total points after spending `levels` (keeps the same fraction of the bar).
// Returns nullopt when the player has fewer levels.
std::optional<u32> spendLevels(u32 totalPoints, u32 levels);

// Points a player keeps on death (Minecraft: 7 per level, at most 100) and
// drops as orbs; the rest is lost.
u32 xpDroppedOnDeath(u32 totalPoints);

// Orb sizes, largest first (Minecraft's split: 2477, 1237, ... 3, 1), so a
// big reward becomes a few orbs instead of hundreds.
std::vector<u16> splitXpOrbs(u32 points);

// ---- Enchantments ------------------------------------------------------------

enum class EnchantId : u8 {
    None = 0,
    // Melee weapons
    Keen,        // + damage on every hit (sharpness)
    Slayer,      // + more damage against monsters (smite)
    Gust,        // + knockback
    Plunder,     // + extra creature loot (looting)
    // Bows
    Draw,        // + arrow damage (power)
    Recoil,      // + arrow knockback (punch)
    Endless,     // shooting uses no arrows while you hold one (infinity)
    // Tools
    Swift,       // + mining speed (efficiency)
    Gentle,      // blocks drop themselves (silk touch)
    Bounty,      // + extra drops from ores and other drop-changing blocks (fortune)
    // Armour
    Guard,       // less damage from everything armour stops, and lava (protection)
    Emberward,   // much less fire and lava damage (fire protection)
    Arrowward,   // much less arrow damage (projectile protection)
    Featherfall, // much less fall damage; boots only (feather falling)
    Gills,       // longer breath underwater; helmets only (respiration)
    Bramble,     // hurts melee attackers (thorns)
    // Anything that wears
    Sturdy,      // uses wear the item less often (unbreaking)
    Mend,        // collected XP repairs worn gear first (mending); never from the table
    Count
};
inline constexpr usize kEnchantCount = static_cast<usize>(EnchantId::Count);

// What an enchantment may go on.
enum class EnchantTarget : u8 {
    Melee,    // swords, war axes, clubs
    Bow,
    Tool,     // pickaxes, shovels, axes, hoes, shears
    Armor,    // any piece
    Head,
    Feet,
    Wearable, // anything with durability
};

struct EnchantInfo {
    EnchantId id = EnchantId::None;
    std::string_view name;        // stable save name, e.g. "keen"
    std::string_view displayName; // "Keen"
    u8 maxLevel = 1;
    EnchantTarget target = EnchantTarget::Wearable;
    u8 weight = 10;               // how often the table picks it (10 common, 1 very rare)
    // Table power window for level L: [minPower + (L-1)*perLevel, that + span].
    u8 minPower = 1;
    u8 perLevel = 10;
    u8 span = 50;
    bool treasure = false;        // never offered by the table (Mend)
    EnchantId conflictsWith = EnchantId::None; // the other one of an exclusive pair
};

// Every enchantment, indexed by EnchantId (entry 0 is None).
std::span<const EnchantInfo> enchantCatalog();
const EnchantInfo& enchantInfo(EnchantId id);
EnchantId enchantByName(std::string_view name); // None if unknown

// "Keen III": the display name and a roman level (no level for max level 1).
std::string enchantLabel(Enchant e);

// Level of `id` on the stack (0 = not there).
u8 enchantLevel(const ItemStack& stack, EnchantId id);
bool isEnchanted(const ItemStack& stack);
// Adds or raises an enchantment. False when every slot is taken by others.
bool addEnchant(ItemStack& stack, Enchant e);
// Whether `id` may go on `item` at all (target kind), ignoring conflicts.
// Books take anything.
bool enchantFits(const Content& content, ItemId item, EnchantId id);
// Whether `id` conflicts with something already on the stack.
bool enchantConflicts(const ItemStack& stack, EnchantId id);

// ---- Effects (used by the sim and client prediction) ------------------------

// Extra melee damage from Keen and Slayer (Slayer only when `targetIsMonster`).
f32 enchantDamageBonus(const ItemStack& weapon, bool targetIsMonster);
// Arrow damage multiplier from Draw: 1 + 0.25 * (level + 1), 1 with none.
f32 bowDamageMultiplier(const ItemStack& bow);
// Extra knockback in m/s from Gust (melee) or Recoil (bows).
f32 enchantKnockbackBonus(const ItemStack& held);
// Break-speed multiplier from Swift when the tool is right for the block:
// speed + level^2 + 1 (Minecraft), as a factor on the tool speed.
f32 swiftSpeedFactor(const ItemStack& tool, f32 toolSpeed);
// Extra loot rolls from Plunder (0..level).
u32 plunderExtra(const ItemStack& weapon, u64 seed);
// Fortune multiplier on a drop count: Minecraft's ore formula
// (count * max(1, random(0..level+1))).
u32 bountyCount(const ItemStack& tool, u32 count, u64 seed);
// Whether this use wears the item, given Sturdy (armour: 60% + 40% / (L+1);
// everything else 1 / (L+1)).
bool sturdyWears(const ItemStack& stack, bool isArmor, u64 seed);

// Damage-cause classes for armour enchantments.
enum class HitKind : u8 { Other = 0, Attack, Projectile, Fire, Fall };
// Total enchantment protection factor of worn armour for a hit kind
// (Guard 1/level, Emberward 2, Arrowward 2, Featherfall 3; capped at 20),
// each point cutting 4% after armour points.
u32 protectionFactor(std::span<const ItemStack> worn, HitKind kind);
f32 protectionReducedDamage(f32 damage, u32 factor);
// Gills: extra seconds of breath (15 per level, Minecraft-like).
f32 gillsBreathBonus(std::span<const ItemStack> worn);
// Bramble: damage reflected to a melee attacker (0 = none), 15% chance per level.
u16 brambleDamage(std::span<const ItemStack> worn, u64 seed);
// Mend: durability points repaired per XP point (2) and how many points that
// uses for a given amount of wear.
inline constexpr u32 kMendPerXp = 2;

// ---- Enchanting table ------------------------------------------------------

inline constexpr u32 kEnchantOffers = 3;
inline constexpr u32 kMaxBookshelves = 15;
inline constexpr u32 kEnchantItemSlot = 0;   // container slots of a table
inline constexpr u32 kEnchantFuelSlot = 1;   // azurite
inline constexpr u32 kEnchantTableSlots = 2;

struct EnchantOffer {
    u8 cost = 0;       // level needed (0 = no offer); spends offer index + 1 levels and azurite
    Enchant hint{};    // one of the enchantments it will give, shown to the player
};

// The three offers for `item` with `bookshelves` nearby. The player's
// enchant seed fixes them until they enchant something, so reopening the
// table shows the same offers. Empty offers (cost 0) for items that cannot be
// enchanted or are already enchanted.
std::array<EnchantOffer, kEnchantOffers> enchantOffers(const Content& content, const ItemStack& item,
                                                       u32 bookshelves, u32 enchantSeed);

// The enchantments offer `index` gives (same seed as the offers, so the hint
// is always among them). Books become the content's enchanted book.
ItemStack applyEnchantOffer(const Content& content, const ItemStack& item, u32 bookshelves, u32 enchantSeed,
                            u32 index);

// ---- Anvil, grindstone, smithing --------------------------------------------

inline constexpr u32 kStationLeft = 0;   // anvil, grindstone, smithing: first input
inline constexpr u32 kStationRight = 1;  // second input (addition, material, book)
inline constexpr u32 kStationOutput = 2; // preview; taking it spends inputs and levels
inline constexpr u32 kStationSlots = 3;

// An anvil refuses jobs costing this many levels or more ("too expensive").
inline constexpr u32 kAnvilMaxCost = 40;

struct StationResult {
    ItemStack output;        // empty = nothing to make
    u32 levelCost = 0;       // anvil: levels the player spends
    u16 rightUsed = 0;       // how many of the right-hand stack it uses up (repair materials)
    u32 xpReturned = 0;      // grindstone: points given back
    bool tooExpensive = false;
};

// Anvil: repair with material (25% of durability per item, 1 level each),
// combine with the same item (durability of both + 12%) or an enchanted book
// (enchantments join: equal levels go up one, up to max), plus the prior-work
// penalty 2^repairCost - 1 of each input. The output's repairCost goes up by one.
StationResult anvilResult(const Content& content, const ItemStack& left, const ItemStack& right);

// Grindstone: one item (either slot) loses its enchantments (Mend too) and
// prior-work penalty, giving back XP; two copies of the same item join with
// +5% durability and no enchantments. `seed` rolls the XP.
StationResult grindstoneResult(const Content& content, const ItemStack& top, const ItemStack& bottom, u64 seed);

// Smithing: the recipe whose inputs are `base` (count 1) and `addition`
// (any count it needs); the output keeps the base's enchantments, wear and
// repairCost. kNoRecipe if none.
RecipeId smithingRecipeFor(const Content& content, const ItemStack& base, const ItemStack& addition);
StationResult smithingResult(const Content& content, const ItemStack& base, const ItemStack& addition);

// Bookshelves counted by the table at `table`: every bookshelf block within
// the 5x5 ring around it (one block gap, same level and one above), capped at
// kMaxBookshelves. `isBookshelf(dx, dy, dz)` looks the offset up.
template <class IsBookshelf> u32 countBookshelves(IsBookshelf isBookshelf) {
    u32 n = 0;
    for (i32 dy = 0; dy <= 1; ++dy)
        for (i32 dz = -2; dz <= 2; ++dz)
            for (i32 dx = -2; dx <= 2; ++dx)
                if ((dx == -2 || dx == 2 || dz == -2 || dz == 2) && isBookshelf(dx, dy, dz))
                    ++n;
    return n < kMaxBookshelves ? n : kMaxBookshelves;
}

// ---- Saving ------------------------------------------------------------------

// Extra tokens for a saved slot line: " ench keen 3 sturdy 1 rc 2" (empty
// when the stack has no enchantments and no repair cost). Saves of every kind
// (players, furnaces, chests) append these after the instance and wear.
std::string encodeStackExtras(const ItemStack& stack);
// Reads tokens written by encodeStackExtras (the rest of a slot line after
// "ench"/"rc"); unknown enchantment names are skipped. False on a malformed line.
bool decodeStackExtras(std::string_view rest, ItemStack& stack);

} // namespace dc::items
