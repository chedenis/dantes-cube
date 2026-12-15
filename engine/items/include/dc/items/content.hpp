#pragma once
// Data-driven item content: item definitions, block drops and crafting recipes
// loaded from a text file (game/assets/data/content.dcc). See docs/crafting.md
// for the format. Names refer to blocks and items, never numeric ids, so
// content keeps working when other blocks are added or reordered.

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/item.hpp"
#include "dc/items/trading.hpp"
#include "dc/world/block.hpp"

namespace dc::items {

using RecipeId = u16;
inline constexpr RecipeId kNoRecipe = 0xFFFF;

struct Recipe {
    std::string name;               // unique, e.g. "oak_planks_from_log"
    std::vector<ItemStack> inputs;  // shapeless: counts of each item consumed
    ItemStack output;
    // Block that must be within reach to craft ("" = by hand), e.g. "workbench", "furnace".
    std::string station;
    world::BlockId stationBlock = world::kInvalidBlock;
    // station = furnace: cooked in a furnace's input slot with fuel
    // (dc/items/furnace.hpp), never crafted straight from the inventory.
    // The input is a single item.
    bool smelting = false;
    // station = the smithing table ([enchanting] smithing = ...): the first
    // input is the base gear (count 1), the second the addition; the output
    // keeps the base's enchantments and wear (dc/items/enchant.hpp). Never
    // crafted straight from the inventory.
    bool smithing = false;
    // Experience points per output item, given when a furnace's output is
    // taken ("xp = 0.7"; fractions add up per player).
    f32 xp = 0.0f;
};

class RecipeBook {
public:
    RecipeId add(Recipe recipe); // kNoRecipe if the name is taken
    const Recipe& get(RecipeId id) const { return m_recipes[id]; }
    usize size() const { return m_recipes.size(); }
    const std::vector<Recipe>& all() const { return m_recipes; }
    RecipeId find(std::string_view name) const;
    // Recipes that produce `item`.
    std::vector<RecipeId> producing(ItemId item) const;

private:
    std::vector<Recipe> m_recipes;
};

// How a block is mined, from the content file's [mining <tool>] sections.
// `tool` is the right tool (faster); with minTier >= 0 the block only drops
// its item when broken with that tool at that tier or higher (by hand or with
// the wrong tool it takes kUnharvestablePenalty times longer and drops nothing).
struct MiningRule {
    ToolType tool = ToolType::None;
    i8 minTier = -1; // -1: drops when broken by hand
};

// What a creature drops when a player kills it ([loot <creature>] sections:
// "drop = feather 1-2 50%"). Each entry rolls on its own.
struct LootDrop {
    ItemId item = kNoItem;
    u16 min = 1;
    u16 max = 1;
    f32 chance = 1.0f; // 0..1
};
struct LootTable {
    std::string creature; // archetype name (dc/creatures/catalog.hpp)
    std::vector<LootDrop> drops;
    // Experience for the kill ("xp = 1-3"); xpMax < 0 = the default by kind
    // (monsters 5, animals 1-3, villagers none).
    i16 xpMin = 0;
    i16 xpMax = -1;
};

// Extra rules for what a block gives when broken, from its [drop <block>]
// section: "chance = stick 1 20%" rolls on top of the fixed `item` drop (each
// entry on its own, like loot), and "keep = shears" makes that tool give the
// block itself instead, with no chance rolls (shears keep leaves whole).
// "xp = 0-2" gives experience when the block is harvested (not with Gentle),
// and marks it as an ore for Bounty (more of its fixed drop).
struct BlockDropRule {
    std::vector<LootDrop> chance;
    ToolType keepWith = ToolType::None;
    u16 xpMin = 0;
    u16 xpMax = 0;
    bool givesXp() const { return xpMax > 0; }
};

// One brewing step ([brew] section: "water_bottle + glowberry = night_vision_potion"):
// a brewing stand with `ingredient` turns each bottle of `base` into `result`.
struct BrewRecipe {
    ItemId base = kNoItem;
    ItemId ingredient = kNoItem;
    ItemId result = kNoItem;
    bool operator==(const BrewRecipe&) const = default;
};

// Maps a block variant (an east-facing stair, a top slab) to the block players
// hold and get back when they break it. Identity by default.
using BlockFamilyFn = std::function<world::BlockId(world::BlockId)>;

struct Content {
    ItemRegistry items;
    RecipeBook recipes;
    // Blocks the world generates (from the file's [natural] section): with
    // drops and recipes they make every block obtainable, which tests check.
    std::vector<world::BlockId> natural;
    // Blocks that are deliberately unobtainable (lava, bedrock-like hell crust).
    std::vector<world::BlockId> unobtainable;
    // Family block per block id (identity unless a BlockFamilyFn said otherwise).
    std::vector<world::BlockId> blockFamily;
    // Mining rule per family block id (default: no right tool, drops by hand).
    std::vector<MiningRule> mining;
    // What a hoe turns a block into when used on its top face ([till]
    // section, "dirt = farmland"), as (from, to) pairs.
    std::vector<std::pair<world::BlockId, world::BlockId>> tilling;
    // Creature loot, by archetype name.
    std::vector<LootTable> loot;
    // Chance drops and keep-whole tools per family block id (see BlockDropRule;
    // blocks past the end, or with an empty rule, drop only their fixed item).
    std::vector<BlockDropRule> dropRules;
    // Fuel per item id: how many smelts one item burns for ([fuel] section,
    // "coal charcoal = 8", "tag:wood = 0.5" for every item with a tag); 0 = not fuel.
    std::vector<f32> fuel;
    // The block whose recipes are smelting (the "furnace" station), or kInvalidBlock.
    world::BlockId furnaceBlock = world::kInvalidBlock;
    // Plain storage blocks ([storage] section, family blocks): "chests = chest"
    // (27 slots; two side by side open as one 54-slot double chest) and
    // "barrels = barrel" (27 slots, never doubled).
    std::vector<world::BlockId> chests;
    std::vector<world::BlockId> barrels;
    // Beds ([beds] section, "blocks = bed_red ..."): using one sets the spawn point.
    std::vector<world::BlockId> beds;
    // Buckets ([buckets] section): "empty = copper_bucket", "water = water_bucket",
    // "lava = lava_bucket". kNoItem = not in this content.
    ItemId emptyBucket = kNoItem;
    ItemId waterBucket = kNoItem;
    ItemId lavaBucket = kNoItem;
    // Villager professions and their trades ([profession <name>] sections,
    // dc/items/trading.hpp), in file order: ProfessionId indexes this.
    std::vector<Profession> professions;
    // The "campfire" block (dc/items/campfire.hpp), or kInvalidBlock.
    world::BlockId campfireBlock = world::kInvalidBlock;
    // Workstream I stations and items, from the [enchanting] section
    // ("table = enchanting_table", "fuel = azurite", "bookshelf = bookshelf",
    // "anvil = anvil", "grindstone = grindstone", "smithing = smithing_table",
    // "book = book", "enchanted_book = enchanted_book"); kInvalidBlock /
    // kNoItem when missing.
    world::BlockId enchantingTableBlock = world::kInvalidBlock;
    world::BlockId bookshelfBlock = world::kInvalidBlock;
    world::BlockId anvilBlock = world::kInvalidBlock;
    world::BlockId grindstoneBlock = world::kInvalidBlock;
    world::BlockId smithingBlock = world::kInvalidBlock;
    ItemId enchantFuel = kNoItem;   // spent by the enchanting table (azurite)
    ItemId book = kNoItem;          // enchantable into enchantedBook
    ItemId enchantedBook = kNoItem;
    // Brewing (dc/items/brewing.hpp): recipes from the [brew] section, the
    // "brewing_stand" block, and its fuel ([brewing] section, "fuel =
    // brimstone_dust 20": one item powers 20 brews).
    std::vector<BrewRecipe> brewing;
    world::BlockId brewingStandBlock = world::kInvalidBlock;
    ItemId brewingFuel = kNoItem;
    u16 brewsPerFuel = 20;
    // Exploration items ([exploration] section: "map = map", "compass =
    // compass", "clock = clock", "spyglass = spyglass"). Carrying the map item
    // fills the world map (dc/world/map.hpp); holding one shows it. kNoItem =
    // not in this content.
    ItemId mapItem = kNoItem;
    ItemId compassItem = kNoItem;
    ItemId clockItem = kNoItem;
    ItemId spyglassItem = kNoItem;
    u64 hash = 0; // of item names and recipes, compared at connect time

    // Loot for an archetype name, or null.
    const LootTable* lootFor(std::string_view creature) const {
        for (const LootTable& t : loot)
            if (t.creature == creature)
                return &t;
        return nullptr;
    }

    f32 fuelSmelts(ItemId item) const { return item < fuel.size() ? fuel[item] : 0.0f; }
    bool isFurnace(world::BlockId b) const {
        return furnaceBlock != world::kInvalidBlock && familyOf(b) == furnaceBlock;
    }

    bool isChest(world::BlockId b) const { return contains(chests, familyOf(b)); }
    bool isStorage(world::BlockId b) const { return isChest(b) || contains(barrels, familyOf(b)); }
    bool isBed(world::BlockId b) const { return contains(beds, familyOf(b)); }
    bool isCampfire(world::BlockId b) const {
        return campfireBlock != world::kInvalidBlock && familyOf(b) == campfireBlock;
    }

    bool isEnchantingTable(world::BlockId b) const { return isStation(b, enchantingTableBlock); }
    bool isBookshelf(world::BlockId b) const { return isStation(b, bookshelfBlock); }
    bool isAnvil(world::BlockId b) const { return isStation(b, anvilBlock); }
    bool isGrindstone(world::BlockId b) const { return isStation(b, grindstoneBlock); }
    bool isSmithingTable(world::BlockId b) const { return isStation(b, smithingBlock); }
    bool isStation(world::BlockId b, world::BlockId station) const {
        return station != world::kInvalidBlock && familyOf(b) == station;
    }
    bool isBrewingStand(world::BlockId b) const {
        return brewingStandBlock != world::kInvalidBlock && familyOf(b) == brewingStandBlock;
    }
    // The brew that turns `base` with `ingredient` into something, or null.
    const BrewRecipe* brewFor(ItemId base, ItemId ingredient) const {
        for (const BrewRecipe& r : brewing)
            if (r.base == base && r.ingredient == ingredient)
                return &r;
        return nullptr;
    }
    // Whether `ingredient` brews anything at all.
    bool isBrewingIngredient(ItemId ingredient) const {
        for (const BrewRecipe& r : brewing)
            if (r.ingredient == ingredient)
                return true;
        return false;
    }

    world::BlockId familyOf(world::BlockId b) const { return b < blockFamily.size() ? blockFamily[b] : b; }
    // What breaking `b` (any variant) gives.
    ItemStack dropFor(world::BlockId b) const { return items.dropFor(familyOf(b)); }
    // Chance drops and keep tool of `b` (any variant), or null.
    const BlockDropRule* dropRuleFor(world::BlockId b) const {
        const world::BlockId f = familyOf(b);
        return f < dropRules.size() ? &dropRules[f] : nullptr;
    }
    // How `b` (any variant) is mined.
    MiningRule miningFor(world::BlockId b) const {
        const world::BlockId f = familyOf(b);
        return f < mining.size() ? mining[f] : MiningRule{};
    }
    // What a hoe turns `b` into, or kInvalidBlock.
    world::BlockId tilledFrom(world::BlockId b) const {
        for (const auto& [from, to] : tilling)
            if (from == b)
                return to;
        return world::kInvalidBlock;
    }

private:
    static bool contains(const std::vector<world::BlockId>& v, world::BlockId b) {
        for (world::BlockId x : v)
            if (x == b)
                return true;
        return false;
    }
};

struct ContentLoadResult {
    std::vector<std::string> warnings; // unknown names (content not registered yet): skipped
    std::vector<std::string> errors;   // malformed lines
    bool ok() const { return errors.empty(); }
};

// Registers one Block item per registered block whose family is itself (air
// and variants are skipped), then applies the text: [item], [drop],
// [natural], [unobtainable], [recipe], [fuel], [brew], [brewing], [storage],
// [beds], [buckets], [exploration] and [profession] sections. Item keys for this workstream:
// "effect = <name> <amplifier> <seconds> [chance%]" (repeatable), "drink =
// <seconds>", "splash = true", "clears_effects = true", "empty = <item>" (what
// a drink leaves), "shield = <raise seconds> [arc] [disable seconds]".
ContentLoadResult loadContent(std::string_view text, const world::BlockRegistry& blocks, Content& out,
                              const BlockFamilyFn& family = {});

// Reads the file and calls loadContent(); a missing file is an error.
ContentLoadResult loadContentFile(const std::string& path, const world::BlockRegistry& blocks, Content& out,
                                  const BlockFamilyFn& family = {});

// Blocks (by family) that cannot be obtained: not natural or not dropping
// anything obtainable (a natural block that needs a tool tier counts only once
// such a tool is obtainable), and not the output of a recipe whose inputs are
// all obtainable. Used by tests to keep "every block is gettable" true.
std::vector<world::BlockId> unobtainableBlocks(const Content& content, const world::BlockRegistry& blocks,
                                               const BlockFamilyFn& family = {});

} // namespace dc::items
